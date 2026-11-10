#include "expand.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Successors are built by adding to a whole state at once. Flipping is linear,
 * so the parent is flipped once and each step adds a change to it. These are
 * vector extensions, not intrinsics: they compile to one AVX2 add where that
 * is available and to something slower but correct elsewhere. */
typedef int8_t Vec __attribute__((vector_size(32), aligned(32), may_alias));
typedef int8_t VecU __attribute__((vector_size(32), aligned(1), may_alias));

/* 32 bytes read from here have -1 in exactly one lane. */
static const int8_t UNIT[63] = {[31] = -1};

/* A checker added at point i, on the mover's side, as a change to the flipped
 * state. It is -1 because the mover's checkers are negative after the flip. */
static inline Vec unit(int i) {
    return *(const VecU *)&UNIT[31 - (BAR - i)];
}

/* What a hit adds to a landing: the blot goes, and joins the opponent's bar. */
static inline Vec hit_change(int dst) {
    return unit(dst) - unit(OPP_BAR);
}

/* A path records how a play was made: 5 bits for the source of each step, then
 * the number of steps, then whether the low die went first. */
enum { PATH_STEP_BITS = 5, PATH_NSTEPS_SHIFT = 20, PATH_LOW_FIRST = 1 << 23 };

/* The rolls in the order of roll_index, high die first. */
static const int8_t ROLL_DICE[ROLLS][2] = {
    {1, 1}, {2, 1}, {2, 2}, {3, 1}, {3, 2}, {3, 3}, {4, 1},
    {4, 2}, {4, 3}, {4, 4}, {5, 1}, {5, 2}, {5, 3}, {5, 4},
    {5, 5}, {6, 1}, {6, 2}, {6, 3}, {6, 4}, {6, 5}, {6, 6},
};

typedef struct {
    Expansion *e;
    int8_t checkers[BAR + 1]; /* changes during a play, restored afterwards */
    uint32_t mine;            /* bit i: the mover has a checker on i */
    uint32_t blot;            /* bit i: i holds a lone opposing checker */
    uint32_t blot_start;      /* blot before the play began */
    uint32_t blocked;         /* bit i: i holds two or more opposing checkers */
    uint32_t open_for[7];     /* by die: sources whose landing point is open */
    Vec step[7][BAR + 1];     /* by die and source: the change to the state */

    /* Steps by different checkers commute unless the bar or a bear-off is
     * involved, so then the low die need only go first for a single checker
     * running both dice, whose route can differ. */
    bool commuting;

    int dice[4];
    int ndice;
    bool low_first;
    int best; /* rank of the plays in leaves */
    int nleaves;
} Search;

/* The rules demand as many dice as possible and, when only one of two dice
 * can be played, the larger one. Ranking by dice used, then pips, says both:
 * plays below the best rank are illegal. */
static bool admit(Search *q, int nsteps) {
    int pips = 0;
    for (int i = 0; i < nsteps; i++)
        pips += q->dice[i];

    int rank = nsteps * 100 + pips;
    if (rank < q->best)
        return false;
    if (rank > q->best) {
        q->best = rank;
        q->nleaves = 0;
    }
    return true;
}

static uint32_t path_end(const Search *q, uint32_t path, int nsteps) {
    return path | (uint32_t)nsteps << PATH_NSTEPS_SHIFT |
           (q->low_first ? PATH_LOW_FIRST : 0);
}

static void record(Search *q, const Vec *sum, int nsteps, uint32_t path) {
    if (admit(q, nsteps)) {
        Expansion *e = q->e;
        *(Vec *)&e->leaves[q->nleaves] = *sum;
        e->leaf_paths[q->nleaves++] = path_end(q, path, nsteps);
    }
}

/* Most plays end here: the last die, with every source going straight to the
 * output. Nothing needs undoing, so nothing needs a branch per play. */
static void record_last_step(Search *q, const Vec *sum, int die, int depth,
                             uint32_t src_set, uint32_t path) {
    if (!admit(q, depth + 1))
        return;

    Expansion *e = q->e;
    int n = q->nleaves;
    uint32_t end = path_end(q, path, depth + 1);
    while (src_set != 0) {
        int src = 31 - __builtin_clz(src_set);
        src_set &= ~(1u << src);
        *(Vec *)&e->leaves[n] = *sum + q->step[die][src];
        e->leaf_paths[n++] = end | (uint32_t)src << (depth * PATH_STEP_BITS);
    }
    q->nleaves = n;
}

/* The points that may move this die. The bar goes first; otherwise, once every
 * checker is home, a checker on the die's point may bear off, and a larger die
 * may bear off the rearmost checker. */
static uint32_t sources(const Search *q, int die) {
    uint32_t mine = q->mine;
    uint32_t bar = 1u << BAR;

    if (mine & bar)
        return q->open_for[die] & bar;

    uint32_t src = mine & q->open_for[die];
    if (mine != 0) {
        int back = 31 - __builtin_clz(mine);
        if (back <= HOME) {
            src |= mine & 1u << die;
            if (back < die)
                src |= 1u << back;
        }
    }
    return src;
}

