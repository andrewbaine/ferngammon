#include "search.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "bearoff.h"
#include "log.h"

/* The working storage of one depth of the tree. A node at depth d expands
 * into level d, and its children's searches use the levels below it, so
 * each level is in use by one node at a time. */
typedef struct {
    Expansion *e;
    float *values;      /* E0 of e's states */
    GameState *turned;  /* e's states with the cube turned */
    float *turned_values;
    float *deeper;      /* E(n-1) of a state, NAN until computed */
} Level;

/* A play and its 0-ply value, for ranking. */
typedef struct {
    float value;
    int index;
} Ranked;

struct Search {
    const Net *net;
    const Bearoff *bearoff; /* NULL, or of the net's rules */
    const atomic_bool *cancel; /* NULL for none */
    Level level[SEARCH_MAX_PLY];
    /* search_rank's. */
    Expansion *root;
    Ranked *ranked;
    float *raw;
    GameState *sorted;
};

static void *alloc(size_t size) {
    void *p = aligned_alloc(64, (size + 63) / 64 * 64);
    if (p == NULL) {
        log_line(stderr, "out of memory");
        abort();
    }
    return p;
}

Search *search_new(const Net *n) {
    Search *s = alloc(sizeof *s);
    memset(s, 0, sizeof *s);
    s->net = n;
    s->root = expansion_new();
    s->ranked = alloc(ROLL_PLAYS_MAX * sizeof *s->ranked);
    s->raw = alloc(ROLL_PLAYS_MAX * sizeof *s->raw);
    s->sorted = alloc(ROLL_PLAYS_MAX * sizeof *s->sorted);
    return s;
}

void search_use_bearoff(Search *s, const Bearoff *b) {
    s->bearoff = b != NULL && b->rules == s->net->rules ? b : NULL;
}

void search_use_cancel(Search *s, const atomic_bool *cancel) {
    s->cancel = cancel;
}

void search_free(Search *s) {
    if (s == NULL)
        return;
    for (int d = 0; d < SEARCH_MAX_PLY; d++) {
        Level *l = &s->level[d];
        if (l->e == NULL)
            continue;
        expansion_free(l->e);
        free(l->values);
        free(l->turned);
        free(l->turned_values);
        free(l->deeper);
    }
    expansion_free(s->root);
    free(s->ranked);
    free(s->raw);
    free(s->sorted);
    free(s);
}

/* Levels are made when first needed: a 1-ply search uses one. */
static Level *level(Search *s, int d) {
    Level *l = &s->level[d];
    if (l->e == NULL) {
        l->e = expansion_new();
        l->values = alloc(PLAYS_MAX * sizeof *l->values);
        l->turned = alloc(PLAYS_MAX * sizeof *l->turned);
        l->turned_values = alloc(PLAYS_MAX * sizeof *l->turned_values);
        l->deeper = alloc(PLAYS_MAX * sizeof *l->deeper);
    }
    return l;
}

/* The mean over the rolls of top[roll], summed as net_backup sums, so that
 * a 1-ply search gives training's target to the bit. */
static float mean_of_rolls(const float top[ROLLS]) {
    float sum = 0;
    for (int hi = 1; hi <= 6; hi++)
        for (int lo = 1; lo <= hi; lo++) {
            float v = top[roll_index(hi, lo)];
            sum += hi == lo ? v : 2 * v;
        }
    return sum / 36;
}

static float value_at(Search *s, const GameState *t, int n, int depth);

/* Hn of the position whose successors are states, which e's rolls index
 * and values gives the 0-ply values of. */
static float hold_over(Search *s, const Expansion *e, const GameState *states,
                       const float *values, int n, int depth) {
    float top[ROLLS];
    Level *l = &s->level[depth];
    if (n > 1)
        for (int i = 0; i < e->nstates; i++)
            l->deeper[i] = NAN;
    for (int roll = 0; roll < ROLLS; roll++) {
        int from = e->roll_start[roll], count = roll_plays(e, roll);
        int best = e->idx[from];
        for (int i = 1; i < count; i++) {
            int k = e->idx[from + i];
            if (-values[k] > -values[best])
                best = k;
        }
        if (n == 1) {
            top[roll] = -values[best];
        } else {
            if (isnan(l->deeper[best]))
                l->deeper[best] = value_at(s, &states[best], n - 1, depth + 1);
            top[roll] = -l->deeper[best];
        }
    }
    return mean_of_rolls(top);
}

/* The successors of t with the cube turned by its player on turn, as
 * training builds them: the successors of state_double(t). */
