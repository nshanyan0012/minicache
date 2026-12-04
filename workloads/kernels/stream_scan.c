/* Pure streaming: sum a 2 MB array 4 times. No reuse within any cache. */
#include "roi.h"
#define LEN (2 * 1024 * 1024 / 8)
static double a[LEN];
int main(void) {
    for (long i = 0; i < LEN; i++) a[i] = (double)(i & 7);
    start_trigger();
    double s = 0;
    for (int r = 0; r < 4; r++)
        for (long i = 0; i < LEN; i++) s += a[i];
    stop_trigger();
    sink = (uint64_t)s;
    return finish();
}
