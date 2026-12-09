#include <stddef.h>
#include <stdbool.h>
#include <math.h>
#include "esp_log.h"
#include "driver/ledc.h"
#include "servo_pwm.h"


static const char *TAG = "SERVO";

/* Anchura del pulso para los extremos del recorrido (valores de TU motor) */
#define PULSE_AT_MIN_DEG_US  500U    /* tiempo a 1 para el angulo minimo */
#define PULSE_AT_MAX_DEG_US  2500U   /* tiempo a 1 para el angulo maximo */ //Según lo hablado, debería de ser hasta 2ms o 2000us. Lo he cambiado de 2500 a 2000 pero lo dejo indicado por si acaso.

/* Parametros de la señal PWM */
#define SERVO_FREQ_HZ        50
#define SERVO_PERIOD_US      20000U
#define SERVO_DUTY_BITS      14
#define SERVO_DUTY_COUNTS    (1UL << SERVO_DUTY_BITS)   /* 2^resolucion */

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
 * y servo_set_coordenates (todas marcadas con "REVISAR (FABRIK)").
 * Pendiente: desfase/sentido de cada servo (el codo sale negativo y se queda en 0).
 */
////////////Variables para el fabrik  -- REVISAR (FABRIK)
/* Angulo de ataque de la pinza respecto a la horizontal, en grados.
 * Fijo a 0 para que entre de frente; se puede hacer configurable por el usuario. */
static float s_attack_angle_deg = 0.0f;

/* Longitudes en mm: [Shoulder->Elbow, Elbow->Wrist, Wrist->PuntaPinza] */
static const float s_lengths[3] = {105.0f, 100.0f, 180.0f};

#define FABRIK_MAX_ITER   20
#define FABRIK_TOL_MM     0.5f

typedef struct { float r; float z; } point2d_t;   /* r = distancia horizontal, z = altura */

/* Posiciones del codo y la muneca de la ultima solucion. FABRIK parte de aqui,
 * asi el brazo no cambia de configuracion (codo arriba) entre llamadas. */
static point2d_t s_elbow = {0.0f, 120.0f};
static point2d_t s_wrist = {120.0f, 120.0f};

static bool s_driver_ready = false;   /* timer + fade se configuran una sola vez */
static int s_gpio_map[TOTAL_JOINTS];

//////////////////////////////////////////////////////////////////////////////////////////
// functions for calculation
//////////////////////////////////////////////////////////////////////////////////////////

static uint32_t degrees_to_duty(float degrees) 
{
    float fraction = (degrees - SERVO_ANGLE_MIN_DEG) /
                     (SERVO_ANGLE_MAX_DEG - SERVO_ANGLE_MIN_DEG);

    float pulse_us = PULSE_AT_MIN_DEG_US +
                     fraction * (PULSE_AT_MAX_DEG_US - PULSE_AT_MIN_DEG_US);

    return (uint32_t)(pulse_us * SERVO_DUTY_COUNTS / SERVO_PERIOD_US);
}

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

//////////////////////////////////////////////////////////////////////////////////////////
//configuration functions
//////////////////////////////////////////////////////////////////////////////////////////

static esp_err_t driver_setup(void)
{
    ledc_timer_config_t timer = 
    {
        .speed_mode      = LEDC_LOW_SPEED_MODE,
        .duty_resolution = LEDC_TIMER_14_BIT,
        .timer_num       = LEDC_TIMER_0,
        .freq_hz         = SERVO_FREQ_HZ,
        .clk_cfg         = LEDC_AUTO_CLK
    };
    esp_err_t err = ledc_timer_config(&timer);
    if (err != ESP_OK) 
    {
        return err;
    }

    /* INVALID_STATE = el servicio de fade ya estaba instalado (otro modulo): no es un error */
    err = ledc_fade_func_install(0);
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) 
    {
        return err;
    }

    s_driver_ready = true;
    return ESP_OK;
}

esp_err_t servo_init(servo_joint_t joint, int gpio)
{
    
    if ((joint < 0) || (joint >= TOTAL_JOINTS))
        return ESP_ERR_INVALID_ARG;

    if (!s_driver_ready) 
    {
        esp_err_t err = driver_setup();
        if (err != ESP_OK) 
        {
            return err;
        }
    }

    ledc_channel_config_t channel = 
    {
        .gpio_num   = gpio,
        .speed_mode = LEDC_LOW_SPEED_MODE,
        .channel    = (ledc_channel_t)joint,
        .intr_type  = LEDC_INTR_DISABLE,
        .timer_sel  = LEDC_TIMER_0,
        .duty       = 0,
        .hpoint     = 0
    };
    esp_err_t err = ledc_channel_config(&channel);
    if (err != ESP_OK) 
    {
        return err;
    }

    s_gpio_map[joint] = gpio;
    ESP_LOGI(TAG, "Servo on GPIO %d, LEDC channel %d", gpio, (int)joint);
    return ESP_OK;
}

