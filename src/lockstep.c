#define _POSIX_C_SOURCE 200809L

#include "lockstep.h"

#include <errno.h>
#include <math.h>
#include <stdalign.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "bearoff.h"
#include "gpu.h"
#include "log.h"
#include "lookahead.h"
#include "search.h"

/* A slot's game and what this step has made for it. Its successors are
 * kept as an Expansion keeps them, as ranges of the step's arrays. */
typedef struct {
    Game g;
    Rng rng;
    bool plays; /* expands and plays this step */
    int roll, rolls[6], nrolls; /* nrolls 0 is all 21 */
    int thread;                 /* whose buffers it was expanded into */
    size_t states_at, idx_at;   /* in those buffers, then the step's */
    int nstates, nidx;
    uint16_t roll_start[ROLLS + 1];
    /* What the step decided for the slot, before any update moved the
     * weights: the cube's equities, if it decides (cube_at not -1), and
     * the ply's target and the play it makes. These, the game and the
     * dice are all a step needs to go on from any slot. */
    float hold, owned;
    int cube_at; /* its pair in the cube batch, -2 by a database, or -1 */
    float target;
    GameState next;
    /* At train ply n >= 1, hold and owned are Hn and Hn(^) of the slot's
     * position, carried from the search that chose the move to it, and
     * carried is that n, or 0 if they are not: after an opening, or at
     * ply 0. next_hold and next_owned are next's, for the next turn.
     * hold1, owned1 and next_hold1, next_owned1 are the same at 1-ply,
     * which train ply 2 trains toward as well (lockstep.h). */
    int carried, next_depth;
    float next_hold, next_owned;
    float hold1, owned1, next_hold1, next_owned1;
    bool taken;          /* this step's cube was doubled and taken */
    int cand_at, ncand;  /* its candidates in the step's search */
    int own_at;          /* its own position there, or -1 */
} Slot;

/* n zeroed slots, aligned for their GameStates: calloc promises only 16
 * bytes, and gcc 13 stores a GameState with 32-byte aligned moves. A
 * Slot's size is a multiple of its alignment, as aligned_alloc needs.
 * NULL if out of memory. */
static Slot *slots_new(int n) {
    size_t size = (size_t)(n > 0 ? n : 1) * sizeof(Slot);
    Slot *s = aligned_alloc(alignof(Slot), size);
    if (s != NULL)
        memset(s, 0, size);
    return s;
}

/* Where a step stands: between steps, or with the cube's or the plies'
 * actions made up to a slot. */
enum { PHASE_START, PHASE_CUBE, PHASE_PLY };

/* A growing array of elements of size bytes, 64-byte aligned. */
typedef struct {
    void *p;
    size_t n, cap;
} Buffer;

static void *grow(Buffer *b, size_t more, size_t size) {
    if (b->n + more > b->cap) {
        size_t cap = b->cap ? b->cap : 1024;
        while (cap < b->n + more)
            cap *= 2;
        void *p = aligned_alloc(64, (cap * size + 63) / 64 * 64);
        if (p == NULL) {
            log_line(stderr, "out of memory");
            abort();
        }
        if (b->n > 0)
            memcpy(p, b->p, b->n * size);
        free(b->p);
        b->p = p;
        b->cap = cap;
    }
    void *at = (char *)b->p + b->n * size;
    b->n += more;
    return at;
}

/* What each thread expands into. */
typedef struct {
    Expansion *e;
    Buffer states, idx;
} Scratch;

struct Lockstep {
    Trainer *t;
    Rules rules;
    int nslots, threads;
    Slot *slots;
    Scratch *scratch;    /* one a pool thread */
    Buffer states, idx;  /* the step's successors, in slot order */
    float *values;
    size_t values_cap;
    GameState *cube_states; /* two a slot */
    float *cube_values;
    LockstepTimes times;
    int phase, at;  /* the step's phase, and its next slot to act */
    int root;       /* the slot whose update's forward pass the batch made,
                     * or -1 */
    Gpu *gpu;       /* NULL to evaluate on the trainer's pool */
    bool stale;     /* the weights moved since they were copied to gpu */
    bool learn;     /* gpu holds the weights and learns */
    int pending, batch;
    GameState *pend_states;
    float *pend_targets, *before, *after;
    /* train ply: its depth, 0 for none, its play filter, and at 2 its
     * target. */
    int ply, play_candidates;
    double play_delta;
    LockstepTarget target;
    Lookahead *la;
    Buffer roots, results, ranked, ranked_values, owner; /* its search */
};

static double now(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)t.tv_sec + (double)t.tv_nsec * 1e-9;
}

LockstepTimes lockstep_times(const Lockstep *l) {
    return l->times;
}

void lockstep_use_gpu(Lockstep *l, Gpu *g) {
    l->gpu = g;
    l->stale = true;
}

void lockstep_use_gpu_learner(Lockstep *l, Gpu *g) {
    lockstep_use_gpu(l, g);
    l->learn = true;
    l->stale = false;
    l->batch = l->t->cfg.batch;
    size_t b = (size_t)l->batch;
    l->pend_states = aligned_alloc(32, b * sizeof(GameState));
    l->pend_targets = malloc(b * sizeof(float));
    l->before = malloc(b * sizeof(float));
    l->after = malloc(b * sizeof(float));
    if (l->pend_states == NULL || l->pend_targets == NULL ||
        l->before == NULL || l->after == NULL) {
        log_line(stderr, "out of memory");
        abort();
    }
}

