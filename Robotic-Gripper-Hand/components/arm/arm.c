#include <stddef.h>          /* NULL */
#include <stdbool.h>
#include <math.h>            /* FABRIK: sqrtf, atan2f... */
#include "arm.h"             /* siempre el primero */
#include "servo_pwm.h"       /* servo_set_angle, joints */
#include "board_pins.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include "esp_log.h"
#include "telemetry.h"         /* telemetry_report_arm, status_t */
#include "adc_sensor.h"        /* read_adc_status: sensor de la pinza */

#define ARM_DEMO_FADE_MS 2000
#define ARM_COORDS_FADE_MS 5000   // lo que tarda cada articulación en arm_set_coordinates
#define ARM_TASK_PRIORITY 5
#define GRIPPER_OPEN_MS    2000   // lo que tarda la pinza en abrirse
#define GRIPPER_STEP_TICKS 1      // espera entre grado y grado al cerrar (1 tick = 10 ms con CONFIG_FREERTOS_HZ=100)
#define GRIPPER_BACKOFF_DEG 3     // al detectar el objeto, la pinza vuelve estos grados (el angulo mandado va por delante del real)

// Códigos de error que se reportan a telemetry
#define NO_ERROR            0
#define ARM_ERR_UNREACHABLE 1   // coordenadas fuera del alcance
#define ARM_ERR_UNKNOWN_CMD 2   // type desconocido

static const char *TAG = "arm";
static QueueHandle_t command_queue;
static esp_err_t gripper_movement(float degrees);   // definida mas abajo; la usa arm_set_coordinates
static arm_pose_t rest_pose = { .gripper_angle = 140, .rotation_angle = 69, .wrist_angle = 150, .elbow_angle = 180, .shoulder_angle = 170, .base_angle = 60 };

/*
 * !!! REVISAR (FABRIK): esta parte NO es el codigo original de la rama 'algorithm'.
 * El original usaba la libreria Fabrik2D de Arduino (C++), que no existe en ESP-IDF:
 *     Fabrik2D fabrik(4, lengths);
 *     fabrik.solve2(x, y, z, tool_angle, lengths);
 *     fabrik.getBaseAngle();  fabrik.getAngle(0..2);
 * Se ha reescrito en C con la misma idea (en el merge con arm-uart):
 *   - La base se calcula con atan2(y, x).
 *   - Con el angulo de ataque fijo se calcula donde queda la muneca (a L3 de la punta)
 *     y FABRIK resuelve solo hombro -> codo -> muneca (antes solve2 hacia toda la cadena).
 *   - Se renombran Atack_angle -> s_attack_angle_deg y lengths -> s_lengths (mismos valores).
 *   - Nuevo: limite 0..180 (clamp_deg) y error si el punto no es alcanzable.
 * Partes afectadas: estas variables, clamp_deg, place_at_distance, fabrik_solve
 * y arm_set_coordinates (todas marcadas con "REVISAR (FABRIK)").
 * Movido de servo_pwm.c a arm.c: servo_pwm mueve un servo; la cinematica es del brazo.
 * Pendiente: desfase/sentido de cada servo. Codo: sentido invertido y desfase
 * ELBOW_STRAIGHT_DEG (provisional). Hombro y muneca sin revisar.
 */
////////////Variables para el fabrik  -- REVISAR (FABRIK)
/* Angulo de ataque de la pinza respecto a la horizontal, en grados.
 * Fijo a 0 para que entre de frente; se puede hacer configurable por el usuario. */
static float s_attack_angle_deg = 0.0f;

/* Longitudes en mm: [Shoulder->Elbow, Elbow->Wrist, Wrist->PuntaPinza] */
static const float s_lengths[3] = {105.0f, 100.0f, 175.0f};

/* Codo: el servo va al reves que el angulo de FABRIK. FABRIK cuenta positivo
 * hacia atras (antihorario, con r hacia delante y z hacia arriba); el servo,
 * con mas grados, lleva el antebrazo hacia delante.
 * ELBOW_STRAIGHT_DEG = grados del servo con el antebrazo recto, en linea con el
 * brazo (angulo relativo 0). PROVISIONAL: medirlo en el brazo. */
#define ELBOW_STRAIGHT_DEG 90.0f

#define FABRIK_MAX_ITER   20
#define FABRIK_TOL_MM     0.5f

typedef struct { float r; float z; } point2d_t;   /* r = distancia horizontal, z = altura */

/* Posiciones del codo y la muneca de la ultima solucion. FABRIK parte de aqui,
 * asi el brazo no cambia de configuracion (codo arriba) entre llamadas. */
static point2d_t s_elbow = {0.0f, 120.0f};
static point2d_t s_wrist = {120.0f, 120.0f};

