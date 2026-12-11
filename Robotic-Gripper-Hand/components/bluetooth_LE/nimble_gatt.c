#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "esp_log.h"
#include "host/ble_hs.h"

#include "nimble_gatt.h"
#include "arm.h"               /* arm_cmd_t, arm_submit, CMD_BYTES_LENGTH */

#define TAG "BLE_GATT"

#define GATT_CMD_MAX_LEN        24   // lo más largo que se copia del mbuf (palabras y 7 bytes)

/* ---------------------------------------------------------------------- */
/* Posiciones predefinidas (grados 0..180) para los comandos de texto      */
/* Orden de arm_cmd_t: gripper, rotation, wrist, elbow, shoulder, base     */
/* ---------------------------------------------------------------------- */

// RESET (posición de reposo)
#define CMD_RESET_BASE           60
#define CMD_RESET_SHOULDER       170
#define CMD_RESET_ELBOW          180
#define CMD_RESET_WRIST          150
#define CMD_RESET_ROTATION       69
#define CMD_RESET_GRIPPER        140

// UP_RIGHT
#define CMD_UP_RIGHT_BASE        60
#define CMD_UP_RIGHT_SHOULDER    20
#define CMD_UP_RIGHT_ELBOW       50
#define CMD_UP_RIGHT_WRIST       50
#define CMD_UP_RIGHT_ROTATION    69
#define CMD_UP_RIGHT_GRIPPER     100

// Parámetros con '_' al final: si se llamaran como los campos (.gripper...), el
// preprocesador también sustituiría los nombres de los campos
#define GATT_CMD_POSE(base_, shoulder_, elbow_, wrist_, rotation_, gripper_) { \
    .type = CMD_POSE,               \
    .pose = {                       \
        .gripper  = (gripper_),     \
        .rotation = (rotation_),    \
        .wrist    = (wrist_),       \
        .elbow    = (elbow_),       \
        .shoulder = (shoulder_),    \
        .base     = (base_),        \
        .flags    = 0,              \
    },                              \
}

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
/* La característica Comando acepta dos formatos:                          */
/*  - Palabras ASCII predefinidas (RESET, UP_RIGHT; tolera \r\n al final)  */
/*  - CMD_BYTES_LENGTH (7) bytes binarios, en el mismo orden que por UART: */
/*      [0] gripper  [1] rotation  [2] wrist  [3] elbow                    */
/*      [4] shoulder [5] base      [6] flags                               */
/* Aquí solo se encola con arm_submit(); NUNCA mover los servos desde este  */
/* callback: corre en la tarea host de NimBLE y la bloquearía.              */
/* ---------------------------------------------------------------------- */

typedef struct {
    const char *word;
    arm_cmd_t cmd;
} gatt_word_cmd_t;

static const gatt_word_cmd_t gatt_word_cmds[] = {
    { "RESET",    GATT_CMD_POSE(CMD_RESET_BASE,    CMD_RESET_SHOULDER,    CMD_RESET_ELBOW,    CMD_RESET_WRIST,    CMD_RESET_ROTATION,    CMD_RESET_GRIPPER) },
    { "UP_RIGHT", GATT_CMD_POSE(CMD_UP_RIGHT_BASE, CMD_UP_RIGHT_SHOULDER, CMD_UP_RIGHT_ELBOW, CMD_UP_RIGHT_WRIST, CMD_UP_RIGHT_ROTATION, CMD_UP_RIGHT_GRIPPER) },
};

// Encola el comando (no bloquea). Si falla, el cliente ve un error de escritura
static int gatt_cmd_submit(const arm_cmd_t *cmd)
{
    esp_err_t err = arm_submit(cmd);
    if (err != ESP_OK) {
        // ESP_ERR_NO_MEM: cola llena | ESP_ERR_INVALID_STATE: falta arm_init()
        ESP_LOGW(TAG, "no se pudo encolar el comando; err=%s", esp_err_to_name(err));
        return BLE_ATT_ERR_INSUFFICIENT_RES;
    }
    return 0;
}

// Traduce una palabra ASCII (tolerando '\r' y '\n' al final) a su entrada en la tabla.
// Devuelve NULL si no coincide con ningún comando conocido.
static const gatt_word_cmd_t *gatt_translate_word(const uint8_t *buf, uint16_t len)
{
    while (len > 0 && (buf[len - 1] == '\r' || buf[len - 1] == '\n')) {
        len--;
    }

    for (size_t i = 0; i < sizeof(gatt_word_cmds) / sizeof(gatt_word_cmds[0]); i++) {
        size_t word_len = strlen(gatt_word_cmds[i].word);
        if (len == word_len && memcmp(buf, gatt_word_cmds[i].word, len) == 0) {
            return &gatt_word_cmds[i];
        }
    }
    return NULL;
}

static int gatt_cmd_write(uint16_t conn_handle, struct os_mbuf *om)
{
    uint8_t buf[GATT_CMD_MAX_LEN];
    uint16_t len = OS_MBUF_PKTLEN(om);

    // PASO 1: descartar vacío o lo que no cabe en ningún formato
    if (len == 0 || len > GATT_CMD_MAX_LEN) {
        ESP_LOGW(TAG, "comando con longitud incorrecta; len=%d", len);
        return BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;
    }

    // PASO 2: copiar el mbuf (puede venir fragmentado) a un buffer plano
    int rc = ble_hs_mbuf_to_flat(om, buf, sizeof(buf), &len);
    if (rc != 0) {
        return BLE_ATT_ERR_UNLIKELY;
    }

    ESP_LOGI(TAG, "comando recibido; conn_handle=%d len=%d", conn_handle, len);
    ESP_LOG_BUFFER_HEX(TAG, buf, len);

    // PASO 3: palabras predefinidas de la app
    const gatt_word_cmd_t *entry = gatt_translate_word(buf, len);
    if (entry != NULL) {
        ESP_LOGI(TAG, "comando '%s' -> [G=%u R=%u W=%u E=%u S=%u B=%u F=%u]",
                 entry->word,
                 entry->cmd.pose.gripper,  entry->cmd.pose.rotation,
                 entry->cmd.pose.wrist,    entry->cmd.pose.elbow,
                 entry->cmd.pose.shoulder, entry->cmd.pose.base,
                 entry->cmd.pose.flags);
        return gatt_cmd_submit(&entry->cmd);
    }

    // PASO 4: formato binario de 7 bytes -> arm_cmd_t
    if (len == CMD_BYTES_LENGTH) {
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
        ESP_LOGI(TAG, "comando binario -> [G=%u R=%u W=%u E=%u S=%u B=%u F=%u]",
                 cmd.pose.gripper,  cmd.pose.rotation,
                 cmd.pose.wrist,    cmd.pose.elbow,
                 cmd.pose.shoulder, cmd.pose.base,
                 cmd.pose.flags);
        return gatt_cmd_submit(&cmd);
    }

    ESP_LOGW(TAG, "comando no reconocido o longitud incorrecta; len=%d (esperado %d bytes o RESET/UP_RIGHT)",
             len, CMD_BYTES_LENGTH);
    return BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;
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
                // Comando: palabra predefinida ("RESET", "UP_RIGHT") o 7 bytes -> arm_submit()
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