/* A batch on the GPU, with the weights copied over first if they moved:
 * never, when it holds them. */
static void gpu_eval(Lockstep *l, const GameState *states, int n,
                     float *values) {
    if (l->stale)
        gpu_upload(l->gpu, l->t->net);
    l->stale = false;
    gpu_values(l->gpu, states, n, values);
}

/* The GPU's step from the pending updates, and their statistics as the
 * trainer keeps them: each delta, and the batch's step, how far the V(s)
 * moved toward their targets over their errors squared. */
static void learn_step(Lockstep *l) {
    int n = l->pending;
    if (n == 0)
        return;
    gpu_learn_step(l->gpu, l->pend_states, l->pend_targets, n, l->before,
                   l->after);
    double toward = 0, sq = 0;
    for (int i = 0; i < n; i++) {
        double d = (double)l->pend_targets[i] - l->before[i];
        toward += ((double)l->after[i] - l->before[i]) * d;
        sq += d * d;
    }
    float step = sq > 0 ? (float)(toward / sq) : 0;
    for (int i = 0; i < n; i++) {
        float delta = l->pend_targets[i] - l->before[i];
        trainer_note(l->t, delta, step);
        trainer_check_finite(l->t, delta);
        trainer_check_finite(l->t, l->after[i]);
    }
    l->pending = 0;
}

void lockstep_set_rates(Lockstep *l, const NetRates *rates) {
    trainer_set_rates(l->t, rates);
    if (l->learn)
        gpu_set_rates(l->gpu, rates);
}

void lockstep_sync(Lockstep *l) {
    if (l->learn)
        gpu_download(l->gpu, l->t->net);
}

/* An update of s toward target: through the trainer, noting that the
 * weights may have moved, or kept for the GPU's next step. Returns delta
 * for the trainer, 0 for the GPU, whose deltas are checked as it steps. */
static float update(Lockstep *l, const GameState *s, float target,
                    bool root) {
    if (l->learn) {
        l->pend_states[l->pending] = *s;
        l->pend_targets[l->pending] = target;
        if (++l->pending == l->batch)
            learn_step(l);
        return 0;
    }
    l->stale = true;
    return root ? trainer_update_root(l->t, s, target)
                : trainer_update(l->t, s, target);
}

uint64_t lockstep_slot_seed(uint64_t seed, int slot) {
    return seed ^ ((uint64_t)slot * 0x9E3779B97F4A7C15ULL);
}

Lockstep *lockstep_new(Trainer *t, Rules rules, int slots, uint64_t seed) {
    Lockstep *l = calloc(1, sizeof *l);
    int threads = net_pool_threads(t->pool);
    if (l == NULL)
        goto oom;
    l->t = t;
    l->rules = rules;
    l->nslots = slots;
    l->threads = threads;
    l->slots = slots_new(slots);
    l->scratch = calloc((size_t)threads, sizeof *l->scratch);
    l->cube_states = aligned_alloc(32, (size_t)slots * 2 * sizeof(GameState));
    l->cube_values = malloc((size_t)slots * 2 * sizeof(float));
    if (l->slots == NULL || l->scratch == NULL || l->cube_states == NULL ||
        l->cube_values == NULL)
        goto oom;
    for (int i = 0; i < threads; i++)
        l->scratch[i].e = expansion_new();
    for (int i = 0; i < slots; i++) {
        Slot *s = &l->slots[i];
        s->rng = rng_seed(lockstep_slot_seed(seed, i));
        game_new(&s->g, &s->rng, rules);
    }
    return l;
oom:
    log_line(stderr, "out of memory");
    abort();
}

void lockstep_free(Lockstep *l) {
    if (l == NULL)
        return;
    for (int i = 0; i < l->threads; i++) {
        expansion_free(l->scratch[i].e);
        free(l->scratch[i].states.p);
        free(l->scratch[i].idx.p);
    }
    free(l->scratch);
    free(l->slots);
    free(l->states.p);
    free(l->idx.p);
    free(l->values);
    free(l->cube_states);
    free(l->cube_values);
    free(l->pend_states);
    free(l->pend_targets);
    free(l->before);
    free(l->after);
    lookahead_free(l->la);
    free(l->roots.p);
    free(l->results.p);
    free(l->ranked.p);
    free(l->ranked_values.p);
    free(l->owner.p);
    free(l);
}

void lockstep_set_game(Lockstep *l, int i, const Game *g) {
    Slot *s = &l->slots[i];
    s->g = *g;
    s->plays = false;
    s->carried = 0;
}

void lockstep_set_ply(Lockstep *l, int ply, int candidates, double delta) {
    l->ply = ply;
    l->play_candidates = candidates;
    l->play_delta = delta;
    if (ply > 0 && l->la == NULL)
        l->la = lookahead_new(l->rules, l->threads);
}

static const char *const TARGET_NAMES[LOCKSTEP_TARGETS] = {"mean", "h1",
                                                           "h2"};

