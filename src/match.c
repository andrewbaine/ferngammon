#include "match.h"

#include <errno.h>
#include <limits.h>
#include <math.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdlib.h>

#include "rng.h"

typedef struct {
    const Net *a, *b;
    const Bearoff *bearoff;
    Rules rules;
    long pairs;
    uint64_t seed;
    const StopFlag *stop;
    atomic_long next; /* the next pair to play */
    int *points;      /* [pairs * 2]: a's points in each game, signed */
} Match;

static void *match_worker(void *arg) {
    Match *m = arg;
    NetPlayer *a = net_player_new(m->a), *b = net_player_new(m->b);
    net_player_use_bearoff(a, m->bearoff);
    net_player_use_bearoff(b, m->bearoff);
    Expansion *e = expansion_new();

    while (!stop_requested(m->stop)) {
        long k = atomic_fetch_add(&m->next, 1);
        if (k >= m->pairs)
            break;
        for (int side = 0; side < 2; side++) {
            Player players[2];
            players[side] = net_player(a);
            players[!side] = net_player(b);
            Rng rng = rng_seed(m->seed + 0x9e3779b97f4a7c15ULL * (uint64_t)k);
            Game g;
            game_new(&g, &rng, m->rules);
            int p = game_run_stop(&g, &rng, players, e, m->stop);
            if (p == 0)
                break;
            m->points[2 * k + side] = g.winner == side ? p : -p;
        }
    }
    expansion_free(e);
    net_player_free(a);
    net_player_free(b);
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
    if (stop_requested(stop)) {
        errno = EINTR;
        return (MatchResult){0};
    }
    if (match_check(pairs, threads) != NULL) {
        errno = EINVAL;
        return (MatchResult){0};
    }
    Match m = {.a = a, .b = b, .bearoff = bearoff, .rules = rules,
               .pairs = pairs, .seed = seed, .stop = stop};
    atomic_init(&m.next, 0);
    m.points = malloc((size_t)pairs * 2 * sizeof *m.points);
    if (m.points == NULL)
        return (MatchResult){0};

    if (threads > pairs)
        threads = pairs > 0 ? (int)pairs : 1;
    pthread_t *workers = malloc((size_t)threads * sizeof *workers);
    if (workers == NULL) {
        free(m.points);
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
    if (stop_requested(stop)) {
        free(m.points);
        errno = EINTR;
        return (MatchResult){0};
    }

    /* Summed in order, so the thread count cannot change the result. */
    MatchResult r = {.games = pairs * 2};
    double sum = 0, sq = 0;
    for (long k = 0; k < pairs; k++) {
        int pair = m.points[2 * k] + m.points[2 * k + 1];
        r.wins += (m.points[2 * k] > 0) + (m.points[2 * k + 1] > 0);
        r.points += pair;
        sum += pair;
        sq += (double)pair * pair;
    }
    if (pairs > 1) {
        double mean = sum / (double)pairs;
        double var = (sq - (double)pairs * mean * mean) / (double)(pairs - 1);
        /* A pair is two games, so a game's mean has half the pair's. */
        r.se = sqrt(var > 0 ? var : 0) / sqrt((double)pairs) / 2;
    }
    free(m.points);
    return r;
}
