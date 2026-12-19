/* ply-agree: how often, by how much and on which turns a 2-ply search
 * would play differently from 0-ply, in the self-play training makes. Not
 * part of fern or its tests; build it with make build/ply-agree.
 *
 *   ply-agree self <net> <games> <seed> <threads> [<every>]
 *
 * plays games of 0-ply self-play, as training and sample at ply 0 play
 * them: the cube by net_cube_0ply, the best play by 0-ply. Game g's dice
 * come from bench_mix(seed, g), as sample's. On every turn it decides again
 * at 2-ply, as train ply 2 and sample would, without changing the game,
 * or with every k past 1 on one turn in k (from an offset that varies by
 * game), which buys more games for the time:
 *
 *   the cube   by H2 and H2(^) of the position: the doubler's choice, and
 *              the taker's where 0-ply doubled, each with the 2-ply equity
 *              0-ply's choice gives up;
 *   the play   among the candidates 0-ply's filter keeps (the best, and up
 *              to 7 more within 0.16, train ply's defaults) by -E2 of each,
 *              with the 2-ply equity 0-ply's play gives up, and how many
 *              positions the search valued (lookahead_states).
 *
 * Turns are split by the 0-ply gap between the two best plays, by how many
 * candidates the filter keeps, and by the board (score's classes). Every
 * standard error resamples whole games. The result does not depend on the
 * thread count.
 *
 *   ply-agree bench <net> <bench> <details 0> <details 2>
 *
 * joins two of score's details files for the net on a benchmark, at ply 0
 * and ply 2, with the benchmark's records and the net's 0-ply ranking of
 * each move decision: how often 2-ply chose differently, and the rollout
 * equity that gained, by the same classes. A miss is charged the record's
 * worst loss, so the gain is also given on the decisions where neither
 * missed. With the provenance <bench>.games beside it, a record counts
 * once a game that met it and the standard errors resample games. */
#define _POSIX_C_SOURCE 200809L

#include <math.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "bench.h"
#include "expand.h"
#include "game.h"
#include "lookahead.h"
#include "net.h"
#include "rng.h"
#include "search.h"
#include "state.h"

enum { CANDIDATES = 8 };
static const double DELTA = 0.16, CUBE_DELTA = 0.16;

static void *must(void *p) {
    if (p == NULL) {
        fprintf(stderr, "out of memory\n");
        exit(1);
    }
    return p;
}

static double now(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)t.tv_sec + (double)t.tv_nsec * 1e-9;
}

/* ---- classes ---- */

/* By the 0-ply gap between the two best plays. FORCED is one legal play,
 * WIDE a gap past the filter's delta, so that the filter keeps one. */
enum { GAP_BINS = 6 };
static const double GAP_EDGE[GAP_BINS] = {0.005, 0.01, 0.02, 0.04, 0.08,
                                          0.16};
static const char *const GAP_NAME[GAP_BINS] = {
    "0-0.005", "0.005-0.01", "0.01-0.02", "0.02-0.04", "0.04-0.08",
    "0.08-0.16"};

enum {
    B_FORCED,
    B_WIDE,
    B_GAP,                       /* GAP_BINS of them */
    B_KEPT = B_GAP + GAP_BINS,   /* kept 2..CANDIDATES */
    B_BOARD = B_KEPT + CANDIDATES - 1, /* BOARDS of them */
    B_CUBE = B_BOARD + 5,        /* cube: close, not close */
    B_TAKE = B_CUBE + 2,         /* take: close, not close */
    B_DEF = B_TAKE + 2,          /* changes by DEF_BINS of their deficit */
    BINS = B_DEF + 5
};

/* A change by how far below the best by 0-ply 2-ply's pick is: what play
 * filter it would take to keep it. */
enum { DEF_BINS = 5 };
static const double DEF_EDGE[DEF_BINS] = {0.01, 0.02, 0.04, 0.08, 0.16};

static const char *const BOARD_NAME[5] = {
    "no contact", "not behind, <2 back", "not behind, 2+ back",
    "behind, <2 back", "behind, 2+ back"};

/* score.c's board classes: no contact, else whether the mover trails the
 * race by 11 pips or more and has 2 or more checkers in the opponent's
 * home board or on the bar. */
static int board_of(const GameState *s) {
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
    if (back_me <= back_op)
        return 0;
    if (pip_op - pip_me <= -11)
        return back >= 2 ? 4 : 3;
    return back >= 2 ? 2 : 1;
}

static int gap_bin(double gap) {
    for (int i = 0; i < GAP_BINS; i++)
        if (gap < GAP_EDGE[i] || (i == GAP_BINS - 1 && gap <= GAP_EDGE[i]))
            return i;
    return GAP_BINS;
}

