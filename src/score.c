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
    Rules rules; /* the benchmark's */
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
    search_cube(s, &d->state, set->ply, &nd, &dt);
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

/* PureTD's choices, as its side makes them in play (puretd.h). */
static void score_puretd(const ScoreSettings *set, Rules rules, Expansion *e,
                         const Decision *d, Outcome *o) {
    const PuretdNet *n = set->puretd;
    if (d->type == BENCH_MOVE) {
        int roll = roll_index(d->dice[0], d->dice[1]);
        expand_roll(&d->state, roll, e);
        int pick = puretd_pick(n, rules, e, roll);
        GameState play = *roll_state(e, roll, pick);
        state_to_id(&play, o->choice);
        int c = 0;
        while (c < d->ncand && !state_equal(&d->cand[c], &play))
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
        return;
    }
    bool offers = puretd_offers(n, rules, &d->state);
    bool takes = puretd_takes(n, &d->state);
    snprintf(o->choice, sizeof o->choice, "%s",
             !offers ? "nd" : takes ? "dt" : "dp");
    double offered = d->dt < 1 ? d->dt : 1;
    double right = d->nd > offered ? d->nd : offered;
    o->loss[SCORE_DOUBLE] = right - (offers ? offered : d->nd);
    o->best[SCORE_DOUBLE] = offers == (offered > d->nd);
    if (d->action != BENCH_ND) {
        bool should = d->dt < 1;
        double take = -d->dt, drop = -1;
        double best = take > drop ? take : drop;
        o->loss[SCORE_TAKE] = best - (takes ? take : drop);
        o->best[SCORE_TAKE] = takes == should;
        snprintf(o->take, sizeof o->take, "%s", takes ? "take" : "drop");
    }
}

static void *puretd_worker(Job *j) {
    Expansion *e = expansion_new();
    for (;;) {
        long i = atomic_fetch_add(&j->next, 1);
        if (i >= j->n)
            break;
        Outcome *o = &j->out[i];
        o->loss[0] = o->loss[1] = o->loss[2] = NAN;
        score_puretd(j->set, j->rules, e, &j->dec[i], o);
    }
    expansion_free(e);
    return NULL;
}

