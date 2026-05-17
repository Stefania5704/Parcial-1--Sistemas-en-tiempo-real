/*
 * uart_module.c
 * Driver UART y parser de comandos ASCII para control por terminal.
 *
 * El usuario escribe comandos en el monitor serie de VS Code (ESP-IDF monitor)
 * terminados con ENTER (\n). El módulo los acumula carácter a carácter,
 * detecta el fin de línea y los parsea.
 */

#include "uart_module.h"
#include "driver/uart.h"
#include "esp_log.h"
#include "esp_err.h"
#include <string.h>
#include <stdio.h>
#include <stdlib.h>

static const char *TAG = "UART";

/* ─────────────────────────────────────────────────────────────────────
 * uart_module_init
 *
 * Pasos según la documentación de ESP-IDF:
 *   1. uart_param_config  → velocidad, bits, paridad, stop bits
 *   2. uart_set_pin       → GPIOs TX/RX (NO_CHANGE = usa los por defecto)
 *   3. uart_driver_install → aloca buffers y activa el driver
 * ───────────────────────────────────────────────────────────────────── */
void uart_module_init(uart_module_t *uart_mod, led_rgb_t *led, adc_module_t *adc)
{
    uart_mod->led_rgb = led;
    uart_mod->adc     = adc;
    uart_mod->cmd_len = 0;
    memset(uart_mod->cmd_buf, 0, UART_CMD_MAX_LEN);

    uart_config_t uart_cfg = {
        .baud_rate  = UART_BAUD_RATE,
        .data_bits  = UART_DATA_8_BITS,
        .parity     = UART_PARITY_DISABLE,
        .stop_bits  = UART_STOP_BITS_1,
        .flow_ctrl  = UART_HW_FLOWCTRL_DISABLE,
        .source_clk = UART_SCLK_DEFAULT,
    };
    ESP_ERROR_CHECK(uart_param_config(UART_PORT, &uart_cfg));

    /* UART_PIN_NO_CHANGE: usa los pines por defecto del UART0
     * En el ESP32-C6: TX=GPIO16, RX=GPIO17 (conectados al USB-Serial) */
    ESP_ERROR_CHECK(uart_set_pin(UART_PORT,
                                  UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE,
                                  UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE));

    /* Instalar driver con buffer RX de UART_BUF_SIZE bytes
     * tx_buffer=0: bloqueante (espera a que se envíe antes de continuar)
     * queue=0, intr=0: sin cola de eventos ni interrupciones externas  */
    ESP_ERROR_CHECK(uart_driver_install(UART_PORT,
                                         UART_BUF_SIZE, 0,
                                         0, NULL, 0));

    ESP_LOGI(TAG, "UART0 iniciado @ %d baud", UART_BAUD_RATE);
    uart_write_bytes(UART_PORT,
                     "\r\n=== Sistema Temperatura RGB ===\r\n"
                     "Escribe HELP para ver los comandos.\r\n> ", 60);
}

/* ─────────────────────────────────────────────────────────────────────
 * Función interna: enviar respuesta por UART
 * ───────────────────────────────────────────────────────────────────── */
static void uart_send(const char *msg)
{
    uart_write_bytes(UART_PORT, msg, strlen(msg));
}

/* ─────────────────────────────────────────────────────────────────────
 * Función interna: mostrar ayuda
 * ───────────────────────────────────────────────────────────────────── */
static void cmd_help(void)
{
    uart_send(
        "\r\n--- Comandos disponibles ---\r\n"
        "  SET_R <min> <max>   Limites LED rojo   (0-100%%)\r\n"
        "  SET_G <min> <max>   Limites LED verde  (0-100%%)\r\n"
        "  SET_B <min> <max>   Limites LED azul   (0-100%%)\r\n"
        "  READ_LED_VALUES     Duty cycles actuales de R, G, B\r\n"
        "  READ_TEMP           Temperatura NTC y voltaje\r\n"
        "  READ_POT            Voltaje y valor raw del potenciometro\r\n"
        "  HELP                Esta ayuda\r\n"
        "Ejemplo: SET_R 5 20\r\n\r\n"
    );
}

/* ─────────────────────────────────────────────────────────────────────
 * Función interna: parsear y ejecutar un comando completo
 * ───────────────────────────────────────────────────────────────────── */
