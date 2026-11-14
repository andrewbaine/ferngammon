#define _POSIX_C_SOURCE 200809L
#ifdef __APPLE__
#define _DARWIN_C_SOURCE
#endif

#include "bearoff.h"

#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

#include "expand.h"

/* The file: this header, then the values as native floats, in the order of
 * values. The header is 64 bytes, so the values start aligned. */
typedef struct {
    char magic[8];
    uint32_t rules, checkers, points, nvalues;
    uint64_t positions, hash;
    uint8_t reserved[24];
} BearoffHeader;

static_assert(sizeof(BearoffHeader) == 64, "the header is 64 bytes");

static const char BEAROFF_MAGIC[8] = "fernbear";

enum { HEADER_SIZE = sizeof(BearoffHeader) };

/* C(n, k) for the small n a database needs. */
static uint64_t binomial(int n, int k) {
    if (k < 0 || k > n)
        return 0;
    uint64_t r = 1;
    for (int i = 1; i <= k; i++)
        r = r * (uint64_t)(n - k + i) / (uint64_t)i;
    return r;
}

uint64_t bearoff_positions(int checkers, int points) {
    return binomial(checkers + points, points);
}

static int nvalues_of(Rules rules) {
    return rules_has_cube(rules) ? BEAROFF_CUBE_VALUES : 1;
}

/* The pairs a database holds: every pair of sides with checkers. */
static uint64_t pair_count(int checkers, int points) {
    uint64_t n = bearoff_positions(checkers, points) - 1;
    return n * n;
}

/* The values a database holds, or 0 if their bytes would not fit a
 * size_t. */
static uint64_t value_count(int checkers, int points, int nvalues) {
    uint64_t n = bearoff_positions(checkers, points);
    if (n > UINT32_MAX ||
        (n - 1) * (n - 1) > (SIZE_MAX / sizeof(float)) / (uint64_t)nvalues)
        return 0;
    return pair_count(checkers, points) * (uint64_t)nvalues;
}

const char *bearoff_check(int checkers, int points) {
    if (checkers < 1 || checkers > CHECKERS)
        return "bearoff checkers is 1..15";
    if (points < 1 || points > BEAROFF_POINTS_MAX)
        return "bearoff points is 1..12";
    if (value_count(checkers, points, BEAROFF_CUBE_VALUES) == 0)
        return "that bearoff database is too big to address";
    return NULL;
}

static void *alloc_aligned(size_t size) {
    return aligned_alloc(64, (size + 63) / 64 * 64);
}

/* A database without its values: the tables lookup needs. */
static Bearoff *bearoff_new(Rules rules, int checkers, int points) {
    Bearoff *b = alloc_aligned(sizeof *b);
    if (b == NULL)
        return NULL;
    memset(b, 0, sizeof *b);
    b->rules = rules;
    b->checkers = checkers;
    b->points = points;
    b->nvalues = nvalues_of(rules);
    b->positions = bearoff_positions(checkers, points);

    /* The sides of k checkers are the compositions of k into P parts, and
     * a composition is fixed by its prefix sums s_j, the checkers on points
     * 1 to j, for j < P. Its rank among them in colex order is the sum of
     * C(s_j + j - 1, j), which needs only the prefix sums: a table read a
     * point. The sides of fewer checkers come first, C(k - 1 + P, P) of
     * them, so the rank does not depend on C. */
    for (int j = 1; j < points; j++)
        for (int s = 0; s <= CHECKERS; s++)
            b->within[j][s] = (uint32_t)binomial(s + j - 1, j);
    for (int k = 0; k <= checkers + 1; k++)
        b->first[k] = (uint32_t)binomial(k - 1 + points, points);
    for (int k = 0; k <= checkers; k++)
        b->count[k] = (uint32_t)binomial(k + points - 1, points - 1);
    /* The blocks in shells by the larger count m: first the mover's fewer
     * against the opponent's m, then the mover's m against each. So every
     * block of counts up to m comes before any block with an m + 1. */
    uint64_t at = 0;
    for (int m = 1; m <= checkers; m++) {
        for (int k = 1; k < m; k++) {
            b->block[k][m] = at;
            at += (uint64_t)b->count[k] * b->count[m];
        }
        for (int l = 1; l <= m; l++) {
            b->block[m][l] = at;
            at += (uint64_t)b->count[m] * b->count[l];
        }
    }
    for (int i = 0; i <= BAR; i++) {
        bool mine = i > points; /* above P, or the bar */
        bool theirs = i < BAR - points;
        b->far_mine[i] = (int8_t)(mine ? -1 : 0);
        b->far_theirs[i] = (int8_t)(theirs ? -1 : 0);
    }
    return b;
}