/* REVISAR (FABRIK): funciones auxiliares nuevas, no estaban en 'algorithm' */
static float clamp_deg(float deg)
{
    if (deg < SERVO_ANGLE_MIN_DEG) return SERVO_ANGLE_MIN_DEG;
    if (deg > SERVO_ANGLE_MAX_DEG) return SERVO_ANGLE_MAX_DEG;
    return deg;
}

/* Coloca 'p' a distancia 'len' de 'anchor', en la direccion anchor->p */
static point2d_t place_at_distance(point2d_t anchor, point2d_t p, float len)
{
    float dr = p.r - anchor.r;
    float dz = p.z - anchor.z;
    float d  = sqrtf(dr * dr + dz * dz);
    if (d < 1e-6f) {            /* puntos coincidentes: direccion arbitraria */
        dr = 0.0f; dz = 1.0f; d = 1.0f;
    }
    point2d_t out = { anchor.r + dr * len / d, anchor.z + dz * len / d };
    return out;
}

/*
 * REVISAR (FABRIK): sustituye a fabrik.solve2() de la libreria Fabrik2D.
 * FABRIK de 2 segmentos en el plano del brazo. El hombro esta fijo en (0,0).
 * Mueve s_elbow y s_wrist para que la muneca llegue a 'target'.
 * Devuelve false si el objetivo esta fuera del alcance.
 */
static bool fabrik_solve(point2d_t target)
{
    const point2d_t shoulder = {0.0f, 0.0f};
    const float l1 = s_lengths[0];
    const float l2 = s_lengths[1];

    float dist = sqrtf(target.r * target.r + target.z * target.z);
    if (dist > l1 + l2 || dist < fabsf(l1 - l2))
        return false;

    for (int i = 0; i < FABRIK_MAX_ITER; i++) {
        /* Hacia atras: la muneca al objetivo, el codo detras */
        s_wrist = target;
        s_elbow = place_at_distance(s_wrist, s_elbow, l2);

        /* Hacia delante: el codo vuelve a su distancia del hombro */
        s_elbow = place_at_distance(shoulder, s_elbow, l1);
        s_wrist = place_at_distance(s_elbow, s_wrist, l2);

        float er = s_wrist.r - target.r;
        float ez = s_wrist.z - target.z;
        if (sqrtf(er * er + ez * ez) < FABRIK_TOL_MM)
            break;
    }
    return true;
}

/*
 * REVISAR (FABRIK): pasos 2-5 reescritos sin Fabrik2D; pasos 1, 6 y 7 como en 'algorithm'.
 * Mueve la punta de la pinza a (x, y, z) en mm, con origen en el eje del hombro.
 * Devuelve ESP_ERR_INVALID_ARG (sin mover nada) si el punto no es alcanzable.
 */
esp_err_t arm_set_coordinates(float x, float y, float z)
{
    //1. angulo de ataque --> lo dejamos fijo para que entre de frente, se puede cambiar para que lo seleccione el usuario
    float tool_angle = s_attack_angle_deg * ((float)M_PI / 180.0f); //radianes

    //2. La base gira hacia el punto; el resto del brazo trabaja en ese plano vertical
    float rad_base = atan2f(y, x);
    float r = sqrtf(x * x + y * y);

    //3. Con el angulo de ataque fijo, la muneca queda a L3 de la punta
    point2d_t wrist_target = {
        r - s_lengths[2] * cosf(tool_angle),
        z - s_lengths[2] * sinf(tool_angle)
    };

    //4. Fabrik (hombro -> codo -> muneca)
    if (!fabrik_solve(wrist_target)) {
        ESP_LOGW(TAG, "Target (%.1f, %.1f, %.1f) out of reach", x, y, z);
        return ESP_ERR_INVALID_ARG;
    }

    //5. Sacar los angulos (cada uno relativo al segmento anterior)
    float abs_upper    = atan2f(s_elbow.z, s_elbow.r);
    float abs_forearm  = atan2f(s_wrist.z - s_elbow.z, s_wrist.r - s_elbow.r);
    float rad_shoulder = abs_upper;
    float rad_elbow    = abs_forearm - abs_upper;
    float rad_wrist    = tool_angle - abs_forearm;

    //6. Pasar radianes a grados para usar nuestra funcion
    //////Aqui puedo sumar un desfase de cada motor, podria ser interesante ya que cada motor varia bastante
    const float k = 180.0f / (float)M_PI;
    float deg_base     = clamp_deg(rad_base     * k);
    float deg_shoulder = clamp_deg(rad_shoulder * k);
    float deg_elbow    = clamp_deg(ELBOW_STRAIGHT_DEG - rad_elbow * k);   // sentido invertido
    float deg_wrist    = clamp_deg(rad_wrist    * k);

    //7. Pasar la posicion: abrir la pinza antes de mover y cerrarla al llegar
    gripper_movement(80);       // abrir
    servo_controled_movement(BASE_JOINT, deg_base, ARM_COORDS_FADE_MS);
    servo_controled_movement(ELBOW_JOINT, deg_elbow, ARM_COORDS_FADE_MS);
    servo_controled_movement(SHOULDER_JOINT, deg_shoulder, ARM_COORDS_FADE_MS);
    // La muneca la ultima: su angulo es relativo al antebrazo y solo deja la pinza
    // horizontal con el codo y el hombro ya colocados (si no, la pinza va girando)
    servo_controled_movement(WRIST_JOINT, deg_wrist, ARM_COORDS_FADE_MS);
    gripper_movement(160);      // cerrar: se para antes si el sensor detecta el objeto

    return ESP_OK;

}


