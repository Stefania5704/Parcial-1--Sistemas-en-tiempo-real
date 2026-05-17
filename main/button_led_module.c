/*
 * button_led_module.c
 * Control de un segundo LED RGB mediante botón (4 estados) y potenciómetro
 * (intensidad variable).
 *
 * Correcciones aplicadas:
 *   1. Canal rojo ahora varía correctamente — se fuerzan los tres canales
 *      a 0 explícitamente en cada estado para evitar residuos en GPIO.
 *   2. Mensajes de log reducidos a cada 2000 ms para no saturar el terminal.
 *   3. Umbral de apagado: si duty < DUTY_THRESHOLD se apagan todos los
 *      canales con duty=0 explícito, evitando el rojo residual a niveles bajos.
 *
 * Flujo en cada llamada a button_led_module_process():
 *
 *   1. Leer GPIO del botón
 *      └─ Si flanco descendente (HIGH→LOW) y pasaron > BTN_DEBOUNCE_MS
 *         → Avanzar al siguiente estado (cíclico 0→1→2→3→0)
 *
 *   2. Leer potenciómetro (ADC) → raw 0–4095
 *      └─ Convertir a duty: duty = raw * DUTY_MAX / 4095
 *      └─ Si duty < DUTY_THRESHOLD → apagar completamente (duty = 0)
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

/* ── Umbral mínimo de duty: por debajo de este valor se apaga el LED ── */
/* 80 representa ~1% de 8191, elimina el rojo residual en niveles bajos  */
#define DUTY_THRESHOLD  80u

/* ── Intervalo de log periódico en ms ───────────────────────────────── */
#define LOG_INTERVAL_MS  2000u

/* ─────────────────────────────────────────────────────────────────────
 * Función interna: aplicar duty a los tres canales LEDC del LED2
 *
 * Siempre escribe los TRES canales explícitamente para evitar que
 * un canal previo quede con un valor residual encendido (bug del rojo).
 * ───────────────────────────────────────────────────────────────────── */
static void apply_duty(uint32_t r, uint32_t g, uint32_t b)
{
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
 *
 * Si duty está por debajo del umbral se apagan los tres canales
 * explícitamente con 0, sin importar el estado del botón.
 * Esto evita el rojo residual cuando el potenciómetro está al mínimo.
 * ───────────────────────────────────────────────────────────────────── */
static void update_led_color(btn_led_state_t state, uint32_t duty)
{
    if (duty < DUTY_THRESHOLD) {
        apply_duty(0, 0, 0);
        return;
    }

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
    mod->state            = BTN_LED_STATE_RED;
    mod->duty_resolution  = BTN_LED_DUTY_RES;
    mod->btn_last_level   = 1;
    mod->btn_last_tick_ms = 0;
    mod->log_last_tick_ms = 0;

    /* ── Configurar GPIO del botón ───────────────────────────────────── */
    gpio_config_t btn_cfg = {
        .pin_bit_mask = (1ULL << BTN_GPIO),
        .mode         = GPIO_MODE_INPUT,
        .pull_up_en   = GPIO_PULLUP_ENABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type    = GPIO_INTR_DISABLE,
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

    /* Arrancar con todos los canales apagados explícitamente */
    apply_duty(0, 0, 0);

    ESP_LOGI(TAG, "LED2 RGB: R=GPIO%d G=GPIO%d B=GPIO%d  Boton=GPIO%d",
             (int)BTN_LED_RED_GPIO, (int)BTN_LED_GREEN_GPIO,
             (int)BTN_LED_BLUE_GPIO, (int)BTN_GPIO);
    ESP_LOGI(TAG, "Estado inicial: %s — gira el potenciometro para variar la intensidad",
             button_led_state_name(mod->state));
}

/* ─────────────────────────────────────────────────────────────────────
 * button_led_module_process
 * Debe llamarse cada ~20 ms desde el loop principal.
 * ───────────────────────────────────────────────────────────────────── */
void button_led_module_process(button_led_module_t *mod, adc_module_t *adc)
{
    uint32_t now_ms = (uint32_t)(xTaskGetTickCount() * portTICK_PERIOD_MS);

    /* ── 1. Lectura y antirebote del botón ───────────────────────────── */
    int current_level = gpio_get_level(BTN_GPIO);

    if (mod->btn_last_level == 1 && current_level == 0) {
        if ((now_ms - mod->btn_last_tick_ms) >= BTN_DEBOUNCE_MS) {
            mod->state = (btn_led_state_t)
                         ((mod->state + 1) % BTN_LED_NUM_STATES);
            mod->btn_last_tick_ms = now_ms;

            /* Log inmediato solo al cambiar de estado con el botón */
            ESP_LOGI(TAG, "Boton pulsado -> Estado: %s",
                     button_led_state_name(mod->state));
        }
    }
    mod->btn_last_level = current_level;

    /* ── 2. Leer potenciómetro → duty proporcional ───────────────────── */
    int pot_raw, pot_mv;
    adc_module_read_pot(adc, &pot_raw, &pot_mv);

    uint32_t duty = ((uint32_t)pot_raw * DUTY_MAX) / 4095u;

    /* ── 3. Aplicar color y duty al LED ─────────────────────────────── */
    update_led_color(mod->state, duty);

    /* ── 4. Log periódico cada LOG_INTERVAL_MS ───────────────────────── */
    if ((now_ms - mod->log_last_tick_ms) >= LOG_INTERVAL_MS) {
        mod->log_last_tick_ms = now_ms;
        ESP_LOGI(TAG, "Estado: %-15s  POT raw=%d  duty=%lu/%lu",
                 button_led_state_name(mod->state),
                 pot_raw, duty, (uint32_t)DUTY_MAX);
    }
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