size_t bearoff_floats(const Bearoff *b) {
    return (size_t)pair_count(b->checkers, b->points) * (size_t)b->nvalues;
}

size_t bearoff_warm(const Bearoff *b, int k) {
    if (b->map == NULL || k < 1)
        return 0;
    if (k > b->checkers)
        k = b->checkers;
    /* The database of k checkers is the start of the values: every pair of
     * sides of 1 to k checkers. */
    uint64_t n = b->first[k + 1] - 1;
    size_t bytes = (size_t)(n * n) * (size_t)b->nvalues * sizeof(float);
    size_t length = HEADER_SIZE + bytes;
    /* Only advice: if the system declines, pages are read as they are
     * touched, which is slower but the same. */
    (void)posix_madvise(b->map,
                        length < b->map_size ? length : b->map_size,
                        POSIX_MADV_WILLNEED);
    return bytes;
}

void bearoff_free(Bearoff *b) {
    if (b == NULL)
        return;
    if (b->map != NULL)
        munmap(b->map, b->map_size);
    free(b->owned);
    free(b);
}

int bearoff_values(const Bearoff *b, const GameState *states, int n,
                   float *values) {
    if (b == NULL)
        return 0;
    int replaced = 0;
    for (int i = 0; i < n; i++) {
        int64_t k = bearoff_index(b, &states[i]);
        if (k >= 0) {
            values[i] = bearoff_pick(b, b->values + k, &states[i]);
            replaced++;
        }
    }
    return replaced;
}

bool bearoff_cube_equities(const Bearoff *b, const GameState *s, float *hold,
                           float *owned) {
    if (b == NULL || b->nvalues == 1)
        return false;
    int64_t k = bearoff_index(b, s);
    if (k < 0)
        return false;
    const float *p = b->values + k;
    int at = s->cube == CUBE_CENTERED ? BEAROFF_CENTRE
             : s->cube == s->turn     ? BEAROFF_OWNED
                                      : BEAROFF_OPPONENT;
    *hold = p[at];
    *owned = p[BEAROFF_OPPONENT];
    return true;
}

static uint64_t fnv1a(uint64_t h, const void *data, size_t n) {
    const unsigned char *p = data;
    for (size_t i = 0; i < n; i++) {
        h ^= p[i];
        h *= 0x100000001b3ULL;
    }
    return h;
}

/* FNV-1a 64 of the parameters, then the values' bytes. */
static uint64_t hash_of(const Bearoff *b) {
    uint32_t params[4] = {(uint32_t)b->rules, (uint32_t)b->checkers,
                          (uint32_t)b->points, (uint32_t)b->nvalues};
    uint64_t h = fnv1a(0xcbf29ce484222325ULL, params, sizeof params);
    return fnv1a(h, b->values,
                 (size_t)pair_count(b->checkers, b->points) *
                     (size_t)b->nvalues * sizeof(float));
}

/* ---- building ---- */