static void turn_cube(const Expansion *e, const GameState *t, GameState *out) {
    GameState doubled = state_double(t);
    GameState after = state_next(&doubled);
    for (int i = 0; i < e->nstates; i++) {
        out[i] = e->states[i];
        out[i].cube = after.cube;
        out[i].can_double = after.can_double;
        out[i].cube_turns = after.cube_turns;
    }
}

/* Expands t into its level and gives Hn(t), and with dt not NULL also
 * DT = 2 Hn(state_double(t)). */
static float hold_and_double(Search *s, const GameState *t, int n, int depth,
                             float *dt) {
    Level *l = level(s, depth);
    expand(t, l->e);
    net_values_exact(s->net, s->bearoff, l->e->states, l->e->nstates,
                     l->values);
    if (dt != NULL) {
        /* Both halves' 0-ply values first: the deeper searches of the first
         * reuse the levels below, never this one. */
        turn_cube(l->e, t, l->turned);
        net_values_exact(s->net, s->bearoff, l->turned, l->e->nstates,
                         l->turned_values);
    }
    float hold = hold_over(s, l->e, l->e->states, l->values, n, depth);
    if (dt != NULL)
        *dt = 2 * hold_over(s, l->e, l->turned, l->turned_values, n, depth);
    return hold;
}

static float value_at(Search *s, const GameState *t, int n, int depth) {
    if (s->cancel != NULL &&
        atomic_load_explicit(s->cancel, memory_order_relaxed))
        return 0;
    int points = rules_points(s->net->rules, t);
    if (points > 0)
        return (float)-points; /* the player on turn has lost */
    float exact;
    if (bearoff_value(s->bearoff, t, &exact))
        return exact;
    if (n == 0)
        return net_value(s->net, t);
    if (!rules_has_cube(s->net->rules) || !t->can_double)
        return hold_and_double(s, t, n, depth, NULL);
    float dt, value;
    float nd = hold_and_double(s, t, n, depth, &dt);
    cube_action(nd, dt, &value);
    return value;
}

float search_value(Search *s, const GameState *t, int n) {
    if (n < 0 || n > SEARCH_MAX_PLY) {
        log_line(stderr, "search_value: depth %d is out of range", n);
        abort();
    }
    return value_at(s, t, n, 0);
}

float search_hold(Search *s, const GameState *t, int n) {
    int points = rules_points(s->net->rules, t);
    if (points > 0)
        return (float)-points;
    float hold, owned;
    if (bearoff_cube_equities(s->bearoff, t, &hold, &owned))
        return hold;
    GameState held = *t;
    held.can_double = false;
    float exact;
    if (bearoff_value(s->bearoff, &held, &exact))
        return exact;
    return hold_and_double(s, t, n, 0, NULL);
}

void search_cube(Search *s, const GameState *t, int n, float *nd, float *dt) {
    float owned;
    if (bearoff_cube_equities(s->bearoff, t, nd, &owned)) {
        *dt = 2 * owned;
        return;
    }
    if (n == 0) {
        net_cube_0ply(s->net, NULL, t, nd, &owned);
        *dt = 2 * owned;
        return;
    }
    *nd = hold_and_double(s, t, n, 0, dt);
}

/* Best first; the index breaks ties, so the order is total and qsort's
 * instability does not matter. */
static int by_value(const void *a, const void *b) {
    const Ranked *x = a, *y = b;
    if (x->value != y->value)
        return x->value > y->value ? -1 : 1;
    return (x->index > y->index) - (x->index < y->index);
}

int search_rank(Search *s, const GameState *t, int roll, GameState *plays,
                float *values) {
    Expansion *e = s->root;
    expand_roll(t, roll, e);
    int count = roll_plays(e, roll);
    for (int i = 0; i < count; i++)
        s->sorted[i] = *roll_state(e, roll, i);
    net_values_exact(s->net, s->bearoff, s->sorted, count, s->raw);
    for (int i = 0; i < count; i++)
        s->ranked[i] = (Ranked){-s->raw[i], i};
    qsort(s->ranked, (size_t)count, sizeof *s->ranked, by_value);
    for (int i = 0; i < count; i++) {
        plays[i] = s->sorted[s->ranked[i].index];
        values[i] = s->ranked[i].value;
    }
    return count;
}

int search_filter(const float *values, int count, int max, double delta) {
    int kept = 1;
    while (kept < count && kept < max &&
           (double)values[0] - (double)values[kept] <= delta)
        kept++;
    return kept;
}

int search_best(Search *s, const GameState *plays, int count, int n,
                float *value) {
    int best = 0;
    float top = -search_value(s, &plays[0], n);
    for (int i = 1; i < count; i++) {
        float v = -search_value(s, &plays[i], n);
        if (v > top) {
            top = v;
            best = i;
        }
    }
    *value = top;
    return best;
}
