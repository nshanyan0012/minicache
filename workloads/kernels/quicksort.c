/* Recursive quicksort of 128K random ints (512 KB): divide and conquer, the
 * working set shrinks as the recursion goes deeper. */
#include "roi.h"
#define LEN (1 << 17)
static int32_t a[LEN];
static void qs(int32_t* x, long lo, long hi) {
    while (lo < hi) {
        int32_t pivot = x[lo + (hi - lo) / 2];
        long i = lo, j = hi;
        while (i <= j) {
            while (x[i] < pivot) i++;
            while (x[j] > pivot) j--;
            if (i <= j) { int32_t t = x[i]; x[i] = x[j]; x[j] = t; i++; j--; }
        }
        if (j - lo < hi - i) { qs(x, lo, j); lo = i; } else { qs(x, i, hi); hi = j; }
    }
}
int main(void) {
    for (long i = 0; i < LEN; i++) a[i] = (int32_t)(rng() & 0x7fffffff);
    start_trigger();
    qs(a, 0, LEN - 1);
    stop_trigger();
    sink = (uint64_t)a[LEN / 2];
    return finish();
}
