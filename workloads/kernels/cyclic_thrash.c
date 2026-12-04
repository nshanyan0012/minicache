/* Loop over a 48 KB array again and again: slightly larger than a 32 KB cache,
 * the worst case for LRU (every access misses), good for BRRIP. */
#include "roi.h"
#define LEN (48 * 1024 / 4)
static int a[LEN];
int main(void) {
    for (int i = 0; i < LEN; i++) a[i] = i;
    start_trigger();
    uint64_t s = 0;
    for (int r = 0; r < 100; r++)
        for (int i = 0; i < LEN; i++) s += (uint64_t)a[i];
    stop_trigger();
    sink = s;
    return finish();
}
