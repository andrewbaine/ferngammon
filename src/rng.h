/* PCG32 (O'Neill): small, fast, and reproducible across platforms. */
#ifndef FERN_RNG_H
#define FERN_RNG_H

#include <stdint.h>

typedef struct {
    uint64_t state;
} Rng;

static inline uint32_t rng_next(Rng *r) {
    uint64_t s = r->state;
    r->state = s * 6364136223846793005ULL + 1442695040888963407ULL;
    uint32_t x = (uint32_t)(((s >> 18) ^ s) >> 27);
    uint32_t rot = (uint32_t)(s >> 59);
    return (x >> rot) | (x << ((-rot) & 31));
}

static inline Rng rng_seed(uint64_t seed) {
    Rng r = {seed};
    rng_next(&r);
    r.state += seed;
    rng_next(&r);
    return r;
}

/* Uniform on 0..n-1. */
static inline uint32_t rng_below(Rng *r, uint32_t n) {
    uint32_t limit = -n % n; /* 2^32 mod n; lower values would add bias */
    for (;;) {
        uint32_t x = rng_next(r);
        if (x >= limit)
            return x % n;
    }
}

static inline int rng_die(Rng *r) {
    return (int)rng_below(r, 6) + 1;
}

#endif
