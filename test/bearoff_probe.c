/* bearoff-probe: how a bearoff database behaves in use, for the report on
 * the (15,6) databases. Not part of fern or its tests; build it with
 * make build/bearoff-probe and run it where the database is:
 *
 *   bearoff-probe <db> <net> <stop games> <through games> <seed>
 *
 * It checks the file (its hash, gnubg's values, and a database of 6
 * checkers on 6 points built here, which must be its start to the bit),
 * then plays self-play games two ways, each from the disk with nothing of
 * the file in memory where the system allows that, and counts every
 * lookup:
 *
 *   stop     each game ends at the first covered position, as a rollout
 *            does, and as training would that ended episodes there;
 *   through  each game is played to the end, as at the table.
 *
 * Every ply expands all 21 rolls and looks up every successor, as a
 * rollout with variance reduction and a training ply do, and the cube's
 * successors too when the player may double. A net of other rules is put
 * under the database's (net_set_rules), which plays checkers as it was
 * trained and decides the cube by the database and its 1-ply backups.
 *
 * Output is one "key value" line a measure. Pages are the system's. A
 * lookup touches the page of the first and of the last byte of its pair.
 *
 * In the through games it also counts the plies in races, positions with
 * no contact, by how far the farther side's farthest checker is and how
 * many checkers it has: how often a race lies beyond the database, as
 * one with a straggler on the 8-point does, which says what a second
 * database or a one-sided one would add. */
#define _POSIX_C_SOURCE 200809L
#ifdef __APPLE__
#define _DARWIN_C_SOURCE
#else
#define _DEFAULT_SOURCE
#endif

#include <fcntl.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>

#include "bearoff.h"
#include "expand.h"
#include "game.h"
#include "net.h"
#include "rng.h"
#include "state.h"

#ifdef __APPLE__
typedef char ResidentVec;
#else
typedef unsigned char ResidentVec;
#endif

enum { HEADER = 64 };

static double now(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)t.tv_sec + (double)t.tv_nsec * 1e-9;
}

static void *must(void *p) {
    if (p == NULL) {
        fprintf(stderr, "out of memory\n");
        exit(1);
    }
    return p;
}

static size_t page_size;

/* ---- the file ---- */

/* Drops the file's pages from the system's cache, so the next reads come
 * from the disk. The file must not be mapped. */
static bool evict(const char *path) {
#ifdef POSIX_FADV_DONTNEED
    int fd = open(path, O_RDONLY);
    if (fd < 0)
        return false;
    fdatasync(fd);
    bool ok = posix_fadvise(fd, 0, 0, POSIX_FADV_DONTNEED) == 0;
    close(fd);
    return ok;
#else
    (void)path;
    return false;
#endif
}

/* The fraction of the bytes from..to of the mapping that are in memory. */
static double resident(const Bearoff *b, size_t from, size_t to) {
    from = from / page_size * page_size;
    if (to > b->map_size)
        to = b->map_size;
    if (to <= from)
        return 0;
    size_t pages = (to - from + page_size - 1) / page_size;
    ResidentVec *v = must(malloc(pages));
    if (mincore((char *)b->map + from, to - from, v) != 0) {
        free(v);
        return -1;
    }
    size_t in = 0;
    for (size_t i = 0; i < pages; i++)
        in += v[i] & 1;
    free(v);
    return (double)in / (double)pages;
}

/* Where the database of C - 1 checkers ends, in bytes of the file. */
static size_t fast_end(const Bearoff *b) {
    uint64_t n = b->first[b->checkers] - 1;
    return HEADER + (size_t)(n * n) * (size_t)b->nvalues * sizeof(float);
}

static uint64_t fnv1a(uint64_t h, const void *data, size_t n) {
    const unsigned char *p = data;
    for (size_t i = 0; i < n; i++) {
        h ^= p[i];
        h *= 0x100000001b3ULL;
    }
    return h;
}

/* gnubg 1.07's two-sided database, by eval, as in test_bearoff_known:
 * cubeless equity, no double and double, take. */