/* What one unit (a game) met in one bin. In the bench mode hit, hit_chg
 * and hit_gain are the decisions where neither ply missed. */
typedef struct {
    double n, chg, gain, states, cand;
    double hit, hit_chg, hit_gain, miss0, miss2;
} Acc;

static void acc_add(Acc *a, const Acc *b) {
    a->n += b->n;
    a->chg += b->chg;
    a->gain += b->gain;
    a->states += b->states;
    a->cand += b->cand;
    a->hit += b->hit;
    a->hit_chg += b->hit_chg;
    a->hit_gain += b->hit_gain;
    a->miss0 += b->miss0;
    a->miss2 += b->miss2;
}

/* sum y / sum x over units, with the standard error of a ratio estimator
 * that resamples units. */
static double ratio(const double *y, const double *x, long units,
                    double *se) {
    double sy = 0, sx = 0;
    for (long u = 0; u < units; u++) {
        sy += y[u];
        sx += x[u];
    }
    if (sx == 0) {
        *se = NAN;
        return NAN;
    }
    double r = sy / sx, sq = 0;
    for (long u = 0; u < units; u++) {
        double d = y[u] - r * x[u];
        sq += d * d;
    }
    *se = units > 1 ? sqrt((double)units / (double)(units - 1) * sq) / sx
                    : NAN;
    return r;
}

/* The units' accumulators, [units][BINS], and the turns of each unit. */
typedef struct {
    Acc *acc;
    double *turns;
    long units;
    double *y, *x; /* scratch */
} Table;

static Acc *acc_of(Table *t, long u, int bin) {
    return &t->acc[u * BINS + bin];
}

typedef double Field(const Acc *a);
static double f_n(const Acc *a) { return a->n; }
static double f_chg(const Acc *a) { return a->chg; }
static double f_gain(const Acc *a) { return a->gain; }
static double f_states(const Acc *a) { return a->states; }
static double f_cand(const Acc *a) { return a->cand; }
static double f_hit(const Acc *a) { return a->hit; }
static double f_hit_chg(const Acc *a) { return a->hit_chg; }
static double f_hit_gain(const Acc *a) { return a->hit_gain; }

/* The ratio of field fy over bins [b0, b1) to fx over bins [c0, c1), or to
 * the unit's turns when fx is NULL. */
static double table_ratio(Table *t, Field *fy, int b0, int b1, Field *fx,
                          int c0, int c1, double *se) {
    for (long u = 0; u < t->units; u++) {
        t->y[u] = t->x[u] = 0;
        for (int b = b0; b < b1; b++)
            t->y[u] += fy(acc_of(t, u, b));
        if (fx == NULL)
            t->x[u] = t->turns[u];
        else
            for (int b = c0; b < c1; b++)
                t->x[u] += fx(acc_of(t, u, b));
    }
    return ratio(t->y, t->x, t->units, se);
}

static double table_sum(Table *t, Field *f, int b0, int b1) {
    double s = 0;
    for (long u = 0; u < t->units; u++)
        for (int b = b0; b < b1; b++)
            s += f(acc_of(t, u, b));
    return s;
}

static double table_turns(const Table *t) {
    double s = 0;
    for (long u = 0; u < t->units; u++)
        s += t->turns[u];
    return s;
}

static void table_new(Table *t, long units) {
    t->units = units;
    t->acc = must(calloc((size_t)units * BINS, sizeof *t->acc));
    t->turns = must(calloc((size_t)units, sizeof *t->turns));
    t->y = must(calloc((size_t)units, sizeof *t->y));
    t->x = must(calloc((size_t)units, sizeof *t->x));
}

/* ---- self ---- */

typedef struct {
    const Net *net;
    long games, every;
    uint64_t seed;
    Table *t;
    pthread_mutex_t lock;
    long next, done;
    double start, last;
} Self;

static void eval_states(void *ctx, const GameState *states, int n,
                        float *values) {
    net_values(ctx, states, n, values);
}

