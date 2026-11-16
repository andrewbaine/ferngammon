#define _POSIX_C_SOURCE 200809L
#ifdef __APPLE__
#define _DARWIN_C_SOURCE
#endif

#include "rollout.h"
#include "build-id.h"

#include <errno.h>
#include <math.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/utsname.h>
#include <time.h>
#include <unistd.h>
#ifdef __APPLE__
#include <sys/sysctl.h>
#endif

#include "game.h"
#include "log.h"
#include "rng.h"

/* One thread's scratch. */
typedef struct {
    Expansion *e;
    float *values;
    GameState *turned;
    float *turned_values;
    GameState *plays; /* one roll's, when the rest are not needed */
} Worker;

struct Rollout {
    RolloutSettings set;
    int nworkers;
    Worker *workers;
    double *results; /* rollout_record's, [alternatives * games] */
    size_t results_size;
};

static void *must(void *p) {
    if (p == NULL) {
        log_line(stderr, "out of memory");
        abort();
    }
    return p;
}

static void *alloc(size_t size) {
    return must(aligned_alloc(64, (size + 63) / 64 * 64));
}

const char *rollout_check(const RolloutSettings *set) {
    if (set->games < BENCH_BLOCK || set->games % BENCH_BLOCK != 0)
        return "rollout games is a positive multiple of 1296";
    /* Even the largest record must fit one addressable array of doubles. */
    if ((uintmax_t)set->games >
        PTRDIFF_MAX / (ROLL_PLAYS_MAX * sizeof(double)))
        return "rollout game count is out of range";
    if (set->threads < 1 || set->threads > 1024)
        return "rollout threads is 1..1024";
    if (set->truncate < 0 || set->truncate == 1)
        return "rollout truncate is off, or 2 or more plies";
    return NULL;
}

Rollout *rollout_new(const RolloutSettings *set) {
    if (rollout_check(set) != NULL) {
        errno = EINVAL;
        return NULL;
    }
    Rollout *r = must(calloc(1, sizeof *r));
    r->set = *set;
    r->nworkers = set->threads > 0 ? set->threads : 1;
    r->workers = must(calloc((size_t)r->nworkers, sizeof *r->workers));
    for (int i = 0; i < r->nworkers; i++) {
        Worker *w = &r->workers[i];
        w->e = expansion_new();
        w->values = alloc(PLAYS_MAX * sizeof *w->values);
        w->turned = alloc(PLAYS_MAX * sizeof *w->turned);
        w->turned_values = alloc(PLAYS_MAX * sizeof *w->turned_values);
        w->plays = alloc(ROLL_PLAYS_MAX * sizeof *w->plays);
    }
    return r;
}

void rollout_free(Rollout *r) {
    if (r == NULL)
        return;
    for (int i = 0; i < r->nworkers; i++) {
        Worker *w = &r->workers[i];
        expansion_free(w->e);
        free(w->values);
        free(w->turned);
        free(w->turned_values);
        free(w->plays);
    }
    free(r->workers);
    free(r->results);
    free(r);
}

/* The successors of t with the cube turned by its player on turn, as
 * training and the search build them. */
static void turn_cube(const Expansion *e, const GameState *t, GameState *out) {
    GameState doubled = state_double(t);
    GameState after = state_next(&doubled);
    for (int i = 0; i < e->nstates; i++) {
        out[i] = e->states[i];
        out[i].cube = after.cube;
        out[i].can_double = after.can_double;
        out[i].cube_turns = after.cube_turns;
    }
}

/* The best of a roll's plays by 0-ply, the first of any that tie, and its
 * value for the roller. */
static int best_of(const Expansion *e, const float *values, int roll,
                   float *top) {
    int from = e->roll_start[roll], count = roll_plays(e, roll), best = 0;
    *top = -values[e->idx[from]];
    for (int i = 1; i < count; i++) {
        float v = -values[e->idx[from + i]];
        if (v > *top) {
            *top = v;
            best = i;
        }
    }
    return best;
}

void rollout_values(const RolloutSettings *set, const GameState *states,
                    int n, float *values) {
    net_values_exact(set->net, set->bearoff, states, n, values);
}