void lockstep_set_target(Lockstep *l, LockstepTarget target) {
    l->target = target;
}

const char *lockstep_target_name(LockstepTarget target) {
    return TARGET_NAMES[target];
}

int lockstep_target_parse(const char *name) {
    for (int i = 0; i < LOCKSTEP_TARGETS; i++)
        if (strcmp(name, TARGET_NAMES[i]) == 0)
            return i;
    return -1;
}

/* Draws a slot's rolls, as trainer_ply does, and expands them into its
 * thread's buffers. The opening, which is not trained, draws none and
 * expands only the thrown roll. */
static void expand_slot(Lockstep *l, Slot *s, Scratch *sc) {
    Expansion *e = sc->e;
    Backup backup = l->t->backup;
    s->roll = roll_index(s->g.dice[0], s->g.dice[1]);
    s->nrolls = 0;
    if (state_is_opening(&s->g.state) || l->ply > 0) {
        s->rolls[0] = s->roll;
        s->nrolls = 1;
        expand_roll(&s->g.state, s->roll, e);
    } else if (backup == BACKUP_SEXTET) {
        int faces[6] = {1, 2, 3, 4, 5, 6};
        for (int i = 5; i > 0; i--) {
            int j = (int)rng_below(&s->rng, (uint32_t)(i + 1));
            int f = faces[i];
            faces[i] = faces[j];
            faces[j] = f;
        }
        net_sextet_rolls(faces, s->rolls);
        s->nrolls = 6;
    } else if (backup == BACKUP_SAMPLED) {
        s->rolls[0] = s->roll;
        s->nrolls = 1;
    }
    if (state_is_opening(&s->g.state) || l->ply > 0) {
        /* expanded above */
    } else if (s->nrolls == 0) {
        expand(&s->g.state, e);
    } else {
        uint32_t mask = 1u << s->roll;
        for (int i = 0; i < s->nrolls; i++)
            mask |= 1u << s->rolls[i];
        expand_rolls(&s->g.state, mask, e);
    }
    s->nstates = e->nstates;
    s->nidx = e->roll_start[ROLLS];
    memcpy(s->roll_start, e->roll_start, sizeof s->roll_start);
    s->states_at = sc->states.n;
    s->idx_at = sc->idx.n;
    memcpy(grow(&sc->states, (size_t)s->nstates, sizeof(GameState)),
           e->states, (size_t)s->nstates * sizeof(GameState));
    memcpy(grow(&sc->idx, (size_t)s->nidx, sizeof(uint16_t)), e->idx,
           (size_t)s->nidx * sizeof(uint16_t));
}

/* A pool thread's share of the expansions: a run of slots. */
static void expand_slice(void *ctx, int index, int threads) {
    Lockstep *l = ctx;
    Scratch *sc = &l->scratch[index];
    sc->states.n = sc->idx.n = 0;
    int from = (int)((int64_t)l->nslots * index / threads);
    int to = (int)((int64_t)l->nslots * (index + 1) / threads);
    for (int i = from; i < to; i++) {
        Slot *s = &l->slots[i];
        s->thread = index;
        if (s->plays)
            expand_slot(l, s, sc);
    }
}

/* Gathers every slot's successors into the step's arrays, in slot order,
 * so that how the slots were shared among threads changes nothing. */
static size_t gather_slots(Lockstep *l) {
    l->states.n = l->idx.n = 0;
    for (int i = 0; i < l->nslots; i++) {
        Slot *s = &l->slots[i];
        if (!s->plays)
            continue;
        const Scratch *sc = &l->scratch[s->thread];
        memcpy(grow(&l->states, (size_t)s->nstates, sizeof(GameState)),
               (const GameState *)sc->states.p + s->states_at,
               (size_t)s->nstates * sizeof(GameState));
        s->states_at = l->states.n - (size_t)s->nstates;
        memcpy(grow(&l->idx, (size_t)s->nidx, sizeof(uint16_t)),
               (const uint16_t *)sc->idx.p + s->idx_at,
               (size_t)s->nidx * sizeof(uint16_t));
        s->idx_at = l->idx.n - (size_t)s->nidx;
    }
    size_t n = l->states.n;
    if (n > l->values_cap) {
        free(l->values);
        l->values_cap = n * 2;
        l->values = aligned_alloc(64, (l->values_cap * sizeof(float) + 63) /
                                          64 * 64);
        if (l->values == NULL) {
            log_line(stderr, "out of memory");
            abort();
        }
    }
    return n;
}

/* The slot's game has ended: starts another in it, then reports the one
 * that ended, so that the lockstep is whole when end sees it, and can be
 * saved from there. */
static bool ended(Lockstep *l, Slot *s, int points, bool covered,
                  LockstepEnd *end, void *ctx) {
    Game over = s->g;
    game_new(&s->g, &s->rng, l->rules);
    s->plays = false;
    s->carried = 0;
    return end(ctx, &over, points, covered);
}

static void eval_states(void *ctx, const GameState *states, int n,
                        float *values);

