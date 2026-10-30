#pragma once


/**
 * Arranca el cliente MQTT hacia ThingsBoard y la tarea que envía datos.
 * Requisito: el WiFi ya debe estar inicializado (NVS, netif y event loop
 * creados por el reto 3). Llamar una sola vez.
 */
void mqtt_app_start(void);

/**
 * Publica {"clave": valor} en la telemetría de ThingsBoard.
 * No hace nada si el cliente MQTT aún no está creado.
 */
void publicar_datos_JSON(const char *clave, int valor);