double rollout_game(Rollout *r, int worker, const GameState *start,
                    bool mover_on_roll, uint64_t key, long g) {
    const RolloutSettings *set = &r->set;
    const Net *net = set->net;
    Worker *w = &r->workers[worker];
    Expansion *e = w->e;
    GameState t = *start;
    double side = mover_on_roll ? 1 : -1; /* the player on roll's sign */
    double luck = 0; /* the mover's, in points of the cube at the start */

    /* A game already over: the player on roll has lost. */
    int points = rules_points(net->rules, &t);
    if (points > 0)
        return -side * (double)points * (double)(1 << t.cube_turns);

    Rng rng = rng_seed(bench_mix(bench_mix(set->seed, key), (uint64_t)g));
    int j = (int)(g % BENCH_BLOCK);
    int fixed[2] = {j / 36, j % 36};

    for (int ply = 1;; ply++) {
        double cube = (double)(1 << t.cube_turns);
        float exact;
        if (bearoff_value(set->bearoff, &t, &exact))
            return side * (double)exact * cube - luck;
        if (set->truncate > 0 && ply > set->truncate)
            return side * (double)net_value(net, &t) * cube - luck;

        int d1, d2;
        if (ply <= 2) {
            d1 = fixed[ply - 1] / 6 + 1;
            d2 = fixed[ply - 1] % 6 + 1;
        } else {
            d1 = rng_die(&rng);
            d2 = rng_die(&rng);
        }
        int roll = roll_index(d1, d2);
        bool doubling = rules_has_cube(net->rules) && t.can_double;

        GameState next;
        if (set->vr || doubling) {
            expand(&t, e);
            rollout_values(set, e->states, e->nstates, w->values);
            const GameState *succ = e->states;
            const float *vals = w->values;
            float mean = net_backup(e, w->values);
            if (doubling) {
                /* The 1-ply cube action of net_player, on the same
                 * expansion. */
                turn_cube(e, &t, w->turned);
                rollout_values(set, w->turned, e->nstates,
                               w->turned_values);
                float owned = net_backup(e, w->turned_values), value;
                CubeAction a = cube_action(mean, 2 * owned, &value);
                if (a == CUBE_DROPPED)
                    return side * cube - luck;
                if (a == CUBE_TAKEN) {
                    t = state_double(&t);
                    cube = (double)(1 << t.cube_turns);
                    succ = w->turned;
                    vals = w->turned_values;
                    mean = owned;
                }
            }
            float top;
            int best = best_of(e, vals, roll, &top);
            if (set->vr)
                luck += side * cube * ((double)top - (double)mean);
            next = succ[roll_state_index(e, roll, best)];
        } else {
            expand_roll(&t, roll, e);
            int count = roll_plays(e, roll);
            for (int i = 0; i < count; i++)
                w->plays[i] = *roll_state(e, roll, i);
            rollout_values(set, w->plays, count, w->values);
            int best = 0;
            for (int i = 1; i < count; i++)
                if (-w->values[i] > -w->values[best])
                    best = i;
            next = w->plays[best];
        }

        points = rules_points(net->rules, &next);
        if (points > 0)
            return side * (double)points * (double)(1 << next.cube_turns) -
                   luck;
        t = next;
        side = -side;
    }
}

/* A batch of alternatives' games shared out among the threads. */
typedef struct {
    Rollout *r;
    const GameState *starts;
    const bool *mover_on_roll;
    uint64_t key;
    long items; /* alternatives * games */
    double *results;
    atomic_long next;
    atomic_int worker;
} Batch;

enum { CHUNK = 16 };

static void *batch_worker(void *arg) {
    Batch *b = arg;
    int worker = atomic_fetch_add(&b->worker, 1);
    long games = b->r->set.games;
    for (;;) {
        long from = atomic_fetch_add(&b->next, CHUNK);
        if (from >= b->items)
            break;
        long to = from + CHUNK < b->items ? from + CHUNK : b->items;
        for (long k = from; k < to; k++) {
            long a = k / games, g = k % games;
            b->results[k] = rollout_game(b->r, worker, &b->starts[a],
                                         b->mover_on_roll[a], b->key, g);
        }
    }
    return NULL;
}

