#define _POSIX_C_SOURCE 200809L

#include "lockstep.h"

#include <errno.h>
#include <stdio.h>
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
    /* What the step decided for the slot, before any update moved the
     * weights: the cube's equities, if it decides (cube_at not -1), and
     * the ply's target and the play it makes. These, the game and the
     * dice are all a step needs to go on from any slot. */
    float hold, owned;
    int cube_at; /* its pair in the cube batch, -2 by a database, or -1 */
    float target;
    GameState next;
} Slot;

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
    if (!l->learn) {
        trainer_flush(l->t);
        return;
    }
    learn_step(l);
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
    free(l->pend_states);
    free(l->pend_targets);
    free(l->before);
    free(l->after);
    free(l);
}

/* Draws a slot's rolls, as trainer_ply does, and expands them into its
 * thread's buffers. The opening, which is not trained, draws none and
 * expands only the thrown roll. */
static void expand_slot(Lockstep *l, Slot *s, Scratch *sc) {
    Expansion *e = sc->e;
    Backup backup = l->t->backup;
    s->roll = roll_index(s->g.dice[0], s->g.dice[1]);
    s->nrolls = 0;
    if (state_is_opening(&s->g.state)) {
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
    if (state_is_opening(&s->g.state)) {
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
    return end(ctx, &over, points, covered);
}

/* 1. The cube's equities of every slot that may double, in one batch. */
static void cube_batch(Lockstep *l) {
    Trainer *t = l->t;
    bool cube = rules_has_cube(l->rules);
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
    for (int i = 0; i < l->nslots; i++) {
        Slot *s = &l->slots[i];
        if (s->cube_at >= 0) {
            s->hold = l->cube_values[s->cube_at];
            s->owned = l->cube_values[s->cube_at + 1];
        }
    }
}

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
    }
    LAP(eval);
#undef LAP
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

/* The file: a header, each slot's game, dice and decisions, then the
 * optimizer's moments, laid out as the net's blob. Fixed widths in the
 * host's byte order: a state lives with the run that wrote it. */
typedef struct {
    char magic[8];
    uint32_t rules, optimizer, backup, learn;
    int32_t slots, batch, phase, at, moments, reserved;
    int64_t steps;
    uint64_t nfloats, net_hash;
} StateHeader;

static const char STATE_MAGIC[8] = {
    'f', 'e', 'r', 'n', 'l', 's', 't', '1'};

/* What a slot keeps between the phases of a step, as explicit fields, so
 * that no padding of its own reaches the file. Its successors are not
 * kept: by PHASE_PLY its target and play were made from them already. */
typedef struct {
    GameState state, next;
    uint64_t rng;
    int32_t dice[2], plies, winner, points, cube_at;
    float hold, owned, target;
    uint8_t plays, reserved[19];
} SlotState;

_Static_assert(sizeof(SlotState) == 128, "SlotState has no padding");
_Static_assert(sizeof(StateHeader) == 72, "StateHeader has no padding");

static int moments_of(const Trainer *t) {
    return t->cfg.optimizer == OPT_ADAM       ? 2
           : t->cfg.optimizer == OPT_MOMENTUM ? 1
                                              : 0;
}

bool lockstep_save(Lockstep *l, const char *path, uint64_t net_hash,
                   char *err, size_t size) {
    Trainer *t = l->t;
    if ((l->learn ? l->pending : t->pending) > 0) {
        snprintf(err, size, "%s: a batch is part made; lockstep_sync first",
                 path);
        return false;
    }
    size_t nf = t->net->nfloats;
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
        ok = fwrite(&ss, sizeof ss, 1, f) == 1;
    }
    if (ok && moments >= 1)
        ok = fwrite(t->moment1, sizeof(float), nf, f) == nf;
    if (ok && moments >= 2)
        ok = fwrite(t->moment2, sizeof(float), nf, f) == nf;
    ok = fclose(f) == 0 && ok;
    if (ok && rename(tmp, path) == 0)
        return true;
    snprintf(err, size, "cannot write %s: %s", path, strerror(errno));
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
    if (fread(&h, sizeof h, 1, f) != 1 ||
        memcmp(h.magic, STATE_MAGIC, sizeof h.magic) != 0)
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
             h.at > l->nslots || h.steps < 0)
        bad = "damaged";
    Slot *slots = calloc((size_t)l->nslots, sizeof *slots);
    float *m1 = moments >= 1 ? malloc(nf * sizeof *m1) : NULL;
    float *m2 = moments >= 2 ? malloc(nf * sizeof *m2) : NULL;
    for (int i = 0; bad == NULL && i < l->nslots; i++) {
        SlotState ss;
        if (fread(&ss, sizeof ss, 1, f) != 1) {
            bad = "truncated";
            break;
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
        if (!state_valid(&ss.state) || ss.dice[0] < 1 || ss.dice[0] > 6 ||
            ss.dice[1] < 1 || ss.dice[1] > 6 || ss.cube_at < -2 ||
            ss.cube_at >= 2 * l->nslots)
            bad = "damaged";
    }
    if (bad == NULL &&
        ((moments >= 1 && fread(m1, sizeof *m1, nf, f) != nf) ||
         (moments >= 2 && fread(m2, sizeof *m2, nf, f) != nf) ||
         fgetc(f) != EOF || ferror(f)))
        bad = "truncated or too long";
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
    }
    free(slots);
    free(m1);
    free(m2);
    if (bad == NULL)
        return true;
    snprintf(err, size, "%s: %s", path, bad);
    return false;
}