static void self_game(Self *self, long g, Search *search, Lookahead *la,
                      GameState *plays, float *values,
                      LookaheadResult *res) {
    const Net *net = self->net;
    Table *tab = self->t;
    Rng rng = rng_seed(bench_mix(self->seed, (uint64_t)g));
    Game game;
    game_new(&game, &rng, net->rules);

    for (long turn = 0;; turn++) {
        GameState *t = &game.state;
        /* Every every-th turn is examined, from an offset that turns with
         * the game, so that no turn of the game is favoured. */
        bool look = (turn + g) % self->every == 0;
        tab->turns[g] += look;

        if (rules_has_cube(net->rules) && t->can_double) {
            float nd0, dt0, nd2, dt2, value;
            search_cube(search, t, 0, &nd0, &dt0);
            CubeAction a0 = cube_action(nd0, dt0, &value);
            if (look) {
            float offered = dt0 < 1 ? dt0 : 1;
            bool close = fabsf(offered - nd0) <= CUBE_DELTA ||
                         fabsf(dt0 - 1) <= CUBE_DELTA;
            lookahead_run(la, 2, NULL, NULL, eval_states, (void *)net, t, 1,
                          res);
            nd2 = res[0].hold;
            dt2 = 2 * res[0].owned;
            float off2 = dt2 < 1 ? dt2 : 1;
            bool double0 = a0 != CUBE_HOLD, double2 = off2 > nd2;
            Acc *c = acc_of(tab, g, B_CUBE + !close);
            c->n++;
            c->states += (double)lookahead_states(la);
            if (double0 != double2) {
                c->chg++;
                c->gain += fabsf(off2 - nd2);
            }
            if (double0) {
                /* The taker's choice, where play put it to them. */
                bool take0 = dt0 < 1, take2 = dt2 < 1;
                Acc *k = acc_of(tab, g, B_TAKE + !close);
                k->n++;
                if (take0 != take2) {
                    k->chg++;
                    k->gain += fabsf(dt2 - 1);
                }
            }
            }
            if (a0 == CUBE_DROPPED)
                break;
            if (a0 == CUBE_TAKEN)
                game_double(&game);
        }

        int roll = roll_index(game.dice[0], game.dice[1]);
        int count = search_rank(search, t, roll, plays, values);
        if (!look)
            count = 0;
        int board = board_of(t);
        if (count == 0) {
            /* Not examined. */
        } else if (count == 1) {
            acc_of(tab, g, B_BOARD + board)->n++;
            acc_of(tab, g, B_FORCED)->n++;
        } else {
            int kept = search_filter(values, count, CANDIDATES, DELTA);
            double gap = (double)values[0] - (double)values[1];
            acc_of(tab, g, B_BOARD + board)->n++;
            if (kept == 1) {
                acc_of(tab, g, B_WIDE)->n++;
            } else {
                lookahead_run(la, 2, NULL, NULL, eval_states, (void *)net,
                              plays, kept, res);
                int best = 0;
                for (int i = 1; i < kept; i++)
                    if (-res[i].value > -res[best].value)
                        best = i;
                double gain = (double)res[0].value - (double)res[best].value;
                Acc one = {.n = 1,
                           .chg = best != 0,
                           .gain = gain,
                           .states = (double)lookahead_states(la),
                           .cand = kept};
                acc_add(acc_of(tab, g, B_GAP + gap_bin(gap)), &one);
                acc_add(acc_of(tab, g, B_KEPT + kept - 2), &one);
                for (int d = 0; d < DEF_BINS; d++)
                    acc_of(tab, g, B_DEF + d)->cand += search_filter(
                        values, count, CANDIDATES, DEF_EDGE[d]);
                if (best != 0) {
                    double deficit = (double)values[0] - (double)values[best];
                    int d = 0;
                    while (d < DEF_BINS - 1 && deficit > DEF_EDGE[d])
                        d++;
                    Acc *a = acc_of(tab, g, B_DEF + d);
                    a->n++;
                    a->gain += gain;
                }
                Acc *b = acc_of(tab, g, B_BOARD + board);
                b->chg += one.chg;
                b->gain += one.gain;
                b->states += one.states;
                b->cand += one.cand;
            }
        }
        if (game_play(&game, &plays[0]) > 0)
            break;
        game.dice[0] = rng_die(&rng);
        game.dice[1] = rng_die(&rng);
    }
}

static void *self_worker(void *arg) {
    Self *self = arg;
    Search *search = search_new(self->net);
    Lookahead *la = lookahead_new(self->net->rules, 1);
    GameState *plays = must(aligned_alloc(32, ROLL_PLAYS_MAX * sizeof *plays));
    float *values = must(malloc(ROLL_PLAYS_MAX * sizeof *values));
    LookaheadResult *res = must(malloc(CANDIDATES * sizeof *res));
    for (;;) {
        pthread_mutex_lock(&self->lock);
        long g = self->next++;
        pthread_mutex_unlock(&self->lock);
        if (g >= self->games)
            break;
        self_game(self, g, search, la, plays, values, res);
        pthread_mutex_lock(&self->lock);
        self->done++;
        double t = now();
        if (t - self->last >= 60) {
            self->last = t;
            fprintf(stderr, "ply-agree: %ld of %ld games, %.0f s\n",
                    self->done, self->games, t - self->start);
        }
        pthread_mutex_unlock(&self->lock);
    }
    free(res);
    free(values);
    free(plays);
    lookahead_free(la);
    search_free(search);
    return NULL;
}

