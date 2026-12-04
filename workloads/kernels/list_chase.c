/* Linked list whose nodes are shuffled in memory (1 MB): pointer chasing,
 * no spatial locality, the next address depends on the current load. */
#include "roi.h"
#define NODES (1 << 16)
struct node { struct node* next; uint64_t value; };
static struct node pool[NODES];
static uint32_t order[NODES];
int main(void) {
    for (uint32_t i = 0; i < NODES; i++) order[i] = i;
    for (uint32_t i = NODES - 1; i > 0; i--) {  /* Fisher-Yates shuffle */
        uint32_t j = (uint32_t)(rng() % (i + 1));
        uint32_t t = order[i]; order[i] = order[j]; order[j] = t;
    }
    for (uint32_t i = 0; i < NODES; i++) {
        pool[order[i]].next = &pool[order[(i + 1) % NODES]];
        pool[order[i]].value = i;
    }
    start_trigger();
    uint64_t s = 0;
    struct node* p = &pool[order[0]];
    for (int r = 0; r < 10; r++)
        for (uint32_t i = 0; i < NODES; i++) { s += p->value; p = p->next; }
    stop_trigger();
    sink = s;
    return finish();
}
