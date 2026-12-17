#define _POSIX_C_SOURCE 200809L
#include "judge.h"

#include <errno.h>
#include <math.h>
#include <pthread.h>
#include <signal.h>
#include <stdalign.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "bearoff.h"
#include "log.h"
#include "search.h"

/* The plays searched above 0-ply: score's filter, as it is by default. */
enum { CANDIDATES = 8 };
static const double DELTA = 0.16;

double double_loss(float nd, float dt, bool doubles) {
    double offered = dt < 1 ? dt : 1;
    return doubles ? nd - offered : offered - nd;
}

double take_loss(float dt, bool takes) {
    double take = -(double)dt, drop = -1;
    return takes ? drop - take : take - drop;
}

struct Judge {
    const Net *net;
    const Bearoff *bearoff;
    int ply;

    pthread_t thread;
    bool running;       /* the thread exists; only the caller reads it */
    atomic_bool cancel; /* drops the search under way */

    pthread_mutex_t lock;
    pthread_cond_t work, done;
    /* Under the lock. Each choice stays where it is as the list grows, so
     * the thread works on one without it. The thread alone writes a choice
     * until it is counted in judged, or while a play of it is asked for. */
    bool stop;
    Choice **list;
    int n, cap, judged;
    int ask, ask_play; /* a play to search: its choice, or -1, and which */
};

static void *must(void *p) {
    if (p == NULL) {
        log_line(stderr, "out of memory");
        abort();
    }
    return p;
}

Judge *judge_new(void) {
    Judge *j = must(calloc(1, sizeof *j));
    j->ask = -1;
    atomic_init(&j->cancel, false);
    pthread_mutex_init(&j->lock, NULL);
    pthread_cond_init(&j->work, NULL);
    pthread_cond_init(&j->done, NULL);
    return j;
}

/* ---- the thread ---- */

static float play_value(Search *s, const Choice *c, int k, int ply) {
    return -search_value(s, &c->plays[k], ply);
}

/* plays and values are scratch of ROLL_PLAYS_MAX. */
static void judge_play(Search *s, Choice *c, int ply, GameState *plays,
                       float *values) {
    int roll = roll_index(c->g.dice[0], c->g.dice[1]);
    c->count = search_rank(s, &c->g.state, roll, plays, values);
    size_t n = (size_t)c->count;
    c->plays = must(aligned_alloc(alignof(GameState), n * sizeof *plays));
    c->values = must(malloc(n * sizeof *values));
    memcpy(c->plays, plays, n * sizeof *plays);
    memcpy(c->values, values, n * sizeof *values);
    int mine = 0;
    while (mine < c->count - 1 && !state_equal(&c->plays[mine], &c->play))
        mine++;
    if (ply > 0) {
        int kept = search_filter(values, c->count, CANDIDATES, DELTA);
        for (int k = 0; k < c->count; k++)
            c->values[k] = k < kept || k == mine ? play_value(s, c, k, ply)
                                                 : NAN;
    }
    c->best = 0;
    for (int k = 1; k < c->count; k++)
        if (c->values[k] > c->values[c->best]) /* never so of NAN */
            c->best = k;
    c->loss = (double)c->values[c->best] - c->values[mine];
}

static void judge_choose(Search *s, Choice *c, int ply, GameState *plays,
                         float *values) {
    if (c->kind == CHOICE_PLAY) {
        judge_play(s, c, ply, plays, values);
        return;
    }
    search_cube(s, &c->g.state, ply, &c->nd, &c->dt);
    c->loss = c->kind == CHOICE_DOUBLE ? double_loss(c->nd, c->dt, c->yes)
                                       : take_loss(c->dt, c->yes);
    if (c->loss < 0)
        c->loss = 0;
}

static void forget(Choice *c) {
    free(c->plays);
    free(c->values);
    c->plays = NULL;
    c->values = NULL;
    c->count = 0;
}

static void *judge_main(void *arg) {
    Judge *j = arg;
    Search *s = search_new(j->net);
    search_use_bearoff(s, j->bearoff);
    search_use_cancel(s, &j->cancel);
    GameState *plays = must(aligned_alloc(alignof(GameState),
                                          ROLL_PLAYS_MAX * sizeof *plays));
    float *values = must(malloc(ROLL_PLAYS_MAX * sizeof *values));

    pthread_mutex_lock(&j->lock);
    for (;;) {
        while (!j->stop && j->ask < 0 && j->judged == j->n)
            pthread_cond_wait(&j->work, &j->lock);
        if (j->stop)
            break;
        bool asked = j->ask >= 0;
        int k = j->ask_play;
        Choice *c = j->list[asked ? j->ask : j->judged];
        pthread_mutex_unlock(&j->lock);
        if (asked)
            c->values[k] = play_value(s, c, k, j->ply);
        else
            judge_choose(s, c, j->ply, plays, values);
        pthread_mutex_lock(&j->lock);
        if (j->stop) { /* it may have been cancelled, so it does not count */
            if (!asked)
                forget(c);
            else
                c->values[k] = NAN;
            break;
        }
        if (asked)
            j->ask = -1;
        else
            j->judged++;
        pthread_cond_signal(&j->done);
    }
    pthread_mutex_unlock(&j->lock);
    search_free(s);
    free(plays);
    free(values);
    return NULL;
}

