/* Build identity without git, timestamps, paths or extra build dependencies.
 * Hash stdin (the compiler, flags and predefined macros), then each named
 * source file. This also identifies a dirty checkout or a source archive. */
#include <inttypes.h>
#include <stdio.h>
#include <string.h>

#include "hash.h"

static int hash_file(FILE *f, uint64_t *hash) {
    unsigned char buf[8192];
    size_t n;
    while ((n = fread(buf, 1, sizeof buf, f)) > 0)
        *hash = hash_fnv1a(*hash, buf, n);
    return !ferror(f);
}

int main(int argc, char **argv) {
    uint64_t hash = HASH_FNV_OFFSET;
    if (!hash_file(stdin, &hash))
        return 1;
    for (int i = 1; i < argc; i++) {
        hash = hash_fnv1a(hash, argv[i], strlen(argv[i]) + 1);
        FILE *f = fopen(argv[i], "rb");
        if (f == NULL)
            return 1;
        int ok = hash_file(f, &hash);
        if (fclose(f) != 0 || !ok)
            return 1;
    }
    return printf("#define FERN_BUILD_ID \"%016" PRIx64 "\"\n", hash) < 0;
}
