#ifndef KERNEL_CONFIG_HPP
#define KERNEL_CONFIG_HPP

/* ---------------------------------------------------------------------------
 * kernel_config.hpp — compile-time knobs for the RTOS.
 *
 * This replaces the old memory_map.h, which carved task stacks out of the top
 * of SRAM by hand. Stacks are now ordinary static arrays (see main.cpp), so
 * the linker places them in .bss and reports if RAM runs out.
 * ------------------------------------------------------------------------- */

#include <stdint.h>

/* Maximum number of TCBs, *including* the idle task that the kernel creates
 * itself in scheduler_start(). The target design in the architecture diagram
 * has net, app, display, input, ota, idle (+ logger) → 8. */
#define MAX_TASKS 8U

/* Idle only runs WFI and an increment, so it needs very little stack.
 * Exception entry from idle still pushes up to 26 words (FPU frame) onto
 * the PSP, so do not go much smaller than this. */
#define IDLE_STACK_WORDS 128U

/* Tick rate. Everything time-related in the kernel is in ticks; with 1000 Hz
 * one tick == one millisecond, which is why the API talks about "ms". */
#define TICK_HZ 1000U

/* ---- Interrupt priority split --------------------------------------------
 * STM32F4 implements 4 priority bits → 16 levels, 0 = most urgent.
 *
 *   0 .. KERNEL_MAX_SYSCALL_PRIORITY-1   "above the kernel"
 *       Never masked by a CriticalSection. Must NOT call any kernel or
 *       sync API (Semaphore::signal etc.). Use for hard real-time work.
 *
 *   KERNEL_MAX_SYSCALL_PRIORITY .. 14    "kernel-aware" ISRs
 *       Masked while a task is inside a CriticalSection. May call
 *       Semaphore::signal() — e.g. DMA complete, UART RX.
 *
 *   15 (lowest)                          SysTick and PendSV
 *
 * Same idea as FreeRTOS's configMAX_SYSCALL_INTERRUPT_PRIORITY. */
#define KERNEL_MAX_SYSCALL_PRIORITY 5U
#define KERNEL_LOWEST_PRIORITY      15U

/* ---- Stack checking -------------------------------------------------------
 * The lowest word of every task stack holds STACK_CANARY. If a task ever
 * overwrites it, its stack overflowed; the scheduler checks this on every
 * context switch and panics with the task's name.
 * The rest of the stack is pre-filled with STACK_FILL so we can later count
 * how many words were never touched ("high-water mark"). */
#define STACK_CANARY 0xDEADBEEFU
#define STACK_FILL   0xA5A5A5A5U

#endif /* KERNEL_CONFIG_HPP */