static const struct {
    const char *id;
    double cubeless, nd, dt;
} KNOWN[] = {
    {"EAAAgAAAAAAAAA", +0.569, +0.500, +1.000},
    {"EAAAOBUAAAAAAA", -0.987, -1.000, -2.000},
    {"CgAAoDkAAAAAAA", -0.988, -1.000, -2.000},
    {"aQAAwAAAAAAAAA", +0.954, +0.954, +1.907},
    {"SAAAkAAAAAAAAA", +0.839, +0.839, +1.679},
    {"KgEAQNkAAAAAAA", -0.688, -0.905, -1.831},
    {"wwIAQCMAAAAAAA", +0.931, +0.970, +1.863},
    {"QgAAEAMAAAAAAA", -0.075, -0.081, -0.325},
};

static bool verify(const Bearoff *b) {
    bool ok = true;
    double t0 = now();
    uint32_t params[4] = {(uint32_t)b->rules, (uint32_t)b->checkers,
                          (uint32_t)b->points, (uint32_t)b->nvalues};
    uint64_t h = fnv1a(0xcbf29ce484222325ULL, params, sizeof params);
    h = fnv1a(h, b->values, bearoff_floats(b) * sizeof(float));
    printf("verify.hash %016llx %s  %.1fs\n", (unsigned long long)h,
           h == b->hash ? "ok" : "MISMATCH", now() - t0);
    ok &= h == b->hash;

    if (b->checkers < 6 || b->points < 6) {
        printf("verify.gnubg skipped: needs 6 checkers on 6 points\n");
        printf("verify.prefix skipped\n");
        return ok;
    }
    int bad = 0;
    for (size_t i = 0; i < sizeof KNOWN / sizeof KNOWN[0]; i++) {
        GameState s;
        float v, hold, owned;
        if (!state_from_id(KNOWN[i].id, &s)) {
            bad++;
            continue;
        }
        if (!rules_has_cube(b->rules))
            bad += !bearoff_value(b, &s, &v) ||
                   fabs(v - KNOWN[i].cubeless) >= 6e-4;
        else
            bad += !bearoff_cube_equities(b, &s, &hold, &owned) ||
                   fabs(hold - KNOWN[i].nd) >= 6e-4 ||
                   fabs(2 * owned - KNOWN[i].dt) >= 1.1e-3;
    }
    printf("verify.gnubg %d of 8 %s\n", 8 - bad, bad ? "WRONG" : "ok");
    ok &= bad == 0;

    /* A database of 6 checkers built here is the start of this one, so
     * every position it covers has the same value to the bit. */
    char err[256];
    Bearoff *small = bearoff_build(b->rules, 6, 6, 4, err, sizeof err);
    if (small == NULL) {
        printf("verify.prefix cannot build: %s\n", err);
        return false;
    }
    Rng r = rng_seed(12345);
    long n = 0, differ = 0;
    for (; n < 1000000; n++) {
        GameState s = {.turn = (int8_t)rng_below(&r, 2),
                       .cube = (int8_t)rng_below(&r, 3),
                       .can_double = rng_below(&r, 2) == 1};
        int x = 1 + (int)rng_below(&r, 6), y = 1 + (int)rng_below(&r, 6);
        for (int i = 0; i < x; i++)
            s.checkers[1 + rng_below(&r, 6)]++;
        for (int i = 0; i < y; i++)
            s.checkers[BAR - 1 - rng_below(&r, 6)]--;
        float u, v;
        if (!bearoff_value(small, &s, &u) || !bearoff_value(b, &s, &v) ||
            memcmp(&u, &v, sizeof u) != 0)
            differ++;
    }
    printf("verify.prefix %ld of %ld positions agree with a (6,6) built "
           "here %s\n", n - differ, n, differ ? "WRONG" : "ok");
    bearoff_free(small);
    return ok && differ == 0;
}

/* ---- lookups ---- */

/* What a lookup reads, by the cube's place and whether the player may
 * double: without the cube, one value; with it, one, or two when they may
 * double. */
enum { CUBE_NONE, CENTRE_MAY, CENTRE_HOLD, OWNED_MAY, OWNED_HOLD, OPPONENT,
       CUBE_KINDS };
static const char *const CUBE_NAMES[] = {"none", "centre-may-double",
                                         "centre-hold", "owned-may-double",
                                         "owned-hold", "opponent"};

