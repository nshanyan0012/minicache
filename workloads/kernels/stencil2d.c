/* 5-point Jacobi stencil on a 192x192 grid of doubles (2 x 288 KB):
 * regular row-wise sweeps that reuse the neighbouring rows. */
#include "roi.h"
#define N 192
static double g0[N][N], g1[N][N];
int main(void) {
    for (int i = 0; i < N; i++)
        for (int j = 0; j < N; j++) g0[i][j] = (double)((i * 7 + j * 3) & 15);
    start_trigger();
    for (int it = 0; it < 6; it++) {
        double (*src)[N] = (it & 1) ? g1 : g0;
        double (*dst)[N] = (it & 1) ? g0 : g1;
        for (int i = 1; i < N - 1; i++)
            for (int j = 1; j < N - 1; j++)
                dst[i][j] = 0.2 * (src[i][j] + src[i - 1][j] + src[i + 1][j] + src[i][j - 1] + src[i][j + 1]);
    }
    stop_trigger();
    sink = (uint64_t)g0[N / 2][N / 2];
    return finish();
}
