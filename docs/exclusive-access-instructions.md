# Cortex-M Exclusive Access Instructions

This note explains the three ARM instructions used in `src/sync.cpp` to build
atomic lock and semaphore operations without disabling interrupts:

- `LDREXW`
- `STREXW`
- `CLREX`

These instructions are part of the Cortex-M exclusive access mechanism.
They are commonly used for lock-free synchronization primitives such as
mutexes, semaphores, counters, and compare-and-swap style loops.

## The basic idea

Normal load/store instructions are not atomic across an interrupt boundary.
If one instruction reads a value and a later instruction writes a new value,
an interrupt can run in between and change the same memory location.

The exclusive sequence solves that by splitting the operation into two parts:

1. `LDREXW(addr)` reads the current 32-bit value and creates a reservation
   for that address.
2. `STREXW(value, addr)` attempts to store a new value only if the reservation
   is still valid.

If nothing disturbed the reservation, `STREXW` succeeds. If something did
disturb it, `STREXW` fails and returns a nonzero status.

## `LDREXW`

`LDREXW` stands for **Load Register Exclusive Word**.

In CMSIS, it is declared as:

```cpp
uint32_t __LDREXW(volatile uint32_t *addr);
```

What it does:

- loads the 32-bit value at `addr` into a CPU register
- marks that address as exclusive in the CPU's internal monitor
- returns the value that was read from memory

What it does **not** do:

- it does not write anything to memory
- it does not lock the variable
- it does not expose the reservation state directly in the return value

The return value is just the memory contents at the time of the load.
The special part is the hidden reservation the CPU remembers internally.

## `STREXW`

`STREXW` stands for **Store Register Exclusive Word**.

In CMSIS, it is declared as:

```cpp
uint32_t __STREXW(uint32_t value, volatile uint32_t *addr);
```

What it does:

- tries to store `value` into `addr`
- checks whether the reservation created by the earlier `LDREXW` is still valid
- returns `0` if the store succeeded
- returns `1` if the store failed

If the store fails, no write is performed. The caller must retry the sequence
from the beginning if it still wants to update the value.

## `CLREX`

`CLREX` stands for **Clear Exclusive**.

It explicitly discards the CPU's current exclusive reservation.

You use it when:

- you performed `LDREXW`
- you decided not to attempt `STREXW`
- you want to abandon the reservation immediately

It does not touch memory. It only clears the CPU's internal exclusive state.

## Why use these instructions

The main reason is to perform an atomic read-modify-write sequence while
keeping interrupts enabled.

For example, this is not safe:

```cpp
if (*lock == 0) {
    *lock = 1;
}
```

An interrupt can happen after the read and before the write. Another task or
interrupt can change the value in that gap, and the update can become wrong.

The exclusive sequence turns that into:

```cpp
old = __LDREXW(lock);
if (old == 0) {
    if (__STREXW(1, lock) == 0) {
        // lock acquired
    }
}
```

Now the CPU can detect interference and make the store fail instead of
silently clobbering another update.

## How this is used in this project

### Mutex fast path

In `src/sync.cpp`, `atomic_try_set()` uses the exclusive sequence to try to
set a lock bit from `0` to `1`:

```cpp
static bool atomic_try_set(volatile uint32_t *addr)
{
    if (__LDREXW(addr) != 0) {
        __CLREX();
        return false;
    }

    if (__STREXW(1u, addr) != 0)
        return false;

    __DMB();
    return true;
}
```

The behavior is:

- read the current value
- if it is already nonzero, give up immediately
- otherwise try to write `1`
- if the write succeeds, the lock is acquired
- if the write fails, another access interfered and the caller retries later

### Semaphore decrement

The semaphore code uses the same pattern to decrement the count only when it
is positive:

```cpp
do {
    val = __LDREXW(reinterpret_cast<volatile uint32_t *>(&count_));
    if (val <= 0) {
        __CLREX();
        break;
    }
} while (__STREXW(static_cast<uint32_t>(val - 1),
                  reinterpret_cast<volatile uint32_t *>(&count_)) != 0);
```

If `STREXW` fails, the loop simply tries again.

## What makes `STREXW` fail

`STREXW` fails whenever the exclusive reservation was invalidated before the
store attempt.

Common causes on Cortex-M:

- an interrupt or exception occurred between `LDREXW` and `STREXW`
- another write touched the same location
- the code explicitly called `CLREX`
- the CPU otherwise lost the reservation for architectural reasons

The key point is that failure is safe. The value is not partially updated.
The store simply does not happen.

## What happens on interrupt entry

On Cortex-M, an interrupt or exception can invalidate the exclusive
reservation automatically.

That means the common flow is:

1. thread code executes `LDREXW`
2. an interrupt occurs
3. the reservation is lost
4. thread code resumes
5. `STREXW` returns failure

You do **not** normally need to call `CLREX` in every interrupt handler.
The architecture handles the reservation loss for you.

The normal recovery strategy is to retry the exclusive sequence.

## What exclusiveness is not

It is not:

- a bit stored in the target variable
- a memory lock that blocks other code
- a visible hardware flag in RAM

It is CPU-internal state associated with the exclusive load.

That is why `LDREXW` feels like a normal load when you look only at the return
value, but it behaves differently when combined with `STREXW`.

## Mental model

Think of it like this:

```cpp
old = LDREXW(addr);     // read value and reserve the address
...                     // maybe interrupted here
ok  = STREXW(new, addr); // write only if nobody disturbed the reservation
```

If `ok == 0`, the update happened.
If `ok != 0`, the update did not happen and the code must retry.

## Practical rule of thumb

- use `LDREXW` to start an atomic read-modify-write sequence
- use `STREXW` to finish it and detect interference
- use `CLREX` when you decide to abandon the sequence
- retry when `STREXW` fails

## How this differs from CAS

`LDREXW`/`STREXW` are often compared to **compare-and-swap** (`CAS`), but
they are not the same mechanism.

### CAS

CAS usually means:

```cpp
if (*addr == expected) {
    *addr = desired;
    return true;
}
return false;
```

The important property is the **value comparison**:

- the store only succeeds if memory still contains the expected old value
- the algorithm compares the current memory value against `expected`
- if the value changed, CAS fails even if the write would otherwise be safe

### LDREXW/STREXW

ARM exclusive access is different:

- `LDREXW` reads the value and creates a reservation
- `STREXW` does **not** compare the current memory value against the loaded
  value
- `STREXW` succeeds only if the reservation is still valid

That means the failure condition is based on **reservation validity**, not on
an explicit software-visible compare.

### Practical difference

With CAS, the operation is conceptually:

```cpp
compare current value with expected
if equal, write new value
```

With ARM exclusive access, the operation is conceptually:

```cpp
read value and reserve address
if reservation still valid, write new value
```

Those two ideas often produce the same result for simple lock-free code, but
they are not identical:

- CAS depends on the observed value still matching
- exclusive access depends on the reservation not being interrupted

On Cortex-M, the exclusive sequence is the native atomic primitive provided by
the architecture.

## Related files

- [src/sync.cpp](/home/ecelik/stm32-eink-dashboard/src/sync.cpp)
- [CMSIS core header](/home/ecelik/stm32-eink-dashboard/CMSIS/core/cmsis_gcc.h)
