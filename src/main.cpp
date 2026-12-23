/* ---------------------------------------------------------------------------
 * main.cpp — Phase 6 application: weather display + sensor telemetry over
 * MQTT, updatable over the air.
 *
 *   status    every 1 s: tick count, idle wake-ups, WiFi state, free stack
 *   blink     LD2: fast blink (100 ms) = no WiFi, slow (1 s) = connected
 *   display   owns SPI2 + the e-paper panel (src/display/display.cpp)
 *   net       owns USART1 + the ESP8266 (src/net/net_task.cpp)
 *   app       waits for new content, refreshes the panel only on change
 *             (src/app/weather_app.cpp)
 *   sensor    owns I2C1: BME280 (or the MCU's internal sensor) every 5 s
 *
 * Data flow:  net_task ─HTTP/JSON─► ContentModel ─sem─► app_task ─► display
 *             sensor_task ─► SensorData ─► net_task ─MQTT─► broker ─► PC dashboard
 *
 * Phase 6: the same program runs either alone at 0x08000000 (`make`) or
 * behind the bootloader in slot A at 0x08010000 (`make OTA=1`). The only
 * difference at run time is where the vector table is, which is why main()
 * starts by pointing VTOR at it. An independent watchdog (iwdg) resets the
 * board if the scheduler ever stops running the status task.
 * ------------------------------------------------------------------------- */

#include "stm32f4xx.h"
#include "rtos.hpp"
#include "sync.hpp"
#include "logger.hpp"
#include "drivers/clock.hpp"
#include "drivers/usart2.hpp"
#include "display/display.hpp"
#include "net/wifi.hpp"
#include "drivers/usart1.hpp"
#include "sensor/sensor.hpp"
#include "drivers/iwdg.hpp"
#include "ota/ota.hpp"
#include "version.hpp"
#include <stdio.h>

void enable_processor_faults(void);   /* fault_handlers.cpp */
extern "C" uint32_t g_pfnVectors[];   /* startup_stm32f446xx.s */

static void status_task(void *)
{
    char line[256];
    while (true) {
        /* Build the whole line first, then print it with ONE log_printf so no
         * other task's output can land in the middle of it. */
        WifiStatus w = wifi_status();
        int len = snprintf(line, sizeof line, "[status] tick=%lu idle=%lu wifi=%s mqtt=%s rxdrop=%lu free:",
                           kernel_ticks(), kernel_idle_count(), wifi_state_name(w.state),
                           mqtt_is_up() ? "up" : "down", usart1_rx_dropped());
        for (uint8_t i = 0; i < task_count() && len < (int)sizeof line; ++i)
            len += snprintf(line + len, sizeof line - len, " %s=%luB",
                            task_name(i), task_stack_unused_words(i) * 4);
        log_printf("%s\r\n", line);
        iwdg_kick();   /* the scheduler is alive: this task just ran */
        task_delay(1000);
    }
}

static void blink_task(void *)
{
    RCC->AHB1ENR |= RCC_AHB1ENR_GPIOAEN;
    GPIOA->MODER = (GPIOA->MODER & ~(3U << (5 * 2))) | (1U << (5 * 2));   /* PA5 output */

    while (true) {
        GPIOA->ODR ^= (1U << 5);
        task_delay(wifi_is_connected() ? 1000 : 100);
    }
}

void app_task(void *);   /* src/app/weather_app.cpp */

/* Stacks are plain static arrays: the linker places them in .bss and the
 * build fails if RAM runs out. alignas(8) keeps SP 8-byte aligned (AAPCS).
 * printf-family calls need around 1 KB, hence 512 words for the printers. */
alignas(8) static uint32_t status_stack[512];
alignas(8) static uint32_t blink_stack[128];
alignas(8) static uint32_t display_stack[768];   /* scene drawing + snprintf */
alignas(8) static uint32_t app_stack[512];
alignas(8) static uint32_t net_stack[1536];      /* AT lines, HTTP request, snprintf */
alignas(8) static uint32_t sensor_stack[384];

#define STACK(arr) arr, (sizeof(arr) / sizeof(arr[0]))

int main(void)
{
    /* Vector table = start of THIS image (0x08000000 or 0x08010000). The
     * bootloader already set VTOR before jumping, but this also covers a
     * debugger that loads the .elf and starts at Reset_Handler directly. */
    SCB->VTOR = reinterpret_cast<uint32_t>(g_pfnVectors);
    __DSB();

    bool wdg_reset = iwdg_caused_last_reset();
    enable_processor_faults();
    clock_init_84mhz();          /* before anything that depends on clock speed */
    usart2_init(115200);

    log_printf("\r\nOpenPane v%u booting — SYSCLK %lu Hz, vectors at 0x%08lX\r\n",
               static_cast<unsigned>(FW_VERSION), SystemCoreClock, SCB->VTOR);
    if (wdg_reset)
        log_printf("! last reset was caused by the watchdog\r\n");
    ota_boot_init();
    if (ota_boot_summary()[0])
        log_printf("[ota] bootloader: %s\r\n", ota_boot_summary());
    iwdg_start();

    task_create("status",   status_task,   nullptr, STACK(status_stack));
    task_create("blink",    blink_task,    nullptr, STACK(blink_stack));
    task_create("display",  display_task,  nullptr, STACK(display_stack));
    task_create("app",      app_task,      nullptr, STACK(app_stack));
    task_create("net",      net_task,      nullptr, STACK(net_stack));
    task_create("sensor",   sensor_task,   nullptr, STACK(sensor_stack));

    scheduler_start();   /* never returns */
}