/* Every pages-a-ply figure is over the plies with a lookup in the slow
 * part, where a side has all C checkers. */
typedef struct {
    long games, plies, plies_hit, plies_slow;
    long lookups, hits, hits_slow;
    long covered_games, entry_slow; /* games that reached the database, and
                                       those whose first covered position
                                       was in the slow part */
    long cube[CUBE_KINDS];
    long pages_slow_a, pages_slow_b, max_slow_a, max_slow_b;
    double time[4];  /* lookup seconds, by games 0-9, 10-99, 100-999, more */
    long tplies[4];
    double max_ply;
    long distinct_fast, distinct_slow;
    long curve_games[8], curve_fast[8], curve_slow[8];
    int ncurve;
    /* Plies in races by the farther side's farthest point, 1 to 24, and
     * by whether both sides have at most 15, 14 and so on checkers left:
     * race[point][c] counts those with the most checkers on a side at
     * most c. */
    long race[BAR + 1][CHECKERS + 1];
    long race_plies, covered_plies;
} Stats;

typedef struct {
    const Bearoff *b;
    size_t npages, fast_page; /* pages below fast_page are the fast part */
    uint8_t *seen;            /* a bit a page: touched in this workload */
    uint64_t *ply_a, *ply_b;  /* the slow pages of one ply, both layouts */
    int nply;
} Pages;

static int by_u64(const void *x, const void *y) {
    uint64_t a = *(const uint64_t *)x, b = *(const uint64_t *)y;
    return (a > b) - (a < b);
}

static long distinct(uint64_t *v, int n) {
    qsort(v, (size_t)n, sizeof *v, by_u64);
    long d = 0;
    for (int i = 0; i < n; i++)
        d += i == 0 || v[i] != v[i - 1];
    return d;
}

static void touch(Pages *pg, Stats *st, size_t page) {
    if (pg->seen[page / 8] >> (page % 8) & 1)
        return;
    pg->seen[page / 8] |= (uint8_t)(1u << (page % 8));
    if (page < pg->fast_page)
        st->distinct_fast++;
    else
        st->distinct_slow++;
}

/* Counts the lookup of s, if covered: its part, its cube kind, and its
 * pages in this layout (A) and in the other within a block (B), where
 * pairs run opponent by opponent rather than mover by mover. */
static void count(Pages *pg, Stats *st, const GameState *s) {
    const Bearoff *b = pg->b;
    st->lookups++;
    int64_t idx = bearoff_index(b, s);
    if (idx < 0)
        return;
    st->hits++;
    uint32_t x = 0, y = 0;
    int mine = 0, theirs = 0;
    for (int i = 1; i < b->points; i++) {
        mine += s->checkers[i];
        theirs -= s->checkers[BAR - i];
        x += b->within[i][mine];
        y += b->within[i][theirs];
    }
    mine += s->checkers[b->points];
    theirs -= s->checkers[BAR - b->points];

    int kind = CUBE_NONE;
    if (b->nvalues > 1) {
        if (s->cube != CUBE_CENTERED && s->cube != s->turn)
            kind = OPPONENT;
        else if (s->cube == CUBE_CENTERED)
            kind = s->can_double ? CENTRE_MAY : CENTRE_HOLD;
        else
            kind = s->can_double ? OWNED_MAY : OWNED_HOLD;
    }
    st->cube[kind]++;

    size_t bytes = (size_t)b->nvalues * sizeof(float);
    size_t a = HEADER + (size_t)idx * sizeof(float);
    touch(pg, st, a / page_size);
    touch(pg, st, (a + bytes - 1) / page_size);
    if (mine == b->checkers || theirs == b->checkers) {
        st->hits_slow++;
        uint64_t pair_b = b->block[mine][theirs] +
                          (uint64_t)y * b->count[mine] + x;
        size_t bb = HEADER + (size_t)pair_b * bytes;
        pg->ply_a[pg->nply] = a / page_size;
        pg->ply_b[pg->nply++] = bb / page_size;
    }
}

