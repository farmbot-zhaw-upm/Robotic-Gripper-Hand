#include <stddef.h>          /* NULL */
#include "arm.h"             /* siempre el primero */
#include "servo_pwm.h"       /* servo_set_angle, joints */

esp_err_t arm_set_pose(arm_pose_t *pose, uint32_t fade_ms)
{
    if (pose == NULL)
        return ESP_ERR_INVALID_ARG;

    servo_set_angle(BASE_JOINT, pose->base_angle, fade_ms);
    servo_set_angle(SHOULDER_JOINT, pose->shoulder_angle, fade_ms);
    servo_set_angle(ELBOW_JOINT, pose->elbow_angle, fade_ms);
    servo_set_angle(WRIST_JOINT, pose->wrist_angle, fade_ms);
    servo_set_angle(ROTATION_WRIST_JOINT, pose->rotation_angle, fade_ms);
    servo_set_angle(GRIPPER_JOINT, pose->gripper_angle, fade_ms);

    return ESP_OK;

}
