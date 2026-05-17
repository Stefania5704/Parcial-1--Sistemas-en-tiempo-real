#ifndef UART_MODULE_H
#define UART_MODULE_H

/*
 * uart_module.h
 * Módulo de comunicación UART para comandos por terminal.
 *
 * Comandos soportados:
 *
 *   SET_R <min> <max>       — Límites del LED rojo   (porcentaje 0-100)
 *   SET_G <min> <max>       — Límites del LED verde  (porcentaje 0-100)
 *   SET_B <min> <max>       — Límites del LED azul   (porcentaje 0-100)
 *   READ_LED_VALUES         — Muestra los duty cycles actuales de R, G, B
 *   READ_TEMP               — Muestra temperatura NTC y voltaje
 *   READ_POT                — Muestra voltaje y raw del potenciómetro
 *   HELP                    — Lista de comandos disponibles
 *
 * Ejemplo de uso en el monitor serie:
 *   SET_R 5 20       → El LED rojo solo operará entre 5% y 20% de brillo
 *   READ_TEMP        → Muestra: "Temp: 23.45 C  Voltaje: 1823 mV"
 */

#include "library_led_c.h"
#include "adc_module.h"
#include "ntc_module.h"

/* ── Configuración UART ─────────────────────────────────────────────── */
#define UART_PORT           UART_NUM_0      /* UART0 = USB-Serial integrado */
#define UART_BAUD_RATE      115200
#define UART_BUF_SIZE       512
#define UART_CMD_MAX_LEN    64

/* ── Contexto del módulo UART ───────────────────────────────────────── */
typedef struct {
    led_rgb_t   *led_rgb;   /* puntero al LED RGB para modificar límites */
    adc_module_t *adc;      /* puntero al módulo ADC para lecturas       */
    char         cmd_buf[UART_CMD_MAX_LEN];
    int          cmd_len;
} uart_module_t;

/* ── API pública ─────────────────────────────────────────────────────── */

/**
 * Inicializa el driver UART0 a 115200 baudios.
 * UART0 ya está conectado al USB-Serial del ESP32-C6 nanoMuseLabs,
 * por lo que no se necesita hardware adicional.
 */
void uart_module_init(uart_module_t *uart_mod, led_rgb_t *led, adc_module_t *adc);

/**
 * Procesa los bytes recibidos por UART.
 * Debe llamarse periódicamente desde el loop principal.
 * Acumula caracteres hasta recibir '\n' y luego parsea el comando.
 */
void uart_module_process(uart_module_t *uart_mod);

#endif /* UART_MODULE_H */