/* The library's lookup of a batch, timed, then each state counted. */
static double lookups(Pages *pg, Stats *st, const GameState *states, int n,
                      float *values) {
    double t0 = now();
    bearoff_values(pg->b, states, n, values);
    double t = now() - t0;
    for (int i = 0; i < n; i++)
        count(pg, st, &states[i]);
    return t;
}

/* The successors in e with the cube turned by the player on turn of s, as
 * the rollout and training build them. */
static void turned(const Expansion *e, const GameState *s, GameState *out) {
    GameState doubled = state_double(s);
    GameState after = state_next(&doubled);
    for (int i = 0; i < e->nstates; i++) {
        out[i] = e->states[i];
        out[i].cube = after.cube;
        out[i].can_double = after.can_double;
        out[i].cube_turns = after.cube_turns;
    }
}

static void workload(const Bearoff *b, const Net *net, bool stop, long games,
                     uint64_t seed, Stats *st) {
    memset(st, 0, sizeof *st);
    Pages pg = {.b = b, .npages = b->map_size / page_size + 1,
                .fast_page = fast_end(b) / page_size};
    pg.seen = must(calloc(pg.npages / 8 + 1, 1));
    pg.ply_a = must(malloc(4 * PLAYS_MAX * sizeof *pg.ply_a));
    pg.ply_b = must(malloc(4 * PLAYS_MAX * sizeof *pg.ply_b));
    Expansion *e = expansion_new();
    float *values = must(malloc(PLAYS_MAX * sizeof *values));
    float *tvalues = must(malloc(PLAYS_MAX * sizeof *tvalues));
    GameState *tstates = must(aligned_alloc(32, PLAYS_MAX * sizeof *tstates));
    long milestone = 1;

    for (long g = 0; g < games; g++) {
        Rng r = rng_seed(seed * 1000003 + (uint64_t)g);
        Game game;
        game_new(&game, &r, b->rules);
        GameState t = game.state;
        int d1 = game.dice[0], d2 = game.dice[1];
        bool entered = false;
        int bucket = g < 10 ? 0 : g < 100 ? 1 : g < 1000 ? 2 : 3;
        for (;;) {
            if (!entered && bearoff_index(b, &t) >= 0) {
                entered = true;
                st->covered_games++;
                int mine = 0, theirs = 0;
                for (int i = 1; i <= b->points; i++) {
                    mine += t.checkers[i];
                    theirs -= t.checkers[BAR - i];
                }
                st->entry_slow += mine == b->checkers ||
                                  theirs == b->checkers;
                if (stop) {
                    /* The rollout scores the game by this one lookup. */
                    pg.nply = 0;
                    float v;
                    double t0 = now();
                    bearoff_value(b, &t, &v);
                    st->time[bucket] += now() - t0;
                    count(&pg, st, &t);
                    break;
                }
            }
            st->plies++;
            /* A race: every checker of the mover's below every checker of
             * the opponent's, so they never meet again. */
            int top = 0, bottom = BAR, most = 0, mine = 0, theirs = 0;
            for (int i = 0; i <= BAR; i++) {
                if (t.checkers[i] > 0) {
                    top = i;
                    mine += t.checkers[i];
                } else if (t.checkers[i] < 0) {
                    if (bottom == BAR)
                        bottom = i;
                    theirs -= t.checkers[i];
                }
            }
            if (top < bottom && t.checkers[BAR] == 0 &&
                t.checkers[OPP_BAR] == 0) {
                int far = top > BAR - bottom ? top : BAR - bottom;
                most = mine > theirs ? mine : theirs;
                for (int c = most; c <= CHECKERS; c++)
                    st->race[far][c]++;
                st->race_plies++;
                st->covered_plies += bearoff_index(b, &t) >= 0;
            }
            pg.nply = 0;
            long hits_before = st->hits;
            expand(&t, e);
            int n = e->nstates;
            net_values(net, e->states, n, values);
            double secs = lookups(&pg, st, e->states, n, values);
            const GameState *succ = e->states;
            const float *vals = values;
            bool over = false;
            if (rules_has_cube(b->rules) && t.can_double) {
                turned(e, &t, tstates);
                net_values(net, tstates, n, tvalues);
                secs += lookups(&pg, st, tstates, n, tvalues);
                float hold = net_backup(e, values);
                float owned = net_backup(e, tvalues), value;
                CubeAction a = cube_action(hold, 2 * owned, &value);
                if (a == CUBE_DROPPED) {
                    over = true;
                } else if (a == CUBE_TAKEN) {
                    t = state_double(&t);
                    succ = tstates;
                    vals = tvalues;
                }
            }
            st->time[bucket] += secs;
            st->tplies[bucket]++;
            if (secs > st->max_ply)
                st->max_ply = secs;
            st->plies_hit += st->hits > hits_before;
            if (pg.nply > 0) {
                long da = distinct(pg.ply_a, pg.nply);
                long db = distinct(pg.ply_b, pg.nply);
                st->plies_slow++;
                st->pages_slow_a += da;
                st->pages_slow_b += db;
                if (da > st->max_slow_a)
                    st->max_slow_a = da;
                if (db > st->max_slow_b)
                    st->max_slow_b = db;
            }
            if (over)
                break;
            int roll = roll_index(d1, d2);
            GameState next = succ[roll_state_index(
                e, roll, net_best_play(e, vals, roll))];
            if (rules_points(b->rules, &next) > 0)
                break;
            t = next;
            d1 = rng_die(&r);
            d2 = rng_die(&r);
        }
        st->games++;
        if (st->games == milestone || st->games == games) {
            if (st->ncurve < 8) {
                st->curve_games[st->ncurve] = st->games;
                st->curve_fast[st->ncurve] = st->distinct_fast;
                st->curve_slow[st->ncurve] = st->distinct_slow;
                st->ncurve++;
            }
            milestone *= 10;
        }
    }
    free(pg.seen);
    free(pg.ply_a);
    free(pg.ply_b);
    expansion_free(e);
    free(values);
    free(tvalues);
    free(tstates);
}

