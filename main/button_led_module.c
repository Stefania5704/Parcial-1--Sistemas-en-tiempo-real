/*
 * button_led_module.c
 * Control de un segundo LED RGB mediante botón (4 estados) y potenciómetro
 * (intensidad variable).
 *
 * Flujo en cada llamada a button_led_module_process():
 *
 *   1. Leer GPIO del botón
 *      └─ Si flanco descendente (HIGH→LOW) y pasaron > BTN_DEBOUNCE_MS
 *         → Avanzar al siguiente estado (cíclico 0→1→2→3→0)
 *
 *   2. Leer potenciómetro (ADC) → raw 0–4095
 *      └─ Convertir a duty: duty = raw * DUTY_MAX / 4095
 *
 *   3. Aplicar duty según estado:
 *      Estado 0 (ROJO):   R=duty  G=0     B=0
 *      Estado 1 (VERDE):  R=0     G=duty  B=0
 *      Estado 2 (AZUL):   R=0     G=0     B=duty
 *      Estado 3 (BLANCO): R=duty  G=duty  B=duty
 */

#include "button_led_module.h"
#include "esp_log.h"
#include "esp_err.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <string.h>

static const char *TAG = "BTN_LED";

/* ── Resolución máxima de duty (13 bits → 8191) ─────────────────────── */
#define DUTY_MAX    ((1u << BTN_LED_DUTY_RES) - 1)

/* ─────────────────────────────────────────────────────────────────────
 * Función interna: aplicar duty a los tres canales LEDC del LED2
 *
 * Escribe directamente en los canales 3/4/5 del LEDC.
 * ───────────────────────────────────────────────────────────────────── */
static void apply_duty(uint32_t r, uint32_t g, uint32_t b)
{
    /* Clamping de seguridad */
    if (r > DUTY_MAX) r = DUTY_MAX;
    if (g > DUTY_MAX) g = DUTY_MAX;
    if (b > DUTY_MAX) b = DUTY_MAX;

    ESP_ERROR_CHECK(ledc_set_duty(LEDC_LOW_SPEED_MODE, BTN_LED_CHANNEL_R, r));
    ESP_ERROR_CHECK(ledc_update_duty(LEDC_LOW_SPEED_MODE, BTN_LED_CHANNEL_R));

    ESP_ERROR_CHECK(ledc_set_duty(LEDC_LOW_SPEED_MODE, BTN_LED_CHANNEL_G, g));
    ESP_ERROR_CHECK(ledc_update_duty(LEDC_LOW_SPEED_MODE, BTN_LED_CHANNEL_G));

    ESP_ERROR_CHECK(ledc_set_duty(LEDC_LOW_SPEED_MODE, BTN_LED_CHANNEL_B, b));
    ESP_ERROR_CHECK(ledc_update_duty(LEDC_LOW_SPEED_MODE, BTN_LED_CHANNEL_B));
}

/* ─────────────────────────────────────────────────────────────────────
 * Función interna: actualizar LED según estado y duty del potenciómetro
 * ───────────────────────────────────────────────────────────────────── */
static void update_led_color(btn_led_state_t state, uint32_t duty)
{
    switch (state) {
        case BTN_LED_STATE_RED:
            apply_duty(duty, 0, 0);
            break;
        case BTN_LED_STATE_GREEN:
            apply_duty(0, duty, 0);
            break;
        case BTN_LED_STATE_BLUE:
            apply_duty(0, 0, duty);
            break;
        case BTN_LED_STATE_WHITE:
            apply_duty(duty, duty, duty);
            break;
        default:
            apply_duty(0, 0, 0);
            break;
    }
}

/* ─────────────────────────────────────────────────────────────────────
 * button_led_module_init
 * ───────────────────────────────────────────────────────────────────── */
