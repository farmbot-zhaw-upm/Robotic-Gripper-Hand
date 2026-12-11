#include <stdint.h>
#include <string.h>

#include "esp_log.h"
#include "host/ble_hs.h"

#include "nimble_gatt.h"
#include "arm.h"               /* arm_cmd_t, arm_submit, CMD_BYTES_LENGTH */

#define TAG "BLE_GATT"

/* ---------------------------------------------------------------------- */
/* UUIDs de 128 bits del servicio propio del brazo                         */
/* Base: 4f1cXXXX-7b2e-4d9a-9c3e-2a5b8e7d1f60                              */
/* IMPORTANTE: BLE_UUID128_INIT recibe los bytes en orden inverso          */
/* (little-endian), empezando por el último byte del UUID.                 */
/* ---------------------------------------------------------------------- */

// Servicio del brazo: 4f1c0001-7b2e-4d9a-9c3e-2a5b8e7d1f60
static const ble_uuid128_t gatt_svc_uuid =
    BLE_UUID128_INIT(0x60, 0x1f, 0x7d, 0x8e, 0x5b, 0x2a, 0x3e, 0x9c,
                     0x9a, 0x4d, 0x2e, 0x7b, 0x01, 0x00, 0x1c, 0x4f);

// Característica Comando (WRITE): 4f1c0002-7b2e-4d9a-9c3e-2a5b8e7d1f60
static const ble_uuid128_t gatt_chr_cmd_uuid =
    BLE_UUID128_INIT(0x60, 0x1f, 0x7d, 0x8e, 0x5b, 0x2a, 0x3e, 0x9c,
                     0x9a, 0x4d, 0x2e, 0x7b, 0x02, 0x00, 0x1c, 0x4f);

// Característica Estado (READ + NOTIFY): 4f1c0003-7b2e-4d9a-9c3e-2a5b8e7d1f60
static const ble_uuid128_t gatt_chr_status_uuid =
    BLE_UUID128_INIT(0x60, 0x1f, 0x7d, 0x8e, 0x5b, 0x2a, 0x3e, 0x9c,
                     0x9a, 0x4d, 0x2e, 0x7b, 0x03, 0x00, 0x1c, 0x4f);

// NimBLE rellena este handle al registrar el servicio; se usará para las notificaciones
static uint16_t gatt_status_val_handle;

/* ---------------------------------------------------------------------- */
/* Servicio de paso de comandos                                            */
/* El cliente escribe CMD_BYTES_LENGTH (7) bytes en la característica      */
/* Comando, en el mismo orden que por UART:                                */
/*   [0] gripper  [1] rotation  [2] wrist  [3] elbow                       */
/*   [4] shoulder [5] base      [6] flags                                  */
/* Aquí solo se encola con arm_submit(); NUNCA mover los servos desde este  */
/* callback: corre en la tarea host de NimBLE y la bloquearía.              */
/* ---------------------------------------------------------------------- */
static int gatt_cmd_write(uint16_t conn_handle, struct os_mbuf *om)
{
    uint8_t buf[CMD_BYTES_LENGTH];
    uint16_t len = 0;

    // PASO 1: el comando tiene que medir exactamente 7 bytes
    if (OS_MBUF_PKTLEN(om) != CMD_BYTES_LENGTH) {
        ESP_LOGW(TAG, "comando con longitud incorrecta; len=%d (esperado %d)",
                 OS_MBUF_PKTLEN(om), CMD_BYTES_LENGTH);
        return BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;
    }

    // PASO 2: copiar el mbuf (puede venir fragmentado) a un buffer plano
    int rc = ble_hs_mbuf_to_flat(om, buf, sizeof(buf), &len);
    if (rc != 0) {
        return BLE_ATT_ERR_UNLIKELY;
    }

    ESP_LOGI(TAG, "comando recibido; conn_handle=%d", conn_handle);
    ESP_LOG_BUFFER_HEX(TAG, buf, len);

    // PASO 3: bytes -> arm_cmd_t
    arm_cmd_t cmd = {
        .type = CMD_POSE,
        .pose = {
            .gripper  = buf[0],
            .rotation = buf[1],
            .wrist    = buf[2],
            .elbow    = buf[3],
            .shoulder = buf[4],
            .base     = buf[5],
            .flags    = buf[6],
        },
    };

    // PASO 4: encolar (no bloquea). Si falla, el cliente ve un error de escritura
    esp_err_t err = arm_submit(&cmd);
    if (err != ESP_OK) {
        // ESP_ERR_NO_MEM: cola llena | ESP_ERR_INVALID_STATE: falta arm_init()
        ESP_LOGW(TAG, "no se pudo encolar el comando; err=%s", esp_err_to_name(err));
        return BLE_ATT_ERR_INSUFFICIENT_RES;
    }

    return 0;
}

