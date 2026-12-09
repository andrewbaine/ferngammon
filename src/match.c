#include "match.h"

#include <errno.h>
#include <limits.h>
#include <math.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "gnubg.h"
#include "pubeval.h"
#include "rng.h"

/* Sums over pairs, from which a result follows. */
typedef struct {
    long pairs, wins, points;
    double sum, sq;
    double adj_sum, adj_sq, luck_sum, luck_sq; /* with a reference */
    long ends[2][MATCH_ENDS], end_points[2][MATCH_ENDS], cubed_points;
} Tally;

/* One game's outcome: a's points, signed, how it ended, whether the
 * cube was turned, and a's luck by the reference. */
typedef struct {
    int points;
    double luck;
    signed char end;
    bool cubed;
} Outcome;

/* A pair's two games, from a's side. */
static void tally_add(Tally *t, const Outcome game[2]) {
    int pair = game[0].points + game[1].points;
    t->pairs++;
    t->points += pair;
    t->sum += pair;
    t->sq += (double)pair * pair;
    double luck = game[0].luck + game[1].luck, adj = pair - luck;
    t->adj_sum += adj;
    t->adj_sq += adj * adj;
    t->luck_sum += luck;
    t->luck_sq += luck * luck;
    for (int i = 0; i < 2; i++) {
        const Outcome *o = &game[i];
        int by = o->points < 0;
        t->wins += !by;
        t->ends[by][o->end]++;
        t->end_points[by][o->end] += abs(o->points);
        t->cubed_points += o->cubed ? o->points : 0;
    }
}

/* The standard error of a game's mean, from the sum and sum of squares
 * of n pairs' totals. A pair is two games, so a game's mean has half the
 * pair's. */
static double pair_se(double sum, double sq, long pairs) {
    if (pairs < 2)
        return 0;
    double n = (double)pairs, mean = sum / n;
    double var = (sq - n * mean * mean) / (n - 1);
    return sqrt(var > 0 ? var : 0) / sqrt(n) / 2;
}

static MatchResult tally_result(const Tally *t, bool adjusted) {
    MatchResult r = {.games = t->pairs * 2, .wins = t->wins,
                     .points = t->points, .cubed_points = t->cubed_points};
    memcpy(r.ends, t->ends, sizeof r.ends);
    memcpy(r.end_points, t->end_points, sizeof r.end_points);
    r.se = pair_se(t->sum, t->sq, t->pairs);
    if (adjusted && t->pairs > 0) {
        double games = (double)r.games;
        r.adjusted = true;
        r.adjusted_ppg = t->adj_sum / games;
        r.adjusted_se = pair_se(t->adj_sum, t->adj_sq, t->pairs);
        r.luck = t->luck_sum / games;
        r.luck_se = pair_se(t->luck_sum, t->luck_sq, t->pairs);
    }
    return r;
}

typedef struct {
    const Engine *engine[2]; /* a, b */
    const Bearoff *bearoff;
    const Net *reference; /* or NULL */
    Rules rules;
    long pairs;
    uint64_t seed;
    const StopFlag *stop;
    atomic_long next; /* the next pair to play */
    atomic_int failed; /* a side failed: every worker stops */
    pthread_mutex_t lock;
    char *err;        /* the first failure's reason */
    size_t err_size;
    Outcome *games;   /* [pairs * 2]: each game, from a's side */
    long every;       /* pairs between reports, with report */
    MatchReport *report;
    void *ctx;
    Tally so_far;     /* the pairs finished, under lock, with report */
} Match;

/* One thread's instance of an engine. */
typedef struct {
    const Engine *engine;
    NetPlayer *net;
    GnubgPlayer *gnubg;
    PuretdPlayer *puretd;
} Side;

static void match_fail(Match *m, const char *why) {
    pthread_mutex_lock(&m->lock);
    if (!atomic_load(&m->failed) && m->err != NULL)
        snprintf(m->err, m->err_size, "%s", why);
    atomic_store(&m->failed, 1);
    pthread_mutex_unlock(&m->lock);
}

/* Counts pair k in the running tally, and reports at every every pairs
 * but the last. The report is made under the lock, so that reports come one
 * at a time and in order. */
