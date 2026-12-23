#ifndef BACKOFF_HPP
#define BACKOFF_HPP

/* ---------------------------------------------------------------------------
 * backoff.hpp — exponential backoff with a cap and optional jitter.
 *
 * Used for reconnect loops: retrying a failed WiFi join immediately and
 * forever hammers the access point and wastes power. Instead each failure
 * doubles the wait, up to a maximum:
 *
 *     base=1000, max=60000:  1 s, 2 s, 4 s, 8 s, 16 s, 32 s, 60 s, 60 s, …
 *
 * Jitter (± jitter_pct %) spreads retries out so many devices that lost
 * WiFi at the same moment (router reboot) do not all retry in lock-step.
 * The pseudo-random source is a tiny xorshift so the class stays portable
 * and deterministic in tests.
 * ------------------------------------------------------------------------- */

#include <stdint.h>

class Backoff {
public:
    Backoff(uint32_t base_ms, uint32_t max_ms, uint8_t jitter_pct = 0, uint32_t seed = 0x1234567u)
        : base_(base_ms), max_(max_ms), jitter_pct_(jitter_pct), rng_(seed ? seed : 1), current_(base_ms) {}

    /* Delay to wait before the next attempt; advances the sequence. */
    uint32_t next()
    {
        uint32_t d = current_;
        current_ = (current_ > max_ / 2) ? max_ : current_ * 2;
        if (d > max_)
            d = max_;
        return apply_jitter(d);
    }

    /* Call after a success so the next failure starts from base again. */
    void     reset()         { current_ = base_; attempts_ = 0; }
    uint32_t attempts() const { return attempts_; }
    void     count_attempt() { ++attempts_; }

private:
    uint32_t apply_jitter(uint32_t d)
    {
        if (jitter_pct_ == 0)
            return d;
        /* xorshift32 (Marsaglia) — good enough for spreading retries. */
        rng_ ^= rng_ << 13;
        rng_ ^= rng_ >> 17;
        rng_ ^= rng_ << 5;
        uint32_t span = static_cast<uint32_t>((uint64_t)d * jitter_pct_ / 100);  /* ± span */
        if (span == 0)
            return d;
        uint32_t offset = rng_ % (2 * span + 1);                                  /* 0 .. 2·span */
        return d - span + offset;
    }

    uint32_t base_, max_;
    uint8_t  jitter_pct_;
    uint32_t rng_;
    uint32_t current_;
    uint32_t attempts_ = 0;
};

#endif /* BACKOFF_HPP */
