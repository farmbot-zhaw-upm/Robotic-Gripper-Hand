# brazo_robotico (ESP-IDF 5.x, ESP32)

## Estructura
    brazo_robotico/
    ├── CMakeLists.txt
    ├── sdkconfig.defaults      <- COPIAR del proyecto anterior (ver abajo)
    ├── main/                   main.c (solo orquesta) + Kconfig.projbuild (modo de arranque)
    └── components/
        ├── board_config/       board_pins.h: TODOS los pines en un sitio
        ├── wifi_manager/       WiFi STA/AP + NVS (wifi_manager.c) y portal web (wifi_portal.c)
        ├── adc_sensor/         ADC generico (LDR ahora; presion/distancia despues)
        ├── local_display/      7 segmentos + OLED
        ├── servo_pwm/          PWM para servos (multi-articulacion)
        ├── power_mgmt/         DFS + light sleep
        ├── my_ota/             OTA por ThingsBoard (my_ota.c original, sin cambios)
        ├── my_mqtt/            MQTT/ThingsBoard (era mqtt_main.c; NO renombrar la carpeta a "mqtt")
        └── ssd1306/            <- FALTA: libreria externa del OLED

## Compilar
    idf.py set-target esp32
    idf.py menuconfig        # Proyecto brazo robotico -> Modo de arranque
    idf.py build flash monitor

## Modos de arranque (menuconfig)
- Completa: WiFi + sensores + MQTT + OTA (comportamiento del hito 2)
- TEST_SERVO: barrido 0 <-> 225 grados, sin nada mas
- TEST_SENSORS: LDR + 7 segmentos + OLED, sin WiFi
- TEST_PORTAL: AP "ESP32_Configuracion" + web para guardar redes

## Ajustes de sdkconfig que NO estan en este zip
Copiad `sdkconfig.defaults` del proyecto anterior. Hace falta, como minimo:
CONFIG_PM_ENABLE=y (ahorro de energia), tabla de particiones con 2 slots OTA,
y los ajustes de MQTT/OTA/SDA/SCL que tuvierais en menuconfig.

## Pines: ojo
GPIO 18 esta en PIN_SERVO_BASE y en PIN_7SEG_A. Hay que cambiar uno al unir brazo + sensores.

## OTA y MQTT (ThingsBoard)
- `fw_title` del paquete en ThingsBoard debe ser igual al nombre del proyecto (`project(brazo_robotico)`
  en el CMakeLists.txt raiz) y la version distinta de la que corre. Si el proyecto antiguo se llamaba
  de otra forma, o cambiais el titulo en ThingsBoard o el nombre en `project()`.
- Rollback: necesita CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE=y y tabla de particiones con 2 slots OTA.
- El token de ThingsBoard esta en components/my_mqtt/mqtt.c (THINGSBOARD_TOKEN). No lo subais a un
  repo publico; mejor moverlo a Kconfig.