/* 1 at train ply n >= 1: every slot's Hn and Hn(^), carried from the
 * search that chose the move to it, or searched now where they are not,
 * as after a resume. The cube is decided by them, as search_cube decides
 * it, and the ply after it trained toward the one of the position the
 * action leaves: Hn held, Hn(^) taken. */
static void cube_search(Lockstep *l) {
    Trainer *t = l->t;
    bool cube = rules_has_cube(l->rules);
    l->roots.n = l->owner.n = 0;
    for (int i = 0; i < l->nslots; i++) {
        Slot *s = &l->slots[i];
        s->plays = true;
        s->cube_at = -1;
        s->taken = false;
        if (state_is_opening(&s->g.state) || s->carried == l->ply)
            continue;
        *(GameState *)grow(&l->roots, 1, sizeof(GameState)) = s->g.state;
        *(int *)grow(&l->owner, 1, sizeof(int)) = i;
    }
    int n = (int)l->roots.n;
    if (n > 0) {
        l->results.n = 0;
        LookaheadResult *res = grow(&l->results, (size_t)n, sizeof *res);
        lookahead_run(l->la, l->ply, t->bearoff, t->pool, eval_states, l,
                      l->roots.p, n, res);
        l->times.states += lookahead_states(l->la);
        const int *owner = l->owner.p;
        for (int k = 0; k < n; k++) {
            Slot *s = &l->slots[owner[k]];
            s->hold = res[k].hold;
            s->owned = res[k].owned;
            s->hold1 = res[k].hold1;
            s->owned1 = res[k].owned1;
            s->carried = l->ply;
        }
    }
    for (int i = 0; i < l->nslots; i++) {
        Slot *s = &l->slots[i];
        if (cube && s->g.state.can_double &&
            !state_is_opening(&s->g.state))
            s->cube_at = -2;
    }
}

/* 1. The cube's equities of every slot that may double, in one batch. */
static void cube_batch(Lockstep *l) {
    Trainer *t = l->t;
    bool cube = rules_has_cube(l->rules);
    int ncube = 0;
    if (l->ply > 0) {
        cube_search(l);
        return;
    }
    for (int i = 0; i < l->nslots; i++) {
        Slot *s = &l->slots[i];
        s->plays = true;
        s->cube_at = -1;
        s->taken = false;
        if (!cube || !s->g.state.can_double)
            continue;
        if (bearoff_cube_equities(t->bearoff, &s->g.state, &s->hold,
                                  &s->owned)) {
            s->cube_at = -2;
            continue;
        }
        s->cube_at = ncube;
        l->cube_states[ncube] = s->g.state;
        l->cube_states[ncube].can_double = false;
        l->cube_states[ncube + 1] = state_double(&s->g.state);
        ncube += 2;
    }
    if (ncube > 0 && l->gpu != NULL)
        gpu_eval(l, l->cube_states, ncube, l->cube_values);
    else if (ncube > 0)
        net_pool_eval(t->pool, l->cube_states, ncube, l->cube_values);
    for (int i = 0; i < l->nslots; i++) {
        Slot *s = &l->slots[i];
        if (s->cube_at >= 0) {
            s->hold = l->cube_values[s->cube_at];
            s->owned = l->cube_values[s->cube_at + 1];
        }
    }
}

static void ply_search(Lockstep *l);

/* 3 and 4. The rolls, expanded across the threads, then every successor
 * through the net, on the weights after the cube's updates, and each
 * slot's target and play from those values. */
static void ply_batch(Lockstep *l) {
    Trainer *t = l->t;
    LockstepTimes *tm = &l->times;
    double clock = now(), lap;
#define LAP(field) (lap = now(), tm->field += lap - clock, clock = lap)
    if (l->nslots == 1)
        expand_slice(l, 0, 1); /* not worth waking the pool for */
    else
        net_pool_run(t->pool, expand_slice, l);
    LAP(expand);
    size_t count = gather_slots(l);
    tm->states += (long)count;
    LAP(gather);
    if (l->ply > 0) {
        ply_search(l);
        LAP(eval);
        return;
    }
    GameState *states = l->states.p;
    /* The first slot to update does so with the weights the batch was made
     * on, so its forward pass is made with the batch, except on the GPU.
     * An opening makes no update. */
    l->root = -1;
    for (int i = 0; i < l->nslots && l->root < 0; i++)
        if (l->slots[i].plays && !state_is_opening(&l->slots[i].g.state))
            l->root = i;
    if (count > 0 && (l->gpu != NULL || l->root < 0)) {
        l->root = -1;
        if (l->gpu != NULL)
            gpu_eval(l, states, (int)count, l->values);
        else
            net_pool_eval(t->pool, states, (int)count, l->values);
    } else if (count > 0) {
        trainer_eval_root(t, states, (int)count, l->values,
                          &l->slots[l->root].g.state);
    }
    if (count > 0)
        bearoff_values(t->bearoff, states, (int)count, l->values);
    const uint16_t *idx = l->idx.p;
    for (int i = 0; i < l->nslots; i++) {
        Slot *s = &l->slots[i];
        if (!s->plays)
            continue;
        const float *values = l->values + s->states_at;
        const uint16_t *sidx = idx + s->idx_at;
        s->target = net_backup_index(s->roll_start, sidx, values, s->rolls,
                                     s->nrolls);
        int best = net_best_play_index(s->roll_start, sidx, values, s->roll);
        s->next = states[s->states_at +
                         (size_t)sidx[s->roll_start[s->roll] + best]];
        s->next_depth = 0;
    }
    LAP(eval);
#undef LAP
}