typedef struct {
    Bearoff *b;
    float *values;
    int checkers, points, nvalues;
    uint32_t n;
    uint8_t *count;   /* [n] checkers on the board */
    uint32_t *rank_in; /* [n] the rank among the sides of its count */
    uint16_t *pips;   /* [n] */
    uint32_t *order;  /* every position with checkers, by pips */
    uint32_t *by_pip; /* [max_pip + 2] where each pip count starts in order */
    int max_pip;
    uint64_t *succ_start; /* [n * ROLLS + 1] into succ */
    uint32_t *succ;       /* each roll's distinct successors, as ranks */

    /* The level being solved: the pairs whose pips sum to total. */
    int total;
    int lo, hi; /* the mover's pips */
    atomic_long next;
    long items; /* movers in the level */
} Builder;

/* What the mover wins by bearing off their last checker, against an
 * opponent with theirs checkers left, from a value slot. */
static double win_points(const Builder *bd, int slot, int theirs) {
    bool gammon = theirs == CHECKERS;
    switch (bd->b->rules) {
    case DMP:
        return 1;
    case CUBELESS:
    case CUBEFUL:
        return gammon ? 2 : 1;
    case JACOBY:
        /* Gammons count once the cube is turned; it is centred only in
         * the centred slot. */
        return gammon && slot != BEAROFF_CENTRE ? 2 : 1;
    }
    return 1;
}

/* Where the values of the pair of mover x and opponent y start. */
static float *pair_values(const Builder *bd, uint32_t x, uint32_t y) {
    const Bearoff *b = bd->b;
    int k = bd->count[x], l = bd->count[y];
    uint64_t pair = b->block[k][l] + (uint64_t)bd->rank_in[x] * b->count[l] +
                    bd->rank_in[y];
    return bd->values + pair * (uint64_t)bd->nvalues;
}

/* Solves the pair of mover x and opponent y, whose successors are solved. */
static void solve_pair(Builder *bd, uint32_t x, uint32_t y) {
    static const int weight[ROLLS] = {1, 2, 1, 2, 2, 1, 2, 2, 2, 1, 2,
                                      2, 2, 2, 1, 2, 2, 2, 2, 2, 1};
    int slots = bd->nvalues;
    double win[BEAROFF_CUBE_VALUES];
    for (int k = 0; k < slots; k++)
        win[k] = win_points(bd, k, bd->count[y]);

    double sum[3] = {0, 0, 0};
    for (int r = 0; r < ROLLS; r++) {
        double best[3] = {-1e30, -1e30, -1e30};
        uint64_t at = (uint64_t)x * ROLLS + (uint64_t)r;
        for (uint64_t i = bd->succ_start[at]; i < bd->succ_start[at + 1];
             i++) {
            uint32_t to = bd->succ[i];
            if (to == 0) {
                for (int k = 0; k < slots; k++)
                    if (win[k] > best[k])
                        best[k] = win[k];
                continue;
            }
            /* The successor's values for its player on turn, the
             * opponent: the cube's place turns around, and they may double
             * whenever the cube lets them, as lookup decides it. */
            const float *v = pair_values(bd, y, to);
            double next[3];
            if (slots == 1) {
                next[0] = v[0];
            } else {
                next[BEAROFF_CENTRE] =
                    bearoff_may_double(v[BEAROFF_CENTRE], v[BEAROFF_OPPONENT]);
                next[BEAROFF_OWNED] = v[BEAROFF_OPPONENT];
                next[BEAROFF_OPPONENT] =
                    bearoff_may_double(v[BEAROFF_OWNED], v[BEAROFF_OPPONENT]);
            }
            for (int k = 0; k < slots; k++) {
                double value = -next[k];
                if (value > best[k])
                    best[k] = value;
            }
        }
        for (int k = 0; k < slots; k++)
            sum[k] += weight[r] * best[k];
    }

    float *out = pair_values(bd, x, y);
    for (int k = 0; k < slots; k++)
        out[k] = (float)(sum[k] / 36);
}

enum { LEVEL_CHUNK = 8 };

/* Solves the movers of the level in chunks, each against every opponent
 * that makes up its total. Each pair is solved by one thread from values of
 * lower totals, so the result does not depend on the threads. */
