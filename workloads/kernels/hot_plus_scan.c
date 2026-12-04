/* A small hot table (4 KB) used all the time, mixed with a long one-time scan
 * (1 MB). LRU lets the scan flush the hot data; scan-resistant policies keep it. */
#include "roi.h"
#define HOT 1024                       /* 4 KB of ints */
#define SCAN (1024 * 1024 / 4)         /* 1 MB of ints */
static int hot[HOT];
static int scan[SCAN];
int main(void) {
    for (int i = 0; i < HOT; i++) hot[i] = i;
    for (long i = 0; i < SCAN; i++) scan[i] = (int)i;
    start_trigger();
    uint64_t s = 0;
    for (int r = 0; r < 3; r++)
        for (long i = 0; i < SCAN; i++) {
            s += (uint64_t)scan[i];
            s += (uint64_t)hot[rng() & (HOT - 1)];
        }
    stop_trigger();
    sink = s;
    return finish();
}
