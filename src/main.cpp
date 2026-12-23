/* ---------------------------------------------------------------------------
 * main.cpp — Phase 1 demo application.
 *
 * Four tasks exercise every kernel feature (Phase 1 validation gate):
 *
 *   status    every 1 s: tick count, idle wake-ups, per-task free stack
 *   blink     toggles LD2 (PA5) every 200 ms           → task_delay()
 *   producer  every 500 ms: signals `sem_item`         → Semaphore::signal()
 *   consumer  waits on `sem_item` with a 300 ms timeout → timed wait
 *             (prints "got" twice a second, "timeout" in between)
 *
 * All printing goes through log_printf(), which is Mutex-protected. Build
 * with `make DEMO_NO_MUTEX=1` to see what happens without it.
 * ------------------------------------------------------------------------- */

#include "stm32f4xx.h"
#include "rtos.hpp"
#include "sync.hpp"
#include "logger.hpp"
#include "drivers/clock.hpp"
#include "drivers/usart2.hpp"
#include <stdio.h>

void enable_processor_faults(void);   /* fault_handlers.cpp */

static Semaphore sem_item(0);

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

static void producer_task(void *)
{
    uint32_t n = 0;
    while (true) {
        task_delay(500);
        log_printf("[producer] item %lu at tick %lu\r\n", ++n, kernel_ticks());
        sem_item.signal();
    }
}

static void consumer_task(void *)
{
    while (true) {
        if (sem_item.wait(300))
            log_printf("[consumer] got item at tick %lu\r\n", kernel_ticks());
        else
            log_printf("[consumer] timeout at tick %lu\r\n", kernel_ticks());
    }
}

/* Stacks are plain static arrays: the linker places them in .bss and the
 * build fails if RAM runs out. alignas(8) keeps SP 8-byte aligned (AAPCS).
 * printf-family calls need around 1 KB, hence 512 words for the printers. */
alignas(8) static uint32_t status_stack[512];
alignas(8) static uint32_t blink_stack[128];
alignas(8) static uint32_t producer_stack[512];
alignas(8) static uint32_t consumer_stack[512];

#define STACK(arr) arr, (sizeof(arr) / sizeof(arr[0]))

int main(void)
{
    enable_processor_faults();
    clock_init_84mhz();          /* before anything that depends on clock speed */
    usart2_init(115200);

    log_printf("\r\nOpenPane booting — SYSCLK %lu Hz\r\n", SystemCoreClock);

    task_create("status",   status_task,   nullptr, STACK(status_stack));
    task_create("blink",    blink_task,    nullptr, STACK(blink_stack));
    task_create("producer", producer_task, nullptr, STACK(producer_stack));
    task_create("consumer", consumer_task, nullptr, STACK(consumer_stack));

    scheduler_start();   /* never returns */
}