static void *level_worker(void *arg) {
    Builder *bd = arg;
    for (;;) {
        long from = atomic_fetch_add(&bd->next, LEVEL_CHUNK);
        if (from >= bd->items)
            return NULL;
        long to = from + LEVEL_CHUNK < bd->items ? from + LEVEL_CHUNK
                                                 : bd->items;
        /* Item i is the i-th position of order from the mover's lowest
         * pips in the level. */
        for (long i = from; i < to; i++) {
            uint32_t x = bd->order[bd->by_pip[bd->lo] + (uint32_t)i];
            int py = bd->total - bd->pips[x];
            for (uint32_t j = bd->by_pip[py]; j < bd->by_pip[py + 1]; j++)
                solve_pair(bd, x, bd->order[j]);
        }
    }
}

static void run_level(Builder *bd, int threads) {
    pthread_t ids[1024];
    int started = 0;
    atomic_store(&bd->next, 0);
    for (int i = 1; i < threads && i < 1024; i++)
        if (pthread_create(&ids[started], NULL, level_worker, bd) == 0)
            started++;
    level_worker(bd);
    for (int i = 0; i < started; i++)
        pthread_join(ids[i], NULL);
}

/* Every position's counts, in rank order, by enumerating them. */
static void enumerate(Builder *bd, int8_t *counts, int i, int used,
                      int8_t *all) {
    if (i == bd->points) {
        uint64_t r = bearoff_rank(bd->b, counts);
        memcpy(all + r * (uint64_t)bd->points, counts, (size_t)bd->points);
        return;
    }
    for (int c = 0; used + c <= bd->checkers; c++) {
        counts[i] = (int8_t)c;
        enumerate(bd, counts, i + 1, used + c, all);
    }
}

static int by_rank(const void *a, const void *b) {
    uint32_t x = *(const uint32_t *)a, y = *(const uint32_t *)b;
    return (x > y) - (x < y);
}

/* Each position's successors by roll, from expand, so that the rules of
 * bearing off are the generator's own. The opponent is a checker on their
 * ace, out of the mover's way. */
static bool successors(Builder *bd, const int8_t *all, char *err,
                       size_t size) {
    uint64_t cap = (uint64_t)bd->n * 64, used = 0;
    bd->succ_start = malloc(((uint64_t)bd->n * ROLLS + 1) * sizeof(uint64_t));
    bd->succ = malloc(cap * sizeof *bd->succ);
    Expansion *e = expansion_new();
    if (bd->succ_start == NULL || bd->succ == NULL || e == NULL) {
        expansion_free(e);
        snprintf(err, size, "out of memory");
        return false;
    }
    int8_t counts[BEAROFF_POINTS_MAX];
    for (uint32_t x = 0; x < bd->n; x++) {
        const int8_t *c = all + (uint64_t)x * (uint64_t)bd->points;
        GameState g = {.cube = CUBE_CENTERED};
        for (int i = 0; i < bd->points; i++)
            g.checkers[i + 1] = c[i];
        g.checkers[BAR - 1] = -1;
        if (x != 0)
            expand(&g, e);
        for (int r = 0; r < ROLLS; r++) {
            uint64_t at = (uint64_t)x * ROLLS + (uint64_t)r;
            bd->succ_start[at] = used;
            if (x == 0)
                continue;
            if (roll_passes(e, r)) {
                expansion_free(e);
                snprintf(err, size, "bearoff: a position with no play");
                return false;
            }
            if (used + ROLL_PLAYS_MAX > cap) {
                cap *= 2;
                uint32_t *grown = realloc(bd->succ, cap * sizeof *grown);
                if (grown == NULL) {
                    expansion_free(e);
                    snprintf(err, size, "out of memory");
                    return false;
                }
                bd->succ = grown;
            }
            uint64_t first = used;
            for (int i = 0; i < roll_plays(e, r); i++) {
                const GameState *t = roll_state(e, r, i);
                /* The mover's checkers, now the opponent's of t. */
                for (int p = 1; p <= bd->points; p++)
                    counts[p - 1] = (int8_t)-t->checkers[BAR - p];
                bd->succ[used++] = (uint32_t)bearoff_rank(bd->b, counts);
            }
            qsort(bd->succ + first, (size_t)(used - first), sizeof *bd->succ,
                  by_rank);
            uint64_t kept = first;
            for (uint64_t i = first; i < used; i++)
                if (i == first || bd->succ[i] != bd->succ[kept - 1])
                    bd->succ[kept++] = bd->succ[i];
            used = kept;
        }
    }
    bd->succ_start[(uint64_t)bd->n * ROLLS] = used;
    expansion_free(e);
    return true;
}

