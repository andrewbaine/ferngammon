#include "lookahead.h"

#include <stdlib.h>
#include <string.h>

#include "bearoff.h"
#include "log.h"

/* Positions expanded into one batch, at most. A position has up to two
 * thousand successors or so with the cube turned, so a batch stays near a
 * million positions and its memory bounded. */
enum { CHUNK = 512 };

/* A growing array, 64-byte aligned. */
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

/* A position to expand, and whether its successors with the cube turned
 * by its player on turn are wanted too. */
typedef struct {
    GameState state;
    bool turned;
} Node;

/* A node's successors: nstates of them, then as many again with the cube
 * turned if it was, from states_at; its rolls' plays as expand's, from
 * idx_at. In the thread's buffers, then the chunk's. */
typedef struct {
    size_t states_at, idx_at;
    int nstates, thread;
    uint16_t roll_start[ROLLS + 1];
} Expanded;

typedef struct {
    Expansion *e;
    Buffer states, idx;
} Scratch;

struct Lookahead {
    Rules rules;
    int threads;
    Scratch *scratch;
    long evaluated;
    /* A chunk: its nodes' expansions, successors and values. */
    const Node *job;
    int job_count;
    Buffer done, states, idx, values;
    /* Level 0, the roots' nodes; level 1, their best replies'. */
    Buffer root_node, l0, held0, once0, map, l1, v1, l1x, l1x_of, held1;
};

Lookahead *lookahead_new(Rules rules, int threads) {
    Lookahead *la = calloc(1, sizeof *la);
    if (la == NULL || threads < 1)
        goto oom;
    la->rules = rules;
    la->threads = threads;
    la->scratch = calloc((size_t)threads, sizeof *la->scratch);
    if (la->scratch == NULL)
        goto oom;
    for (int i = 0; i < threads; i++)
        la->scratch[i].e = expansion_new();
    return la;
oom:
    log_line(stderr, "out of memory");
    abort();
}

void lookahead_free(Lookahead *la) {
    if (la == NULL)
        return;
    for (int i = 0; i < la->threads; i++) {
        expansion_free(la->scratch[i].e);
        free(la->scratch[i].states.p);
        free(la->scratch[i].idx.p);
    }
    free(la->scratch);
    Buffer *bufs[] = {&la->done, &la->states, &la->idx, &la->values,
                      &la->root_node, &la->l0, &la->held0, &la->once0, &la->map,
                      &la->l1, &la->v1, &la->l1x, &la->l1x_of, &la->held1};
    for (size_t i = 0; i < sizeof bufs / sizeof bufs[0]; i++)
        free(bufs[i]->p);
    free(la);
}

long lookahead_states(const Lookahead *la) {
    return la->evaluated;
}

/* The successors of parent with the cube turned by its player on turn, as
 * search.c's turn_cube builds them. */
static void turn_cube(const GameState *parent, const GameState *in, int n,
                      GameState *out) {
    GameState doubled = state_double(parent);
    GameState after = state_next(&doubled);
    for (int i = 0; i < n; i++) {
        out[i] = in[i];
        out[i].cube = after.cube;
        out[i].can_double = after.can_double;
        out[i].cube_turns = after.cube_turns;
    }
}

/* A pool thread's share of a chunk's expansions: a run of its nodes. */
static void expand_slice(void *ctx, int index, int threads) {
    Lookahead *la = ctx;
    Scratch *sc = &la->scratch[index];
    sc->states.n = sc->idx.n = 0;
    int from = (int)((int64_t)la->job_count * index / threads);
    int to = (int)((int64_t)la->job_count * (index + 1) / threads);
    Expanded *out = la->done.p;
    for (int i = from; i < to; i++) {
        const Node *nd = &la->job[i];
        Expanded *x = &out[i];
        Expansion *e = sc->e;
        expand(&nd->state, e);
        int n = e->nstates, nidx = e->roll_start[ROLLS];
        x->thread = index;
        x->nstates = n;
        memcpy(x->roll_start, e->roll_start, sizeof x->roll_start);
        x->states_at = sc->states.n;
        x->idx_at = sc->idx.n;
        GameState *to_states =
            grow(&sc->states, (size_t)n * (nd->turned ? 2 : 1),
                 sizeof(GameState));
        memcpy(to_states, e->states, (size_t)n * sizeof(GameState));
        if (nd->turned)
            turn_cube(&nd->state, e->states, n, to_states + n);
        memcpy(grow(&sc->idx, (size_t)nidx, sizeof(uint16_t)), e->idx,
               (size_t)nidx * sizeof(uint16_t));
    }
}

/* Expands count nodes, gathers their successors in node order, so that how
 * the threads shared them changes nothing, and values them. */