static void run_batch(Rollout *r, const GameState *starts,
                      const bool *mover_on_roll, int alternatives,
                      uint64_t key, double *results) {
    Batch b = {.r = r, .starts = starts, .mover_on_roll = mover_on_roll,
               .key = key, .items = (long)alternatives * r->set.games,
               .results = results};
    atomic_init(&b.next, 0);
    atomic_init(&b.worker, 0);
    pthread_t threads[1024];
    int started = 0;
    for (int i = 1; i < r->nworkers && i < 1024; i++)
        if (pthread_create(&threads[started], NULL, batch_worker, &b) == 0)
            started++;
    batch_worker(&b);
    for (int i = 0; i < started; i++)
        pthread_join(threads[i], NULL);
}

void rollout_alternative(Rollout *r, const GameState *start,
                         bool mover_on_roll, uint64_t key, double *results) {
    run_batch(r, start, &mover_on_roll, 1, key, results);
}

/* The mean of n results and its standard error. */
static void mean_se(const double *x, long n, double *mean, double *se) {
    double sum = 0;
    for (long i = 0; i < n; i++)
        sum += x[i];
    double m = sum / (double)n, sq = 0;
    for (long i = 0; i < n; i++)
        sq += (x[i] - m) * (x[i] - m);
    *mean = m;
    *se = n > 1 ? sqrt(sq / (double)(n - 1) / (double)n) : 0;
}

/* The standard error of the mean of a[i] - b[i]. */
static double paired_se(const double *a, const double *b, long n) {
    double sum = 0;
    for (long i = 0; i < n; i++)
        sum += a[i] - b[i];
    double m = sum / (double)n, sq = 0;
    for (long i = 0; i < n; i++) {
        double d = a[i] - b[i] - m;
        sq += d * d;
    }
    return n > 1 ? sqrt(sq / (double)(n - 1) / (double)n) : 0;
}

void rollout_record(Rollout *r, BenchRecord *rec) {
    long games = r->set.games;
    int alts = rec->type == BENCH_CUBE ? 2 : rec->ncand;
    size_t need = (size_t)alts * (size_t)games;
    if (need > r->results_size) {
        free(r->results);
        r->results = must(malloc(need * sizeof *r->results));
        r->results_size = need;
    }
    double *res = r->results;
    uint64_t key = bench_decision_key(rec);
    GameState *starts = alloc((size_t)alts * sizeof *starts);
    bool *mover = must(malloc((size_t)alts * sizeof *mover));

    if (rec->type == BENCH_CUBE) {
        starts[0] = rec->state; /* ND: the mover rolls without doubling */
        starts[0].can_double = false;
        starts[1] = state_double(&rec->state); /* DT, at cube_turns 1 */
        mover[0] = mover[1] = true;
        run_batch(r, starts, mover, 2, key, res);
        double nd_se, dt_se;
        mean_se(res, games, &rec->nd, &nd_se);
        mean_se(res + games, games, &rec->dt, &dt_se);
        rec->nd_se = nd_se;
        rec->dt_se = dt_se;
        rec->diff_se = paired_se(res + games, res, games);
    } else {
        for (int a = 0; a < alts; a++) {
            starts[a] = rec->cand[a];
            mover[a] = false;
        }
        run_batch(r, starts, mover, alts, key, res);
        double *eq = must(malloc((size_t)alts * sizeof *eq));
        double *se = must(malloc((size_t)alts * sizeof *se));
        int *order = must(malloc((size_t)alts * sizeof *order));
        int best = 0;
        for (int a = 0; a < alts; a++) {
            mean_se(res + (size_t)a * games, games, &eq[a], &se[a]);
            if (eq[a] > eq[best])
                best = a;
        }
        /* The best, then the rest by loss, ties in the sample's order. */
        int n = 0;
        order[n++] = best;
        for (int a = 0; a < alts; a++) {
            if (a == best)
                continue;
            int at = n++;
            while (at > 1 && eq[order[at - 1]] < eq[a]) {
                order[at] = order[at - 1];
                at--;
            }
            order[at] = a;
        }
        const double *top = res + (size_t)best * games;
        for (int i = 0; i < alts; i++)
            rec->value[i] = i == 0 ? eq[best] : eq[best] - eq[order[i]];
        for (int i = 0; i < alts; i++)
            rec->se[i] = i == 0 ? se[best]
                                : paired_se(top, res + (size_t)order[i] * games,
                                            games);
        for (int i = 0; i < alts; i++)
            starts[i] = rec->cand[order[i]];
        memcpy(rec->cand, starts, (size_t)alts * sizeof *starts);
        free(eq);
        free(se);
        free(order);
    }
    rec->rolled = true;
    free(starts);
    free(mover);
}

