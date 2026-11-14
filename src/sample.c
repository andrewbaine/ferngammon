#include "sample.h"

#include <pthread.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "game.h"
#include "log.h"
#include "rng.h"
#include "search.h"

enum { KEY_MAX = 32 }; /* "m <id> <cube> <dice>" and its terminator */

/* A decision kept in one game: its leading fields, and the rest of its
 * record after the weight. */
typedef struct {
    char key[KEY_MAX];
    char *tail;
} Kept;

/* What one game left. */
typedef struct {
    Kept *kept;
    int nkept, cap;
    long plies, cube_met, cube_kept, move_met, move_kept;
} GameLog;

typedef struct {
    const SampleSettings *set;
    atomic_long next; /* the next game to play */
    atomic_long done;
    GameLog *logs;    /* [games] */
    double start, last; /* the last progress line, which the caller writes */
    pthread_t caller;
} Sampler;

static double now(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)t.tv_sec + (double)t.tv_nsec * 1e-9;
}

static void *must(void *p) {
    if (p == NULL) {
        log_line(stderr, "out of memory");
        abort();
    }
    return p;
}

static void keep(GameLog *log, const char *key, const char *tail) {
    if (log->nkept == log->cap) {
        log->cap = log->cap ? 2 * log->cap : 16;
        log->kept =
            must(realloc(log->kept, (size_t)log->cap * sizeof *log->kept));
    }
    Kept *k = &log->kept[log->nkept++];
    snprintf(k->key, sizeof k->key, "%s", key);
    k->tail = must(strdup(tail));
}

/* The state a record of t rebuilds: the level of the cube gone, and with
 * it any limit the level put on doubling. */
static GameState canonical(const GameState *t, bool can_double) {
    GameState c = *t;
    c.cube_turns = 0;
    c.can_double = can_double;
    return c;
}

static const char *const ACTION_NAMES[] = {"nd", "dt", "dp"};

/* Plays game g, noting what it meets. */
static void play_game(const SampleSettings *set, Search *search, long g,
                      GameLog *log, GameState *plays, float *values) {
    const Net *net = set->net;
    Rng rng = rng_seed(bench_mix(set->seed, (uint64_t)g));
    Game game;
    game_new(&game, &rng, net->rules);
    char key[KEY_MAX], *tail = must(malloc(ROLL_PLAYS_MAX * 16 + 64));

    for (;;) {
        log->plies++;
        GameState *t = &game.state;

        /* The cube, judged and decided on the state a record rebuilds, so
         * that the record depends on nothing else. It differs from the
         * game's only in the cube's level, which the net does not see. */
        if (rules_has_cube(net->rules) && t->can_double) {
            log->cube_met++;
            GameState c = canonical(t, true);
            float nd, dt, value;
            search_cube(search, &c, 1, &nd, &dt);
            float offered = dt < 1 ? dt : 1;
            bool close = (offered > nd ? offered - nd : nd - offered) <=
                             set->cube_delta ||
                         (dt > 1 ? dt - 1 : 1 - dt) <= set->cube_delta;
            if (set->ply > 1)
                search_cube(search, &c, set->ply, &nd, &dt);
            CubeAction action = cube_action(nd, dt, &value);
            if (close) {
                log->cube_kept++;
                bench_decision_text(BENCH_CUBE, &c, NULL, key, sizeof key);
                keep(log, key, ACTION_NAMES[action == CUBE_HOLD    ? BENCH_ND
                                            : action == CUBE_TAKEN ? BENCH_DT
                                                                   : BENCH_DP]);
            }
            if (action == CUBE_DROPPED)
                break;
            if (action == CUBE_TAKEN)
                game_double(&game);
        }

        /* The move. */
        int roll = roll_index(game.dice[0], game.dice[1]);
        int count = search_rank(search, t, roll, plays, values);
        GameState c = canonical(t, false);
        if (count > 1) {
            log->move_met++;
            /* The record is of the rebuilt state, whose successors differ
             * from the game's only in the cube's level. The net does not
             * see it and IDs do not hold it, so the game's ranking is the
             * record's. */
            int kept = search_filter(values, count, set->candidates,
                                     set->delta);
            if (kept >= 2) {
                log->move_kept++;
                bench_decision_text(BENCH_MOVE, &c, game.dice, key, sizeof key);
                int n = snprintf(tail, 32, "%d", count);
                for (int i = 0; i < kept; i++) {
                    tail[n++] = ' ';
                    state_to_id(&plays[i], tail + n);
                    n += STATE_ID_LEN;
                }
                tail[n] = '\0';
                keep(log, key, tail);
            }
        }
        int best = 0;
        if (count > 1 && set->ply > 0) {
            float v;
            int play = search_filter(values, count, set->play_candidates,
                                     set->play_delta);
            best = search_best(search, plays, play, set->ply, &v);
        }
        if (game_play(&game, &plays[best]) > 0)
            break;
        game.dice[0] = rng_die(&rng);
        game.dice[1] = rng_die(&rng);
    }
    free(tail);
}