static void match_finished(Match *m, long k) {
    pthread_mutex_lock(&m->lock);
    tally_add(&m->so_far, &m->games[2 * k]);
    if (m->so_far.pairs % m->every == 0 && m->so_far.pairs < m->pairs &&
        !atomic_load(&m->failed)) {
        MatchResult r = tally_result(&m->so_far, m->reference != NULL);
        m->report(&r, m->ctx);
    }
    pthread_mutex_unlock(&m->lock);
}

static bool side_start(Match *m, const Engine *en, Side *s) {
    char why[512];
    *s = (Side){.engine = en};
    switch (en->kind) {
    case ENGINE_NET:
        s->net = net_player_new(en->net);
        net_player_use_bearoff(s->net, m->bearoff);
        return true;
    case ENGINE_GNUBG:
        s->gnubg = gnubg_player_new(en->path, en->plies, m->rules, why,
                                    sizeof why);
        if (s->gnubg == NULL)
            match_fail(m, why);
        return s->gnubg != NULL;
    case ENGINE_PURETD:
        s->puretd = puretd_player_new(en->puretd, m->rules);
        return true;
    case ENGINE_PUBEVAL:
        return true;
    }
    return false;
}

static Player side_player(Side *s) {
    switch (s->engine->kind) {
    case ENGINE_NET:
        return net_player(s->net);
    case ENGINE_GNUBG:
        return gnubg_player(s->gnubg);
    case ENGINE_PURETD:
        return puretd_player(s->puretd);
    case ENGINE_PUBEVAL:
        break;
    }
    return pubeval_player();
}

/* Why the side has failed, or NULL. */
static const char *side_error(const Side *s) {
    return s->gnubg != NULL ? gnubg_player_error(s->gnubg) : NULL;
}

static void side_stop(Side *s) {
    if (s->net != NULL)
        net_player_free(s->net);
    gnubg_player_free(s->gnubg);
    puretd_player_free(s->puretd);
}

/* One thread's luck of a game by the reference, from a's side. */
typedef struct {
    const Net *net;
    const Bearoff *bearoff;
    Expansion *e;
    float *values; /* [PLAYS_MAX] */
    int side;      /* a's seat in this game */
    double luck;
} Luck;

/* The luck of the roll about to be played: the reference's value of its
 * best play less the mean of that over the 21 rolls, times the cube, as
 * PureTD's bgc_play_game_vr has it. The opening roll is not counted: it
 * is never a double, so it has another mean, and PureTD leaves it out. */
static void luck_watch(const Game *g, void *ctx) {
    Luck *l = ctx;
    if (g->plies == 0)
        return;
    expand(&g->state, l->e);
    net_values_exact(l->net, l->bearoff, l->e->states, l->e->nstates,
                     l->values);
    float mean = net_backup(l->e, l->values);
    int roll = roll_index(g->dice[0], g->dice[1]);
    int best = net_best_play(l->e, l->values, roll);
    float top = -l->values[roll_state_index(l->e, roll, best)];
    double luck = ((double)top - (double)mean) *
                  (double)(1 << g->state.cube_turns);
    l->luck += g->state.turn == l->side ? luck : -luck;
}

static void *match_worker(void *arg) {
    Match *m = arg;
    Side sides[2] = {{0}};
    bool ok = side_start(m, m->engine[0], &sides[0]);
    ok = ok && side_start(m, m->engine[1], &sides[1]);
    Expansion *e = expansion_new();
    Luck luck = {.net = m->reference, .bearoff = m->bearoff};
    if (m->reference != NULL) {
        luck.e = expansion_new();
        luck.values = malloc(PLAYS_MAX * sizeof *luck.values);
        if (luck.values == NULL) {
            match_fail(m, "cannot allocate the reference's values");
            ok = false;
        }
    }

    while (ok && !stop_requested(m->stop) && !atomic_load(&m->failed)) {
        long k = atomic_fetch_add(&m->next, 1);
        if (k >= m->pairs)
            break;
        for (int side = 0; side < 2; side++) {
            Player players[2];
            players[side] = side_player(&sides[0]);
            players[!side] = side_player(&sides[1]);
            Rng rng = rng_seed(m->seed + 0x9e3779b97f4a7c15ULL * (uint64_t)k);
            Game g;
            game_new(&g, &rng, m->rules);
            luck.side = side;
            luck.luck = 0;
            int p = game_run_watch(&g, &rng, players, e, m->stop,
                                   m->reference != NULL ? luck_watch : NULL,
                                   &luck);
            const char *why = side_error(&sides[0]);
            why = why != NULL ? why : side_error(&sides[1]);
            if (why != NULL) {
                match_fail(m, why);
                ok = false;
            }
            if (p == 0 || !ok)
                break;
            /* A drop leaves the game unfinished on the board. */
            int kind = state_win_value(&g.state);
            m->games[2 * k + side] = (Outcome){
                .points = g.winner == side ? p : -p,
                .luck = luck.luck,
                .end = (signed char)(kind == 0 ? MATCH_DROP : kind),
                .cubed = g.state.cube_turns > 0};
            if (side == 1 && m->report != NULL)
                match_finished(m, k);
        }
    }
    expansion_free(e);
    if (luck.e != NULL)
        expansion_free(luck.e);
    free(luck.values);
    side_stop(&sides[0]);
    side_stop(&sides[1]);
    return NULL;
}