/* Doubles step from rearmost to foremost: any legal play can be reordered that
 * way, since landing spots do not depend on order and moving back checkers
 * first only ever helps bearing off. So each distinct play is seen once,
 * rather than up to 4! times. */
static void search(Search *q, const Vec *sum, int depth, int top, int ran_to,
                   uint32_t path) {
    if (depth == q->ndice) {
        record(q, sum, depth, path);
        return;
    }

    int die = q->dice[depth];
    bool doubles = q->dice[0] == q->dice[1];
    uint32_t src_set = sources(q, die) & ((2u << top) - 1);

    if (q->low_first && q->commuting && depth == 1)
        src_set &= 1u << ran_to;

    if (src_set == 0) {
        if (depth > 0)
            record(q, sum, depth, path);
        return;
    }

    /* The step table assumes every blot is still there. */
    if (depth + 1 == q->ndice && q->blot == q->blot_start) {
        record_last_step(q, sum, die, depth, src_set, path);
        return;
    }

    uint32_t mine = q->mine, blot = q->blot;
    while (src_set != 0) {
        int src = 31 - __builtin_clz(src_set);
        src_set &= ~(1u << src);

        int dst = src > die ? src - die : 0;
        int8_t old_src = q->checkers[src], old_dst = q->checkers[dst];
        Vec next = *sum + q->step[die][src];

        q->checkers[src]--;
        if (old_src == 1)
            q->mine = mine & ~(1u << src);
        if (dst > 0) {
            if (blot >> dst & 1) {
                q->checkers[dst] = 0;
                q->blot = blot & ~(1u << dst);
            } else if (q->blot_start >> dst & 1) {
                next -= hit_change(dst); /* already hit in this play */
            }
            q->checkers[dst]++;
            q->mine |= 1u << dst;
        }

        search(q, &next, depth + 1, doubles ? src : BAR, dst,
               path | (uint32_t)src << (depth * PATH_STEP_BITS));

        q->checkers[src] = old_src;
        q->checkers[dst] = old_dst;
        q->mine = mine;
        q->blot = blot;
    }
}

static inline uint32_t state_hash(const uint64_t w[4]) {
    uint64_t h = w[0] * 0x9E3779B97F4A7C15ULL + w[1] * 0xC2B2AE3D27D4EB4FULL +
                 w[2] * 0x165667B19E3779F9ULL + w[3] * 0xD6E8FEB86659FD93ULL;
    return (uint32_t)(h >> (64 - EXPAND_TABLE_BITS));
}

/* The index of s in states, adding it if it is new. */
static int intern(Expansion *e, const GameState *s) {
    uint64_t w[4];
    memcpy(w, s, sizeof w);

    uint32_t tag = e->generation << EXPAND_TABLE_BITS;
    uint32_t mask = EXPAND_TABLE_SIZE - 1;
    for (uint32_t h = state_hash(w);; h = (h + 1) & mask) {
        uint32_t slot = e->table[h];
        if ((slot & ~mask) != tag) {
            int i = e->nstates++;
            e->table[h] = tag | (uint32_t)i;
            e->states[i] = *s;
            e->seen_in_roll[i] = 0;
            return i;
        }
        int i = (int)(slot & mask);
        if (memcmp(&e->states[i], s, sizeof *s) == 0)
            return i;
    }
}

/* Moves one roll's plays into the output. Two orders of a non-double can meet
 * at one state, which is the same state seen twice in this roll. */
static void flush_roll(Search *q, int roll, int *nplays) {
    Expansion *e = q->e;
    uint8_t mark = (uint8_t)(roll + 1);

    for (int i = 0; i < q->nleaves; i++) {
        int s = intern(e, &e->leaves[i]);
        if (e->seen_in_roll[s] == mark)
            continue;
        e->seen_in_roll[s] = mark;
        e->idx[*nplays] = (uint16_t)s;
        e->path[*nplays] = e->leaf_paths[i];
        (*nplays)++;
    }
}

Expansion *expansion_new(void) {
    Expansion *e = aligned_alloc(alignof(Expansion), sizeof *e);
    if (e == NULL) {
        fputs("out of memory\n", stderr);
        abort();
    }
    memset(e->table, 0, sizeof e->table);
    e->generation = 0;
    return e;
}

void expansion_free(Expansion *e) {
    free(e);
}

/* What every roll of a position shares. The tables for each die are left to
 * prepare_die, since one roll needs only its own dice. */
