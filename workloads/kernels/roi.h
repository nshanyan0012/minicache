/* Shared helpers for the workload kernels.
 *
 * start_trigger()/stop_trigger() mark the Region Of Interest (ROI): the trace
 * collector keeps only the memory accesses made between the first call of
 * start_trigger and the first call of stop_trigger (same convention as Embench).
 */
#ifndef ROI_H
#define ROI_H

#include <stdint.h>
#include <stdio.h>

__attribute__((noinline, used)) void start_trigger(void) { __asm__ volatile(""); }
__attribute__((noinline, used)) void stop_trigger(void) { __asm__ volatile(""); }

/* Deterministic pseudo-random numbers (xorshift64), same sequence on every run. */
static uint64_t rng_state = 88172645463325252ULL;
static inline uint64_t rng(void) {
    rng_state ^= rng_state << 13;
    rng_state ^= rng_state >> 7;
    rng_state ^= rng_state << 17;
    return rng_state;
}

/* Keeps the compiler from deleting the work; printed at the end. */
static volatile uint64_t sink;

static inline int finish(void) {
    printf("%llu\n", (unsigned long long)sink);
    return 0;
}

#endif
