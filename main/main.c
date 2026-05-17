/*
 * main.c
 * Sistema de monitoreo de temperatura con LED RGB y control UART.
 *
 * Hardware:
 *   LED RGB #1 (temperatura, cátodo común):
 *     R  → GPIO2   G  → GPIO4   B  → GPIO5
 *
 *   LED RGB #2 (botón + potenciómetro, cátodo común):
 *     R  → GPIO10  G  → GPIO11  B  → GPIO12
 *
 *   Botón → GPIO9  (activo en bajo, pull-up interno)
 *
 *   ADC:
 *     NTC (termistor 10kΩ) → GPIO0 (ADC_CHANNEL_0)
 *     Potenciómetro        → GPIO1 (ADC_CHANNEL_1)
 *
 *   Circuito divisor de voltaje para NTC:
 *     3.3V ── 10kΩ ── GPIO0 ── NTC ── GND
 *
 * Comportamiento LED #1 (temperatura):
 *   - Cambia de color según temperatura:
 *       < 20°C  → Azul   (frío)
 *       20–35°C → Verde  (templado)
 *       > 35°C  → Rojo   (caliente)
 *
 * Comportamiento LED #2 (botón + potenciómetro):
 *   - Cada pulsación del botón avanza entre 4 estados de color:
 *       Estado 0: ROJO
 *       Estado 1: VERDE
 *       Estado 2: AZUL
 *       Estado 3: BLANCO (R+G+B)
 *   - El potenciómetro controla la intensidad (duty cycle) del color activo.
 *   - Al girar el potenciómetro al mínimo el LED se apaga completamente.
 *
 * Control UART (115200 baud):
 *   SET_R <min> <max> / SET_G / SET_B  — límites del LED #1
 *   READ_TEMP / READ_POT / READ_LED_VALUES / HELP
 *
 * Logs en terminal:
 *   - LED #1: cada 2000 ms
 *   - LED #2: cada 2000 ms (log periódico) + inmediato al pulsar botón
 */

#include <stdio.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"

#include "library_led_c.h"
#include "adc_module.h"
#include "ntc_module.h"
#include "uart_module.h"
#include "button_led_module.h"

static const char *TAG = "MAIN";

/* ── Rangos de temperatura para el mapeo de color del LED #1 ───────── */
#define TEMP_MIN    20.0f   /* °C → por debajo: azul puro  */
#define TEMP_MAX    35.0f   /* °C → por encima: rojo puro  */

/* ── Períodos de actualización ──────────────────────────────────────── */
#define LOOP_PERIOD_MS          20      /* período base del loop principal */
#define LED1_UPDATE_PERIOD_MS   2000    /* actualizar LED #1 y log cada 2 s */

void app_main(void)
{
    ESP_LOGI(TAG, "Iniciando sistema temperatura RGB...");

    /* ── 1. Configurar LED RGB #1 (temperatura) ─────────────────────── */
    led_rgb_t led_rgb = {
        .led_red = {
            .gpio_num = LED_RED_GPIO,
            .channel  = LEDC_CHANNEL_0,
            .duty     = 0,
            .duty_min = 0,
            .duty_max = DUTY_MAX,
        },
        .led_green = {
            .gpio_num = LED_GREEN_GPIO,
            .channel  = LEDC_CHANNEL_1,
            .duty     = 0,
            .duty_min = 0,
            .duty_max = DUTY_MAX,
        },
        .led_blue = {
            .gpio_num = LED_BLUE_GPIO,
            .channel  = LEDC_CHANNEL_2,
            .duty     = 0,
            .duty_min = 0,
            .duty_max = DUTY_MAX,
        },
        .timer           = LEDC_TIMER_0,
        .duty_resolution = LEDC_TIMER_13_BIT,
        .frequency       = 1000,
        .speed_mode      = LEDC_LOW_SPEED_MODE,
    };
    config_led_rgb(&led_rgb);

    /* ── 2. Inicializar ADC (compartido por ambos LEDs y UART) ──────── */
    adc_module_t adc;
    adc_module_init(&adc);

    /* ── 3. Inicializar UART ────────────────────────────────────────── */
    uart_module_t uart_mod;
    uart_module_init(&uart_mod, &led_rgb, &adc);

    /* ── 4. Inicializar LED RGB #2 con botón y potenciómetro ────────── */
    button_led_module_t btn_led;
    button_led_module_init(&btn_led);

    /* ── 5. Contador para actualizar LED #1 cada LED1_UPDATE_PERIOD_MS─ */
    uint32_t ticks_since_led1_update = 0;
    const uint32_t led1_update_ticks = LED1_UPDATE_PERIOD_MS / LOOP_PERIOD_MS;

    ESP_LOGI(TAG, "Sistema listo.");
    ESP_LOGI(TAG, "  LED #1 (temperatura): rango %.0f-%.0f C", TEMP_MIN, TEMP_MAX);
    ESP_LOGI(TAG, "  LED #2 (boton): GPIO%d  ROJO/VERDE/AZUL/BLANCO",
             (int)BTN_GPIO);
    ESP_LOGI(TAG, "  Potenciometro: controla intensidad del LED #2");

    /* ── 6. Loop principal ──────────────────────────────────────────── */
    while (1) {
        /* ── 6a. Procesar comandos UART (no bloqueante) ─────────────── */
        uart_module_process(&uart_mod);

        /* ── 6b. Procesar botón + potenciómetro → LED #2 ────────────── */
        /*        Se ejecuta en CADA iteración (cada 20 ms) para tener
         *        respuesta ágil al botón y actualización fluida del POT.
         *        El log interno solo imprime cada 2000 ms.              */
        button_led_module_process(&btn_led, &adc);

        /* ── 6c. Actualizar color LED #1 según temperatura (cada 2 s) ─ */
        ticks_since_led1_update++;
        if (ticks_since_led1_update >= led1_update_ticks) {
            ticks_since_led1_update = 0;

            int ntc_raw, ntc_mv;
            adc_module_read_ntc(&adc, &ntc_raw, &ntc_mv);
            float temp = ntc_voltage_to_celsius(ntc_mv);

            set_led_rgb_by_temperature(&led_rgb, temp, TEMP_MIN, TEMP_MAX);

            ESP_LOGI(TAG, "LED1 | T=%.2f C  V=%d mV  R=%lu G=%lu B=%lu",
                     temp, ntc_mv,
                     led_rgb.led_red.duty,
                     led_rgb.led_green.duty,
                     led_rgb.led_blue.duty);
        }

        /* ── Ceder CPU al scheduler FreeRTOS cada 20 ms ─────────────── */
        vTaskDelay(pdMS_TO_TICKS(LOOP_PERIOD_MS));
    }
}
