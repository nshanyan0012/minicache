/* C = A x B, i-j-k order: B is read column-wise (stride N). ~220 KB working set. */
#include "roi.h"
#define N 96
static double A[N][N], B[N][N], C[N][N];
int main(void) {
    for (int i = 0; i < N; i++)
        for (int j = 0; j < N; j++) { A[i][j] = i + j; B[i][j] = i - j; }
    start_trigger();
    for (int i = 0; i < N; i++)
        for (int j = 0; j < N; j++) {
            double s = 0;
            for (int k = 0; k < N; k++) s += A[i][k] * B[k][j];
            C[i][j] = s;
        }
    stop_trigger();
    sink = (uint64_t)C[N / 2][N / 3];
    return finish();
}