/* The step's evaluator for the lookahead: the GPU, or the trainer's pool. */
static void eval_states(void *ctx, const GameState *states, int n,
                        float *values) {
    Lockstep *l = ctx;
    if (l->gpu != NULL)
        gpu_eval(l, states, n, values);
    else
        net_pool_eval(l->t->pool, states, n, values);
}

/* A play and its 0-ply value, for ranking as search_rank ranks. */
typedef struct {
    float value;
    int index;
} Ranked;

/* Best first; the index breaks ties, as search_rank's order does. */
static int by_value(const void *a, const void *b) {
    const Ranked *x = a, *y = b;
    if (x->value != y->value)
        return x->value > y->value ? -1 : 1;
    return (x->index > y->index) - (x->index < y->index);
}

/* What the update is trained toward at train ply n >= 1, from the n-ply
 * backup and the 1-ply one of the same position: the n-ply one at 1, and
 * at 2 the run's target (lockstep_set_target). Training toward H2 alone
 * leaves an error common to every value where it is: H2 is the net's
 * value two negations on, so a constant c added to every value adds c to
 * H2 as well, and no update sees it. H1 is one negation on and takes c
 * away, pulling it back by twice the rate; the mean holds none of it, and
 * training toward it pulls c back as a plain regression would
 * (docs/train-ply.md, "Which backup"). */
static float backup_of(const Lockstep *l, float deep, float once) {
    if (l->ply < 2)
        return deep;
    switch (l->target) {
    case LOCKSTEP_TARGET_H1:
        return once;
    case LOCKSTEP_TARGET_H2:
        return deep;
    default:
        return (deep + once) / 2;
    }
}

/* The backup carried to this turn: of the position, or of it with the
 * cube turned if the cube was. */
static float trained_backup(const Lockstep *l, const Slot *s) {
    return s->taken ? backup_of(l, s->owned, s->owned1)
                    : backup_of(l, s->hold, s->hold1);
}

/* 4 at train ply n >= 1: each slot's thrown roll ranked by 0-ply, its
 * candidates kept by the play filter, and every slot's candidates searched
 * together. Each plays the candidate of highest -En, the first of any that
 * tie, as search_best does, and keeps its Hn and Hn(^) for its next turn.
 * The chosen play is searched even when it is the only candidate, so that
 * they exist. The ply's target is the backup carried to this turn: Hn of
 * the position, or Hn(^) if the cube was turned, at ply 2 with H1 as the
 * run's target has it (backup_of). */
static void ply_search(Lockstep *l) {
    Trainer *t = l->t;
    GameState *states = l->states.p;
    const uint16_t *idx = l->idx.p;
    size_t count = l->states.n;
    l->root = -1;
    if (count > 0) {
        eval_states(l, states, (int)count, l->values);
        bearoff_values(t->bearoff, states, (int)count, l->values);
    }
    l->roots.n = 0;
    for (int i = 0; i < l->nslots; i++) {
        Slot *s = &l->slots[i];
        if (!s->plays)
            continue;
        s->target = trained_backup(l, s);
        /* Not carried only where the ply changed in a step a resume
         * went on with: then the position the cube left is searched for
         * its target too. */
        s->own_at = -1;
        if (s->carried != l->ply && !state_is_opening(&s->g.state)) {
            s->own_at = (int)l->roots.n;
            *(GameState *)grow(&l->roots, 1, sizeof(GameState)) = s->g.state;
        }
        const uint16_t *sidx = idx + s->idx_at;
        int from = s->roll_start[s->roll];
        int n = s->roll_start[s->roll + 1] - from;
        l->ranked.n = 0;
        Ranked *ranked = grow(&l->ranked, (size_t)n, sizeof *ranked);
        l->ranked_values.n = 0;
        float *keep = grow(&l->ranked_values, (size_t)n, sizeof *keep);
        for (int k = 0; k < n; k++)
            ranked[k] = (Ranked){-l->values[s->states_at + sidx[from + k]],
                                 k};
        qsort(ranked, (size_t)n, sizeof *ranked, by_value);
        for (int k = 0; k < n; k++)
            keep[k] = ranked[k].value;
        s->ncand = search_filter(keep, n, l->play_candidates, l->play_delta);
        s->cand_at = (int)l->roots.n;
        GameState *to = grow(&l->roots, (size_t)s->ncand, sizeof(GameState));
        for (int k = 0; k < s->ncand; k++)
            to[k] = states[s->states_at + sidx[from + ranked[k].index]];
    }
    int nroots = (int)l->roots.n;
    if (nroots == 0)
        return;
    l->results.n = 0;
    LookaheadResult *res = grow(&l->results, (size_t)nroots, sizeof *res);
    lookahead_run(l->la, l->ply, t->bearoff, t->pool, eval_states, l,
                  l->roots.p, nroots, res);
    l->times.states += lookahead_states(l->la);
    const GameState *roots = l->roots.p;
    for (int i = 0; i < l->nslots; i++) {
        Slot *s = &l->slots[i];
        if (!s->plays)
            continue;
        if (s->own_at >= 0)
            s->target = backup_of(l, res[s->own_at].hold,
                                  res[s->own_at].hold1);
        int best = s->cand_at;
        for (int k = s->cand_at + 1; k < s->cand_at + s->ncand; k++)
            if (-res[k].value > -res[best].value)
                best = k;
        s->next = roots[best];
        s->next_hold = res[best].hold;
        s->next_owned = res[best].owned;
        s->next_hold1 = res[best].hold1;
        s->next_owned1 = res[best].owned1;
        s->next_depth = l->ply;
    }
}