/* 
VALE VOY A DEJAR ESTA FUNCION AQUI QUE LO QUE HARIA SERIA LIMITAR EL BRAZO DE 1-179, sin embargo creo que no seria la solucion correcta, 
ya que no haria el movimiento correcto y acumulariamos error hasta el fin del mundo. 
GEMINI ME HA DICHO ESTO :
"
Muchas veces el servo corta la fuente en 0° y 180° porque los tiempos de pulso definidos en tu código (PULSE_AT_MIN_DEG_US y PULSE_AT_MAX_DEG_US, típicamente 500 µs y 2500 µs) superan ligeramente el recorrido físico real de los engranajes.

    Qué hacer: Reduce un poco ese margen en tus constantes (por ejemplo, usa 560 µs para 0° y 2440 µs para 180°). De este modo podrás seguir usando el rango 0° a 180° en tu código sin que el motor llegue a hacer tope físico.

    Verificación: Envía el servo sin carga a 0° y 180°. El motor no debe emitir ningún zumbido ni vibración al detenerse y el consumo de la fuente debe caer en picado al instante de llegar.
"
ASI QUE NO SE EXACTAMENTE QUE QUEREIS HACER EN ESTE CASO, 




int limit_range (servo_joint_t joint,float degrees){
    int aux; 
    if(joint == SHOULDER_JOINT){
        if(degrees < 5){
            aux = 5; 
        }
    }else {
        if(degrees < 1){
            aux = 1; 
        }
    }
        
    if(degrees > 179){
        aux = 179;
    }
    return aux;

}


*/

//////////////////////////////////////////////////////////////////////////////////////////
// momevement functions
//////////////////////////////////////////////////////////////////////////////////////////

esp_err_t servo_set_angle(servo_joint_t joint, float degrees, uint32_t fade_ms)
{   
    if ((joint < 0) || (joint >= TOTAL_JOINTS))
        return ESP_ERR_INVALID_ARG;
    
    uint32_t duty = degrees_to_duty(degrees);
    ledc_channel_t ch = (ledc_channel_t)joint;

    if (fade_ms == 0) 
    {
        esp_err_t err = ledc_set_duty(LEDC_LOW_SPEED_MODE, ch, duty);
        if (err != ESP_OK) 
        {
            return err;
        }
        return ledc_update_duty(LEDC_LOW_SPEED_MODE, ch);
    }

    esp_err_t err = ledc_set_fade_with_time(LEDC_LOW_SPEED_MODE, ch, duty, fade_ms);
    if (err != ESP_OK) 
    {
        return err;
    }
    return ledc_fade_start(LEDC_LOW_SPEED_MODE, ch, LEDC_FADE_NO_WAIT);
}


esp_err_t servo_controled_movement(servo_joint_t joint, float degrees, uint32_t fade_ms)
{
    //LLAMAR AQUI A LIMIT RANGE
    float deg = degrees / 3;  
    uint32_t start_ms = (uint32_t)(fade_ms * 0.4);
    uint32_t mid_ms = (uint32_t)(fade_ms * 0.2);

    servo_set_angle(joint, deg, start_ms);
    servo_set_angle(joint, deg, start_ms);
    servo_set_angle(joint, deg, start_ms);

    return ESP_OK;

}

/*
 * REVISAR (FABRIK): pasos 2-5 reescritos sin Fabrik2D; pasos 1, 6 y 7 como en 'algorithm'.
 * Mueve la punta de la pinza a (x, y, z) en mm, con origen en el eje del hombro.
 * Devuelve ESP_ERR_INVALID_ARG (sin mover nada) si el punto no es alcanzable.
 */
esp_err_t servo_set_coordenates (float x, float y, float z)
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
    float deg_elbow    = clamp_deg(rad_elbow    * k);
    float deg_wrist    = clamp_deg(rad_wrist    * k);

    //7. Pasar la posicion
    servo_controled_movement(BASE_JOINT, deg_base, 5000);
    servo_controled_movement(SHOULDER_JOINT, deg_shoulder, 5000);
    servo_controled_movement(ELBOW_JOINT, deg_elbow, 5000);
    servo_controled_movement(WRIST_JOINT, deg_wrist, 5000);

    return ESP_OK;

}

/*
esp_err_t gripper_movement (gripper_pose position){
    int i, status; 
    if(position == GRIPPER_OPEN){
        servo_controled_movement(GRIPPER_JOINT, 179, 5000); ////////////////////////////////////////REVISAR 
    }else{
        status = read_status(); // esto seria una funcion que leyese el estado del sensor y actualizase Goodnotes pag 15
        for(i = 179;(status == 0 && i >= 0) ; i--){
            servo_controled_movement(GRIPPER_JOINT, i, 10);//lo he dejado como int, 1 agarrado 0 vacio??
            status = read_status ();
        }
        
    }
}
*/