/* ---- the build ---- */

static void trim(char *s) {
    size_t n = strlen(s);
    while (n > 0 && (s[n - 1] == '\n' || s[n - 1] == ' ' || s[n - 1] == '\t'))
        s[--n] = '\0';
    size_t lead = strspn(s, " \t");
    memmove(s, s + lead, strlen(s + lead) + 1);
}

void rollout_build(char *cc, size_t cc_size, char *cpu, size_t cpu_size) {
#if defined(__clang__)
    snprintf(cc, cc_size, "build %s; clang %s", FERN_BUILD_ID,
             __clang_version__);
#elif defined(__GNUC__)
    snprintf(cc, cc_size, "build %s; gcc %s", FERN_BUILD_ID, __VERSION__);
#else
    snprintf(cc, cc_size, "build %s; unknown compiler", FERN_BUILD_ID);
#endif
    trim(cc);
#ifdef FERN_FP_CONTRACT_FAST
    /* Fused multiply-adds round differently from a multiply and an add. */
    size_t used = strlen(cc);
    snprintf(cc + used, cc_size - used, " fp-contract=fast");
#endif
    cpu[0] = '\0';
#ifdef __APPLE__
    size_t len = cpu_size;
    if (sysctlbyname("machdep.cpu.brand_string", cpu, &len, NULL, 0) != 0)
        cpu[0] = '\0';
#else
    FILE *f = fopen("/proc/cpuinfo", "r");
    if (f != NULL) {
        char line[1024];
        while (fgets(line, sizeof line, f) != NULL) {
            if (strncmp(line, "model name", 10) == 0 && strchr(line, ':')) {
                snprintf(cpu, cpu_size, "%s", strchr(line, ':') + 1);
                break;
            }
        }
        fclose(f);
    }
#endif
    if (cpu[0] == '\0') {
        struct utsname u;
        snprintf(cpu, cpu_size, "%s", uname(&u) == 0 ? u.machine : "unknown");
    }
    trim(cpu);
}

/* ---- the command ---- */

static bool copy_games(const char *sample, const char *out, char *err,
                       size_t size);

static double now(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)t.tv_sec + (double)t.tv_nsec * 1e-9;
}

/* Reads a sample file through, checking every record. */
static bool read_sample(const char *path, BenchHeader *h, char *err,
                        size_t size) {
    FILE *f = fopen(path, "r");
    if (f == NULL) {
        snprintf(err, size, "%s: %s", path, strerror(errno));
        return false;
    }
    BenchReader rd;
    bench_reader_init(&rd, f);
    BenchRecord *rec = bench_record_new();
    char why[300];
    bool ok = bench_read_header(&rd, h, why, sizeof why);
    int got = 0;
    while (ok && (got = bench_read_record(&rd, h, rec, why, sizeof why)) > 0)
        ;
    ok = ok && got == 0 && bench_reader_finish(&rd, h, why, sizeof why);
    if (!ok) {
        snprintf(err, size, "%s: %s", path, why);
        bench_header_free(h);
    } else if (h->rolled) {
        snprintf(err, size, "%s is a benchmark, not a sample file", path);
        bench_header_free(h);
        ok = false;
    }
    bench_record_free(rec);
    bench_reader_free(&rd);
    fclose(f);
    return ok;
}

/* How many of out's records are done: the lines after the header, which
 * must be exactly want. Cuts off a partial last line. -1 with err set. */
static long records_done(const char *out, const char *want, size_t want_len,
                         char *err, size_t size) {
    FILE *f = fopen(out, "r+");
    if (f == NULL) {
        snprintf(err, size, "%s: %s", out, strerror(errno));
        return -1;
    }
    char *have = must(malloc(want_len + 1));
    size_t got = fread(have, 1, want_len, f);
    if (got != want_len || memcmp(have, want, want_len) != 0) {
        free(have);
        fclose(f);
        snprintf(err, size, "%s exists with another header: a rollout of "
                 "another sample, net, setting or build; remove it, or give "
                 "another name", out);
        return -1;
    }
    free(have);
    long lines = 0, end = (long)want_len, at = (long)want_len;
    int c;
    while ((c = fgetc(f)) != EOF) {
        at++;
        if (c == '\n') {
            lines++;
            end = at;
        }
    }
    bool bad = ferror(f) != 0;
    if (!bad && end != at)
        bad = fflush(f) != 0 || ftruncate(fileno(f), end) != 0;
    if (fclose(f) != 0 || bad) {
        snprintf(err, size, "%s: %s", out, strerror(errno));
        return -1;
    }
    return lines;
}