static void chunk(Lookahead *la, const Node *nodes, int count,
                  const Bearoff *b, NetPool *pool, LookaheadEval *eval,
                  void *ctx) {
    la->done.n = 0;
    grow(&la->done, (size_t)count, sizeof(Expanded));
    la->job = nodes;
    la->job_count = count;
    int threads = pool != NULL ? net_pool_threads(pool) : 1;
    if (threads > la->threads) {
        log_line(stderr, "lookahead: %d threads, for at most %d", threads,
                 la->threads);
        abort();
    }
    if (threads == 1 || count == 1)
        expand_slice(la, 0, 1);
    else
        net_pool_run(pool, expand_slice, la);
    la->states.n = la->idx.n = 0;
    Expanded *done = la->done.p;
    for (int i = 0; i < count; i++) {
        Expanded *x = &done[i];
        const Scratch *sc = &la->scratch[x->thread];
        size_t n = (size_t)x->nstates * (nodes[i].turned ? 2 : 1);
        size_t nidx = x->roll_start[ROLLS];
        memcpy(grow(&la->states, n, sizeof(GameState)),
               (const GameState *)sc->states.p + x->states_at,
               n * sizeof(GameState));
        x->states_at = la->states.n - n;
        memcpy(grow(&la->idx, nidx, sizeof(uint16_t)),
               (const uint16_t *)sc->idx.p + x->idx_at,
               nidx * sizeof(uint16_t));
        x->idx_at = la->idx.n - nidx;
    }
    size_t total = la->states.n;
    la->values.n = 0;
    float *values = grow(&la->values, total, sizeof(float));
    if (total > 0) {
        eval(ctx, la->states.p, (int)total, values);
        bearoff_values(b, la->states.p, (int)total, values);
    }
    la->evaluated += (long)total;
}

/* The local index of the best play of a roll by 0-ply in a half of a
 * node's successors, the first of any that tie, as search.c finds it. */
static int best_play(const Lookahead *la, const Expanded *x, int half,
                     int roll) {
    const uint16_t *idx = (const uint16_t *)la->idx.p + x->idx_at;
    const float *values =
        (const float *)la->values.p + x->states_at +
        (size_t)half * (size_t)x->nstates;
    int from = x->roll_start[roll], count = x->roll_start[roll + 1] - from;
    int best = idx[from];
    for (int i = 1; i < count; i++) {
        int k = idx[from + i];
        if (-values[k] > -values[best])
            best = k;
    }
    return best;
}

/* The mean over the rolls, summed as search.c and net_backup sum it. */
static float mean_of_rolls(const float top[ROLLS]) {
    float sum = 0;
    for (int hi = 1; hi <= 6; hi++)
        for (int lo = 1; lo <= hi; lo++) {
            float v = top[roll_index(hi, lo)];
            sum += hi == lo ? v : 2 * v;
        }
    return sum / 36;
}

/* H1 of each node, held[2 k], and of its turned half, held[2 k + 1]. */
static void leaf_level(Lookahead *la, const Node *nodes, int count,
                       float *held, const Bearoff *b, NetPool *pool,
                       LookaheadEval *eval, void *ctx) {
    for (int at = 0; at < count; at += CHUNK) {
        int n = count - at < CHUNK ? count - at : CHUNK;
        chunk(la, nodes + at, n, b, pool, eval, ctx);
        const Expanded *done = la->done.p;
        const float *values = la->values.p;
        for (int i = 0; i < n; i++) {
            const Expanded *x = &done[i];
            for (int half = 0; half <= nodes[at + i].turned; half++) {
                const float *v = values + x->states_at +
                                 (size_t)half * (size_t)x->nstates;
                float top[ROLLS];
                for (int roll = 0; roll < ROLLS; roll++)
                    top[roll] = -v[best_play(la, x, half, roll)];
                held[2 * (at + i) + half] = mean_of_rolls(top);
            }
        }
    }
}

/* The best play of each roll of each node and half, as level 1's nodes,
 * each distinct one of a half once: map[(2 k + half) * ROLLS + roll] is
 * its index in la->l1. held is H1 of each node and half, as leaf_level
 * gives it. */
static void pick_level(Lookahead *la, const Node *nodes, int count, int *map,
                       float *held, const Bearoff *b, NetPool *pool,
                       LookaheadEval *eval, void *ctx) {
    for (int at = 0; at < count; at += CHUNK) {
        int n = count - at < CHUNK ? count - at : CHUNK;
        chunk(la, nodes + at, n, b, pool, eval, ctx);
        const Expanded *done = la->done.p;
        const GameState *states = la->states.p;
        const float *values = la->values.p;
        for (int i = 0; i < n; i++) {
            const Expanded *x = &done[i];
            for (int half = 0; half <= nodes[at + i].turned; half++) {
                int *m = map + (size_t)(2 * (at + i) + half) * ROLLS;
                const float *v = values + x->states_at +
                                 (size_t)half * (size_t)x->nstates;
                int best[ROLLS];
                float top[ROLLS];
                for (int roll = 0; roll < ROLLS; roll++) {
                    best[roll] = best_play(la, x, half, roll);
                    top[roll] = -v[best[roll]];
                    int same = -1;
                    for (int r = 0; r < roll && same < 0; r++)
                        if (best[r] == best[roll])
                            same = m[r];
                    if (same >= 0) {
                        m[roll] = same;
                        continue;
                    }
                    m[roll] = (int)la->l1.n;
                    Node *nd = grow(&la->l1, 1, sizeof(Node));
                    nd->state = states[x->states_at +
                                       (size_t)half * (size_t)x->nstates +
                                       (size_t)best[roll]];
                    nd->turned = false;
                }
                held[2 * (at + i) + half] = mean_of_rolls(top);
            }
        }
    }
}