static void begin(Search *q, const GameState *s, Expansion *e) {
    /* Table entries are tagged with the generation that wrote them, which
     * clears the table in one step. Generation 0 means empty. */
    e->generation = (e->generation + 1) & 0xFFFF;
    if (e->generation == 0) {
        memset(e->table, 0, sizeof e->table);
        e->generation = 1;
    }
    e->nstates = 0;

    q->e = e;
    q->mine = 0;
    q->blot = 0;
    q->blocked = 0;
    memcpy(q->checkers, s->checkers, sizeof q->checkers);
    for (int i = 1; i <= BAR; i++) {
        if (s->checkers[i] > 0)
            q->mine |= 1u << i;
        else if (s->checkers[i] == -1)
            q->blot |= 1u << i;
        else if (s->checkers[i] < -1)
            q->blocked |= 1u << i;
    }
    int outside = 0;
    for (int i = HOME + 1; i < BAR; i++)
        if (s->checkers[i] > 0)
            outside += s->checkers[i];
    q->commuting = s->checkers[BAR] == 0 && outside > 2;

    q->blot_start = q->blot;
}

/* Hits only remove blots, so what is blocked cannot change this turn. */
static void prepare_die(Search *q, int die) {
    q->open_for[die] = ~(q->blocked << die) & ~((2u << die) - 1);
    for (int src = 1; src <= BAR; src++) {
        int dst = src > die ? src - die : 0;
        Vec v = -unit(src);
        if (dst > 0) {
            v += unit(dst);
            if (q->blot >> dst & 1)
                v += hit_change(dst);
        }
        q->step[die][src] = v;
    }
}

/* Appends one roll's plays to the output. next is the pass. */
static void search_roll(Search *q, const GameState *next, int roll,
                        int *nplays) {
    const Vec *base = (const Vec *)next;
    int hi = ROLL_DICE[roll][0], lo = ROLL_DICE[roll][1];

    q->best = 0;
    q->nleaves = 0;
    q->low_first = false;
    q->dice[0] = hi;
    q->dice[1] = lo;

    if (hi == lo) {
        q->dice[2] = q->dice[3] = hi;
        q->ndice = 4;
        search(q, base, 0, BAR, 0, 0);
    } else {
        q->ndice = 2;
        search(q, base, 0, BAR, 0, 0);
        q->low_first = true;
        q->dice[0] = lo;
        q->dice[1] = hi;
        search(q, base, 0, BAR, 0, 0);
    }

    if (q->nleaves == 0) {
        q->e->leaves[0] = *next;
        q->e->leaf_paths[0] = 0;
        q->nleaves = 1;
    }
    flush_roll(q, roll, nplays);
}

void expand(const GameState *s, Expansion *e) {
    Search q;

    begin(&q, s, e);
    for (int die = 1; die <= 6; die++)
        prepare_die(&q, die);

    GameState next = state_next(s);
    int nplays = 0;

    for (int roll = 0; roll < ROLLS; roll++) {
        e->roll_start[roll] = (uint16_t)nplays;
        search_roll(&q, &next, roll, &nplays);
    }
    e->roll_start[ROLLS] = (uint16_t)nplays;
}

void expand_roll(const GameState *s, int roll, Expansion *e) {
    Search q;

    begin(&q, s, e);
    prepare_die(&q, ROLL_DICE[roll][0]);
    prepare_die(&q, ROLL_DICE[roll][1]);

    GameState next = state_next(s);
    int nplays = 0;

    search_roll(&q, &next, roll, &nplays);
    for (int r = 0; r <= ROLLS; r++)
        e->roll_start[r] = r <= roll ? 0 : (uint16_t)nplays;
}

int roll_index(int d1, int d2) {
    int hi = d1 > d2 ? d1 : d2;
    int lo = d1 > d2 ? d2 : d1;
    return hi * (hi - 1) / 2 + lo - 1;
}

static int path_nsteps(uint32_t path) {
    return (int)(path >> PATH_NSTEPS_SHIFT) & 7;
}

bool roll_passes(const Expansion *e, int roll) {
    return path_nsteps(e->path[e->roll_start[roll]]) == 0;
}

void play_format(const Expansion *e, const GameState *parent, int roll, int i,
                 char *buf, size_t size) {
    uint32_t path = e->path[e->roll_start[roll] + i];
    int hi = ROLL_DICE[roll][0], lo = ROLL_DICE[roll][1];
    int first = path & PATH_LOW_FIRST ? lo : hi;
    int second = path & PATH_LOW_FIRST ? hi : lo;
    int8_t c[BAR + 1];
    size_t used = 0;

    memcpy(c, parent->checkers, sizeof c);
    buf[0] = '\0';
    for (int n = 0; n < path_nsteps(path) && used < size; n++) {
        int src = (int)(path >> (n * PATH_STEP_BITS)) & 31;
        int die = n == 1 ? second : first;
        int dst = src > die ? src - die : 0;
        bool hit = dst > 0 && c[dst] == -1;
        char from[4], to[4];

        snprintf(from, sizeof from, src == BAR ? "bar" : "%d", src);
        snprintf(to, sizeof to, dst == 0 ? "off" : "%d", dst);
        int w = snprintf(buf + used, size - used, "%s%s/%s%s",
                         n > 0 ? " " : "", from, to, hit ? "*" : "");
        if (w < 0)
            return;
        used += (size_t)w;

        c[src]--;
        if (dst > 0)
            c[dst] = hit ? 1 : (int8_t)(c[dst] + 1);
    }
}