/* A rollout may reorder the candidates, but must neither add nor drop
 * one. Cube actions are allowed to change: the rollout decides afresh. */
static bool same_decision(const BenchRecord *a, const BenchRecord *b) {
    if (a->type != b->type || !state_equal(&a->state, &b->state) ||
        a->weight != b->weight || a->ncand != b->ncand)
        return false;
    if (a->type == BENCH_CUBE)
        return true;
    if (a->dice[0] != b->dice[0] || a->dice[1] != b->dice[1] ||
        a->legal != b->legal)
        return false;
    for (int i = 0; i < a->ncand; i++) {
        int j = 0;
        while (j < b->ncand && !state_equal(&a->cand[i], &b->cand[j]))
            j++;
        if (j == b->ncand)
            return false;
    }
    return true;
}

/* Checks that out's first done records are the shard's first. */
static bool check_done(const char *out, const char *sample,
                       const BenchHeader *sh, long done, int shard,
                       int shards, char *err, size_t size) {
    FILE *s = fopen(sample, "r"), *o = fopen(out, "r");
    if (s == NULL || o == NULL) {
        snprintf(err, size, "%s: %s", s ? out : sample, strerror(errno));
        if (s != NULL)
            fclose(s);
        if (o != NULL)
            fclose(o);
        return false;
    }
    BenchReader rd, ord;
    bench_reader_init(&rd, s);
    bench_reader_init(&ord, o);
    BenchHeader h = {0}, oh = {0};
    BenchRecord *rec = bench_record_new(), *have = bench_record_new();
    char why[300] = "";
    bool ok = bench_read_header(&rd, &h, why, sizeof why) &&
              bench_read_header(&ord, &oh, why, sizeof why);
    for (long i = 0, seen = 0; ok && seen < done; i++) {
        int got = bench_read_record(&rd, sh, rec, why, sizeof why);
        if (got <= 0) {
            if (got == 0)
                snprintf(why, sizeof why, "more records than its sample");
            ok = false;
            break;
        }
        if (shards > 0 && i % shards != shard)
            continue;
        got = bench_read_record(&ord, &oh, have, why, sizeof why);
        if (got != 1 || !same_decision(rec, have)) {
            if (got >= 0)
                snprintf(why, sizeof why, "its record %ld is not the sample's",
                         seen + 1);
            ok = false;
        }
        seen++;
    }
    if (ok && bench_read_record(&ord, &oh, have, why, sizeof why) != 0) {
        snprintf(why, sizeof why, "unexpected records after the completed part");
        ok = false;
    }
    if (!ok)
        snprintf(err, size, "%s: %s", out, why);
    bench_header_free(&h);
    bench_header_free(&oh);
    bench_record_free(rec);
    bench_record_free(have);
    bench_reader_free(&rd);
    bench_reader_free(&ord);
    fclose(s);
    fclose(o);
    return ok;
}