const char *match_check(long pairs, int threads) {
    if (pairs < 1 || pairs > LONG_MAX / (2 * (3 << CUBE_TURNS_MAX)) ||
        (uintmax_t)pairs > PTRDIFF_MAX / (2 * sizeof(int)))
        return "match game count is out of range";
    if (threads < 1 || threads > 1024)
        return "match threads is 1..1024";
    return NULL;
}

MatchResult match_play(const Net *a, const Net *b, Rules rules, long pairs,
                       uint64_t seed, int threads) {
    return match_play_stop(a, b, rules, pairs, seed, threads, NULL, NULL);
}

MatchResult match_play_stop(const Net *a, const Net *b, Rules rules,
                            long pairs, uint64_t seed, int threads,
                            const Bearoff *bearoff, const StopFlag *stop) {
    Engine ea = {.kind = ENGINE_NET, .net = a};
    Engine eb = {.kind = ENGINE_NET, .net = b};
    return match_engines(&ea, &eb, rules, pairs, seed, threads, bearoff,
                         NULL, stop, 0, NULL, NULL, NULL, 0);
}

MatchResult match_engines(const Engine *a, const Engine *b, Rules rules,
                          long pairs, uint64_t seed, int threads,
                          const Bearoff *bearoff, const Net *reference,
                          const StopFlag *stop, long every,
                          MatchReport *report, void *ctx, char *err,
                          size_t size) {
    if (stop_requested(stop)) {
        errno = EINTR;
        return (MatchResult){0};
    }
    if (match_check(pairs, threads) != NULL) {
        errno = EINVAL;
        return (MatchResult){0};
    }
    Match m = {.engine = {a, b}, .bearoff = bearoff,
               .reference = reference, .rules = rules,
               .pairs = pairs, .seed = seed, .stop = stop, .err = err,
               .err_size = size, .every = every,
               .report = every > 0 ? report : NULL, .ctx = ctx};
    atomic_init(&m.next, 0);
    atomic_init(&m.failed, 0);
    m.games = malloc((size_t)pairs * 2 * sizeof *m.games);
    if (m.games == NULL)
        return (MatchResult){0};
    pthread_mutex_init(&m.lock, NULL);

    if (threads > pairs)
        threads = pairs > 0 ? (int)pairs : 1;
    pthread_t *workers = malloc((size_t)threads * sizeof *workers);
    if (workers == NULL) {
        free(m.games);
        pthread_mutex_destroy(&m.lock);
        return (MatchResult){0};
    }
    /* The caller plays too; a thread that cannot start leaves it more. */
    int started = 0;
    for (int i = 1; i < threads; i++)
        if (pthread_create(&workers[started], NULL, match_worker, &m) == 0)
            started++;
    match_worker(&m);
    for (int i = 0; i < started; i++)
        pthread_join(workers[i], NULL);
    free(workers);
    pthread_mutex_destroy(&m.lock);
    bool failed = atomic_load(&m.failed);
    if (stop_requested(stop) || failed) {
        free(m.games);
        /* A stop may have cut a side off mid-answer: it is still a stop. */
        errno = stop_requested(stop) ? EINTR : EIO;
        return (MatchResult){0};
    }

    /* Summed in order, so the thread count cannot change the result. */
    Tally t = {0};
    for (long k = 0; k < pairs; k++)
        tally_add(&t, &m.games[2 * k]);
    MatchResult r = tally_result(&t, reference != NULL);
    free(m.games);
    return r;
}
