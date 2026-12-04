/* Same product as matmul_naive, but in 16x16 tiles: much better locality. */
#include "roi.h"
#define N 96
#define T 16
static double A[N][N], B[N][N], C[N][N];
int main(void) {
    for (int i = 0; i < N; i++)
        for (int j = 0; j < N; j++) { A[i][j] = i + j; B[i][j] = i - j; C[i][j] = 0; }
    start_trigger();
    for (int ii = 0; ii < N; ii += T)
        for (int kk = 0; kk < N; kk += T)
            for (int jj = 0; jj < N; jj += T)
                for (int i = ii; i < ii + T; i++)
                    for (int k = kk; k < kk + T; k++) {
                        double a = A[i][k];
                        for (int j = jj; j < jj + T; j++) C[i][j] += a * B[k][j];
                    }
    stop_trigger();
    sink = (uint64_t)C[N / 2][N / 3];
    return finish();
}