/* A root or reply that needs no expansion: a finished game, or one the
 * database covers. value as search.c's value_at gives it. */
static bool settled(const Lookahead *la, const Bearoff *b, const GameState *s,
                    float *value) {
    int points = rules_points(la->rules, s);
    if (points > 0) {
        *value = (float)-points; /* the player on turn has lost */
        return true;
    }
    return bearoff_value(b, s, value);
}

void lookahead_run(Lookahead *la, int n, const Bearoff *b, NetPool *pool,
                   LookaheadEval *eval, void *ctx, const GameState *roots,
                   int count, LookaheadResult *out) {
    if (n < 1 || n > LOOKAHEAD_MAX_PLY) {
        log_line(stderr, "lookahead_run: depth %d is out of range", n);
        abort();
    }
    bool cube = rules_has_cube(la->rules);
    la->evaluated = 0;

    /* The roots: settled, or level 0's nodes. */
    la->root_node.n = la->l0.n = 0;
    int *root_node = grow(&la->root_node, (size_t)count, sizeof(int));
    for (int i = 0; i < count; i++) {
        const GameState *r = &roots[i];
        float value;
        root_node[i] = -1;
        if (settled(la, b, r, &value)) {
            out[i] = (LookaheadResult){value, value, 0, value, 0};
            if (rules_points(la->rules, r) > 0)
                continue;
            /* As search_hold and search_cube take them. */
            float hold, owned;
            if (bearoff_cube_equities(b, r, &hold, &owned)) {
                out[i].hold = hold;
                out[i].owned = cube && r->can_double ? owned : 0;
            } else {
                GameState held = *r;
                held.can_double = false;
                bearoff_value(b, &held, &out[i].hold);
            }
            out[i].hold1 = out[i].hold;
            out[i].owned1 = out[i].owned;
            continue;
        }
        root_node[i] = (int)la->l0.n;
        Node *nd = grow(&la->l0, 1, sizeof(Node));
        nd->state = *r;
        nd->turned = cube && r->can_double;
    }
    int n0 = (int)la->l0.n;
    const Node *l0 = la->l0.p;
    la->held0.n = 0;
    float *held0 = grow(&la->held0, 2 * (size_t)n0, sizeof(float));
    float *once0 = held0; /* H1 of each root and half */

    if (n == 1) {
        leaf_level(la, l0, n0, held0, b, pool, eval, ctx);
    } else {
        la->once0.n = la->map.n = la->l1.n = 0;
        once0 = grow(&la->once0, 2 * (size_t)n0, sizeof(float));
        int *map = grow(&la->map, 2 * (size_t)n0 * ROLLS, sizeof(int));
        pick_level(la, l0, n0, map, once0, b, pool, eval, ctx);

        /* Level 1: E1 of each best reply. */
        int n1 = (int)la->l1.n;
        const Node *l1 = la->l1.p;
        la->v1.n = la->l1x.n = la->l1x_of.n = 0;
        float *v1 = grow(&la->v1, (size_t)n1, sizeof(float));
        int *of = grow(&la->l1x_of, (size_t)n1, sizeof(int));
        for (int k = 0; k < n1; k++) {
            of[k] = -1;
            if (settled(la, b, &l1[k].state, &v1[k]))
                continue;
            of[k] = (int)la->l1x.n;
            Node *nd = grow(&la->l1x, 1, sizeof(Node));
            nd->state = l1[k].state;
            nd->turned = cube && l1[k].state.can_double;
        }
        int nx = (int)la->l1x.n;
        const Node *l1x = la->l1x.p;
        la->held1.n = 0;
        float *held1 = grow(&la->held1, 2 * (size_t)nx, sizeof(float));
        leaf_level(la, l1x, nx, held1, b, pool, eval, ctx);
        for (int k = 0; k < n1; k++) {
            int j = of[k];
            if (j < 0)
                continue;
            if (l1x[j].turned)
                cube_action(held1[2 * j], 2 * held1[2 * j + 1], &v1[k]);
            else
                v1[k] = held1[2 * j];
        }

        /* Level 0: H2 of each root and its turned half. */
        for (int k = 0; k < n0; k++)
            for (int half = 0; half <= l0[k].turned; half++) {
                const int *m = map + (size_t)(2 * k + half) * ROLLS;
                float top[ROLLS];
                for (int roll = 0; roll < ROLLS; roll++)
                    top[roll] = -v1[m[roll]];
                held0[2 * k + half] = mean_of_rolls(top);
            }
    }

    for (int i = 0; i < count; i++) {
        int k = root_node[i];
        if (k < 0)
            continue;
        float hold = held0[2 * k];
        out[i] = (LookaheadResult){hold, hold, 0, once0[2 * k], 0};
        if (l0[k].turned) {
            out[i].owned = held0[2 * k + 1];
            out[i].owned1 = once0[2 * k + 1];
            cube_action(hold, 2 * out[i].owned, &out[i].value);
        }
    }
}
