#define _POSIX_C_SOURCE 200809L

#include "score.h"

#include <errno.h>
#include <math.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>

#include "bench.h"
#include "log.h"
#include "search.h"

/* A benchmark record, kept compactly. */
typedef struct {
    BenchType type;
    GameState state;
    int dice[2];
    long weight;
    BenchAction action;
    int ncand;
    GameState *cand; /* best first */
    double *loss;    /* candidate i's loss, 0 for the best */
    double nd, dt;
} Decision;

/* What the engine did on one record. */
typedef struct {
    double loss[3]; /* move, double, take; NAN where not scored */
    bool best[3];
    bool miss;
    char choice[STATE_ID_LEN + 1]; /* the play's ID, or nd, dt, dp */
    char take[8];                  /* take or drop */
} Outcome;

typedef struct {
    const ScoreSettings *set;
    const Decision *dec;
    long n;
    Outcome *out;
    atomic_long next;
} Job;

static void *must(void *p) {
    if (p == NULL) {
        log_line(stderr, "out of memory");
        abort();
    }
    return p;
}

static void score_move(const ScoreSettings *set, Search *s, const Decision *d,
                       GameState *plays, float *values, Outcome *o) {
    int roll = roll_index(d->dice[0], d->dice[1]);
    int count = search_rank(s, &d->state, roll, plays, values);
    int pick = 0;
    if (set->ply > 0 && count > 1) {
        float v;
        int kept = search_filter(values, count, set->play_candidates,
                                 set->play_delta);
        pick = search_best(s, plays, kept, set->ply, &v);
    }
    state_to_id(&plays[pick], o->choice);
    int c = 0;
    while (c < d->ncand && !state_equal(&d->cand[c], &plays[pick]))
        c++;
    if (c < d->ncand) {
        o->loss[SCORE_MOVE] = d->loss[c];
        o->best[SCORE_MOVE] = c == 0;
    } else {
        double worst = 0;
        for (int i = 1; i < d->ncand; i++)
            if (d->loss[i] > worst)
                worst = d->loss[i];
        o->loss[SCORE_MOVE] = worst;
        o->miss = true;
    }
}

static void score_cube(const ScoreSettings *set, Search *s, const Decision *d,
                       Outcome *o) {
    float nd, dt, value;
    search_cube(s, &d->state, set->ply > 0 ? set->ply : 1, &nd, &dt);
    CubeAction mine = cube_action(nd, dt, &value);
    snprintf(o->choice, sizeof o->choice, "%s",
             mine == CUBE_HOLD ? "nd" : mine == CUBE_TAKEN ? "dt" : "dp");

    /* The double: the right action's worth over the engine's, by the
     * rollout's equities. A double is worth min(dt, 1), the opponent
     * answering it rightly. */
    double offered = d->dt < 1 ? d->dt : 1;
    double right = d->nd > offered ? d->nd : offered;
    double got = mine == CUBE_HOLD ? d->nd : offered;
    o->loss[SCORE_DOUBLE] = right - got;
    o->best[SCORE_DOUBLE] = (mine != CUBE_HOLD) == (offered > d->nd);

    /* The take, where the sampler doubled: the taker's equity is -dt if
     * they take and -1 if they drop. */
    if (d->action != BENCH_ND) {
        bool takes = dt < 1, should = d->dt < 1;
        double take = -d->dt, drop = -1;
        double best = take > drop ? take : drop;
        o->loss[SCORE_TAKE] = best - (takes ? take : drop);
        o->best[SCORE_TAKE] = takes == should;
        snprintf(o->take, sizeof o->take, "%s", takes ? "take" : "drop");
    }
}

static void *score_worker(void *arg) {
    Job *j = arg;
    Search *s = search_new(j->set->net);
    search_use_bearoff(s, j->set->bearoff);
    GameState *plays = must(aligned_alloc(32, ROLL_PLAYS_MAX * sizeof *plays));
    float *values = must(malloc(ROLL_PLAYS_MAX * sizeof *values));
    for (;;) {
        long i = atomic_fetch_add(&j->next, 1);
        if (i >= j->n)
            break;
        Outcome *o = &j->out[i];
        o->loss[0] = o->loss[1] = o->loss[2] = NAN;
        if (j->dec[i].type == BENCH_MOVE)
            score_move(j->set, s, &j->dec[i], plays, values, o);
        else
            score_cube(j->set, s, &j->dec[i], o);
    }
    search_free(s);
    free(plays);
    free(values);
    return NULL;
}

