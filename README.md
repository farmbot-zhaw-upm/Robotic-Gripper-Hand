# Farmbot · Robotic Gripper Hand

Sistemas Basados en Computador (SBC). Grado en Ingeniería de Computadores.  
ETSI de Sistemas Informáticos, Universidad Politécnica de Madrid.

Brazo robótico de 6 grados de libertad con pinza para un rover agrícola autónomo. Lo hemos desarrollado junto con la ZHAW (Zurich University of Applied Sciences), que pone el rover.

## 1. Grupo: SBC26M10
**Espacio de trabajo:** [SharePoint SBC26M10](https://upm365.sharepoint.com/sites/SBC26M10)

| Miembro | Nombre y apellidos | Responsabilidad |
| --- | --- | --- |
| 1 | Sergio Valdivieso | Bluetooth LE (NimBLE), servicio GATT |
| 2 | Enrique Revueltas | Aplicación móvil (Kotlin) |
| 3 | Daniel McNeilis | Movimiento del brazo, cinemática inversa, sensor de la pinza |
| 4 | Víctor Romera | Comunicaciones: protocolo, telemetría, integración |

Por parte de la ZHAW han participado Tim Badertscher (rover, ROS2 y LiDAR) y Nóirin Graham (integración), con Christian Glahn como responsable.

## 2. Objetivo del proyecto

Desarrollar el brazo de un robot agrícola de cuatro ruedas que recoge plantas y retira malas hierbas. El brazo tiene seis grados de libertad y una pinza, va montado sobre el chasis RaspRover y lo gobierna un ESP32-S3. Tiene que detectar cuándo ha agarrado la planta, moverse al punto que le indique el rover, poder manejarse a mano desde una aplicación móvil y publicar su estado en una plataforma IoT.

Aparte del brazo, el proyecto define y documenta la interfaz de comunicación entre el rover y el brazo. Esa es la parte que hemos acordado con el equipo de la ZHAW.

Quedan fuera el vehículo, su navegación autónoma y la capa de control con LLM y MCP del robot completo.

## 3. Prototipo final

![Montaje real del prototipo](docs/img/prototipo.jpg)

El brazo montado, con el panel de ThingsBoard a la izquierda enseñando los ángulos en tiempo real.

## 4. Lista de componentes (Bill of Materials, BOM)

| Componente / modelo | Fabricante | Ref. fabricante | Cantidad | Función | Proveedor |
| --- | --- | --- | ---: | --- | --- |
| ESP32-S3 DevKitC-1 N16R8 (16 MB flash, 8 MB PSRAM) | diymore | ESP32-S3 DevKitC-1 N16R8 | 1 | Procesamiento, PWM, Wi-Fi y BLE | Compra propia |
| Brazo robótico de 6 GdL con pinza | — | — | 1 | Estructura mecánica | — |
| Servomotores | — | — | 6 | Base, hombro, codo, muñeca, rotación de muñeca y pinza | Incluidos con el brazo |
| Sensor de presión de película delgada, 10 g – 10 kg | QUARKZMAN | FSR-410B | 1 | Detección de objeto agarrado (ADC1) | Compra propia |
| Fuente de alimentación | — | — | 2 | Alimentación de los servos | Universidad |
| Protoboard y cables Dupont | — | — | — | Montaje y conexiones | Universidad |

Los guiones son datos que no tenemos.

## 5. Arquitectura del sistema (SysML)

### 5.1. Diagrama de definición de bloques (BDD)

```mermaid
flowchart TB
    SIS["Sistema Farmbot"] --- ROVER["Rover ZHAW<br/>(Raspberry Pi + ROS2 + LiDAR)"]
    SIS --- BRAZO["Brazo robótico UPM"]
    SIS --- APP["Aplicación móvil<br/>(Kotlin)"]
    SIS --- IOT["Plataforma IoT<br/>(ThingsBoard)"]
    BRAZO --- CTRL["Controlador<br/>ESP32-S3 + FreeRTOS"]
    BRAZO --- MEC["Estructura mecánica<br/>6 GdL + pinza"]
    CTRL --- SRV["6 servomotores"]
    CTRL --- SENS["Sensor FSR de la pinza"]
```

El sistema se reparte entre el rover, que es de la ZHAW, y el brazo, que es nuestro. Nosotros cubrimos el brazo, la aplicación móvil, la plataforma IoT y la interfaz con el rover.

### 5.2. Diagrama de bloques internos (IBD)

![Arquitectura del sistema](docs/img/arquitectura.jpg)

El ESP32-S3 es el único punto de unión entre las cuatro partes. Habla con la aplicación móvil por BLE, con el rover por UART intercambiando JSON, con ThingsBoard por MQTT sobre Wi-Fi y con el brazo por PWM y ADC. Dentro del ESP32 conviven los cuatro bloques de firmware del apartado siguiente.

### 5.3. Arquitectura lógica del firmware

```mermaid
flowchart LR
    subgraph T["Transporte"]
        UART["uart_comunication"]
        BLE["bluetooth_LE"]
        MQTT["my_mqtt"]
    end
    subgraph P["Protocolo"]
        PROT["protocol<br/>protocol_task"]
        JSONF["json_format"]
        TLM["telemetry<br/>telemetry_task"]
    end
    subgraph L["Lógica"]
        ARM["arm<br/>arm_task + cola"]
        ADC["adc_sensor"]
    end
    HW["servo_pwm → 6 servos"]

    UART --> PROT
    BLE --> PROT
    PROT --> ARM
    PROT --> JSONF
    ARM --> HW
    ADC --> ARM
    ARM --> TLM
    PROT --> TLM
    TLM --> UART
    TLM --> BLE
    TLM --> MQTT
    TLM --> JSONF
```

Cada bloque es un componente de ESP-IDF independiente:

| Componente | Qué hace |
| --- | --- |
| `board_config` | Mapa de pines del proyecto, todos en un único fichero |
| `servo_pwm` | Control de un servo por PWM (LEDC): inicialización, movimiento con rampa y límites de ángulo por articulación |
| `arm` | Cola de comandos, tarea del brazo, poses, cinemática inversa (FABRIK) y cierre de la pinza con realimentación del sensor |
| `adc_sensor` | Lectura del sensor FSR por ADC y normalización a «hay objeto / no hay objeto» |
| `protocol` | Tarea que lee la UART, elige el parser (trama binaria o JSON) y encola el comando en el brazo |
| `json_format` | Construcción y análisis de los JSON de entrada y salida con cJSON |
| `telemetry` | Cola de cambios de estado y tarea que los publica por UART, BLE y MQTT |
| `uart_comunication` | Driver de la UART: envío y recepción de bytes, sin interpretarlos |
| `bluetooth_LE` | Pila NimBLE: anuncio GAP y servicio GATT con las características de comando y de estado |
| `my_mqtt` | Cliente MQTT contra ThingsBoard y atención de los RPC |
| `my_ota` | Descarga y escritura del firmware nuevo, y comunicación de la versión instalada |
| `wifi_manager` | Conexión Wi-Fi, almacenamiento de redes en NVS y portal de configuración |

El firmware está en tres capas y las dependencias van siempre hacia abajo, así que CMake no encuentra ciclos. El transporte solo mueve bytes, `protocol` interpreta lo que entra y `telemetry` construye lo que sale. Entre `protocol` y `arm` hay una cola de FreeRTOS: los comandos se encolan y los ejecuta `arm_task`. Gracias a eso la recepción no se queda sorda mientras el brazo se mueve.

![Estados del brazo](docs/img/estados-brazo.jpg)

La tarea del brazo saca un comando de la cola, avisa de que empieza (`busy`), ejecuta el movimiento y avisa de que ha terminado (`done`). Mientras se mueve, los comandos nuevos esperan en la cola; cuando se vacía, vuelve a `idle`.

### 5.4. Parámetros técnicos del firmware

| Parámetro | Valor configurado | Referencia |
| --- | --- | --- |
| ESP-IDF | 5.5.5 | [CMakeLists.txt](Robotic-Gripper-Hand/CMakeLists.txt) |
| Nombre del proyecto / título OTA | `brazo_robotico` | [CMakeLists.txt](Robotic-Gripper-Hand/CMakeLists.txt) |
| Versión de firmware | 1.0.0 | [version.txt](Robotic-Gripper-Hand/version.txt) |
| Target | ESP32-S3 | [sdkconfig.defaults](Robotic-Gripper-Hand/sdkconfig.defaults) |
| Flash configurada | 8 MB | [sdkconfig.defaults](Robotic-Gripper-Hand/sdkconfig.defaults) |
| Particiones OTA | `ota_0`, `ota_1` de 0x1F0000 (1,94 MB) cada una | [partitions.csv](Robotic-Gripper-Hand/partitions.csv) |
| Tamaño del binario (integración + MQTT + OTA) | 1,22 MB (37 % libre del slot) | compilación en depuración `-Og` |
| Rollback del bootloader | `CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE=y` | sdkconfig (no versionado) |
| UART | 115200 8N1, TX 43 / RX 44 | [uart.c](Robotic-Gripper-Hand/components/uart_comunication/uart.c) |
| Buffer de recepción del protocolo | 256 bytes por mensaje | [protocol.c](Robotic-Gripper-Hand/components/protocol/protocol.c) |
| Cola de comandos del brazo | 10 huecos | [arm.h](Robotic-Gripper-Hand/components/arm/include/arm.h) |
| Duración de movimiento por pose | 2000 ms por articulación que cambia | [arm.c](Robotic-Gripper-Hand/components/arm/arm.c) |
| Duración de movimiento por coordenadas | 5000 ms por articulación | [arm.c](Robotic-Gripper-Hand/components/arm/arm.c) |
| Longitudes de los segmentos (FABRIK) | 105 / 100 / 175 mm | [arm.c](Robotic-Gripper-Hand/components/arm/arm.c) |
| Límites de ángulo | hombro 5–179°, pinza 80–160°, resto 1–179° | [servo_pwm.c](Robotic-Gripper-Hand/components/servo_pwm/servo_pwm.c) |
| Periodo de reenvío de telemetría MQTT | 5 s | [telemetry.c](Robotic-Gripper-Hand/components/telemetry/telemetry.c) |
| Comprobación programada de OTA | al arrancar y a diario a las 12:10 | [my_ota](Robotic-Gripper-Hand/components/my_ota/) |

## 6. Diseño electrónico y conexiones

### 6.1. Circuito esquemático

![Cableado del brazo con dos fuentes de alimentación](docs/img/cableado.jpg)

Los seis servos no se alimentan desde el ESP32, sino desde dos fuentes externas. Una lleva el hombro y el codo, que son los que más corriente piden, y la otra la base, la rotación, la muñeca y la pinza. Del ESP32 sale solo la señal PWM de cada servo.

Las tres masas van unidas, la de las dos fuentes y la de la placa. Sin esa masa común la señal PWM se deforma y el brazo da tirones; nos pasó al principio.

### 6.2. Pinout de conexiones

| Pin ESP32-S3 | Componente | Señal / función |
| --- | --- | --- |
| GPIO48 | Servo de la base | PWM (LEDC) |
| GPIO45 | Servo del hombro | PWM (LEDC) |
| GPIO35 | Servo del codo | PWM (LEDC) |
| GPIO36 | Servo de la muñeca | PWM (LEDC) |
| GPIO37 | Servo de rotación de la muñeca | PWM (LEDC) |
| GPIO38 | Servo de la pinza | PWM (LEDC) |
| ADC1, canal 3 | Sensor FSR de la pinza | Entrada analógica |
| GPIO43 | UART (hacia el PC / rover) | TX |
| GPIO44 | UART (hacia el PC / rover) | RX |
| GND común | Servos y sensor | Masa compartida con las fuentes |

Todos los pines están centralizados en [`board_pins.h`](Robotic-Gripper-Hand/components/board_config/include/board_pins.h).

## 7. Casos de uso

### 7.1. Casos de uso de la especificación

Son los tres casos de uso del documento del proyecto, *Robotic Gripper Hand for an Autonomous Agricultural Robot*.

| ID | Caso de uso | Acción del usuario o evento | Resultado esperado | ¿Implementado? |
| --- | --- | --- | --- | :---: |
| UC1 | **Control manual del vehículo** | El usuario pulsa `FORWARD`, `BACKWARD`, `TURN_LEFT`, `TURN_RIGHT` o `STOP` en la aplicación | La orden viaja App → BLE → ESP32 → UART → Raspberry Pi, que mueve el vehículo | No\* |
| UC2 | **Control manual del brazo** | El usuario pulsa `OPEN`, `CLOSE`, `PRESS_DOWN` o `MOVE_UP` en la aplicación | El ESP32 traduce la orden en movimiento del brazo | Parcial |
| UC3 | **Monitorización de sensores** | El brazo opera y el sensor mide | La medida sirve de realimentación para el control y se envía a la plataforma IoT; la aplicación muestra el estado | Sí |

**UC1:** el canal UART hacia la Raspberry Pi está hecho y funcionando, pero no se han definido comandos de movimiento del vehículo: por ese canal viajan hoy las coordenadas y el estado del brazo. El control del vehículo corresponde al lado de la ZHAW.

**UC2:** están implementados `OPEN`, `CLOSE`, `PRESS_DOWN` y `RESET`, además del control articulación por articulación mediante una trama de 7 bytes. No existe un comando `MOVE_UP` como tal; `RESET` lleva el brazo a su posición de reposo.

**UC3:** el sensor FSR de la pinza sirve para las dos cosas que pide el documento. Por un lado da realimentación: la pinza cierra grado a grado y se para en cuanto nota la planta. Por otro, el resultado sale como `picked` hacia ThingsBoard y la aplicación, junto con los seis ángulos y la batería.

![Cadena de detección de la pinza](docs/img/sensor-pinza.jpg)

### 7.2. Casos de uso adicionales implementados

| ID | Caso de uso | Acción del usuario o evento | Resultado esperado |
| --- | --- | --- | --- |
| CU-04 | Configurar la red Wi-Fi | Conectarse al AP `ESP32_Config` y guardar la red | Las credenciales quedan en NVS y la placa reinicia conectada |
| CU-05 | Ir a una posición (x, y, z) | El rover envía `{"x":..,"y":..,"z":..}` por UART | La cinemática inversa calcula los ángulos y el brazo se desplaza |
| CU-06 | Informar del estado al rover | El brazo recibe y ejecuta un comando | Salen por UART los JSON `idle` → `busy` → `done` |
| CU-07 | Actualizar el firmware (OTA) | Pulsar «Check for update» en el panel | El dispositivo compara versiones y descarga la nueva si procede |

![De coordenadas a ángulos](docs/img/cinematica.jpg)

En el CU-05 el ángulo de la base sale de `atan2(y, x)` y el resto de articulaciones las resuelve FABRIK en el plano vertical; después los ángulos se recortan al rango útil de cada servo antes de mover el brazo.

## 8. EVIDENCIAS sobre implementación de los retos de la asignatura

**Sí** significa que la funcionalidad está implementada y probada en placa; **Parcial**, que está implementada pero sin verificar del todo; **No\*** indica que no consta su implementación.

| Funcionalidad | ¿Implementado? | Descripción / evidencia |
| --- | :---: | --- |
| Sensores | Sí | Sensor de fuerza FSR en la pinza que detecta el objeto agarrado (UC3) |
| Actuadores | Sí | Seis servomotores por PWM (LEDC), con límites por articulación (UC2, CU-05) |
| Plataforma IoT | Sí | ThingsBoard Cloud por MQTT (UC3) |
| ↳ Paneles de monitorización de datos | Sí | Panel «Farmbot - Robotic Arm»: ángulos, batería y objeto agarrado (UC3) |
| ↳ Alarmas y reglas | No\* | No hay reglas de alarma definidas sobre la telemetría del brazo |
| Punto de acceso para configurar Wi-Fi | Sí | AP `ESP32_Config` (192.168.4.1) con formulario web; las redes se guardan en NVS (CU-04) |
| Telegram unidireccional | No\* | No se ha integrado Telegram en este proyecto |
| Telegram bidireccional | No\* | No se ha integrado Telegram en este proyecto |
| Bluetooth | Sí | BLE con NimBLE: característica de comando (`OPEN`, `CLOSE`, `PRESS_DOWN`, `RESET` y trama de 7 bytes) y característica de estado con notificación JSON (UC2, UC3) |
| Actualización remota de firmware (OTA) | Parcial | Modo `APP_MODE_INTEGRATION_OTA` en placa: el dispositivo reporta `current_fw_title = brazo_robotico` y `current_fw_version = 1.0.0` y atiende la comprobación desde el panel. **No hay ningún paquete cargado** en el repositorio de ThingsBoard, así que falta la evidencia de una descarga completa |
| Estrategias de ahorro de consumo | Sí | Poses definidas para que el brazo descanse en la postura de menor consumo de corriente |

### 8.0. Trazabilidad de los retos en el código fuente

| Funcionalidad | Implementación | Evidencia |
| --- | --- | --- |
| Actuadores / servos | [servo_pwm](Robotic-Gripper-Hand/components/servo_pwm/), [arm](Robotic-Gripper-Hand/components/arm/) | UC2, CU-05 |
| Sensor de la pinza | [adc_sensor](Robotic-Gripper-Hand/components/adc_sensor/), `gripper_movement` en [arm.c](Robotic-Gripper-Hand/components/arm/arm.c) | UC3 |
| Cinemática inversa (FABRIK) | `arm_set_coordinates` en [arm.c](Robotic-Gripper-Hand/components/arm/arm.c) | CU-05 |
| Protocolo de entrada | [protocol](Robotic-Gripper-Hand/components/protocol/), [json_format](Robotic-Gripper-Hand/components/json_format/) | CU-05, CU-06 |
| Telemetría de salida | [telemetry](Robotic-Gripper-Hand/components/telemetry/) | UC3, CU-06 |
| Bluetooth LE | [bluetooth_LE](Robotic-Gripper-Hand/components/bluetooth_LE/) | UC2 |
| IoT (MQTT) | [my_mqtt](Robotic-Gripper-Hand/components/my_mqtt/) | UC3 |
| Access Point y portal | [wifi_manager](Robotic-Gripper-Hand/components/wifi_manager/) | CU-04 |
| OTA | [my_ota](Robotic-Gripper-Hand/components/my_ota/), [partitions.csv](Robotic-Gripper-Hand/partitions.csv), [version.txt](Robotic-Gripper-Hand/version.txt) | CU-07 |
| Herramienta de pruebas por UART | [tools/uart_tool.py](Robotic-Gripper-Hand/tools/uart_tool.py) | CU-05, CU-06 |

### 8.1. Punto de acceso y configuración

Si al arrancar no consigue conectarse a ninguna red guardada, el ESP32 levanta el punto de acceso `ESP32_Config` y sirve un formulario en 192.168.4.1 donde se eligen la red y la contraseña. Los parámetros se guardan en NVS y la placa reinicia ya conectada.

### 8.2. Plataforma IoT: paneles y datos

![Panel de ThingsBoard](docs/img/thingsboard.jpg)

El panel «Farmbot - Robotic Arm» enseña en tiempo real los seis ángulos del brazo, la batería, si hay un objeto agarrado y un botón para buscar firmware nuevo. El ESP32 publica por MQTT un JSON de claves planas, en cada cambio y al menos cada 5 segundos:

```json
{"gripper":155,"rotation":69,"wrist":150,"elbow":179,"shoulder":170,"base":90,"picked":false,"battery":0}
```

![Telemetría recibida en el dispositivo](docs/img/telemetria-dispositivo.jpg)

La batería sale a 0 porque ese dato es del rover y todavía no nos lo manda. El brazo lo reenvía tal cual en cuanto llegue por UART.

### 8.3. Actualización remota del firmware (OTA)

| Característica | Implementación |
| --- | --- |
| Plataforma de alojamiento del binario | ThingsBoard (repositorio de paquetes OTA) |
| Protocolo de descarga | MQTT sobre la conexión del dispositivo con ThingsBoard |
| Actualización automática periódica | Sí, una comprobación diaria |
| Frecuencia u horario de comprobación | Al arrancar y todos los días a las 12:10 |
| Actualización automática por evento | No |
| Actualización manual por el usuario | Sí |
| Mecanismo de activación manual | Botón «Check for update» del panel de ThingsBoard (RPC `checkFirmware`) |
| Control de versiones | `version.txt` en la raíz del proyecto; el título del paquete debe ser `brazo_robotico` |
| Protección ante fallos | Rollback del bootloader y dos particiones OTA de 1,94 MB |

**Política de actualización:** el dispositivo solo descarga si el paquete asignado en ThingsBoard lleva el mismo título que el nombre del proyecto y una versión distinta de la que está corriendo. Si la versión coincide, marca el estado como `UPDATED` y no hace nada. El firmware nuevo arranca a prueba y se valida al conectar con MQTT. Si se reinicia antes de validarse, el bootloader vuelve a la partición anterior.

Código: [componente de OTA](Robotic-Gripper-Hand/components/my_ota/), [tabla de particiones](Robotic-Gripper-Hand/partitions.csv) y [version.txt](Robotic-Gripper-Hand/version.txt).

### 8.4. Política de ahorro energético

Lo que consume en este montaje son los seis servos, no el microcontrolador. Un servo que aguanta el brazo contra su propio peso está tirando corriente todo el rato. Por eso hemos trabajado el ahorro desde la mecánica: hemos definido unas poses en las que el brazo queda en la postura que menos corriente consume, para que entre operación y operación los servos trabajen lo mínimo posible.

## 9. Limitaciones y aspectos de mejora

| Limitación / mejora | Impacto | Mejora propuesta |
| --- | --- | --- |
| Ángulo de ataque de la pinza fijo a 0° | La pinza siempre llega horizontal, así que no puede coger objetos del suelo desde arriba; y montada sobre el rover quedará elevada | Hacer configurable el ángulo de ataque y medir los desfases y el sentido reales de cada servo |
| No hay acuse de recibo (ACK) | El emisor no sabe si su mensaje llegó y era válido; solo recibe el estado del brazo segundos después, cuando el movimiento acaba | Devolver un ACK síncrono al recibir y validar el mensaje, por el mismo camino por el que entró |
| Códigos de error sin definir | El JSON de estado lleva un campo de error, pero no hay una tabla acordada de qué significa cada código | Acordar y documentar con la ZHAW la lista de códigos y su significado |
| Falta una interfaz conjunta de comandos de movimiento | Los comandos del brazo y los del vehículo no comparten un formato común, así que la aplicación y el rover hablan de formas distintas | Definir con la ZHAW una única interfaz de comandos de movimiento para el vehículo y el brazo |

## 10. Coste y dedicación reales

### 10.1. Coste en materiales

| Componente | Cantidad | Origen | Coste unitario real (€) | Importe pagado (€) | Reposición estimada (€) |
| --- | ---: | --- | ---: | ---: | ---: |
| ESP32-S3 DevKitC-1 N16R8 (diymore) | 3 | Compra propia | 10,00 | 30,00 | 10,00 |
| Sensor FSR-410B (QUARKZMAN) | 1 | Compra propia | 9,00 | 9,00 | 9,00 |
| Brazo de 6 GdL con servos | 1 | — | — | — | — |
| Fuentes de alimentación | 2 | Universidad | — | 0,00 | — |
| Protoboard y cables | — | Universidad | — | 0,00 | — |
| **Total** | | | | **39,00 + brazo** | **—** |

En el prototipo va una sola ESP32-S3. Compramos tres para poder desarrollar y probar en paralelo. El resto del material es de la universidad, así que no hemos pagado nada por él. Del brazo no sabemos el precio.

### 10.2. Horas de trabajo reales

Unas 70 horas-persona en total entre los cuatro, repartidas entre el montaje del hardware, el firmware, la aplicación móvil, la plataforma IoT y las reuniones con la ZHAW.

## 11. Versiones de software y librerías utilizadas

| Elemento | Versión |
| --- | --- |
| ESP-IDF | 5.5.5 |
| Target | ESP32-S3 |
| FreeRTOS | el incluido en ESP-IDF 5.5.5 |
| Pila Bluetooth | NimBLE (componente `bt` de ESP-IDF) |
| Generación de PWM | Periférico LEDC de ESP-IDF, con rampa por hardware |
| Lectura analógica | Driver ADC *oneshot* de ESP-IDF |
| Puerto serie | Driver UART de ESP-IDF |
| Wi-Fi y almacenamiento de credenciales | `esp_wifi` + NVS |
| Portal de configuración | Servidor web `esp_http_server` en modo AP |
| Cliente MQTT | `esp-mqtt` de ESP-IDF |
| Actualización remota | `app_update` / `esp_ota_ops` con dos particiones OTA y rollback |
| cJSON | el incluido en ESP-IDF (componente `json`) |
| Plataforma IoT | ThingsBoard Cloud 4.4.2 (PaaS, región EU) |
| Aplicación móvil | Kotlin |
| Herramientas de prueba | Python 3 + pyserial (`tools/uart_tool.py`) |
| Control de versiones | Git · GitHub (organización `farmbot-zhaw-upm`) |

---

<sub>Grupo SBC26M10. Última actualización: 21 de diciembre de 2026.</sub>