/* Starts the thread if there is work and something to judge it by. Signals
 * stay with the caller's thread, whose reads they must interrupt. */
static void start(Judge *j) {
    if (j->running || j->net == NULL || (j->judged == j->n && j->ask < 0))
        return;
    sigset_t all, old;
    sigfillset(&all);
    pthread_sigmask(SIG_SETMASK, &all, &old);
    int err = pthread_create(&j->thread, NULL, judge_main, j);
    pthread_sigmask(SIG_SETMASK, &old, NULL);
    if (err != 0) {
        log_line(stderr, "cannot start a thread: %s", strerror(err));
        abort();
    }
    j->running = true;
}

/* Ends the thread, dropping what it is at. What it has judged is kept. */
static void halt(Judge *j) {
    if (!j->running)
        return;
    atomic_store(&j->cancel, true);
    pthread_mutex_lock(&j->lock);
    j->stop = true;
    pthread_cond_signal(&j->work);
    pthread_mutex_unlock(&j->lock);
    pthread_join(j->thread, NULL);
    atomic_store(&j->cancel, false);
    j->stop = false;
    j->ask = -1;
    j->running = false;
}

/* ---- the caller ---- */

bool judge_uses(const Judge *j, const Net *net, const Bearoff *b, int ply) {
    return j->net == net && j->bearoff == b && j->ply == ply;
}

void judge_use(Judge *j, const Net *net, const Bearoff *b, int ply) {
    if (judge_uses(j, net, b, ply))
        return;
    halt(j);
    for (int i = 0; i < j->judged; i++)
        forget(j->list[i]);
    j->judged = 0;
    j->net = net;
    j->bearoff = b;
    j->ply = ply;
    start(j);
}

void judge_add(Judge *j, const Choice *c) {
    Choice *mine = must(aligned_alloc(alignof(Choice), sizeof *mine));
    *mine = *c;
    mine->plays = NULL;
    mine->values = NULL;
    mine->count = 0;
    pthread_mutex_lock(&j->lock);
    if (j->n == j->cap) {
        j->cap = j->cap ? 2 * j->cap : 64;
        j->list = must(realloc(j->list, (size_t)j->cap * sizeof *j->list));
    }
    j->list[j->n++] = mine;
    pthread_cond_signal(&j->work);
    pthread_mutex_unlock(&j->lock);
    start(j);
}

void judge_clear(Judge *j) {
    if (j->n == 0)
        return;
    halt(j);
    for (int i = 0; i < j->n; i++) {
        forget(j->list[i]);
        free(j->list[i]);
    }
    j->n = j->judged = 0;
}

void judge_free(Judge *j) {
    if (j == NULL)
        return;
    halt(j);
    judge_clear(j);
    free(j->list);
    pthread_mutex_destroy(&j->lock);
    pthread_cond_destroy(&j->work);
    pthread_cond_destroy(&j->done);
    free(j);
}

int judge_count(const Judge *j) {
    return j->n;
}

const Choice *judge_choice(const Judge *j, int i) {
    return j->list[i];
}

void judge_ask(Judge *j, int i, int k) {
    pthread_mutex_lock(&j->lock);
    if (j->ask < 0 && isnan(j->list[i]->values[k])) {
        j->ask = i;
        j->ask_play = k;
        pthread_cond_signal(&j->work);
    }
    pthread_mutex_unlock(&j->lock);
    start(j);
}

JudgeWait judge_wait(Judge *j, int ms, const StopFlag *stop) {
    enum { STEP_MS = 50 }; /* how soon a stop, set by a signal, is seen */
    JudgeWait how = JUDGE_DONE;
    pthread_mutex_lock(&j->lock);
    for (int waited = 0; j->judged < j->n || j->ask >= 0;) {
        if (stop_requested(stop)) {
            how = JUDGE_STOPPED;
            break;
        }
        if (ms >= 0 && waited >= ms) {
            how = JUDGE_LATE;
            break;
        }
        struct timespec at;
        clock_gettime(CLOCK_REALTIME, &at);
        at.tv_nsec += STEP_MS * 1000000L;
        if (at.tv_nsec >= 1000000000L) {
            at.tv_sec++;
            at.tv_nsec -= 1000000000L;
        }
        if (pthread_cond_timedwait(&j->done, &j->lock, &at) == ETIMEDOUT)
            waited += STEP_MS;
    }
    pthread_mutex_unlock(&j->lock);
    return how;
}
