/* Open-addressing hash table (1 MB): uniform random inserts then lookups. */
#include "roi.h"
#define SLOTS (1 << 18)   /* 256K x 4 bytes */
static uint32_t table[SLOTS];
static void insert(uint32_t key) {
    uint32_t h = (key * 2654435761u) & (SLOTS - 1);
    while (table[h] != 0 && table[h] != key) h = (h + 1) & (SLOTS - 1);
    table[h] = key;
}
static int lookup(uint32_t key) {
    uint32_t h = (key * 2654435761u) & (SLOTS - 1);
    while (table[h] != 0) {
        if (table[h] == key) return 1;
        h = (h + 1) & (SLOTS - 1);
    }
    return 0;
}
int main(void) {
    start_trigger();
    for (int i = 0; i < 150000; i++) insert((uint32_t)(rng() % 2000000) + 1);
    uint64_t found = 0;
    for (int i = 0; i < 600000; i++) found += (uint64_t)lookup((uint32_t)(rng() % 2000000) + 1);
    stop_trigger();
    sink = found;
    return finish();
}