Bearoff *bearoff_build(Rules rules, int checkers, int points, int threads,
                       char *err, size_t size) {
    const char *bad = bearoff_check(checkers, points);
    if (bad != NULL) {
        snprintf(err, size, "%s", bad);
        return NULL;
    }
    Bearoff *b = bearoff_new(rules, checkers, points);
    Builder bd = {.b = b,
                  .checkers = checkers,
                  .points = points,
                  .nvalues = b ? b->nvalues : 1,
                  .n = (uint32_t)bearoff_positions(checkers, points),
                  .max_pip = checkers * points};
    uint64_t nvals = value_count(checkers, points, bd.nvalues);
    int8_t *all = malloc((uint64_t)bd.n * (uint64_t)points);
    bd.count = malloc(bd.n);
    bd.rank_in = malloc(bd.n * sizeof *bd.rank_in);
    bd.pips = malloc(bd.n * sizeof *bd.pips);
    bd.order = malloc(bd.n * sizeof *bd.order);
    bd.by_pip = calloc((size_t)bd.max_pip + 2, sizeof *bd.by_pip);
    if (b != NULL)
        b->owned = calloc(nvals, sizeof(float));
    bool ok = b != NULL && b->owned != NULL && all != NULL &&
              bd.count != NULL && bd.rank_in != NULL && bd.pips != NULL &&
              bd.order != NULL && bd.by_pip != NULL;
    if (!ok)
        snprintf(err, size, "out of memory for a database of %llu values",
                 (unsigned long long)nvals);

    if (ok) {
        bd.values = b->owned;
        b->values = b->owned;
        int8_t counts[BEAROFF_POINTS_MAX] = {0};
        enumerate(&bd, counts, 0, 0, all);
        for (uint32_t x = 0; x < bd.n; x++) {
            int c = 0, p = 0;
            for (int i = 0; i < points; i++) {
                c += all[(uint64_t)x * (uint64_t)points + (uint64_t)i];
                p += (i + 1) * all[(uint64_t)x * (uint64_t)points + (uint64_t)i];
            }
            bd.count[x] = (uint8_t)c;
            bd.rank_in[x] = x - b->first[c];
            bd.pips[x] = (uint16_t)p;
        }
        /* Order the positions with checkers by pips, ranks ascending
         * within a pip count, by counting. */
        uint32_t *start = calloc((size_t)bd.max_pip + 2, sizeof *start);
        ok = start != NULL;
        if (ok) {
            for (uint32_t x = 1; x < bd.n; x++)
                bd.by_pip[bd.pips[x] + 1]++;
            for (int p = 0; p <= bd.max_pip; p++)
                bd.by_pip[p + 1] += bd.by_pip[p];
            memcpy(start, bd.by_pip, ((size_t)bd.max_pip + 2) * sizeof *start);
            for (uint32_t x = 1; x < bd.n; x++)
                bd.order[start[bd.pips[x]]++] = x;
            free(start);
        } else {
            snprintf(err, size, "out of memory");
        }
    }
    if (ok)
        ok = successors(&bd, all, err, size);

    /* Every play lowers the mover's pips, so the successors of a pair have
     * a lower total than the pair, and the levels are solved in order. */
    if (ok) {
        for (int total = 2; total <= 2 * bd.max_pip; total++) {
            bd.total = total;
            bd.lo = total - bd.max_pip > 1 ? total - bd.max_pip : 1;
            bd.hi = total - 1 < bd.max_pip ? total - 1 : bd.max_pip;
            if (bd.lo > bd.hi)
                continue;
            bd.items = (long)(bd.by_pip[bd.hi + 1] - bd.by_pip[bd.lo]);
            run_level(&bd, threads < 1 ? 1 : threads);
        }
        b->hash = hash_of(b);
    }

    free(all);
    free(bd.count);
    free(bd.rank_in);
    free(bd.pips);
    free(bd.order);
    free(bd.by_pip);
    free(bd.succ_start);
    free(bd.succ);
    if (!ok) {
        bearoff_free(b);
        return NULL;
    }
    return b;
}

