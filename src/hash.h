/* FNV-1a for checkpoint and benchmark identities, over the bytes as stored. */
#ifndef FERN_HASH_H
#define FERN_HASH_H

#include <stddef.h>
#include <stdint.h>

#define HASH_FNV_OFFSET UINT64_C(0xcbf29ce484222325)

/* Continues a hash over n bytes; start from HASH_FNV_OFFSET. */
static inline uint64_t hash_fnv1a(uint64_t hash, const void *data, size_t n) {
    const unsigned char *p = data;
    for (size_t i = 0; i < n; i++) {
        hash ^= p[i];
        hash *= UINT64_C(0x100000001b3);
    }
    return hash;
}

#endif
