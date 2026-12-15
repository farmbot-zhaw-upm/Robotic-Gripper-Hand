# uart_tool

> Manda JSON o una trama de 7 bytes al brazo por UART y lee lo que contesta.
> Antes: cerrar el monitor (Ctrl+]); el puerto solo lo puede usar un programa a la vez.
> Python: `tools/.venv/bin/python` (lleva pyserial), o `source tools/.venv/bin/activate`.

- **Modo interactivo** (recomendado para mover el brazo): abre el puerto una vez y manda cada línea que escribas.
  Vale `80 110 150 180 170 60` (bytes), `{"x": 200, "y": 0, "z": 0}` (JSON) o `@secuencia.json`; `q` o Ctrl+D para salir:

`python tools/uart_tool.py -i --out sesion.json`

- Mover el brazo a una pose (GRIPPER ROTATION WRIST ELBOW SHOULDER BASE [FLAGS], grados 0..180):

`python tools/uart_tool.py --bytes 80 69 150 180 170 60 --show`

- Lo mismo con flags y en hexadecimal:

`python tools/uart_tool.py --bytes 0x50 0x45 0x96 0xb4 0xaa 0x3c 0x00 --show`

- Mandar coordenadas en mm, con origen en el eje del hombro (FABRIK):

`echo '{"x": 200, "y": 0, "z": 0}' > coords.json && python tools/uart_tool.py --json coords.json --show`

- Mandar varios mensajes seguidos (lista JSON; 0,3 s entre uno y otro):

`python tools/uart_tool.py --json secuencia.json --show --listen 15`

- Mandar solo la batería del rover (0..100), o junto con coordenadas:

`{"battery": 75}`  ·  `{"x": 150, "y": 50, "z": -50, "battery": 75}`

- Guardar todo lo recibido en un fichero JSON y verlo a la vez por pantalla:

`python tools/uart_tool.py --json coords.json --show --out result.json`

- Solo escuchar durante 30 s, sin mandar nada:

`python tools/uart_tool.py --listen 30 --show`

- Elegir el puerto (por defecto el primero de ttyUSB0, ttyUSB1, ttyACM0, ttyACM1):

`python tools/uart_tool.py --port /dev/ttyACM0 --bytes 80 69 150 180 170 60 --show`

- Probar el script sin placa (devuelve lo que se manda):

`python tools/uart_tool.py --port loop:// --json coords.json --show`

## Qué devuelve

- `JSON`: telemetría del brazo, `{"status":"idle|busy|done|error","error":N,"time":"hh:mm:ss"}`.
- `LOG`: líneas de `ESP_LOG` (p. ej. `protocol: coordinates x=.. y=.. z=..`, `arm: Target (...) out of reach`).
- `--out` guarda `[{"t": segundos desde el inicio, "type": "json"|"log", "data": ...}]`.

## Ojo

- Abrir el puerto **reinicia la placa** (el driver activa DTR/RTS). El script lo detecta y espera al primer
  `{"status":"idle"}` antes de mandar (`--boot-timeout`, 30 s; con el Wi-Fi guardado tarda ~4 s).
  Tras un reinicio la placa no sabe dónde están los servos (cree que en 0): el primer movimiento
  de cada articulación da un bandazo. Para mandar varias poses seguidas, usar `-i` (un solo arranque).
  No reinicia siempre (a veces abre sin reiniciar); el script lo detecta en los dos casos.
- Una pose tarda ~2 s por articulación (una detrás de otra): para ver el `done` usar `--listen 15`.
- GRIPPER = 123 es el carácter `{`: la placa tomaría la trama por JSON y la descartaría. Usar 122 o 124.
- Un mensaje = un `write`; no mandar dos a menos de ~100 ms (llegarían pegados). Máx. 256 bytes.
- Tras coordenadas solo llega `busy` / `done` / `error`: los ángulos de FABRIK no salen en ningún log,
  y si un ángulo se sale de 0..180 se recorta sin avisar (`done` aunque no llegue).
- Opciones: `--listen S` (5 s por defecto), `--gap S` (0,3 s), `--baud N` (115200).