/* Reads every record of a benchmark. */
static Decision *read_bench(const char *path, BenchHeader *h, long *count,
                            char *err, size_t size) {
    FILE *f = fopen(path, "r");
    if (f == NULL) {
        snprintf(err, size, "%s: %s", path, strerror(errno));
        return NULL;
    }
    BenchReader rd;
    bench_reader_init(&rd, f);
    BenchRecord *rec = bench_record_new();
    char why[300];
    Decision *dec = NULL;
    long n = 0, cap = 0;
    bool ok = bench_read_header(&rd, h, why, sizeof why);
    if (ok && !h->rolled) {
        snprintf(why, sizeof why, "a sample file, not a benchmark: roll it "
                 "out first");
        ok = false;
    }
    if (ok && h->shards > 0) {
        snprintf(why, sizeof why, "one shard of a benchmark: merge them "
                 "first");
        ok = false;
    }
    int got = 0;
    while (ok && (got = bench_read_record(&rd, h, rec, why, sizeof why)) > 0) {
        if (n == cap) {
            if ((uintmax_t)cap > PTRDIFF_MAX / (2 * sizeof *dec)) {
                snprintf(why, sizeof why, "too many benchmark records");
                ok = false;
                break;
            }
            cap = cap ? 2 * cap : 256;
            /* Decision contains a GameState; realloc need not preserve its
             * extended alignment, even when the original was aligned. */
            Decision *grown = must(aligned_alloc(alignof(Decision),
                                                 (size_t)cap * sizeof *dec));
            if (n > 0)
                memcpy(grown, dec, (size_t)n * sizeof *dec);
            free(dec);
            dec = grown;
        }
        Decision *d = &dec[n++];
        memset(d, 0, sizeof *d);
        d->type = rec->type;
        d->state = rec->state;
        d->dice[0] = rec->dice[0];
        d->dice[1] = rec->dice[1];
        d->weight = rec->weight;
        d->action = rec->action;
        d->nd = rec->nd;
        d->dt = rec->dt;
        if (rec->type == BENCH_MOVE) {
            d->ncand = rec->ncand;
            d->cand = must(
                aligned_alloc(32, (size_t)d->ncand * sizeof *d->cand));
            d->loss = must(malloc((size_t)d->ncand * sizeof *d->loss));
            memcpy(d->cand, rec->cand, (size_t)d->ncand * sizeof *d->cand);
            for (int i = 0; i < d->ncand; i++)
                d->loss[i] = i == 0 ? 0 : rec->value[i];
        }
    }
    ok = ok && got == 0 && bench_reader_finish(&rd, h, why, sizeof why);
    if (!ok)
        snprintf(err, size, "%s: %s", path, why);
    bench_record_free(rec);
    bench_reader_free(&rd);
    fclose(f);
    if (!ok) {
        for (long i = 0; i < n; i++) {
            free(dec[i].cand);
            free(dec[i].loss);
        }
        free(dec);
        bench_header_free(h);
        return NULL;
    }
    *count = n;
    return dec;
}

/* Reads the provenance: unit[k] and record[k] for each line. -1 with err
 * set if it does not belong to the benchmark. */
static long read_games(const char *path, long records, long games,
                       long **rec_out, long **unit_out, char *err,
                       size_t size) {
    FILE *f = fopen(path, "r");
    if (f == NULL) {
        snprintf(err, size, "%s: %s", path, strerror(errno));
        return -1;
    }
    long n = 0, cap = 0, *rec = NULL, *unit = NULL, r, g;
    int got;
    while ((got = fscanf(f, "%ld %ld", &r, &g)) == 2) {
        if (r < 0 || r >= records || g < 0 || g >= games) {
            snprintf(err, size, "%s: line %ld is not of this benchmark",
                     path, n + 1);
            n = -1;
            break;
        }
        if (n == cap) {
            cap = cap ? 2 * cap : 1024;
            rec = must(realloc(rec, (size_t)cap * sizeof *rec));
            unit = must(realloc(unit, (size_t)cap * sizeof *unit));
        }
        rec[n] = r;
        unit[n++] = g;
    }
    if (n >= 0 && got != EOF) {
        snprintf(err, size, "%s: line %ld is not \"<record> <game>\"", path,
                 n + 1);
        n = -1;
    }
    fclose(f);
    if (n < 0) {
        free(rec);
        free(unit);
        return -1;
    }
    *rec_out = rec;
    *unit_out = unit;
    return n;
}

/* The ratio estimate of a mean over clusters, and its standard error:
 * m = sum T / sum N, se = sqrt(U / (U - 1) sum (T - m N)^2) / sum N. */
static void cluster_mean(const double *t, const double *n, long units,
                         double *mean, double *se) {
    double st = 0, sn = 0;
    for (long u = 0; u < units; u++) {
        st += t[u];
        sn += n[u];
    }
    *mean = sn > 0 ? st / sn : 0;
    double sq = 0;
    for (long u = 0; u < units; u++) {
        double r = t[u] - *mean * n[u];
        sq += r * r;
    }
    *se = sn > 0 && units > 1
              ? sqrt((double)units / (double)(units - 1) * sq) / sn
              : 0;
}