bool rollout_file(const RolloutSettings *set, uint64_t net_hash,
                  const char *sample, const char *out, int shard, int shards,
                  char *err, size_t size) {
    const char *bad = rollout_check(set);
    if (bad != NULL) {
        snprintf(err, size, "%s", bad);
        return false;
    }
    BenchHeader h;
    if (!read_sample(sample, &h, err, size))
        return false;
    bool ok = false;
    FILE *f = NULL, *s = NULL;
    char *header = NULL;
    size_t header_len = 0;
    Rollout *r = NULL;
    BenchReader rd = {0};
    BenchRecord *rec = NULL;

    if (h.net_hash != net_hash) {
        snprintf(err, size, "the loaded net is not the sample's: its "
                 "checkpoint's hash is %016llx, the sample's net.hash "
                 "%016llx", (unsigned long long)net_hash,
                 (unsigned long long)h.net_hash);
        goto done;
    }
    if (h.rules != set->net->rules) {
        snprintf(err, size, "the loaded net's rules are not the sample's");
        goto done;
    }
    if (!bench_file_hash(sample, &h.sample_hash)) {
        snprintf(err, size, "%s: %s", sample, strerror(errno));
        goto done;
    }
    /* The sample's records are read by the sample's header, which in is;
     * h becomes the benchmark's. They share the sample part, which h
     * frees. */
    BenchHeader in = h;
    h.rolled = true;
    h.rollout_games = set->games;
    h.vr = set->vr;
    h.truncate = set->truncate;
    h.rollout_seed = set->seed;
    h.build_lanes = NET_LANES;
    rollout_build(h.build_cc, sizeof h.build_cc, h.build_cpu,
                  sizeof h.build_cpu);
    h.build = bench_build_hash(h.build_lanes, h.build_cc, h.build_cpu);
    h.shard = shard;
    h.shards = shards;
    if (set->bearoff != NULL) {
        if (set->bearoff->rules != set->net->rules) {
            snprintf(err, size, "the bearoff database is of %s, but the "
                     "loaded net is of %s", rules_name(set->bearoff->rules),
                     rules_name(set->net->rules));
            goto done;
        }
        h.bearoff_checkers = set->bearoff->checkers;
        h.bearoff_points = set->bearoff->points;
        h.bearoff_hash = set->bearoff->hash;
    }
    /* A sample that skipped the races of a database is rolled out with
     * it: without, its equities would be the net's in races the sample
     * deliberately left to the database, and not what it measures. */
    if (h.sample_bearoff_checkers > 0 &&
        (set->bearoff == NULL || set->bearoff->hash != h.sample_bearoff_hash)) {
        snprintf(err, size, "the sample was made with the bearoff database "
                 "%016llx, of %d checkers on %d points; load bearoff that "
                 "one", (unsigned long long)h.sample_bearoff_hash,
                 h.sample_bearoff_checkers, h.sample_bearoff_points);
        goto done;
    }
    FILE *mem = open_memstream(&header, &header_len);
    bench_write_header(mem, &h);
    fclose(mem);

    if (set->truncate == 2 && set->games > BENCH_BLOCK)
        log_line(stderr, "warning: a rollout truncated at 2 plies has no "
                 "noise, so games past 1296 change nothing");

    long done = 0;
    struct stat st;
    if (stat(out, &st) == 0) {
        done = records_done(out, header, header_len, err, size);
        if (done < 0 || !check_done(out, sample, &in, done,
                                    shard, shards, err, size))
            goto done;
        f = fopen(out, "a");
    } else {
        char tmp[2048];
        snprintf(tmp, sizeof tmp, "%s.tmp", out);
        f = fopen(tmp, "w");
        if (f != NULL && (fwrite(header, 1, header_len, f) != header_len ||
                          fflush(f) != 0 || rename(tmp, out) != 0)) {
            fclose(f);
            f = NULL;
            remove(tmp);
        }
    }
    if (f == NULL) {
        snprintf(err, size, "cannot write %s: %s", out, strerror(errno));
        goto done;
    }

    long total = shards > 0 ? h.records / shards +
                                 (shard < h.records % shards)
                            : h.records;
    if (done > 0 && !set->quiet)
        log_line(stdout, "rollout %s: %ld of %ld records done, continuing",
                 out, done, total);
    s = fopen(sample, "r");
    if (s == NULL) {
        snprintf(err, size, "%s: %s", sample, strerror(errno));
        goto done;
    }
    bench_reader_init(&rd, s);
    rec = bench_record_new();
    BenchHeader again;
    char why[300];
    if (!bench_read_header(&rd, &again, why, sizeof why)) {
        snprintf(err, size, "%s: %s", sample, why);
        goto done;
    }
    bench_header_free(&again);
    r = rollout_new(set);
    double start = now();
    long seen = 0, rolled = 0;
    for (long i = 0;; i++) {
        int got = bench_read_record(&rd, &in, rec, why, sizeof why);
        if (got < 0) {
            snprintf(err, size, "%s: %s", sample, why);
            goto done;
        }
        if (got == 0)
            break;
        if (shards > 0 && i % shards != shard)
            continue;
        if (seen++ < done)
            continue;
        if (stop_requested(set->stop)) {
            snprintf(err, size, "rollout %s: stopped after %ld of %ld "
                     "records; run the same again to continue", out,
                     seen - 1, total);
            goto done;
        }
        double t0 = now();
        rollout_record(r, rec);
        bench_write_record(f, rec);
        if (fflush(f) != 0 || ferror(f)) {
            snprintf(err, size, "cannot write %s: %s", out, strerror(errno));
            goto done;
        }
        rolled++;
        double t = now(), per = (t - start) / (double)rolled;
        if (!set->quiet)
            log_line(stdout, "rollout %s: record %ld of %ld (%ld of the "
                     "sample), %d alternatives, %.1fs; about %.0fs to go",
                     out, seen, total, i + 1,
                     rec->type == BENCH_CUBE ? 2 : rec->ncand, t - t0,
                     per * (double)(total - seen));
    }
    char trunc[16] = "off";
    if (set->truncate > 0)
        snprintf(trunc, sizeof trunc, "%d", set->truncate);
    if (!set->quiet)
        log_line(stdout, "rollout %s: %s, %ld records, %ld games each, vr "
                 "%s, truncate %s, seed %llu  %.1fs", out, rules_name(h.rules),
                 total, set->games, set->vr ? "on" : "off", trunc,
                 (unsigned long long)set->seed, now() - start);
    ok = shards > 0 || copy_games(sample, out, err, size);

done:
    if (rec != NULL) {
        bench_record_free(rec);
        bench_reader_free(&rd);
    }
    if (s != NULL)
        fclose(s);
    if (f != NULL && fclose(f) != 0 && ok) {
        snprintf(err, size, "cannot write %s: %s", out, strerror(errno));
        ok = false;
    }
    rollout_free(r);
    free(header);
    bench_header_free(&h);
    return ok;
}