/* ---- files ---- */

bool bearoff_save(const Bearoff *b, const char *path) {
    BearoffHeader h = {.rules = (uint32_t)b->rules,
                       .checkers = (uint32_t)b->checkers,
                       .points = (uint32_t)b->points,
                       .nvalues = (uint32_t)b->nvalues,
                       .positions = b->positions,
                       .hash = b->hash};
    memcpy(h.magic, BEAROFF_MAGIC, sizeof h.magic);

    char tmp[4096];
    if (snprintf(tmp, sizeof tmp, "%s.tmp", path) >= (int)sizeof tmp) {
        errno = ENAMETOOLONG;
        return false;
    }
    FILE *f = fopen(tmp, "wb");
    if (f == NULL)
        return false;
    size_t count = (size_t)pair_count(b->checkers, b->points) *
                   (size_t)b->nvalues;
    bool ok = fwrite(&h, sizeof h, 1, f) == 1 &&
              fwrite(b->values, sizeof(float), count, f) == count;
    ok = fclose(f) == 0 && ok;
    if (ok && rename(tmp, path) == 0)
        return true;
    int saved = errno;
    remove(tmp);
    errno = saved;
    return false;
}

Bearoff *bearoff_load(const char *path, char *err, size_t size) {
    int fd = open(path, O_RDONLY);
    if (fd < 0) {
        snprintf(err, size, "cannot load %s: %s", path, strerror(errno));
        return NULL;
    }
    BearoffHeader h;
    struct stat st;
    const char *why = NULL;
    if (fstat(fd, &st) != 0 || pread(fd, &h, sizeof h, 0) != (ssize_t)sizeof h ||
        memcmp(h.magic, BEAROFF_MAGIC, sizeof h.magic) != 0)
        why = "not a bearoff database";
    else if (h.rules > CUBEFUL || h.checkers > CHECKERS ||
             h.points > BEAROFF_POINTS_MAX ||
             bearoff_check((int)h.checkers, (int)h.points) != NULL ||
             h.nvalues != (uint32_t)nvalues_of((Rules)h.rules) ||
             h.positions != bearoff_positions((int)h.checkers, (int)h.points))
        why = "its header is damaged";
    else if ((uint64_t)st.st_size !=
             HEADER_SIZE + value_count((int)h.checkers, (int)h.points,
                                       (int)h.nvalues) *
                               sizeof(float))
        why = "it is truncated or too long";
    if (why != NULL) {
        close(fd);
        snprintf(err, size, "cannot load %s: %s", path, why);
        return NULL;
    }
    void *map = mmap(NULL, (size_t)st.st_size, PROT_READ, MAP_SHARED, fd, 0);
    int saved = errno;
    close(fd);
    Bearoff *b = map == MAP_FAILED
                     ? NULL
                     : bearoff_new((Rules)h.rules, (int)h.checkers,
                                   (int)h.points);
    if (b == NULL) {
        if (map != MAP_FAILED)
            munmap(map, (size_t)st.st_size);
        snprintf(err, size, "cannot load %s: %s", path,
                 map == MAP_FAILED ? strerror(saved) : "out of memory");
        return NULL;
    }
    b->map = map;
    b->map_size = (size_t)st.st_size;
    b->values = (const float *)((const char *)map + HEADER_SIZE);
    b->hash = h.hash;
    return b;
}
