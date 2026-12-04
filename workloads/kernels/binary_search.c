/* Many binary searches in a sorted 4 MB array: the top levels of the
 * implicit search tree are hot, the leaves are cold. */
#include "roi.h"
#define LEN (1 << 20)
static uint32_t a[LEN];
int main(void) {
    for (uint32_t i = 0; i < LEN; i++) a[i] = i * 3;
    start_trigger();
    uint64_t s = 0;
    for (int q = 0; q < 120000; q++) {
        uint32_t key = (uint32_t)(rng() % (3u * LEN));
        long lo = 0, hi = LEN - 1;
        while (lo < hi) {
            long mid = (lo + hi) / 2;
            if (a[mid] < key) lo = mid + 1; else hi = mid;
        }
        s += (uint64_t)lo;
    }
    stop_trigger();
    sink = s;
    return finish();
}