bool score_file(const ScoreSettings *set, const char *path, const char *games,
                FILE *details, ScoreResult *result, char *err, size_t size) {
    BenchHeader h;
    long n;
    Decision *dec = read_bench(path, &h, &n, err, size);
    if (dec == NULL)
        return false;
    bool ok = false;
    long *prov_rec = NULL, *prov_unit = NULL, lines = 0, units = 0;
    Outcome *out = NULL;
    double *t = NULL, *cnt = NULL;

    if (h.rules != set->net->rules) {
        snprintf(err, size, "the net was trained under %s, the benchmark is "
                 "of %s", rules_name(set->net->rules), rules_name(h.rules));
        goto done;
    }
    if (games != NULL) {
        lines = read_games(games, n, h.games, &prov_rec, &prov_unit, err,
                           size);
        if (lines < 0)
            goto done;
        /* Each record's weight is its number of lines. */
        long *seen = must(calloc((size_t)n, sizeof *seen));
        for (long k = 0; k < lines; k++)
            seen[prov_rec[k]]++;
        for (long i = 0; i < n; i++) {
            if (seen[i] != dec[i].weight) {
                snprintf(err, size, "%s is not this benchmark's provenance: "
                         "record %ld has weight %ld and %ld lines", games,
                         i + 1, dec[i].weight, seen[i]);
                free(seen);
                goto done;
            }
        }
        free(seen);
        units = h.games;
    } else {
        units = n;
    }

    out = must(calloc((size_t)n, sizeof *out));
    Job job = {.set = set, .dec = dec, .n = n, .out = out};
    atomic_init(&job.next, 0);
    int threads = set->threads < 1 ? 1 : set->threads;
    if (threads > n)
        threads = (int)n;
    pthread_t *workers = must(malloc((size_t)threads * sizeof *workers));
    int started = 0;
    for (int i = 1; i < threads; i++)
        if (pthread_create(&workers[started], NULL, score_worker, &job) == 0)
            started++;
    score_worker(&job);
    for (int i = 0; i < started; i++)
        pthread_join(workers[i], NULL);
    free(workers);

    if (details != NULL) {
        for (long i = 0; i < n; i++) {
            Outcome *o = &out[i];
            if (dec[i].type == BENCH_MOVE) {
                fprintf(details, "%ld move %s %.6f %d %d\n", i, o->choice,
                        o->loss[SCORE_MOVE], o->best[SCORE_MOVE], o->miss);
            } else {
                fprintf(details, "%ld double %s %.6f %d 0\n", i, o->choice,
                        o->loss[SCORE_DOUBLE], o->best[SCORE_DOUBLE]);
                if (!isnan(o->loss[SCORE_TAKE]))
                    fprintf(details, "%ld take %s %.6f %d 0\n", i, o->take,
                            o->loss[SCORE_TAKE], o->best[SCORE_TAKE]);
            }
        }
    }

    /* Each kind's totals by unit, in order, so the threads cannot change
     * them. */
    memset(result, 0, sizeof *result);
    result->by_games = games != NULL;
    t = must(malloc((size_t)units * sizeof *t));
    cnt = must(malloc((size_t)units * sizeof *cnt));
    for (int k = 0; k < SCORE_KINDS; k++) {
        ScoreKind *sk = &result->kind[k];
        memset(t, 0, (size_t)units * sizeof *t);
        memset(cnt, 0, (size_t)units * sizeof *cnt);
        long occurrences = games != NULL ? lines : n;
        for (long q = 0; q < occurrences; q++) {
            long i = games != NULL ? prov_rec[q] : q;
            long u = games != NULL ? prov_unit[q] : q;
            double w = games != NULL ? 1 : (double)dec[i].weight;
            const Outcome *o = &out[i];
            for (int j = 0; j < 3; j++) {
                if ((k != SCORE_ALL && k != j) || isnan(o->loss[j]))
                    continue;
                t[u] += w * o->loss[j];
                cnt[u] += w;
                sk->decisions += (long)w;
                sk->best += o->best[j] ? (long)w : 0;
                sk->misses += j == SCORE_MOVE && o->miss ? (long)w : 0;
            }
        }
        cluster_mean(t, cnt, units, &sk->loss, &sk->se);
        sk->units = units;
    }
    ok = true;

done:
    for (long i = 0; i < n; i++) {
        free(dec[i].cand);
        free(dec[i].loss);
    }
    free(dec);
    free(out);
    free(prov_rec);
    free(prov_unit);
    free(t);
    free(cnt);
    bench_header_free(&h);
    return ok;
}