static void report(status_t status, int error, const arm_pose_t *pose)
{
    if (pose == NULL)
    {
        telemetry_report_arm(status, error, NULL);
        return;
    }

    telemetry_pose_t p =
    {
        .gripper  = pose->gripper_angle,
        .rotation = pose->rotation_angle,
        .wrist    = pose->wrist_angle,
        .elbow    = pose->elbow_angle,
        .shoulder = pose->shoulder_angle,
        .base     = pose->base_angle,
    };
    telemetry_report_arm(status, error, &p);
}

/* Pose real del brazo: el último ángulo mandado a cada servo (vale también tras FABRIK) */
static void current_pose(arm_pose_t *pose)
{
    pose->gripper_angle  = (uint8_t)lroundf(servo_get_angle(GRIPPER_JOINT));
    pose->rotation_angle = (uint8_t)lroundf(servo_get_angle(ROTATION_WRIST_JOINT));
    pose->wrist_angle    = (uint8_t)lroundf(servo_get_angle(WRIST_JOINT));
    pose->elbow_angle    = (uint8_t)lroundf(servo_get_angle(ELBOW_JOINT));
    pose->shoulder_angle = (uint8_t)lroundf(servo_get_angle(SHOULDER_JOINT));
    pose->base_angle     = (uint8_t)lroundf(servo_get_angle(BASE_JOINT));
}

static void arm_task (void *arg)
{
    arm_cmd_t cmd;

    report(STATUS_IDLE, NO_ERROR, NULL);   
    while(1)
    {
        xQueueReceive(command_queue, &cmd, portMAX_DELAY);

        switch (cmd.type)
        {
            case CMD_POSE:
            {
                arm_pose_t pose =
                {
                    .gripper_angle  = cmd.pose.gripper,
                    .rotation_angle = cmd.pose.rotation,
                    .wrist_angle    = cmd.pose.wrist,
                    .elbow_angle    = cmd.pose.elbow,
                    .shoulder_angle = cmd.pose.shoulder,
                    .base_angle     = cmd.pose.base,
                };

                report(STATUS_BUSY, NO_ERROR, &pose);    // empieza a moverse hacia pose
                arm_set_pose(&pose, ARM_DEMO_FADE_MS);  // bloquea hasta que el brazo llega: no hace falta esperar más
                report(STATUS_DONE, NO_ERROR, &pose);    // ha llegado
                break;
            }

            case CMD_GRIPPER:
            {
                arm_pose_t pose;
                current_pose(&pose);
                pose.gripper_angle = cmd.gripper;               // destino, como en CMD_POSE
                report(STATUS_BUSY, NO_ERROR, &pose);
                arm_set_gripper(cmd.gripper, ARM_DEMO_FADE_MS);
                current_pose(&pose);                            // donde se ha parado (el sensor puede cortar el cierre)
                report(STATUS_DONE, NO_ERROR, &pose);
                break;
            }

            case CMD_COORDS:
                report(STATUS_BUSY, NO_ERROR, NULL);
                if (arm_set_coordinates(cmd.coords.x, cmd.coords.y, cmd.coords.z) != ESP_OK)
                {
                    ESP_LOGW(TAG, "unreachable point x=%d y=%d z=%d", cmd.coords.x, cmd.coords.y, cmd.coords.z);
                    report(STATUS_ERROR, ARM_ERR_UNREACHABLE, NULL);
                }
                else
                {
                    report(STATUS_DONE, NO_ERROR, NULL);   // arm_set_coordinates ya bloquea hasta llegar
                }
                break;

            default:
                ESP_LOGW(TAG, "unknown command type %d", (int)cmd.type);
                report(STATUS_ERROR, ARM_ERR_UNKNOWN_CMD, NULL);
                break;
        }

        // Si no queda nada en la cola, el brazo pasa a estar parado
        if (uxQueueMessagesWaiting(command_queue) == 0)
            report(STATUS_IDLE, NO_ERROR, NULL);

        ESP_LOGI(TAG, "Minimum free stack %u", uxTaskGetStackHighWaterMark(NULL));
    }
}


