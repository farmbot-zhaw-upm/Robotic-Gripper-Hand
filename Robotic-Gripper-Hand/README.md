# brazo_robotico (ESP-IDF 5.x, ESP32)

## Estructura
    brazo_robotico/
    ├── CMakeLists.txt
    ├── sdkconfig.defaults      target esp32s3 + Bluetooth (NimBLE) activado
    ├── sdkconfig.ble_test      overlay para el modo de prueba BLE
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
        ├── bluetooth_LE/       BLE con NimBLE: advertising GAP (NO renombrar a "bt" ni "nimble")
        └── ssd1306/            <- FALTA: libreria externa del OLED

## Compilar
    idf.py set-target esp32s3
    idf.py menuconfig        # Proyecto brazo robotico -> Modo de arranque
    idf.py build flash monitor

## Modos de arranque (menuconfig)
- Completa: WiFi + sensores + MQTT + OTA (comportamiento del hito 2)
- TEST_SERVO: barrido 0 <-> 225 grados, sin nada mas
- TEST_SENSORS: LDR + 7 segmentos + OLED, sin WiFi
- TEST_PORTAL: AP "ESP32_Configuracion" + web para guardar redes
- TEST_BLE: solo Bluetooth LE, se anuncia como "ESP32" (ver abajo)

## Probar Bluetooth LE
Compila en su propia carpeta (`build_ble/`) y no toca vuestro `sdkconfig` ni `build/`:

    idf.py -B build_ble -D SDKCONFIG=build_ble/sdkconfig \
           -D SDKCONFIG_DEFAULTS="sdkconfig.defaults;sdkconfig.ble_test" \
           -p /dev/ttyACM0 flash monitor

(Alternativa: `idf.py menuconfig` -> Modo de arranque -> "Prueba: solo Bluetooth LE").

Con la app **nRF Connect** en el movil:
1. Scan: aparece "ESP32" -> el advertising funciona. En el monitor sale `BLE anunciando...` cada 2 s.
2. Connect: el monitor muestra `conectado; conn_handle=...` y pasa a `BLE conectado`.
   Se ven los servicios Generic Access (0x1800) y Generic Attribute (0x1801).
3. Disconnect: el monitor muestra `desconectado; reason=...` y "ESP32" vuelve a salir en el scan.

## Ajustes de sdkconfig que NO estan en este repo
`sdkconfig.defaults` trae: target esp32s3, Bluetooth (NimBLE), flash de 8 MB y la tabla
`partitions.csv` (2 slots OTA de 1,9 MB). La placa tiene 16 MB, pero de momento se configura
como 8 MB. Solo se aplica al generar un `sdkconfig` nuevo: si ya teneis uno, renombradlo
(p. ej. a `sdkconfig.bak`) y volved a compilar.

Al cambiar a esta tabla de particiones, la NVS se reduce: haced `idf.py erase-flash` una vez
antes de flashear y volved a guardar la red WiFi desde el portal.

Falta, como minimo: CONFIG_PM_ENABLE=y (ahorro de energia) y los ajustes de MQTT/OTA/SDA/SCL
que tuvierais en menuconfig.

## Pines: ojo
GPIO 18 esta en PIN_SERVO_BASE y en PIN_7SEG_A. Hay que cambiar uno al unir brazo + sensores.

## OTA y MQTT (ThingsBoard)
- `fw_title` del paquete en ThingsBoard debe ser igual al nombre del proyecto (`project(brazo_robotico)`
  en el CMakeLists.txt raiz) y la version distinta de la que corre. Si el proyecto antiguo se llamaba
  de otra forma, o cambiais el titulo en ThingsBoard o el nombre en `project()`.
- Rollback: necesita CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE=y y tabla de particiones con 2 slots OTA.
- El token de ThingsBoard esta en components/my_mqtt/mqtt.c (THINGSBOARD_TOKEN). No lo subais a un
  repo publico; mejor moverlo a Kconfig.
