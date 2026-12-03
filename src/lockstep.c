#define _POSIX_C_SOURCE 200809L

#include "lockstep.h"

#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "bearoff.h"
#include "gpu.h"
#include "log.h"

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
    float hold, owned;   /* the cube, if it decides */
    int cube_at;         /* its pair in the cube batch, or -1 */
} Slot;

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
    Gpu *gpu;       /* NULL to evaluate on the trainer's pool */
    bool stale;     /* the weights moved since they were copied to gpu */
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

/* A batch on the GPU, with the weights copied over first if they moved. */
static void gpu_eval(Lockstep *l, const GameState *states, int n,
                     float *values) {
    if (l->stale)
        gpu_upload(l->gpu, l->t->net);
    l->stale = false;
    gpu_values(l->gpu, states, n, values);
}

/* trainer_update, noting that the weights may have moved. */
static float update(Lockstep *l, const GameState *s, float target,
                    bool root) {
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
    l->slots = calloc((size_t)slots, sizeof *l->slots);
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
    free(l);
}

/* Draws a slot's rolls, as trainer_ply does, and expands them into its
 * thread's buffers. */
static void expand_slot(Lockstep *l, Slot *s, Scratch *sc) {
    Expansion *e = sc->e;
    Backup backup = l->t->backup;
    s->roll = roll_index(s->g.dice[0], s->g.dice[1]);
    s->nrolls = 0;
    if (backup == BACKUP_SEXTET) {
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
    if (s->nrolls == 0) {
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

/* The slot's game has ended: reports it and starts another. */
static bool ended(Lockstep *l, Slot *s, int points, bool covered,
                  LockstepEnd *end, void *ctx) {
    bool go = end(ctx, &s->g, points, covered);
    game_new(&s->g, &s->rng, l->rules);
    s->plays = false;
    return go;
}

bool lockstep_step(Lockstep *l, LockstepEnd *end, void *ctx, long *plies) {
    Trainer *t = l->t;
    bool cube = rules_has_cube(l->rules);
    LockstepTimes *tm = &l->times;
    double clock = now(), lap;
#define LAP(field) (lap = now(), tm->field += lap - clock, clock = lap)
    tm->steps++;

    /* 1. The cube, every slot's that may double in one batch. */
    int ncube = 0;
    for (int i = 0; i < l->nslots; i++) {
        Slot *s = &l->slots[i];
        s->plays = true;
        s->cube_at = -1;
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
    LAP(cube_eval);

    /* 2. The cube's updates and actions, in slot order. */
    for (int i = 0; cube && i < l->nslots; i++) {
        Slot *s = &l->slots[i];
        if (s->cube_at == -1)
            continue;
        if (s->cube_at >= 0) {
            s->hold = l->cube_values[s->cube_at];
            s->owned = l->cube_values[s->cube_at + 1];
        }
        float target;
        CubeAction action = cube_action(s->hold, 2 * s->owned, &target);
        trainer_check_finite(t, update(l, &s->g.state, target, false));
        (*plies)++;
        if (action == CUBE_DROPPED) {
            int points = game_drop(&s->g);
            if (!ended(l, s, points, false, end, ctx))
                return false;
        } else if (action == CUBE_TAKEN) {
            game_double(&s->g);
        } else {
            s->g.state.can_double = false;
        }
    }

    LAP(cube_update);

    /* 3 and 4. The rolls, expanded across the threads, then every
     * successor through the net, on the weights after the cube's updates. */
    if (l->nslots == 1)
        expand_slice(l, 0, 1); /* not worth waking the pool for */
    else
        net_pool_run(t->pool, expand_slice, l);
    LAP(expand);
    size_t count = gather_slots(l);
    tm->states += (long)count;
    LAP(gather);
    GameState *states = l->states.p;
    /* The first slot to update does so with the weights the batch was made
     * on, so its forward pass is made with the batch. */
    const Slot *first = NULL;
    for (int i = 0; i < l->nslots && first == NULL; i++)
        if (l->slots[i].plays)
            first = &l->slots[i];
    if (count > 0 && l->gpu != NULL) {
        /* The CPU makes every update's forward pass itself. */
        first = NULL;
        gpu_eval(l, states, (int)count, l->values);
    } else if (count > 0) {
        trainer_eval_root(t, states, (int)count, l->values, &first->g.state);
    }
    if (count > 0)
        bearoff_values(t->bearoff, states, (int)count, l->values);
    LAP(eval);

    /* 5. Each ply's update, then its play, in slot order. */
    const uint16_t *idx = l->idx.p;
    for (int i = 0; i < l->nslots; i++) {
        Slot *s = &l->slots[i];
        if (!s->plays)
            continue;
        const float *values = l->values + s->states_at;
        const uint16_t *sidx = idx + s->idx_at;
        float target = net_backup_index(s->roll_start, sidx, values,
                                        s->rolls, s->nrolls);
        float delta = update(l, &s->g.state, target, s == first);
        trainer_check_finite(t, delta);
        if (s->cube_at == -1)
            (*plies)++;
        int best = net_best_play_index(s->roll_start, sidx, values, s->roll);
        int at = sidx[s->roll_start[s->roll] + best];
        int points = game_play(&s->g, &states[s->states_at + (size_t)at]);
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
    LAP(update);
#undef LAP
    return true;
}