esp_err_t arm_init(void)
{
    servo_init(GRIPPER_JOINT,  PIN_SERVO_GRIPPER);
    servo_init(ELBOW_JOINT,    PIN_SERVO_ELBOW);
    servo_init(SHOULDER_JOINT, PIN_SERVO_SHOULDER);
    servo_init(BASE_JOINT, PIN_SERVO_BASE);
    servo_init(ROTATION_WRIST_JOINT, PIN_SERVO_ROTATION);
    servo_init(WRIST_JOINT, PIN_SERVO_WRIST);

    // La pinza arranca abierta (80) sin fade: si no, la placa cree que esta en 0 y el
    // primer movimiento pasa por debajo de 80 y empuja contra el tope de apertura
    servo_set_angle(GRIPPER_JOINT, 80, 0);

    command_queue = xQueueCreate (MAX_QUEUE_LENGTH, sizeof(arm_cmd_t));
    if (command_queue == NULL)
        return ESP_ERR_NO_MEM; 

    if(xTaskCreate(arm_task, "arm_cmd_task", 4096, NULL, ARM_TASK_PRIORITY, NULL) != pdPASS) //4096 hasta que tengamos la info de uxTaskGetStackHighWaterMark y lo restemos
    {
        vQueueDelete (command_queue);
        command_queue = NULL;
        return ESP_FAIL;
    }    

    return ESP_OK;
}


/* Abre la pinza (<=80), cierra con sensor (>=160) o mueve a un ángulo intermedio (81..159) */
static esp_err_t gripper_movement (float degrees){
    int i, deg;
    bool status = false;    // al abrir se suelta el objeto: no picked
    float start = servo_get_angle(GRIPPER_JOINT);
    float commanded = start;    // ultimo angulo mandado al cerrar
    deg = limit_range(GRIPPER_JOINT, degrees);
    if (deg <= 80) { ///// open
        servo_controled_movement(GRIPPER_JOINT, 80, GRIPPER_OPEN_MS);
    } else if (deg >= 160) { /// Cerrar
        status = read_adc_status(); // esto seria una funcion que leyese el estado del sensor y actualizase Goodnotes pag 15
        for (i = start; (status == 0 && i <= 160); i++) {
            // Un grado de golpe, sin fade (con menos de 20 ms el LEDC avisa "fade too fast").
            // servo_set_angle no aplica limit_range: se aplica aquí para no bajar de 80
            commanded = limit_range(GRIPPER_JOINT, i);
            servo_set_angle(GRIPPER_JOINT, commanded, 0);
            vTaskDelay(GRIPPER_STEP_TICKS);     // dar tiempo al servo a moverse antes de leer el sensor
            status = read_adc_status();
        }
        if (status) {
            // Tocado: el servo aun no ha llegado a 'commanded' y seguiria apretando. Se abre un poco
            servo_set_angle(GRIPPER_JOINT, limit_range(GRIPPER_JOINT, commanded - GRIPPER_BACKOFF_DEG), 0);
        }
    } else { /// Ángulo intermedio: mover directamente sin cerrar del todo
        servo_controled_movement(GRIPPER_JOINT, deg, GRIPPER_OPEN_MS);
    }
    telemetry_report_picked(status);
    return ESP_OK;
}

esp_err_t arm_set_pose(arm_pose_t *pose, uint32_t fade_ms)
{
    if (pose == NULL)
        return ESP_ERR_INVALID_ARG;

    servo_controled_movement(ROTATION_WRIST_JOINT, pose->rotation_angle, fade_ms);
    servo_controled_movement(WRIST_JOINT, pose->wrist_angle, fade_ms);
    servo_controled_movement(ELBOW_JOINT, pose->elbow_angle, fade_ms);
    servo_controled_movement(SHOULDER_JOINT, pose->shoulder_angle, fade_ms);
    servo_controled_movement(BASE_JOINT, pose->base_angle, fade_ms);
    gripper_movement(pose->gripper_angle);      // la pinza no va directa: se para al detectar el objeto

    return ESP_OK;
}

esp_err_t arm_set_gripper(uint8_t angle, uint32_t fade_ms)
{
    (void)fade_ms;                      // gripper_movement usa sus propios tiempos
    return gripper_movement(angle);     // al cerrar se para al detectar el objeto
}

esp_err_t arm_submit(const arm_cmd_t *cmd)
{ 
    if (cmd == NULL || command_queue == NULL)
        return ESP_ERR_INVALID_STATE;
    if (xQueueSend(command_queue, cmd, 0) != pdTRUE)
        return ESP_ERR_NO_MEM;

    return ESP_OK;
}