static void *score_worker(void *arg) {
    Job *j = arg;
    if (j->set->net == NULL)
        return puretd_worker(j);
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

/* Bit c set for each class c (score.h) of the position s. */
static unsigned classes_of(const GameState *s) {
    const int8_t *c = s->checkers;
    int pip_me = 0, pip_op = 0, back_me = 0, back_op = BAR, back = 0;
    for (int p = OPP_BAR; p <= BAR; p++) {
        if (c[p] > 0) {
            pip_me += p * c[p];
            back_me = p;
            if (p > BAR - 1 - HOME)
                back += c[p];
        } else if (c[p] < 0) {
            pip_op -= (BAR - p) * c[p];
            if (back_op == BAR)
                back_op = p;
        }
    }
    int board;
    if (back_me <= back_op)
        board = SCORE_NO_CONTACT;
    else if (pip_op - pip_me <= -11)
        board = back >= 2 ? SCORE_BEHIND_BACK : SCORE_BEHIND_FEW_BACK;
    else
        board = back >= 2 ? SCORE_AHEAD_BACK : SCORE_AHEAD_FEW_BACK;
    int cube = s->cube == CUBE_CENTERED ? SCORE_CUBE_CENTRED
               : s->cube == s->turn     ? SCORE_CUBE_MOVER
                                        : SCORE_CUBE_OPPONENT;
    return 1u << board | 1u << cube;
}

const char *score_class_name(int cls) {
    static const char *const names[SCORE_CLASSES] = {
        "no contact",      "not behind, <2 back", "not behind, 2+ back",
        "behind, <2 back", "behind, 2+ back",     "cube centred",
        "cube mover's",    "cube opponent's"};
    return cls >= 0 && cls < SCORE_CLASSES ? names[cls] : "?";
}

struct ScoreBench {
    BenchHeader h;
    Decision *dec;
    unsigned *cls; /* each record's classes_of */
    long n;
    long *prov_rec, *prov_unit; /* the provenance, or NULL */
    long lines;
    long units; /* games with provenance, else records */
};

struct ScoreRun {
    Outcome *out;
};

Rules score_bench_rules(const ScoreBench *b) {
    return b->h.rules;
}

long score_bench_records(const ScoreBench *b) {
    return b->n;
}

void score_bench_free(ScoreBench *b) {
    if (b == NULL)
        return;
    for (long i = 0; i < b->n; i++) {
        free(b->dec[i].cand);
        free(b->dec[i].loss);
    }
    free(b->dec);
    free(b->cls);
    free(b->prov_rec);
    free(b->prov_unit);
    bench_header_free(&b->h);
    free(b);
}

ScoreBench *score_bench_load(const char *path, const char *games, char *err,
                             size_t size) {
    ScoreBench *b = must(calloc(1, sizeof *b));
    b->dec = read_bench(path, &b->h, &b->n, err, size);
    if (b->dec == NULL) {
        free(b);
        return NULL;
    }
    b->cls = must(malloc((size_t)(b->n > 0 ? b->n : 1) * sizeof *b->cls));
    for (long i = 0; i < b->n; i++)
        b->cls[i] = classes_of(&b->dec[i].state);
    if (games == NULL) {
        b->units = b->n;
        return b;
    }
    b->lines = read_games(games, b->n, b->h.games, &b->prov_rec,
                          &b->prov_unit, err, size);
    if (b->lines < 0) {
        b->prov_rec = b->prov_unit = NULL;
        score_bench_free(b);
        return NULL;
    }
    /* Each record's weight is its number of lines. */
    long *seen = must(calloc((size_t)b->n, sizeof *seen));
    for (long k = 0; k < b->lines; k++)
        seen[b->prov_rec[k]]++;
    for (long i = 0; i < b->n; i++) {
        if (seen[i] != b->dec[i].weight) {
            snprintf(err, size, "%s is not this benchmark's provenance: "
                     "record %ld has weight %ld and %ld lines", games, i + 1,
                     b->dec[i].weight, seen[i]);
            free(seen);
            score_bench_free(b);
            return NULL;
        }
    }
    free(seen);
    b->units = b->h.games;
    return b;
}

ScoreRun *score_bench_run(const ScoreBench *b, const ScoreSettings *set,
                          char *err, size_t size) {
    if (set->net == NULL) {
        const char *bad = puretd_rules_check(set->puretd, b->h.rules);
        if (bad != NULL) {
            snprintf(err, size, "%s, the benchmark is of %s", bad,
                     rules_name(b->h.rules));
            return NULL;
        }
    } else if (b->h.rules != set->net->rules) {
        snprintf(err, size, "the net was trained under %s, the benchmark is "
                 "of %s", rules_name(set->net->rules), rules_name(b->h.rules));
        return NULL;
    }
    ScoreRun *r = must(malloc(sizeof *r));
    r->out = must(calloc((size_t)b->n, sizeof *r->out));
    Job job = {.set = set, .dec = b->dec, .n = b->n, .rules = b->h.rules,
               .out = r->out};
    atomic_init(&job.next, 0);
    int threads = set->threads < 1 ? 1 : set->threads;
    if (threads > b->n)
        threads = (int)b->n;
    pthread_t *workers = must(malloc((size_t)threads * sizeof *workers));
    int started = 0;
    for (int i = 1; i < threads; i++)
        if (pthread_create(&workers[started], NULL, score_worker, &job) == 0)
            started++;
    score_worker(&job);
    for (int i = 0; i < started; i++)
        pthread_join(workers[i], NULL);
    free(workers);
    return r;
}

void score_run_free(ScoreRun *r) {
    if (r == NULL)
        return;
    free(r->out);
    free(r);
}

/* What totals averages: a's loss, b's, or a's less b's. */
typedef enum { OF_A, OF_B, A_LESS_B, A_MISSES, B_MISSES } Quantity;

static double capped(double loss, double cap) {
    return cap > 0 && loss > cap ? cap : loss;
}

/* Each kind's mean of a per-decision quantity and its error, grouped by
 * unit and summed in order, so that the threads cannot change it. b may be
 * NULL for OF_A. A_MISSES is a's loss where it missed and 0 elsewhere, and
 * B_MISSES b's. With hits set, only the move decisions where neither a nor
 * b missed count; with cls not negative, only the records of that class.
 * With cap above 0, each side's loss on a decision counts as at most cap. */
static void totals(const ScoreBench *bench, const ScoreRun *a,
                   const ScoreRun *b, Quantity what, bool hits, int cls,
                   double cap, ScoreKind *kinds, long *differ) {
    long units = bench->units;
    double *t = must(malloc((size_t)units * sizeof *t));
    double *cnt = must(malloc((size_t)units * sizeof *cnt));
    bool prov = bench->prov_rec != NULL;
    for (int k = 0; k < SCORE_KINDS; k++) {
        ScoreKind *sk = &kinds[k];
        memset(sk, 0, sizeof *sk);
        if (differ != NULL)
            differ[k] = 0;
        memset(t, 0, (size_t)units * sizeof *t);
        memset(cnt, 0, (size_t)units * sizeof *cnt);
        long occurrences = prov ? bench->lines : bench->n;
        for (long q = 0; q < occurrences; q++) {
            long i = prov ? bench->prov_rec[q] : q;
            long u = prov ? bench->prov_unit[q] : q;
            double w = prov ? 1 : (double)bench->dec[i].weight;
            const Outcome *o = &a->out[i];
            if (hits && (o->miss || (b != NULL && b->out[i].miss)))
                continue;
            if (cls >= 0 && !(bench->cls[i] >> cls & 1))
                continue;
            for (int j = 0; j < 3; j++) {
                if ((k != SCORE_ALL && k != j) || isnan(o->loss[j]) ||
                    (hits && j != SCORE_MOVE))
                    continue;
                /* A decision either side has no loss for is left out of
                 * b's totals and the paired difference, not made NaN. */
                if ((what == A_LESS_B || what == OF_B) &&
                    isnan(b->out[i].loss[j]))
                    continue;
                double x = capped(o->loss[j], cap);
                if (what == OF_B) {
                    x = capped(b->out[i].loss[j], cap);
                } else if (what == A_MISSES || what == B_MISSES) {
                    const Outcome *m = what == A_MISSES ? o : &b->out[i];
                    x = m->miss ? capped(m->loss[j], cap) : 0;
                } else if (what == A_LESS_B) {
                    const Outcome *ob = &b->out[i];
                    x -= capped(ob->loss[j], cap);
                    bool same = j == SCORE_TAKE
                                    ? strcmp(o->take, ob->take) == 0
                                    : strcmp(o->choice, ob->choice) == 0;
                    if (!same && differ != NULL)
                        differ[k] += (long)w;
                }
                t[u] += w * x;
                cnt[u] += w;
                sk->decisions += (long)w;
                sk->best += o->best[j] ? (long)w : 0;
                sk->misses += j == SCORE_MOVE && o->miss ? (long)w : 0;
            }
        }
        cluster_mean(t, cnt, units, &sk->loss, &sk->se);
        sk->units = units;
    }
    free(t);
    free(cnt);
}

void score_run_result(const ScoreBench *b, const ScoreRun *r,
                      ScoreResult *result) {
    memset(result, 0, sizeof *result);
    result->by_games = b->prov_rec != NULL;
    totals(b, r, NULL, OF_A, false, -1, 0, result->kind, NULL);
}

void score_run_pair(const ScoreBench *bench, const ScoreRun *a,
                    const ScoreRun *b, double cap, ScorePair *pair) {
    memset(pair, 0, sizeof *pair);
    pair->cap = cap;
    pair->by_games = bench->prov_rec != NULL;
    totals(bench, a, b, A_LESS_B, false, -1, 0, pair->kind, pair->differ);
    ScoreKind k[SCORE_KINDS];
    totals(bench, a, b, A_LESS_B, true, -1, cap, k, NULL);
    pair->hits = k[SCORE_MOVE];
    totals(bench, a, b, OF_A, true, -1, cap, k, NULL);
    pair->hits_a = k[SCORE_MOVE].loss;
    totals(bench, a, b, OF_B, true, -1, cap, k, NULL);
    pair->hits_b = k[SCORE_MOVE].loss;
    totals(bench, a, b, A_MISSES, false, -1, 0, k, NULL);
    pair->charge_a = k[SCORE_MOVE].loss;
    totals(bench, a, b, B_MISSES, false, -1, 0, k, NULL);
    pair->charge_b = k[SCORE_MOVE].loss;
    for (int c = 0; c < SCORE_CLASSES; c++) {
        totals(bench, a, b, A_LESS_B, true, c, cap, k, NULL);
        pair->cls[c] = k[SCORE_MOVE];
        totals(bench, a, b, OF_A, true, c, cap, k, NULL);
        pair->cls_a[c] = k[SCORE_MOVE].loss;
        totals(bench, a, b, OF_B, true, c, cap, k, NULL);
        pair->cls_b[c] = k[SCORE_MOVE].loss;
    }
}

static void write_details(const ScoreBench *b, const ScoreRun *r, FILE *f) {
    for (long i = 0; i < b->n; i++) {
        const Outcome *o = &r->out[i];
        if (b->dec[i].type == BENCH_MOVE) {
            fprintf(f, "%ld move %s %.6f %d %d\n", i, o->choice,
                    o->loss[SCORE_MOVE], o->best[SCORE_MOVE], o->miss);
        } else {
            fprintf(f, "%ld double %s %.6f %d 0\n", i, o->choice,
                    o->loss[SCORE_DOUBLE], o->best[SCORE_DOUBLE]);
            if (!isnan(o->loss[SCORE_TAKE]))
                fprintf(f, "%ld take %s %.6f %d 0\n", i, o->take,
                        o->loss[SCORE_TAKE], o->best[SCORE_TAKE]);
        }
    }
}

bool score_file(const ScoreSettings *set, const char *path, const char *games,
                FILE *details, ScoreResult *result, char *err, size_t size) {
    ScoreBench *b = score_bench_load(path, games, err, size);
    if (b == NULL)
        return false;
    ScoreRun *r = score_bench_run(b, set, err, size);
    if (r == NULL) {
        score_bench_free(b);
        return false;
    }
    if (details != NULL)
        write_details(b, r, details);
    score_run_result(b, r, result);
    score_run_free(r);
    score_bench_free(b);
    return true;
}