/* ---------------------------------------------------------------------- */
/* Callback de acceso: NimBLE lo llama cuando el cliente lee o escribe     */
/* ---------------------------------------------------------------------- */
static int gatt_access_cb(uint16_t conn_handle, uint16_t attr_handle,
                          struct ble_gatt_access_ctxt *ctxt, void *arg)
{
    (void)attr_handle;
    (void)arg;

    const ble_uuid_t *uuid = ctxt->chr->uuid;
    int rc;

    switch (ctxt->op) {

    case BLE_GATT_ACCESS_OP_READ_CHR:
        if (ble_uuid_cmp(uuid, &gatt_chr_status_uuid.u) == 0) {
            // Valor provisional hasta integrar el estado real del brazo
            const char *status = "IDLE";
            rc = os_mbuf_append(ctxt->om, status, strlen(status));
            return (rc == 0) ? 0 : BLE_ATT_ERR_INSUFFICIENT_RES;
        }
        break;

    case BLE_GATT_ACCESS_OP_WRITE_CHR:
        if (ble_uuid_cmp(uuid, &gatt_chr_cmd_uuid.u) == 0) {
            return gatt_cmd_write(conn_handle, ctxt->om);
        }
        break;

    default:
        break;
    }

    // Operación o característica no esperada
    return BLE_ATT_ERR_UNLIKELY;
}

/* ---------------------------------------------------------------------- */
/* Tabla de servicios GATT                                                 */
/* ---------------------------------------------------------------------- */
static const struct ble_gatt_svc_def gatt_svcs[] = {
    {
        .type = BLE_GATT_SVC_TYPE_PRIMARY,
        .uuid = &gatt_svc_uuid.u,
        .characteristics = (struct ble_gatt_chr_def[]) {
            {
                // Comando: el cliente envía 7 bytes con la pose -> arm_submit()
                .uuid = &gatt_chr_cmd_uuid.u,
                .access_cb = gatt_access_cb,
                .flags = BLE_GATT_CHR_F_WRITE,
            },
            {
                // Estado: el cliente lo lee o se suscribe a notificaciones
                .uuid = &gatt_chr_status_uuid.u,
                .access_cb = gatt_access_cb,
                .flags = BLE_GATT_CHR_F_READ | BLE_GATT_CHR_F_NOTIFY,
                .val_handle = &gatt_status_val_handle,
            },
            {0} // fin de características
        },
    },
    {0} // fin de servicios
};

/* ---------------------------------------------------------------------- */
/* API pública (nimble_gatt.h)                                             */
/* ---------------------------------------------------------------------- */
int gatt_svc_init(void)
{
    int rc;

    // PASO 1: reservar memoria para los servicios, características y descriptores
    rc = ble_gatts_count_cfg(gatt_svcs);
    if (rc != 0) {
        ESP_LOGE(TAG, "error al contar la configuración GATT; rc=%d", rc);
        return rc;
    }

    // PASO 2: añadir la tabla; se registra de verdad cuando arranca el host
    rc = ble_gatts_add_svcs(gatt_svcs);
    if (rc != 0) {
        ESP_LOGE(TAG, "error al añadir los servicios GATT; rc=%d", rc);
        return rc;
    }

    return 0;
}