bool lockstep_step(Lockstep *l, LockstepEnd *end, void *ctx, long *plies) {
    Trainer *t = l->t;
    LockstepTimes *tm = &l->times;
    double clock = now(), lap;
#define LAP(field) (lap = now(), tm->field += lap - clock, clock = lap)

    if (l->phase == PHASE_START) {
        tm->steps++;
        cube_batch(l);
        LAP(cube_eval);
        l->phase = PHASE_CUBE;
        l->at = 0;
    }

    /* 2. The cube's updates and actions, in slot order. */
    if (l->phase == PHASE_CUBE) {
        while (l->at < l->nslots) {
            Slot *s = &l->slots[l->at++];
            if (s->cube_at == -1)
                continue;
            float target;
            CubeAction action = cube_action(s->hold, 2 * s->owned, &target);
            if (l->ply >= 2) {
                float once;
                cube_action(s->hold1, 2 * s->owned1, &once);
                target = backup_of(l, target, once);
            }
            trainer_check_finite(t, update(l, &s->g.state,
                                           trained_target(t, target),
                                           false));
            (*plies)++;
            if (action == CUBE_DROPPED) {
                int points = game_drop(&s->g);
                if (!ended(l, s, points, false, end, ctx))
                    return false;
            } else if (action == CUBE_TAKEN) {
                game_double(&s->g);
                s->taken = true;
            } else {
                s->g.state.can_double = false;
            }
        }
        LAP(cube_update);
        ply_batch(l);
        clock = now();
        l->phase = PHASE_PLY;
        l->at = 0;
    }

    /* 5. Each ply's update, then its play, in slot order. */
    while (l->at < l->nslots) {
        int i = l->at++;
        Slot *s = &l->slots[i];
        if (!s->plays)
            continue;
        if (!state_is_opening(&s->g.state)) {
            float delta = update(l, &s->g.state,
                                 trained_target(t, s->target), i == l->root);
            trainer_check_finite(t, delta);
        }
        if (s->cube_at == -1)
            (*plies)++;
        int points = game_play(&s->g, &s->next);
        if (l->ply > 0) {
            s->hold = s->next_hold;
            s->owned = s->next_owned;
            s->hold1 = s->next_hold1;
            s->owned1 = s->next_owned1;
        }
        s->carried = s->next_depth;
        if (points > 0) {
            if (!ended(l, s, points, false, end, ctx))
                return false;
            continue;
        }
        s->g.dice[0] = rng_die(&s->rng);
        s->g.dice[1] = rng_die(&s->rng);
        /* Under stop a game ends where the database takes over. */
        if (trainer_stops_at(t, &s->g.state) &&
            !ended(l, s, 0, true, end, ctx))
            return false;
    }
    l->phase = PHASE_START;
    LAP(update);
#undef LAP
    return true;
}

/* ---- saving ---- */

/* The file: a header, each slot's game, dice and decisions, the
 * optimizer's moments, laid out as the net's blob, then the partial
 * batch: its states, then their targets. Fixed widths in the host's byte
 * order: a state lives with the run that wrote it. A state from before
 * the partial batch was kept has 0 where pending is. */
typedef struct {
    char magic[8];
    uint32_t rules, optimizer, backup, learn;
    int32_t slots, batch, phase, at, moments, pending;
    int64_t steps;
    uint64_t nfloats, net_hash;
} StateHeader;

static const char STATE_MAGIC[8] = {
    'f', 'e', 'r', 'n', 'l', 's', 't', '2'};

/* The first version, before the 1-ply backups were kept. It loads, with
 * them taken from the n-ply ones, which is exact at ply 0 and 1; a slot
 * that carried them from ply 2 is searched again. */
static const char STATE_MAGIC_1[8] = {
    'f', 'e', 'r', 'n', 'l', 's', 't', '1'};

/* What a slot keeps between the phases of a step, as explicit fields, so
 * that no padding of its own reaches the file. Its successors are not
 * kept: by PHASE_PLY its target and play were made from them already. */
typedef struct {
    GameState state, next;
    uint64_t rng;
    int32_t dice[2], plies, winner, points, cube_at;
    float hold, owned, target;
    uint8_t plays, taken, carried, next_depth;
    float next_hold, next_owned;
    uint8_t reserved[8];
    /* Not in the first version, whose slots end here. */
    float hold1, owned1, next_hold1, next_owned1;
    uint8_t reserved2[16];
} SlotState;

enum { SLOT_STATE_1 = 128 }; /* a slot's size in the first version */