static void execute_command(uart_module_t *uart_mod, char *cmd)
{
    char response[128];
    led_rgb_t   *led = uart_mod->led_rgb;
    adc_module_t *adc = uart_mod->adc;

    /* ── Eliminar \r si viene de Windows ───────────────────────── */
    int len = strlen(cmd);
    if (len > 0 && cmd[len-1] == '\r') cmd[--len] = '\0';

    /* ── HELP ───────────────────────────────────────────────────── */
    if (strcmp(cmd, "HELP") == 0) {
        cmd_help();

    /* ── SET_R <min> <max> ──────────────────────────────────────── */
    } else if (strncmp(cmd, "SET_R ", 6) == 0) {
        int mn, mx;
        if (sscanf(cmd + 6, "%d %d", &mn, &mx) == 2
            && mn >= 0 && mx <= 100 && mn < mx) {
            led->led_red.duty_min = percent_to_duty(led, mn);
            led->led_red.duty_max = percent_to_duty(led, mx);
            snprintf(response, sizeof(response),
                     "LED Rojo  → min=%d%% max=%d%%\r\n", mn, mx);
            uart_send(response);
        } else {
            uart_send("Error: SET_R <min 0-100> <max 0-100>, min < max\r\n");
        }

    /* ── SET_G <min> <max> ──────────────────────────────────────── */
    } else if (strncmp(cmd, "SET_G ", 6) == 0) {
        int mn, mx;
        if (sscanf(cmd + 6, "%d %d", &mn, &mx) == 2
            && mn >= 0 && mx <= 100 && mn < mx) {
            led->led_green.duty_min = percent_to_duty(led, mn);
            led->led_green.duty_max = percent_to_duty(led, mx);
            snprintf(response, sizeof(response),
                     "LED Verde → min=%d%% max=%d%%\r\n", mn, mx);
            uart_send(response);
        } else {
            uart_send("Error: SET_G <min 0-100> <max 0-100>, min < max\r\n");
        }

    /* ── SET_B <min> <max> ──────────────────────────────────────── */
    } else if (strncmp(cmd, "SET_B ", 6) == 0) {
        int mn, mx;
        if (sscanf(cmd + 6, "%d %d", &mn, &mx) == 2
            && mn >= 0 && mx <= 100 && mn < mx) {
            led->led_blue.duty_min = percent_to_duty(led, mn);
            led->led_blue.duty_max = percent_to_duty(led, mx);
            snprintf(response, sizeof(response),
                     "LED Azul  → min=%d%% max=%d%%\r\n", mn, mx);
            uart_send(response);
        } else {
            uart_send("Error: SET_B <min 0-100> <max 0-100>, min < max\r\n");
        }

    /* ── READ_LED_VALUES ────────────────────────────────────────── */
    } else if (strcmp(cmd, "READ_LED_VALUES") == 0) {
        uint32_t max_duty = (1u << led->duty_resolution) - 1;
        snprintf(response, sizeof(response),
                 "LED R: duty=%lu (%.1f%%)  min=%lu max=%lu\r\n"
                 "LED G: duty=%lu (%.1f%%)  min=%lu max=%lu\r\n"
                 "LED B: duty=%lu (%.1f%%)  min=%lu max=%lu\r\n",
                 led->led_red.duty,
                 (float)led->led_red.duty * 100.0f / max_duty,
                 led->led_red.duty_min, led->led_red.duty_max,
                 led->led_green.duty,
                 (float)led->led_green.duty * 100.0f / max_duty,
                 led->led_green.duty_min, led->led_green.duty_max,
                 led->led_blue.duty,
                 (float)led->led_blue.duty * 100.0f / max_duty,
                 led->led_blue.duty_min, led->led_blue.duty_max);
        uart_send(response);

    /* ── READ_TEMP ──────────────────────────────────────────────── */
    } else if (strcmp(cmd, "READ_TEMP") == 0) {
        int raw, mv;
        adc_module_read_ntc(adc, &raw, &mv);
        float r   = ntc_voltage_to_resistance(mv);
        float temp = ntc_resistance_to_celsius(r);
        snprintf(response, sizeof(response),
                 "NTC: raw=%d  voltaje=%d mV  R=%.1f ohm  Temp=%.2f C\r\n",
                 raw, mv, r, temp);
        uart_send(response);

    /* ── READ_POT ───────────────────────────────────────────────── */
    } else if (strcmp(cmd, "READ_POT") == 0) {
        int raw, mv;
        adc_module_read_pot(adc, &raw, &mv);
        snprintf(response, sizeof(response),
                 "POT: raw=%d  voltaje=%d mV  (%.1f%%)\r\n",
                 raw, mv, (float)raw * 100.0f / 4095.0f);
        uart_send(response);

    /* ── Comando desconocido ─────────────────────────────────────── */
    } else if (len > 0) {
        snprintf(response, sizeof(response),
                 "Comando desconocido: '%s'. Escribe HELP.\r\n", cmd);
        uart_send(response);
    }

    uart_send("> ");  /* prompt */
}

/* ─────────────────────────────────────────────────────────────────────
 * uart_module_process
 *
 * Lee los bytes disponibles en el buffer RX y los acumula.
 * Cuando llega '\n' (ENTER), ejecuta el comando acumulado.
 * El timeout=0 hace que sea no bloqueante: si no hay datos, retorna
 * inmediatamente para no detener el loop principal.
 * ───────────────────────────────────────────────────────────────────── */
void uart_module_process(uart_module_t *uart_mod)
{
    uint8_t byte;

    /* Leer de a un byte hasta vaciar el buffer o completar un comando */
    while (uart_read_bytes(UART_PORT, &byte, 1, 0) == 1) {

        /* Eco: reenviar el carácter para que el usuario lo vea en terminal */
        uart_write_bytes(UART_PORT, (const char *)&byte, 1);

        if (byte == '\n' || byte == '\r') {
            /* Fin de línea: terminar string y ejecutar */
            uart_mod->cmd_buf[uart_mod->cmd_len] = '\0';
            uart_write_bytes(UART_PORT, "\r\n", 2);
            execute_command(uart_mod, uart_mod->cmd_buf);
            uart_mod->cmd_len = 0;

        } else if (byte == 0x7F || byte == '\b') {
            /* Backspace: borrar último carácter */
            if (uart_mod->cmd_len > 0) {
                uart_mod->cmd_len--;
                /* Secuencia ANSI para borrar carácter en terminal */
                uart_write_bytes(UART_PORT, "\b \b", 3);
            }

        } else if (uart_mod->cmd_len < UART_CMD_MAX_LEN - 1) {
            /* Carácter normal: convertir a mayúsculas y acumular */
            if (byte >= 'a' && byte <= 'z') byte -= 32;
            uart_mod->cmd_buf[uart_mod->cmd_len++] = (char)byte;
        }
    }
}