/* One row of a move table: share of turns, change rate, gain per change,
 * gain per turn of all, positions searched a turn of the row. */
static void move_row(Table *t, const char *name, int b0, int b1) {
    double se_share, se_rate, se_per, se_all;
    double share = table_ratio(t, f_n, b0, b1, NULL, 0, 0, &se_share);
    double rate = table_ratio(t, f_chg, b0, b1, f_n, b0, b1, &se_rate);
    double per = table_ratio(t, f_gain, b0, b1, f_chg, b0, b1, &se_per);
    double all = table_ratio(t, f_gain, b0, b1, NULL, 0, 0, &se_all);
    double n = table_sum(t, f_n, b0, b1);
    double states = n > 0 ? table_sum(t, f_states, b0, b1) / n : NAN;
    double cand = n > 0 ? table_sum(t, f_cand, b0, b1) / n : NAN;
    printf("| %s | %.0f | %.3f ± %.3f | %.3f ± %.3f | %.4f ± %.4f | "
           "%.5f ± %.5f | %.1f | %.0f |\n",
           name, n, share, se_share, rate, se_rate, per, se_per, all, se_all,
           cand, states);
}

static void move_header(const char *what) {
    printf("\n| %s | turns | share of turns | changed | 2-ply gain a "
           "change | gain a turn, of all turns | candidates | positions "
           "searched |\n|---|---:|---:|---:|---:|---:|---:|---:|\n", what);
}

/* The mean of field f in bin b over the units, with its standard error. */
static double per_game(Table *t, Field *f, int b, double *se) {
    double sum = 0, sq = 0;
    for (long u = 0; u < t->units; u++)
        sum += f(acc_of(t, u, b));
    double mean = sum / (double)t->units;
    for (long u = 0; u < t->units; u++) {
        double d = f(acc_of(t, u, b)) - mean;
        sq += d * d;
    }
    *se = sqrt(sq / (double)(t->units - 1) / (double)t->units);
    return mean;
}

