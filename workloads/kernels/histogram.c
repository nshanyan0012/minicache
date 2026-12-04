/* Read a 1 MB input sequentially and update a 256 KB histogram at random-looking
 * positions: one streaming stream + one random-update stream. */
#include "roi.h"
#define IN (1024 * 1024 / 4)
#define BINS (1 << 16)
static uint32_t input[IN];
static uint32_t hist[BINS];
int main(void) {
    for (long i = 0; i < IN; i++) input[i] = (uint32_t)rng();
    start_trigger();
    for (int r = 0; r < 3; r++)
        for (long i = 0; i < IN; i++) hist[(input[i] >> 7) & (BINS - 1)]++;
    stop_trigger();
    uint64_t s = 0;
    for (int i = 0; i < BINS; i += 97) s += hist[i];
    sink = s;
    return finish();
}
