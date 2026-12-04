/* Skewed popularity: a few entries are used very often, most rarely
 * (approximately Zipf-like). 512 KB table. Frequency matters more than recency. */
#include "roi.h"
#define LEN (512 * 1024 / 8)
static uint64_t table[LEN];
int main(void) {
    for (long i = 0; i < LEN; i++) table[i] = (uint64_t)i * 3;
    start_trigger();
    uint64_t s = 0;
    for (int i = 0; i < 1500000; i++) {
        /* u in [0,1): index = LEN * u^4 -> strongly skewed to small indexes,
           then scattered with a multiplicative hash so hot items are spread out. */
        double u = (double)(rng() >> 11) / 9007199254740992.0;
        long idx = (long)((double)LEN * u * u * u * u);
        idx = (long)(((uint64_t)idx * 40503u) & (LEN - 1));
        s += table[idx];
    }
    stop_trigger();
    sink = s;
    return finish();
}