static void report(const char *mode, const Bearoff *b, const Stats *st) {
    double mb = (double)page_size / 1e6;
    printf("%s.games %ld\n", mode, st->games);
    if (st->race_plies > 0 && !strcmp(mode, "through")) {
        printf("%s.race-plies %ld of %ld plies (%.1f%%), covered %ld "
               "(%.1f%% of race plies)\n", mode, st->race_plies, st->plies,
               100.0 * (double)st->race_plies / (double)st->plies,
               st->covered_plies,
               100.0 * (double)st->covered_plies / (double)st->race_plies);
        /* The share of race plies a database of c checkers on P points
         * would cover, for P up to 12 and c 15, 12, 9, 6. */
        static const int CS[] = {15, 12, 9, 6};
        for (int k = 0; k < 4; k++) {
            printf("%s.race-share-within C=%-2d", mode, CS[k]);
            long sum = 0;
            for (int p = 1; p <= 12; p++) {
                sum += st->race[p][CS[k]];
                if (p >= 6)
                    printf("  P=%d %.1f%%", p,
                           100.0 * (double)sum / (double)st->race_plies);
            }
            printf("\n");
        }
        long beyond = 0;
        for (int p = 13; p <= BAR; p++)
            beyond += st->race[p][CHECKERS];
        printf("%s.race-share-beyond P=12 %.1f%%\n", mode,
               100.0 * (double)beyond / (double)st->race_plies);
    }
    printf("%s.games-reaching-database %ld\n", mode, st->covered_games);
    printf("%s.first-covered-in-slow-part %ld\n", mode, st->entry_slow);
    printf("%s.plies %ld (%.1f a game)\n", mode, st->plies,
           (double)st->plies / (double)st->games);
    printf("%s.plies-with-a-hit %ld\n", mode, st->plies_hit);
    printf("%s.lookups %ld, hits %ld, in the slow part %ld (%.1f%% of "
           "hits)\n", mode, st->lookups, st->hits, st->hits_slow,
           st->hits ? 100.0 * (double)st->hits_slow / (double)st->hits : 0);
    if (b->nvalues > 1)
        for (int k = 1; k < CUBE_KINDS; k++)
            printf("%s.cube.%s %ld (%.1f%%)\n", mode, CUBE_NAMES[k],
                   st->cube[k],
                   st->hits ? 100.0 * (double)st->cube[k] / (double)st->hits
                            : 0);
    printf("%s.pages-touched fast %ld (%.0f MB), slow %ld (%.0f MB)\n", mode,
           st->distinct_fast, (double)st->distinct_fast * mb,
           st->distinct_slow, (double)st->distinct_slow * mb);
    for (int i = 0; i < st->ncurve; i++)
        printf("%s.working-set after %ld games: fast %ld pages, slow %ld\n",
               mode, st->curve_games[i], st->curve_fast[i],
               st->curve_slow[i]);
    if (st->plies_slow > 0)
        printf("%s.slow-pages-a-ply this layout %.1f (max %ld), the other "
               "%.1f (max %ld), over %ld plies\n", mode,
               (double)st->pages_slow_a / (double)st->plies_slow,
               st->max_slow_a,
               (double)st->pages_slow_b / (double)st->plies_slow,
               st->max_slow_b, st->plies_slow);
    static const char *const BUCKETS[] = {"games 1-10", "games 11-100",
                                          "games 101-1000", "games 1001-"};
    for (int k = 0; k < 4; k++)
        if (st->tplies[k] > 0)
            printf("%s.lookup-time %s: %.1f us a ply\n", mode, BUCKETS[k],
                   st->time[k] * 1e6 / (double)st->tplies[k]);
    printf("%s.lookup-time worst ply %.1f us\n", mode, st->max_ply * 1e6);
}