static void self_report(Table *t) {
    double turns = table_turns(t);
    printf("games %ld, turns examined %.0f (%.1f a game)\n", t->units, turns,
           turns / (double)t->units);

    move_header("0-ply gap of the two best plays");
    move_row(t, "one legal play", B_FORCED, B_FORCED + 1);
    move_row(t, "past 0.16 (filter keeps one)", B_WIDE, B_WIDE + 1);
    for (int i = 0; i < GAP_BINS; i++)
        move_row(t, GAP_NAME[i], B_GAP + i, B_GAP + i + 1);
    move_row(t, "all searched (2+ kept)", B_GAP, B_GAP + GAP_BINS);

    /* What searching only the closest turns would catch. */
    double se;
    double all_gain = table_sum(t, f_gain, B_GAP, B_GAP + GAP_BINS);
    double all_states = table_sum(t, f_states, B_GAP, B_GAP + GAP_BINS);
    double all_chg = table_sum(t, f_chg, B_GAP, B_GAP + GAP_BINS);
    printf("\n| search turns with gap below | share of turns | share of "
           "changes | share of 2-ply gain | share of positions |\n"
           "|---|---:|---:|---:|---:|\n");
    for (int i = 0; i < GAP_BINS; i++) {
        double share = table_ratio(t, f_n, B_GAP, B_GAP + i + 1, NULL, 0, 0,
                                   &se);
        double se_c, se_g;
        double chg = table_ratio(t, f_chg, B_GAP, B_GAP + i + 1, f_chg,
                                 B_GAP, B_GAP + GAP_BINS, &se_c);
        double gain = table_ratio(t, f_gain, B_GAP, B_GAP + i + 1, f_gain,
                                  B_GAP, B_GAP + GAP_BINS, &se_g);
        double states =
            table_sum(t, f_states, B_GAP, B_GAP + i + 1) / all_states;
        printf("| %g | %.3f ± %.3f | %.3f ± %.3f | %.3f ± %.3f | %.3f |\n",
               GAP_EDGE[i], share, se, chg, se_c, gain, se_g, states);
    }
    (void)all_gain;
    (void)all_chg;

    printf("\n| 2-ply's pick within this of 0-ply's best | share of "
           "changes | share of 2-ply gain | candidates a searched turn at "
           "this delta |\n|---|---:|---:|---:|\n");
    double searched = table_sum(t, f_n, B_GAP, B_GAP + GAP_BINS);
    for (int d = 0; d < DEF_BINS; d++) {
        double se_c, se_g;
        double chg = table_ratio(t, f_n, B_DEF, B_DEF + d + 1, f_chg, B_GAP,
                                 B_GAP + GAP_BINS, &se_c);
        double gain = table_ratio(t, f_gain, B_DEF, B_DEF + d + 1, f_gain,
                                  B_GAP, B_GAP + GAP_BINS, &se_g);
        printf("| %g | %.3f ± %.3f | %.3f ± %.3f | %.2f |\n", DEF_EDGE[d],
               chg, se_c, gain, se_g,
               table_sum(t, f_cand, B_DEF + d, B_DEF + d + 1) / searched);
    }

    move_header("candidates the filter keeps");
    for (int k = 2; k <= CANDIDATES; k++) {
        char name[16];
        snprintf(name, sizeof name, "%d", k);
        move_row(t, name, B_KEPT + k - 2, B_KEPT + k - 1);
    }

    move_header("board (all turns)");
    for (int b = 0; b < 5; b++)
        move_row(t, BOARD_NAME[b], B_BOARD + b, B_BOARD + b + 1);

    if (table_sum(t, f_n, B_CUBE, B_CUBE + 2) == 0)
        return;
    printf("\n| cube | decisions a game | changed | 2-ply gain a change | "
           "gain a decision | positions searched |\n"
           "|---|---:|---:|---:|---:|---:|\n");
    static const char *const CUBE_NAME[4] = {
        "double, close at 0-ply", "double, not close", "take, close",
        "take, not close"};
    for (int i = 0; i < 4; i++) {
        int b = B_CUBE + i;
        double se_n, se_r, se_p, se_d;
        double n = per_game(t, f_n, b, &se_n);
        double sum_n = table_sum(t, f_n, b, b + 1);
        double rate = table_ratio(t, f_chg, b, b + 1, f_n, b, b + 1, &se_r);
        double per = table_ratio(t, f_gain, b, b + 1, f_chg, b, b + 1, &se_p);
        double dec = table_ratio(t, f_gain, b, b + 1, f_n, b, b + 1, &se_d);
        double states = sum_n > 0 ? table_sum(t, f_states, b, b + 1) / sum_n
                                  : NAN;
        printf("| %s | %.2f ± %.2f | %.3f ± %.3f | %.4f ± %.4f | "
               "%.5f ± %.5f | %.0f |\n",
               CUBE_NAME[i], n, se_n, rate, se_r, per, se_p, dec, se_d,
               states);
    }
}

static int self_main(int argc, char **argv) {
    if (argc != 6 && argc != 7) {
        fprintf(stderr, "usage: ply-agree self <net> <games> <seed> "
                        "<threads> [<every>]\n");
        return 2;
    }
    Net *net = net_load(argv[2], NULL);
    if (net == NULL) {
        fprintf(stderr, "cannot load %s\n", argv[2]);
        return 1;
    }
    long games = atol(argv[3]);
    int threads = atoi(argv[5]);
    if (games < 2 || threads < 1 || (argc == 7 && atol(argv[6]) < 1)) {
        fprintf(stderr, "need 2 or more games and 1 or more threads\n");
        return 2;
    }
    Table tab;
    table_new(&tab, games);
    Self self = {.net = net,
                 .games = games,
                 .every = argc == 7 ? atol(argv[6]) : 1,
                 .seed = strtoull(argv[4], NULL, 10),
                 .t = &tab,
                 .start = now()};
    self.last = self.start;
    pthread_mutex_init(&self.lock, NULL);
    pthread_t *th = must(malloc((size_t)threads * sizeof *th));
    for (int i = 0; i < threads; i++)
        pthread_create(&th[i], NULL, self_worker, &self);
    for (int i = 0; i < threads; i++)
        pthread_join(th[i], NULL);
    printf("ply-agree self %s: %s, %ld games, seed %s, every %ld turn(s), "
           "%.0f s\n", argv[2], rules_name(net->rules), games, argv[4],
           self.every, now() - self.start);
    self_report(&tab);
    free(th);
    net_free(net);
    return 0;
}

/* ---- bench ---- */

typedef struct {
    const char *name;
    int b0, b1;
} Row;

/* One record's decisions, as a details file gives them. */
typedef struct {
    char move[64], dbl[64], take[64];
    double move_loss, dbl_loss, take_loss;
    int miss;
    bool has_take;
} Choice;

/* Reads a details file of score's for n records, of the types in type:
 * false unless every record has its line. */
