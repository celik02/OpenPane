#ifndef CRITICAL_HPP
#define CRITICAL_HPP

/* ---------------------------------------------------------------------------
 * critical.hpp — critical sections based on BASEPRI.
 *
 * A critical section is a piece of code that must not be interrupted by
 * anything else that touches the same data. In this kernel that "anything
 * else" is: SysTick (wakes sleepers), PendSV (switches tasks) and ISRs that
 * call Semaphore::signal().
 *
 * Two ways to block interrupts on Cortex-M:
 *
 *   PRIMASK (__disable_irq)  masks *every* configurable interrupt.
 *                            Simple, but it also delays ISRs that have
 *                            nothing to do with the kernel.
 *
 *   BASEPRI                  masks only interrupts whose priority value is
 *                            >= BASEPRI. Urgent ISRs (priority value below
 *                            KERNEL_MAX_SYSCALL_PRIORITY) keep running.
 *
 * We use BASEPRI. Rule: an ISR that is *not* masked here must never call the
 * kernel (see kernel_config.hpp).
 *
 * Usage (RAII — the destructor restores the previous mask, so early returns
 * are safe and sections can nest):
 *
 *   {
 *       CriticalSection cs;
 *       ... touch shared kernel state ...
 *   }   // interrupts re-enabled here
 *
 * Keep critical sections short. Every microsecond spent inside one adds
 * latency to every kernel-aware interrupt.
 * ------------------------------------------------------------------------- */

#include <stdint.h>
#include "stm32f4xx.h"
#include "kernel_config.hpp"

/* Priority values live in the top __NVIC_PRIO_BITS (4) bits of the 8-bit
 * BASEPRI register, so level 5 is written as 5 << 4 = 0x50. */
constexpr uint32_t KERNEL_BASEPRI = KERNEL_MAX_SYSCALL_PRIORITY << (8U - __NVIC_PRIO_BITS);

class CriticalSection {
public:
    CriticalSection() : saved_(__get_BASEPRI())
    {
        /* BASEPRI_MAX only ever *raises* the mask (writes are ignored if they
         * would lower it). That makes nesting correct even when an outer
         * section already masked more. */
        __set_BASEPRI_MAX(KERNEL_BASEPRI);
        /* The architecture guarantees the new mask is in effect only after a
         * context-synchronising event. DSB+ISB is the documented recipe. */
        __DSB();
        __ISB();
    }

    ~CriticalSection()
    {
        __set_BASEPRI(saved_);
        /* If PendSV was pended while masked, it fires right here. The ISB
         * makes sure that happens before the next instruction executes. */
        __ISB();
    }

    CriticalSection(const CriticalSection &)            = delete;
    CriticalSection &operator=(const CriticalSection &) = delete;

private:
    uint32_t saved_;
};

#endif /* CRITICAL_HPP */