static void *sample_worker(void *arg) {
    Sampler *s = arg;
    const SampleSettings *set = s->set;
    Search *search = search_new(set->net);
    GameState *plays = must(aligned_alloc(32, ROLL_PLAYS_MAX * sizeof *plays));
    float *values = must(malloc(ROLL_PLAYS_MAX * sizeof *values));
    bool reporter = pthread_equal(pthread_self(), s->caller);

    for (;;) {
        long g = atomic_fetch_add(&s->next, 1);
        if (g >= set->games)
            break;
        play_game(set, search, g, &s->logs[g], plays, values);
        long done = atomic_fetch_add(&s->done, 1) + 1;
        double t = now();
        if (set->progress && reporter && t - s->last >= 30) {
            s->last = t;
            double secs = t - s->start;
            log_line(stdout, "sample: %ld of %ld games, %.1f s a game, "
                     "%.0f s to go", done, set->games,
                     secs / (double)done,
                     secs / (double)done * (double)(set->games - done));
        }
    }
    search_free(search);
    free(plays);
    free(values);
    return NULL;
}

/* The records, in the order first met, with repeats merged. */
typedef struct {
    char key[KEY_MAX];
    const char *tail;
    long weight;
} Merged;

static uint64_t hash_key(const char *key) {
    return bench_fnv1a(BENCH_FNV_OFFSET, key, strlen(key));
}

bool sample_run(const SampleSettings *set, BenchHeader *h, FILE *out,
                FILE *games, char *err, size_t size) {
    Sampler s = {.set = set, .start = now(), .caller = pthread_self()};
    s.last = s.start;
    atomic_init(&s.next, 0);
    atomic_init(&s.done, 0);
    s.logs = must(calloc((size_t)set->games, sizeof *s.logs));

    int threads = set->threads;
    if (threads > set->games)
        threads = (int)set->games;
    if (threads < 1)
        threads = 1;
    pthread_t *workers = must(malloc((size_t)threads * sizeof *workers));
    int started = 0;
    for (int i = 1; i < threads; i++)
        if (pthread_create(&workers[started], NULL, sample_worker, &s) == 0)
            started++;
    sample_worker(&s);
    for (int i = 0; i < started; i++)
        pthread_join(workers[i], NULL);
    free(workers);

    /* Merged in order of game, then ply. */
    long kept = 0;
    for (long g = 0; g < set->games; g++)
        kept += s.logs[g].nkept;
    size_t slots = 64;
    while (slots < 2 * (size_t)kept + 2)
        slots *= 2;
    long *table = must(malloc(slots * sizeof *table));
    for (size_t i = 0; i < slots; i++)
        table[i] = -1;
    Merged *recs = must(malloc(((size_t)kept + 1) * sizeof *recs));
    long nrecs = 0;
    h->plies = h->cube_met = h->cube_kept = h->move_met = h->move_kept = 0;
    for (long g = 0; g < set->games; g++) {
        GameLog *log = &s.logs[g];
        h->plies += log->plies;
        h->cube_met += log->cube_met;
        h->cube_kept += log->cube_kept;
        h->move_met += log->move_met;
        h->move_kept += log->move_kept;
        for (int i = 0; i < log->nkept; i++) {
            Kept *k = &log->kept[i];
            size_t at = (size_t)hash_key(k->key) & (slots - 1);
            while (table[at] >= 0 && strcmp(recs[table[at]].key, k->key) != 0)
                at = (at + 1) & (slots - 1);
            if (table[at] < 0) {
                table[at] = nrecs;
                Merged *m = &recs[nrecs++];
                memcpy(m->key, k->key, sizeof m->key);
                m->tail = k->tail;
                m->weight = 0;
            }
            recs[table[at]].weight++;
            fprintf(games, "%ld %ld\n", table[at], g);
        }
    }

    bool ok = nrecs > 0;
    if (!ok) {
        snprintf(err, size, "no decision was close enough to keep in %ld "
                 "games; play more, or widen the deltas", set->games);
    } else {
        h->rolled = false;
        h->ply = set->ply;
        h->play_candidates = set->play_candidates;
        h->play_delta = set->play_delta;
        h->candidates = set->candidates;
        h->delta = set->delta;
        h->cube_delta = set->cube_delta;
        h->sample_seed = set->seed;
        h->games = set->games;
        h->records = nrecs;
        bench_write_header(out, h);
        for (long i = 0; i < nrecs; i++) {
            /* "c <id> <cube>" or "m <id> <cube> <dice>", the weight, the
             * rest. */
            fprintf(out, "%s %ld %s\n", recs[i].key, recs[i].weight,
                    recs[i].tail);
        }
    }

    for (long g = 0; g < set->games; g++) {
        for (int i = 0; i < s.logs[g].nkept; i++)
            free(s.logs[g].kept[i].tail);
        free(s.logs[g].kept);
    }
    free(s.logs);
    free(table);
    free(recs);
    return ok;
}