/* Copies <sample>.games to <out>.games, by a temporary file, if the first
 * exists: a benchmark's provenance is its sample's. */
static bool copy_games(const char *sample, const char *out, char *err,
                       size_t size) {
    char from[2048], to[2048], tmp[2100];
    snprintf(from, sizeof from, "%s.games", sample);
    snprintf(to, sizeof to, "%s.games", out);
    snprintf(tmp, sizeof tmp, "%s.tmp", to);
    FILE *in = fopen(from, "r");
    if (in == NULL)
        return true;
    FILE *o = fopen(tmp, "w");
    bool ok = o != NULL;
    char buf[65536];
    size_t n;
    while (ok && (n = fread(buf, 1, sizeof buf, in)) > 0)
        ok = fwrite(buf, 1, n, o) == n;
    ok = ok && !ferror(in);
    fclose(in);
    if (o != NULL && fclose(o) != 0)
        ok = false;
    if (ok && rename(tmp, to) != 0)
        ok = false;
    if (!ok) {
        snprintf(err, size, "cannot write %s: %s", to, strerror(errno));
        remove(tmp);
    }
    return ok;
}

/* ---- merging shards ---- */

typedef struct {
    FILE *f;
    BenchReader rd;
    BenchHeader h;
    char *header; /* as written, rollout.shard left out */
    size_t header_len;
} Shard;

static char *header_text(const BenchHeader *h, size_t *len) {
    char *text = NULL;
    FILE *mem = open_memstream(&text, len);
    bench_write_header(mem, h);
    fclose(mem);
    return text;
}