_Static_assert(sizeof(SlotState) == 160, "SlotState has no padding");
_Static_assert(sizeof(StateHeader) == 72, "StateHeader has no padding");

static int moments_of(const Trainer *t) {
    return t->cfg.optimizer == OPT_ADAM       ? 2
           : t->cfg.optimizer == OPT_MOMENTUM ? 1
                                              : 0;
}

bool lockstep_save(Lockstep *l, const char *path, uint64_t net_hash,
                   char *err, size_t size) {
    Trainer *t = l->t;
    size_t nf = t->net->nfloats;
    /* The partial batch, the GPU learner's or the trainer's. */
    int pending = l->learn ? l->pending : t->pending;
    const GameState *pend_states =
        l->learn ? l->pend_states : t->pending_states;
    const float *pend_targets =
        l->learn ? l->pend_targets : t->pending_target;
    int moments = moments_of(t);
    if (l->learn && moments > 0)
        gpu_get_state(l->gpu, t);
    StateHeader h = {.rules = (uint32_t)l->rules,
                     .optimizer = (uint32_t)t->cfg.optimizer,
                     .backup = (uint32_t)t->backup,
                     .learn = l->learn,
                     .slots = l->nslots,
                     .batch = t->cfg.batch,
                     .phase = l->phase,
                     .at = l->at,
                     .moments = moments,
                     .pending = pending,
                     .steps = t->steps,
                     .nfloats = nf,
                     .net_hash = net_hash};
    memcpy(h.magic, STATE_MAGIC, sizeof h.magic);
    char tmp[4096];
    if (snprintf(tmp, sizeof tmp, "%s.tmp", path) >= (int)sizeof tmp) {
        snprintf(err, size, "%s: path too long", path);
        return false;
    }
    FILE *f = fopen(tmp, "wb");
    if (f == NULL) {
        snprintf(err, size, "cannot write %s: %s", tmp, strerror(errno));
        return false;
    }
    bool ok = fwrite(&h, sizeof h, 1, f) == 1;
    for (int i = 0; ok && i < l->nslots; i++) {
        const Slot *s = &l->slots[i];
        SlotState ss;
        memset(&ss, 0, sizeof ss);
        ss.state = s->g.state;
        ss.next = s->next;
        ss.rng = s->rng.state;
        ss.dice[0] = s->g.dice[0];
        ss.dice[1] = s->g.dice[1];
        ss.plies = s->g.plies;
        ss.winner = s->g.winner;
        ss.points = s->g.points;
        ss.cube_at = s->cube_at;
        ss.hold = s->hold;
        ss.owned = s->owned;
        ss.target = s->target;
        ss.plays = s->plays;
        ss.taken = s->taken;
        ss.carried = (uint8_t)s->carried;
        ss.next_depth = (uint8_t)s->next_depth;
        ss.next_hold = s->next_hold;
        ss.next_owned = s->next_owned;
        ss.hold1 = s->hold1;
        ss.owned1 = s->owned1;
        ss.next_hold1 = s->next_hold1;
        ss.next_owned1 = s->next_owned1;
        ok = fwrite(&ss, sizeof ss, 1, f) == 1;
    }
    if (ok && moments >= 1)
        ok = fwrite(t->moment1, sizeof(float), nf, f) == nf;
    if (ok && moments >= 2)
        ok = fwrite(t->moment2, sizeof(float), nf, f) == nf;
    size_t np = (size_t)pending;
    if (ok && np > 0)
        ok = fwrite(pend_states, sizeof *pend_states, np, f) == np &&
             fwrite(pend_targets, sizeof *pend_targets, np, f) == np;
    /* Synced before the rename, so that a crash cannot leave the name
     * pointing at a file whose data never reached the disk. The error
     * reported is the first one, not what fclose or rename left. */
    ok = ok && fflush(f) == 0 && fsync(fileno(f)) == 0;
    int saved = ok ? 0 : errno;
    if (fclose(f) != 0 && ok) {
        ok = false;
        saved = errno;
    }
    if (ok && rename(tmp, path) == 0)
        return true;
    if (ok)
        saved = errno;
    snprintf(err, size, "cannot write %s: %s", path, strerror(saved));
    remove(tmp);
    return false;
}

