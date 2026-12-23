/* ---------------------------------------------------------------------------
 * main.cpp — Phase 2 demo application.
 *
 *   status    every 1 s: tick count, idle wake-ups, per-task free stack
 *   blink     toggles LD2 (PA5) every 200 ms
 *   display   owns SPI2 + the e-paper panel (src/display/display.cpp)
 *   app       updates the demo model and requests a refresh every
 *             DISPLAY_MIN_REFRESH_MS
 *
 * Phase 2 validation gate: the screen is drawn by the display task while
 * status keeps printing every second and LD2 keeps blinking at the same
 * rate — even during the ~26 s panel refresh.
 * ------------------------------------------------------------------------- */

#include "stm32f4xx.h"
#include "rtos.hpp"
#include "sync.hpp"
#include "logger.hpp"
#include "drivers/clock.hpp"
#include "drivers/usart2.hpp"
#include "display/display.hpp"
#include "ui/demo_screen.hpp"
#include <stdio.h>

void enable_processor_faults(void);   /* fault_handlers.cpp */

static void status_task(void *)
{
    char line[160];
    while (true) {
        /* Build the whole line first, then print it with ONE log_printf so no
         * other task's output can land in the middle of it. */
        int len = snprintf(line, sizeof line, "[status] tick=%lu idle=%lu free:",
                           kernel_ticks(), kernel_idle_count());
        for (uint8_t i = 0; i < task_count() && len < (int)sizeof line; ++i)
            len += snprintf(line + len, sizeof line - len, " %s=%luB",
                            task_name(i), task_stack_unused_words(i) * 4);
        log_printf("%s\r\n", line);
        task_delay(1000);
    }
}

static void blink_task(void *)
{
    RCC->AHB1ENR |= RCC_AHB1ENR_GPIOAEN;
    GPIOA->MODER = (GPIOA->MODER & ~(3U << (5 * 2))) | (1U << (5 * 2));   /* PA5 output */

    while (true) {
        GPIOA->ODR ^= (1U << 5);
        task_delay(200);
    }
}

/* The app's shared model. In later phases the network task writes it;
 * here the app task itself bumps the counters. */
static Mutex     model_mutex;
static DemoModel model;

class DemoScene : public Scene {
public:
    void prepare() override
    {
        LockGuard g(model_mutex);
        snap_ = model;                 /* one consistent copy per frame */
    }
    void draw(Canvas &c) override { draw_demo_screen(c, snap_); }
private:
    DemoModel snap_{};
};
static DemoScene demo_scene;

static void app_task(void *)
{
    display_set_scene(&demo_scene);
    while (true) {
        {
            LockGuard g(model_mutex);
            model.uptime_s = kernel_ticks() / 1000;
            model.frame    = display_frames_drawn() + 1;
        }
        display_request_refresh();
        task_delay(DISPLAY_MIN_REFRESH_MS);
    }
}

/* Stacks are plain static arrays: the linker places them in .bss and the
 * build fails if RAM runs out. alignas(8) keeps SP 8-byte aligned (AAPCS).
 * printf-family calls need around 1 KB, hence 512 words for the printers. */
alignas(8) static uint32_t status_stack[512];
alignas(8) static uint32_t blink_stack[128];
alignas(8) static uint32_t display_stack[768];   /* scene drawing + snprintf */
alignas(8) static uint32_t app_stack[256];

#define STACK(arr) arr, (sizeof(arr) / sizeof(arr[0]))

int main(void)
{
    enable_processor_faults();
    clock_init_84mhz();          /* before anything that depends on clock speed */
    usart2_init(115200);

    log_printf("\r\nOpenPane booting — SYSCLK %lu Hz\r\n", SystemCoreClock);

    task_create("status",   status_task,   nullptr, STACK(status_stack));
    task_create("blink",    blink_task,    nullptr, STACK(blink_stack));
    task_create("display",  display_task,  nullptr, STACK(display_stack));
    task_create("app",      app_task,      nullptr, STACK(app_stack));

    scheduler_start();   /* never returns */
}