static bool read_details(const char *path, Choice *c, long n,
                         const char *type_of) {
    FILE *f = fopen(path, "r");
    if (f == NULL) {
        perror(path);
        return false;
    }
    char line[256], type[16], choice[64];
    long i;
    double loss;
    int best, miss;
    while (fgets(line, sizeof line, f) != NULL) {
        if (sscanf(line, "%ld %15s %63s %lf %d %d", &i, type, choice, &loss,
                   &best, &miss) != 6 ||
            i < 0 || i >= n) {
            fprintf(stderr, "%s: bad line: %s", path, line);
            fclose(f);
            return false;
        }
        if (strcmp(type, "move") == 0) {
            snprintf(c[i].move, sizeof c[i].move, "%s", choice);
            c[i].move_loss = loss;
            c[i].miss = miss;
        } else if (strcmp(type, "double") == 0) {
            snprintf(c[i].dbl, sizeof c[i].dbl, "%s", choice);
            c[i].dbl_loss = loss;
        } else {
            snprintf(c[i].take, sizeof c[i].take, "%s", choice);
            c[i].take_loss = loss;
            c[i].has_take = true;
        }
    }
    fclose(f);
    for (long r = 0; r < n; r++)
        if ((type_of[r] == BENCH_MOVE ? c[r].move : c[r].dbl)[0] == '\0') {
            fprintf(stderr, "%s: no line for record %ld\n", path, r);
            return false;
        }
    return true;
}