bool lockstep_load(Lockstep *l, const char *path, uint64_t net_hash,
                   char *err, size_t size) {
    Trainer *t = l->t;
    size_t nf = t->net->nfloats;
    int moments = moments_of(t);
    FILE *f = fopen(path, "rb");
    if (f == NULL) {
        snprintf(err, size, "%s: %s", path, strerror(errno));
        return false;
    }
    StateHeader h;
    const char *bad = NULL;
    bool first = false;
    if (fread(&h, sizeof h, 1, f) != 1)
        bad = "not a training state";
    else if (memcmp(h.magic, STATE_MAGIC_1, sizeof h.magic) == 0)
        first = true;
    else if (memcmp(h.magic, STATE_MAGIC, sizeof h.magic) != 0)
        bad = "not a training state";
    else if (h.net_hash != net_hash)
        bad = "the state of another checkpoint";
    else if (h.nfloats != nf || h.rules != (uint32_t)l->rules)
        bad = "the state of another net";
    else if (h.optimizer != (uint32_t)t->cfg.optimizer ||
             h.moments != moments)
        bad = "the state of another optimizer";
    else if (h.slots != l->nslots)
        bad = "the state of another number of slots";
    else if (h.phase < PHASE_START || h.phase > PHASE_PLY || h.at < 0 ||
             h.at > l->nslots || h.steps < 0 || h.pending < 0 ||
             (h.pending > 0 && h.pending >= h.batch))
        bad = "damaged";
    Slot *slots = slots_new(l->nslots);
    float *m1 = moments >= 1 ? malloc(nf * sizeof *m1) : NULL;
    float *m2 = moments >= 2 ? malloc(nf * sizeof *m2) : NULL;
    size_t np = bad == NULL ? (size_t)h.pending : 0;
    GameState *pend = aligned_alloc(32, (np + 1) * sizeof *pend);
    float *targets = malloc((np + 1) * sizeof *targets);
    if (slots == NULL || (moments >= 1 && m1 == NULL) ||
        (moments >= 2 && m2 == NULL) || pend == NULL || targets == NULL) {
        log_line(stderr, "out of memory");
        abort();
    }
    for (int i = 0; bad == NULL && i < l->nslots; i++) {
        SlotState ss;
        memset(&ss, 0, sizeof ss);
        if (fread(&ss, first ? SLOT_STATE_1 : sizeof ss, 1, f) != 1) {
            bad = "truncated";
            break;
        }
        if (first) {
            ss.hold1 = ss.hold;
            ss.owned1 = ss.owned;
            ss.next_hold1 = ss.next_hold;
            ss.next_owned1 = ss.next_owned;
            if (ss.carried >= 2)
                ss.carried = 0;
            if (ss.next_depth >= 2)
                ss.next_depth = 0;
        }
        Slot *s = &slots[i];
        s->g = (Game){.rules = l->rules,
                      .state = ss.state,
                      .dice = {ss.dice[0], ss.dice[1]},
                      .plies = ss.plies,
                      .winner = ss.winner,
                      .points = ss.points};
        s->rng.state = ss.rng;
        s->plays = ss.plays != 0;
        s->cube_at = ss.cube_at;
        s->hold = ss.hold;
        s->owned = ss.owned;
        s->target = ss.target;
        s->next = ss.next;
        s->taken = ss.taken != 0;
        s->carried = ss.carried;
        s->next_depth = ss.next_depth;
        s->next_hold = ss.next_hold;
        s->next_owned = ss.next_owned;
        s->hold1 = ss.hold1;
        s->owned1 = ss.owned1;
        s->next_hold1 = ss.next_hold1;
        s->next_owned1 = ss.next_owned1;
        if (ss.carried > LOOKAHEAD_MAX_PLY ||
            ss.next_depth > LOOKAHEAD_MAX_PLY)
            bad = "damaged";
        if (!state_valid(&ss.state) || ss.dice[0] < 1 || ss.dice[0] > 6 ||
            ss.dice[1] < 1 || ss.dice[1] > 6 || ss.cube_at < -2 ||
            ss.cube_at >= 2 * l->nslots)
            bad = "damaged";
    }
    if (bad == NULL &&
        ((moments >= 1 && fread(m1, sizeof *m1, nf, f) != nf) ||
         (moments >= 2 && fread(m2, sizeof *m2, nf, f) != nf) ||
         fread(pend, sizeof *pend, np, f) != np ||
         fread(targets, sizeof *targets, np, f) != np ||
         fgetc(f) != EOF || ferror(f)))
        bad = "truncated or too long";
    for (size_t i = 0; bad == NULL && i < np; i++)
        if (!state_valid(&pend[i]) || !isfinite(targets[i]))
            bad = "damaged";
    fclose(f);
    if (bad == NULL) {
        memcpy(l->slots, slots, (size_t)l->nslots * sizeof *slots);
        l->phase = h.phase;
        l->at = h.at;
        /* Every update's forward pass is made afresh: on the same weights
         * it is the same to the bit as the one the batch would have made. */
        l->root = -1;
        t->steps = h.steps;
        if (moments >= 1)
            memcpy(t->moment1, m1, nf * sizeof *m1);
        if (moments >= 2)
            memcpy(t->moment2, m2, nf * sizeof *m2);
        if (l->learn && moments > 0)
            gpu_put_state(l->gpu, t);
        /* The GPU's weights are the checkpoint's, as it loaded them. */
        l->stale = !l->learn;
        /* The partial batch, made again on the checkpoint's weights, which
         * are those it was made on: the trainer's summed gradient comes out
         * the same to the bit, as the same updates in the same order. A
         * smaller batch than the saved one may step on the way. */
        if (t->pending > 0) {
            memset(t->grad, 0, nf * sizeof *t->grad);
            t->pending = 0;
        }
        l->pending = 0;
        for (size_t i = 0; i < np; i++)
            update(l, &pend[i], targets[i], false);
    }
    free(slots);
    free(pend);
    free(targets);
    free(m1);
    free(m2);
    if (bad == NULL)
        return true;
    snprintf(err, size, "%s: %s", path, bad);
    return false;
}