void button_led_module_init(button_led_module_t *mod)
{
    /* ── Inicializar contexto ────────────────────────────────────────── */
    mod->state            = BTN_LED_STATE_RED;
    mod->duty_resolution  = BTN_LED_DUTY_RES;
    mod->btn_last_level   = 1;      /* pull-up → reposo en HIGH */
    mod->btn_last_tick_ms = 0;

    /* ── Configurar GPIO del botón ───────────────────────────────────── */
    gpio_config_t btn_cfg = {
        .pin_bit_mask = (1ULL << BTN_GPIO),
        .mode         = GPIO_MODE_INPUT,
        .pull_up_en   = GPIO_PULLUP_ENABLE,     /* pull-up interno: reposo=1 */
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type    = GPIO_INTR_DISABLE,      /* polling, sin interrupción */
    };
    ESP_ERROR_CHECK(gpio_config(&btn_cfg));

    /* ── Configurar timer LEDC para el segundo LED ───────────────────── */
    ledc_timer_config_t timer_cfg = {
        .speed_mode      = LEDC_LOW_SPEED_MODE,
        .duty_resolution = BTN_LED_DUTY_RES,
        .timer_num       = BTN_LED_LEDC_TIMER,
        .freq_hz         = BTN_LED_FREQ_HZ,
        .clk_cfg         = LEDC_AUTO_CLK,
    };
    ESP_ERROR_CHECK(ledc_timer_config(&timer_cfg));

    /* ── Configurar los tres canales PWM ────────────────────────────── */
    ledc_channel_config_t ch = {
        .speed_mode = LEDC_LOW_SPEED_MODE,
        .timer_sel  = BTN_LED_LEDC_TIMER,
        .intr_type  = LEDC_INTR_DISABLE,
        .duty       = 0,
        .hpoint     = 0,
    };

    ch.channel  = BTN_LED_CHANNEL_R;
    ch.gpio_num = BTN_LED_RED_GPIO;
    ESP_ERROR_CHECK(ledc_channel_config(&ch));

    ch.channel  = BTN_LED_CHANNEL_G;
    ch.gpio_num = BTN_LED_GREEN_GPIO;
    ESP_ERROR_CHECK(ledc_channel_config(&ch));

    ch.channel  = BTN_LED_CHANNEL_B;
    ch.gpio_num = BTN_LED_BLUE_GPIO;
    ESP_ERROR_CHECK(ledc_channel_config(&ch));

    /* ── Arrancar en estado inicial: ROJO con duty mínimo (0) ───────── */
    apply_duty(0, 0, 0);

    ESP_LOGI(TAG, "LED2 RGB: R=GPIO%d G=GPIO%d B=GPIO%d  Botón=GPIO%d",
             (int)BTN_LED_RED_GPIO, (int)BTN_LED_GREEN_GPIO,
             (int)BTN_LED_BLUE_GPIO, (int)BTN_GPIO);
    ESP_LOGI(TAG, "Estado inicial: %s — gira el potenciómetro para variar la intensidad",
             button_led_state_name(mod->state));
}

/* ─────────────────────────────────────────────────────────────────────
 * button_led_module_process
 *
 * Debe llamarse cada ~20 ms desde el loop principal.
 * ───────────────────────────────────────────────────────────────────── */
void button_led_module_process(button_led_module_t *mod, adc_module_t *adc)
{
    /* ── 1. Lectura y antirebote del botón ───────────────────────────── */
    int current_level = gpio_get_level(BTN_GPIO);
    uint32_t now_ms   = (uint32_t)(xTaskGetTickCount() * portTICK_PERIOD_MS);

    /* Detectar flanco descendente: HIGH → LOW  (botón presionado) */
    if (mod->btn_last_level == 1 && current_level == 0) {
        if ((now_ms - mod->btn_last_tick_ms) >= BTN_DEBOUNCE_MS) {
            /* Pulsación válida: avanzar al siguiente estado */
            mod->state = (btn_led_state_t)
                         ((mod->state + 1) % BTN_LED_NUM_STATES);
            mod->btn_last_tick_ms = now_ms;

            ESP_LOGI(TAG, "Botón pulsado → Estado: %s",
                     button_led_state_name(mod->state));
        }
    }
    mod->btn_last_level = current_level;

    /* ── 2. Leer potenciómetro → duty proporcional ───────────────────── */
    int pot_raw, pot_mv;
    adc_module_read_pot(adc, &pot_raw, &pot_mv);

    /* Mapeo lineal: raw 0–4095 → duty 0–DUTY_MAX (0–8191)
     * duty = pot_raw * DUTY_MAX / 4095                        */
    uint32_t duty = ((uint32_t)pot_raw * DUTY_MAX) / 4095u;

    /* ── 3. Aplicar color y duty al LED ─────────────────────────────── */
    update_led_color(mod->state, duty);

    ESP_LOGD(TAG, "POT raw=%d  duty=%lu  estado=%s",
             pot_raw, duty, button_led_state_name(mod->state));
}

/* ─────────────────────────────────────────────────────────────────────
 * button_led_state_name
 * ───────────────────────────────────────────────────────────────────── */
const char *button_led_state_name(btn_led_state_t state)
{
    switch (state) {
        case BTN_LED_STATE_RED:   return "ROJO";
        case BTN_LED_STATE_GREEN: return "VERDE";
        case BTN_LED_STATE_BLUE:  return "AZUL";
        case BTN_LED_STATE_WHITE: return "BLANCO (R+G+B)";
        default:                  return "DESCONOCIDO";
    }
}