int main(int argc, char **argv) {
    if (argc != 6) {
        fprintf(stderr, "usage: bearoff-probe <db> <net> <stop games> "
                        "<through games> <seed>\n");
        return 2;
    }
    page_size = (size_t)sysconf(_SC_PAGESIZE);
    const char *path = argv[1];
    long stop_games = atol(argv[3]), through_games = atol(argv[4]);
    uint64_t seed = strtoull(argv[5], NULL, 10);
    char err[1200];
    setvbuf(stdout, NULL, _IOLBF, 0);

    Net *net = net_load(argv[2], NULL);
    if (net == NULL) {
        fprintf(stderr, "cannot load %s\n", argv[2]);
        return 1;
    }
    Bearoff *b = bearoff_load(path, err, sizeof err);
    if (b == NULL) {
        fprintf(stderr, "%s\n", err);
        return 1;
    }
    Rules rules = b->rules;
    printf("database %s: %s, %d checkers on %d points, %.1f GB, fast part "
           "%.1f GB, page %zu bytes\n", path, rules_name(rules), b->checkers,
           b->points, (double)b->map_size / 1e9, (double)fast_end(b) / 1e9,
           page_size);
    if (net->rules != rules) {
        printf("net %s: %s, put under %s (a proxy for a net of its own)\n",
               argv[2], rules_name(net->rules), rules_name(rules));
        net_set_rules(net, rules);
    } else {
        printf("net %s: %s\n", argv[2], rules_name(rules));
    }
    bool ok = verify(b);

    /* Each workload starts from the disk, nothing of the file in memory. */
    size_t fast = fast_end(b);
    Stats st;
    bearoff_free(b);
    bool evicts = evict(path);
    printf("evict %s\n", evicts ? "yes" : "unsupported here; times are warm");
    b = bearoff_load(path, err, sizeof err);
    printf("resident-before fast %.3f, slow %.3f\n", resident(b, 0, fast),
           resident(b, fast, b->map_size));
    double t0 = now();
    workload(b, net, true, stop_games, seed, &st);
    printf("stop.seconds %.1f\n", now() - t0);
    report("stop", b, &st);
    printf("stop.resident-after fast %.3f, slow %.3f\n",
           resident(b, 0, fast), resident(b, fast, b->map_size));

    bearoff_free(b);
    evict(path);
    b = bearoff_load(path, err, sizeof err);
    t0 = now();
    workload(b, net, false, through_games, seed + 1, &st);
    printf("through.seconds %.1f\n", now() - t0);
    report("through", b, &st);
    printf("through.resident-after fast %.3f, slow %.3f\n",
           resident(b, 0, fast), resident(b, fast, b->map_size));

    printf("result %s\n", ok ? "ok" : "VERIFY FAILED");
    bearoff_free(b);
    net_free(net);
    return ok ? 0 : 1;
}
