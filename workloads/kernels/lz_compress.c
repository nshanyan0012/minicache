/* LZ77-style compression of 256 KB of semi-repetitive text with a hash table
 * of previous positions (64 KB): sequential input + random table + back-references. */
#include "roi.h"
#define IN (256 * 1024)
#define HBITS 14
static uint8_t in[IN];
static uint32_t head[1 << HBITS];
static uint8_t out[IN * 2];
int main(void) {
    static const char* words[] = {"cache ", "memory ", "line ", "set ", "way ", "miss ", "hit ",
                                  "policy ", "replace ", "evict ", "victim ", "tag ", "index "};
    long n = 0;
    while (n < IN) {
        const char* w = words[rng() % 13];
        while (*w && n < IN) in[n++] = (uint8_t)*w++;
    }
    start_trigger();
    long op = 0;
    for (long i = 0; i + 4 < IN;) {
        uint32_t h = ((uint32_t)in[i] | (uint32_t)in[i + 1] << 8 | (uint32_t)in[i + 2] << 16) * 2654435761u >> (32 - HBITS);
        long cand = (long)head[h];
        head[h] = (uint32_t)i;
        long len = 0;
        if (cand > 0 && i - cand < 65535)
            while (i + len < IN && len < 255 && in[cand + len] == in[i + len]) len++;
        if (len >= 4) { out[op++] = 1; out[op++] = (uint8_t)len; out[op++] = (uint8_t)((i - cand) & 255); i += len; }
        else { out[op++] = in[i++]; }
    }
    stop_trigger();
    sink = (uint64_t)op;
    return finish();
}
