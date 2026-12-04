/* Breadth-first search on a random graph stored in CSR form
 * (32K vertices, 256K edges): irregular, graph-analytics-like accesses. */
#include "roi.h"
#define V (1 << 15)
#define DEG 8
#define E (V * DEG)
static uint32_t rowStart[V + 1], edges[E], queue[V];
static int32_t dist[V];
int main(void) {
    for (uint32_t v = 0; v <= V; v++) rowStart[v] = v * DEG;
    for (uint32_t e = 0; e < E; e++) {
        /* half of the edges are local (nearby vertex), half are random */
        uint32_t v = e / DEG;
        edges[e] = (e & 1) ? (uint32_t)(rng() % V) : (v + 1 + (uint32_t)(rng() % 64)) % V;
    }
    start_trigger();
    uint64_t total = 0;
    for (int src = 0; src < 4; src++) {
        for (uint32_t v = 0; v < V; v++) dist[v] = -1;
        uint32_t head = 0, tail = 0, s = (uint32_t)(src * 9973) % V;
        dist[s] = 0; queue[tail++] = s;
        while (head < tail) {
            uint32_t v = queue[head++];
            for (uint32_t e = rowStart[v]; e < rowStart[v + 1]; e++) {
                uint32_t w = edges[e];
                if (dist[w] < 0) { dist[w] = dist[v] + 1; queue[tail++] = w; }
            }
        }
        for (uint32_t v = 0; v < V; v++) total += (uint64_t)(dist[v] + 1);
    }
    stop_trigger();
    sink = total;
    return finish();
}