bool rollout_merge(const char *out, const char *sample, char *const *paths,
                   int nshards, char *err, size_t size) {
    if (nshards < 1) {
        snprintf(err, size, "merge needs at least one shard");
        return false;
    }
    BenchHeader sh;
    if (!read_sample(sample, &sh, err, size))
        return false;
    uint64_t sample_hash;
    if (!bench_file_hash(sample, &sample_hash)) {
        snprintf(err, size, "%s: %s", sample, strerror(errno));
        bench_header_free(&sh);
        return false;
    }
    bool ok = false;
    Shard *sd = must(calloc((size_t)nshards, sizeof *sd));
    Shard **by_index = must(calloc((size_t)nshards, sizeof *by_index));
    FILE *s = NULL, *o = NULL;
    BenchReader srd = {0};
    BenchRecord *want = NULL, *rec = NULL;
    char tmp[2048], why[300];
    snprintf(tmp, sizeof tmp, "%s.tmp", out);

    for (int i = 0; i < nshards; i++) {
        Shard *d = &sd[i];
        d->f = fopen(paths[i], "r");
        if (d->f == NULL) {
            snprintf(err, size, "%s: %s", paths[i], strerror(errno));
            goto done;
        }
        bench_reader_init(&d->rd, d->f);
        if (!bench_read_header(&d->rd, &d->h, why, sizeof why)) {
            snprintf(err, size, "%s: %s", paths[i], why);
            goto done;
        }
        if (!d->h.rolled || d->h.shards == 0) {
            snprintf(err, size, "%s is not a shard of a benchmark", paths[i]);
            goto done;
        }
        if (d->h.shards != nshards) {
            snprintf(err, size, "%s is a shard of %d, but %d were given",
                     paths[i], d->h.shards, nshards);
            goto done;
        }
        if (d->h.sample_hash != sample_hash) {
            snprintf(err, size, "%s is not a rollout of %s", paths[i], sample);
            goto done;
        }
        if (by_index[d->h.shard] != NULL) {
            snprintf(err, size, "%s and another file are both shard %d/%d",
                     paths[i], d->h.shard, nshards);
            goto done;
        }
        by_index[d->h.shard] = d;
        BenchHeader whole = d->h;
        whole.shards = 0;
        whole.shard = 0;
        d->header = header_text(&whole, &d->header_len);
        if (i > 0 && (d->header_len != sd[0].header_len ||
                      memcmp(d->header, sd[0].header, d->header_len) != 0)) {
            snprintf(err, size, "%s and %s disagree: another net, setting or "
                     "build", paths[0], paths[i]);
            goto done;
        }
    }

    s = fopen(sample, "r");
    o = fopen(tmp, "w");
    if (s == NULL || o == NULL) {
        snprintf(err, size, "%s: %s", s ? tmp : sample, strerror(errno));
        goto done;
    }
    bench_reader_init(&srd, s);
    want = bench_record_new();
    rec = bench_record_new();
    BenchHeader again;
    if (!bench_read_header(&srd, &again, why, sizeof why)) {
        snprintf(err, size, "%s: %s", sample, why);
        goto done;
    }
    bench_header_free(&again);
    fwrite(sd[0].header, 1, sd[0].header_len, o);
    for (long i = 0;; i++) {
        int got = bench_read_record(&srd, &sh, want, why, sizeof why);
        if (got < 0) {
            snprintf(err, size, "%s: %s", sample, why);
            goto done;
        }
        if (got == 0)
            break;
        Shard *d = by_index[i % nshards];
        got = bench_read_record(&d->rd, &d->h, rec, why, sizeof why);
        if (got < 0) {
            snprintf(err, size, "%s: %s", paths[d - sd], why);
            goto done;
        }
        if (got == 0) {
            snprintf(err, size, "%s is unfinished: it has %ld of its "
                     "records", paths[d - sd], d->rd.nrecords);
            goto done;
        }
        if (!same_decision(rec, want)) {
            snprintf(err, size, "%s: record %ld is not the sample's",
                     paths[d - sd], d->rd.nrecords);
            goto done;
        }
        bench_write_record(o, rec);
    }
    for (int k = 0; k < nshards; k++) {
        Shard *d = by_index[k];
        if (bench_read_record(&d->rd, &d->h, rec, why, sizeof why) != 0 ||
            !bench_reader_finish(&d->rd, &d->h, why, sizeof why)) {
            snprintf(err, size, "%s has more records than its shard of the "
                     "sample", paths[d - sd]);
            goto done;
        }
    }
    if (fflush(o) != 0 || ferror(o)) {
        snprintf(err, size, "cannot write %s: %s", tmp, strerror(errno));
        goto done;
    }
    ok = true;

done:
    if (o != NULL && fclose(o) != 0 && ok) {
        snprintf(err, size, "cannot write %s: %s", tmp, strerror(errno));
        ok = false;
    }
    if (ok && rename(tmp, out) != 0) {
        snprintf(err, size, "cannot write %s: %s", out, strerror(errno));
        ok = false;
    }
    if (!ok)
        remove(tmp);
    if (ok)
        ok = copy_games(sample, out, err, size);
    if (want != NULL) {
        bench_record_free(want);
        bench_record_free(rec);
        bench_reader_free(&srd);
    }
    if (s != NULL)
        fclose(s);
    for (int i = 0; i < nshards; i++) {
        Shard *d = &sd[i];
        if (d->f == NULL)
            continue;
        bench_reader_free(&d->rd);
        bench_header_free(&d->h);
        free(d->header);
        fclose(d->f);
    }
    free(sd);
    free(by_index);
    bench_header_free(&sh);
    return ok;
}
