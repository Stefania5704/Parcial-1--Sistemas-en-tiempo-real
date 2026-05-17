#ifndef BUTTON_LED_MODULE_H
#define BUTTON_LED_MODULE_H

/*
 * button_led_module.h
 * Módulo de control de un segundo LED RGB mediante botón y potenciómetro.
 *
 * Funcionamiento:
 *   - Un botón cicla entre 4 estados de color con cada pulsación:
 *       Estado 0: ROJO   (solo canal R activo)
 *       Estado 1: VERDE  (solo canal G activo)
 *       Estado 2: AZUL   (solo canal B activo)
 *       Estado 3: BLANCO (canales R + G + B activos simultáneamente)
 *
 *   - El potenciómetro controla la intensidad del color activo en cada
 *     estado. El duty cycle se escala linealmente entre 0% y 100% según
 *     el valor del ADC del potenciómetro (0–4095).
 *     Si el duty cae por debajo del umbral mínimo, el LED se apaga
 *     completamente (sin rojo residual).
 *
 * Hardware:
 *   Segundo LED RGB (cátodo común):
 *     R  → GPIO_NUM_10
 *     G  → GPIO_NUM_11
 *     B  → GPIO_NUM_12
 *   Botón  → GPIO_NUM_9  (activo en bajo, pull-up interno)
 *
 * Canales LEDC:
 *   Usa LEDC_TIMER_1 y LEDC_CHANNEL_3/4/5 para no interferir
 *   con el primer LED RGB (TIMER_0, CHANNEL_0/1/2).
 */

#include "driver/ledc.h"
#include "driver/gpio.h"
#include "adc_module.h"
#include <stdint.h>

/* ── GPIOs del segundo LED RGB ──────────────────────────────────────── */
#define BTN_LED_RED_GPIO    GPIO_NUM_10
#define BTN_LED_GREEN_GPIO  GPIO_NUM_11
#define BTN_LED_BLUE_GPIO   GPIO_NUM_12

/* ── GPIO del botón ──────────────────────────────────────────────────── */
#define BTN_GPIO            GPIO_NUM_9

/* ── Canales LEDC para el segundo LED (separados del primero) ───────── */
#define BTN_LED_LEDC_TIMER      LEDC_TIMER_1
#define BTN_LED_CHANNEL_R       LEDC_CHANNEL_3
#define BTN_LED_CHANNEL_G       LEDC_CHANNEL_4
#define BTN_LED_CHANNEL_B       LEDC_CHANNEL_5
#define BTN_LED_DUTY_RES        LEDC_TIMER_13_BIT   /* 0–8191, igual que LED1 */
#define BTN_LED_FREQ_HZ         1000

/* ── Antirebote del botón ────────────────────────────────────────────── */
#define BTN_DEBOUNCE_MS         50      /* tiempo mínimo entre pulsaciones */

/* ── Número de estados del botón ────────────────────────────────────── */
#define BTN_LED_NUM_STATES      4

/* ── Tipo enumerado de estados ───────────────────────────────────────── */
typedef enum {
    BTN_LED_STATE_RED   = 0,    /* Solo rojo   */
    BTN_LED_STATE_GREEN = 1,    /* Solo verde  */
    BTN_LED_STATE_BLUE  = 2,    /* Solo azul   */
    BTN_LED_STATE_WHITE = 3,    /* R + G + B   */
} btn_led_state_t;

/* ── Contexto del módulo ─────────────────────────────────────────────── */
typedef struct {
    btn_led_state_t  state;             /* estado de color actual           */
    uint32_t         duty_resolution;   /* bits de resolución LEDC          */
    int              btn_last_level;    /* nivel GPIO anterior (antirebote)  */
    uint32_t         btn_last_tick_ms;  /* timestamp de la última pulsación  */
    uint32_t         log_last_tick_ms;  /* timestamp del último log periódico*/
} button_led_module_t;

/* ── API pública ─────────────────────────────────────────────────────── */

/**
 * Inicializa el segundo LED RGB (LEDC TIMER_1, canales 3-4-5)
 * y el botón con pull-up interno.
 * El LED arranca apagado en estado ROJO.
 */
void button_led_module_init(button_led_module_t *mod);

/**
 * Debe llamarse en cada iteración del loop principal (~20 ms).
 *
 * - Lee el botón con antirebote y avanza el estado de color al pulsarlo.
 * - Lee el potenciómetro y ajusta el duty cycle del color activo.
 * - Imprime log periódico cada 2000 ms (no en cada iteración).
 *
 * @param mod  Contexto del módulo
 * @param adc  Módulo ADC compartido con el sistema principal
 */
void button_led_module_process(button_led_module_t *mod, adc_module_t *adc);

/**
 * Devuelve el nombre del estado actual como string (para debug/UART).
 */
const char *button_led_state_name(btn_led_state_t state);

#endif /* BUTTON_LED_MODULE_H */