static int bench_main(int argc, char **argv) {
    if (argc != 6) {
        fprintf(stderr, "usage: ply-agree bench <net> <bench> <details 0> "
                        "<details 2>\n");
        return 2;
    }
    Net *net = net_load(argv[2], NULL);
    if (net == NULL) {
        fprintf(stderr, "cannot load %s\n", argv[2]);
        return 1;
    }
    FILE *f = fopen(argv[3], "r");
    if (f == NULL) {
        perror(argv[3]);
        return 1;
    }
    char err[1200];
    BenchReader rd;
    bench_reader_init(&rd, f);
    BenchHeader h;
    if (!bench_read_header(&rd, &h, err, sizeof err)) {
        fprintf(stderr, "%s: %s\n", argv[3], err);
        return 1;
    }
    if (h.rules != net->rules) {
        fprintf(stderr, "the net is %s, the benchmark %s\n",
                rules_name(net->rules), rules_name(h.rules));
        return 1;
    }

    /* Each record's bins and its weight. */
    long cap = 1024, n = 0;
    int *move_bin = must(malloc((size_t)cap * sizeof *move_bin));
    int *kept_of = must(malloc((size_t)cap * sizeof *kept_of));
    int *board = must(malloc((size_t)cap * sizeof *board));
    long *weight = must(malloc((size_t)cap * sizeof *weight));
    char *type = must(malloc((size_t)cap));
    Search *search = search_new(net);
    GameState *plays = must(aligned_alloc(32, ROLL_PLAYS_MAX * sizeof *plays));
    float *values = must(malloc(ROLL_PLAYS_MAX * sizeof *values));
    BenchRecord *rec = bench_record_new();
    int got;
    while ((got = bench_read_record(&rd, &h, rec, err, sizeof err)) == 1) {
        if (n == cap) {
            cap *= 2;
            move_bin = must(realloc(move_bin, (size_t)cap * sizeof *move_bin));
            kept_of = must(realloc(kept_of, (size_t)cap * sizeof *kept_of));
            board = must(realloc(board, (size_t)cap * sizeof *board));
            weight = must(realloc(weight, (size_t)cap * sizeof *weight));
            type = must(realloc(type, (size_t)cap));
        }
        type[n] = (char)rec->type;
        weight[n] = rec->weight;
        board[n] = board_of(&rec->state);
        move_bin[n] = kept_of[n] = -1;
        if (rec->type == BENCH_MOVE) {
            int roll = roll_index(rec->dice[0], rec->dice[1]);
            int count = search_rank(search, &rec->state, roll, plays, values);
            int kept = search_filter(values, count, CANDIDATES, DELTA);
            kept_of[n] = kept;
            move_bin[n] = count == 1 ? B_FORCED
                          : kept == 1
                              ? B_WIDE
                              : B_GAP + gap_bin((double)values[0] -
                                                (double)values[1]);
        }
        n++;
    }
    if (got < 0) {
        fprintf(stderr, "%s: %s\n", argv[3], err);
        return 1;
    }
    fclose(f);

    Choice *c0 = must(calloc((size_t)n, sizeof *c0));
    Choice *c2 = must(calloc((size_t)n, sizeof *c2));
    if (!read_details(argv[4], c0, n, type) ||
        !read_details(argv[5], c2, n, type))
        return 1;

    /* The units: games by the provenance, else records. */
    char games_path[4096];
    snprintf(games_path, sizeof games_path, "%s.games", argv[3]);
    FILE *gf = fopen(games_path, "r");
    long lines = 0, lcap = 4096, units = 0;
    long *lrec = must(malloc((size_t)lcap * sizeof *lrec));
    long *lunit = must(malloc((size_t)lcap * sizeof *lunit));
    if (gf != NULL) {
        long r, g;
        while (fscanf(gf, "%ld %ld", &r, &g) == 2) {
            if (r < 0 || r >= n || g < 0) {
                fprintf(stderr, "%s: bad line\n", games_path);
                return 1;
            }
            if (lines == lcap) {
                lcap *= 2;
                lrec = must(realloc(lrec, (size_t)lcap * sizeof *lrec));
                lunit = must(realloc(lunit, (size_t)lcap * sizeof *lunit));
            }
            lrec[lines] = r;
            lunit[lines++] = g;
            if (g + 1 > units)
                units = g + 1;
        }
        fclose(gf);
    } else {
        for (long r = 0; r < n; r++)
            for (long w = 0; w < weight[r]; w++) {
                if (lines == lcap) {
                    lcap *= 2;
                    lrec = must(realloc(lrec, (size_t)lcap * sizeof *lrec));
                    lunit = must(realloc(lunit, (size_t)lcap * sizeof *lunit));
                }
                lrec[lines] = r;
                lunit[lines++] = r;
            }
        units = n;
    }

    Table tab;
    table_new(&tab, units);
    for (long l = 0; l < lines; l++) {
        long r = lrec[l], u = lunit[l];
        if (type[r] == BENCH_MOVE) {
            tab.turns[u]++;
            bool chg = strcmp(c0[r].move, c2[r].move) != 0;
            bool hit = !c0[r].miss && !c2[r].miss;
            double gain = c0[r].move_loss - c2[r].move_loss;
            Acc one = {.n = 1,
                       .chg = chg,
                       .gain = gain,
                       .cand = kept_of[r],
                       .hit = hit,
                       .hit_chg = hit && chg,
                       .hit_gain = hit ? gain : 0,
                       .miss0 = c0[r].miss,
                       .miss2 = c2[r].miss};
            acc_add(acc_of(&tab, u, move_bin[r]), &one);
            if (kept_of[r] >= 2)
                acc_add(acc_of(&tab, u, B_KEPT + kept_of[r] - 2), &one);
            acc_add(acc_of(&tab, u, B_BOARD + board[r]), &one);
        } else {
            Acc d = {.n = 1,
                     .chg = strcmp(c0[r].dbl, c2[r].dbl) != 0,
                     .gain = c0[r].dbl_loss - c2[r].dbl_loss};
            acc_add(acc_of(&tab, u, B_CUBE), &d);
            if (c0[r].has_take && c2[r].has_take) {
                Acc k = {.n = 1,
                         .chg = strcmp(c0[r].take, c2[r].take) != 0,
                         .gain = c0[r].take_loss - c2[r].take_loss};
                acc_add(acc_of(&tab, u, B_TAKE), &k);
            }
        }
    }

    printf("ply-agree bench %s on %s: %ld records, %ld units (%s)\n",
           argv[2], argv[3], n, units, gf != NULL ? "games" : "records");
    printf("\n| move decisions | decisions | changed | rollout gain a "
           "decision | neither missed | changed | rollout gain a decision "
           "| gain a change | misses 0 / 2 |\n"
           "|---|---:|---:|---:|---:|---:|---:|---:|---:|\n");
    Row rows[3 + GAP_BINS + CANDIDATES - 1 + 5];
    int nr = 0;
    rows[nr++] = (Row){"all", B_FORCED, B_GAP + GAP_BINS};
    rows[nr++] = (Row){"one legal play", B_FORCED, B_FORCED + 1};
    rows[nr++] = (Row){"gap past 0.16", B_WIDE, B_WIDE + 1};
    char names[GAP_BINS + CANDIDATES][32];
    for (int i = 0; i < GAP_BINS; i++) {
        snprintf(names[i], sizeof names[i], "gap %s", GAP_NAME[i]);
        rows[nr++] = (Row){names[i], B_GAP + i, B_GAP + i + 1};
    }
    for (int k = 2; k <= CANDIDATES; k++) {
        snprintf(names[GAP_BINS + k - 2], 32, "kept %d", k);
        rows[nr++] = (Row){names[GAP_BINS + k - 2],
                                       B_KEPT + k - 2, B_KEPT + k - 1};
    }
    for (int b = 0; b < 5; b++)
        rows[nr++] = (Row){BOARD_NAME[b], B_BOARD + b,
                                       B_BOARD + b + 1};
    for (int i = 0; i < nr; i++) {
        int b0 = rows[i].b0, b1 = rows[i].b1;
        double se_r, se_g, se_hr, se_hg, se_pc;
        double dn = table_sum(&tab, f_n, b0, b1);
        if (dn == 0)
            continue;
        double rate = table_ratio(&tab, f_chg, b0, b1, f_n, b0, b1, &se_r);
        double gain = table_ratio(&tab, f_gain, b0, b1, f_n, b0, b1, &se_g);
        double hn = table_sum(&tab, f_hit, b0, b1);
        double hrate =
            table_ratio(&tab, f_hit_chg, b0, b1, f_hit, b0, b1, &se_hr);
        double hgain =
            table_ratio(&tab, f_hit_gain, b0, b1, f_hit, b0, b1, &se_hg);
        double pc =
            table_ratio(&tab, f_hit_gain, b0, b1, f_hit_chg, b0, b1, &se_pc);
        double m0 = 0, m2 = 0;
        for (long u = 0; u < units; u++)
            for (int b = b0; b < b1; b++) {
                m0 += acc_of(&tab, u, b)->miss0;
                m2 += acc_of(&tab, u, b)->miss2;
            }
        printf("| %s | %.0f | %.3f ± %.3f | %.5f ± %.5f | %.0f | "
               "%.3f ± %.3f | %.5f ± %.5f | %.4f ± %.4f | %.0f / %.0f |\n",
               rows[i].name, dn, rate, se_r, gain, se_g, hn, hrate, se_hr,
               hgain, se_hg, pc, se_pc, m0, m2);
    }
    printf("\n| move decisions with gap below | share of decisions | share "
           "of changes | share of rollout gain |\n|---|---:|---:|---:|\n");
    for (int i = 0; i < GAP_BINS; i++) {
        double se_n, se_c, se_g;
        double share = table_ratio(&tab, f_n, B_FORCED, B_GAP + i + 1, f_n,
                                   B_FORCED, B_GAP + GAP_BINS, &se_n);
        /* Forced and wide decisions never change, so the gap bins below
         * the edge hold every change and gain below it. */
        double chg = table_ratio(&tab, f_chg, B_GAP, B_GAP + i + 1, f_chg,
                                 B_FORCED, B_GAP + GAP_BINS, &se_c);
        double gain = table_ratio(&tab, f_gain, B_GAP, B_GAP + i + 1, f_gain,
                                  B_FORCED, B_GAP + GAP_BINS, &se_g);
        printf("| %g | %.3f ± %.3f | %.3f ± %.3f | %.3f ± %.3f |\n",
               GAP_EDGE[i], share, se_n, chg, se_c, gain, se_g);
    }
    if (table_sum(&tab, f_n, B_CUBE, B_CUBE + 1) > 0) {
        printf("\n| cube | decisions | changed | rollout gain a decision | "
               "gain a change |\n|---|---:|---:|---:|---:|\n");
        for (int i = 0; i < 2; i++) {
            int b = i == 0 ? B_CUBE : B_TAKE;
            double se_r, se_g, se_pc;
            double dn = table_sum(&tab, f_n, b, b + 1);
            double rate = table_ratio(&tab, f_chg, b, b + 1, f_n, b, b + 1,
                                      &se_r);
            double gain = table_ratio(&tab, f_gain, b, b + 1, f_n, b, b + 1,
                                      &se_g);
            double pc = table_ratio(&tab, f_gain, b, b + 1, f_chg, b, b + 1,
                                    &se_pc);
            printf("| %s | %.0f | %.3f ± %.3f | %.5f ± %.5f | "
                   "%.4f ± %.4f |\n",
                   i == 0 ? "double" : "take", dn, rate, se_r, gain, se_g,
                   pc, se_pc);
        }
    }
    (void)f_states;
    bench_record_free(rec);
    free(values);
    free(plays);
    search_free(search);
    net_free(net);
    return 0;
}

int main(int argc, char **argv) {
    setvbuf(stdout, NULL, _IOLBF, 0);
    if (argc >= 2 && strcmp(argv[1], "self") == 0)
        return self_main(argc, argv);
    if (argc >= 2 && strcmp(argv[1], "bench") == 0)
        return bench_main(argc, argv);
    fprintf(stderr, "usage: ply-agree self <net> <games> <seed> <threads> "
                    "[<every>]\n"
                    "       ply-agree bench <net> <bench> <details 0> "
                    "<details 2>\n");
    return 2;
}
