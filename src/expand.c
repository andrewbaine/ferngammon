#include "expand.h"
#include "log.h"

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
        log_line(stderr, "out of memory");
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

void expand_rolls(const GameState *s, uint32_t mask, Expansion *e) {
    Search q;

    begin(&q, s, e);
    bool die_used[7] = {false};
    for (int roll = 0; roll < ROLLS; roll++)
        if (mask >> roll & 1)
            die_used[ROLL_DICE[roll][0]] = die_used[ROLL_DICE[roll][1]] = true;
    for (int die = 1; die <= 6; die++)
        if (die_used[die])
            prepare_die(&q, die);

    GameState next = state_next(s);
    int nplays = 0;

    for (int roll = 0; roll < ROLLS; roll++) {
        e->roll_start[roll] = (uint16_t)nplays;
        if (mask >> roll & 1)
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

/* Parsing a play. The text becomes a list of moves, each a source, a
 * destination and whether a hit was marked there. A search then makes the
 * moves in every order and with every split of the dice, and each position
 * it reaches is looked up among the roll's plays. */
enum { PARSE_MOVES_MAX = 4, PARSE_BARE = -1 };

typedef struct {
    int8_t src, dst; /* dst 0 is off, PARSE_BARE a source on its own */
    bool hit;        /* "*" was written at dst */
} ParsedMove;

typedef struct {
    const Expansion *e;
    const GameState *parent;
    int roll;
    ParsedMove moves[PARSE_MOVES_MAX];
    int nmoves;
    int dice[4];
    int ndice;
    int found;     /* the play, or -1 */
    int found_bar; /* the opponent's bar after it: fewer is fewer hits */
    bool ambiguous;
    int most_dice; /* the most dice any reading used */
} Parse;

static bool word_is(const char *s, size_t n, const char *word) {
    if (strlen(word) != n)
        return false;
    for (size_t i = 0; i < n; i++)
        if ((s[i] | 0x20) != word[i])
            return false;
    return true;
}

/* A point: 1..25, "bar" or "b" for 25, "off", "o" or 0 for off. Returns -1
 * if there is none at *p. */
static int parse_point(const char **p) {
    const char *s = *p;
    size_t n = 0;
    while (s[n] >= '0' && s[n] <= '9' && n < 3)
        n++;
    if (n > 0) {
        if (n > 2)
            return -1;
        *p = s + n;
        int v = s[0] - '0';
        if (n == 2)
            v = v * 10 + s[1] - '0';
        return v <= BAR ? v : -1;
    }
    while (((s[n] | 0x20) >= 'a' && (s[n] | 0x20) <= 'z'))
        n++;
    *p = s + n;
    if (word_is(s, n, "bar") || word_is(s, n, "b"))
        return BAR;
    if (word_is(s, n, "off") || word_is(s, n, "o"))
        return 0;
    return -1;
}

/* Splits text into moves. Returns NULL or what is wrong. */
static const char *parse_moves(Parse *q, const char *text) {
    const char *p = text;
    q->nmoves = 0;
    for (;;) {
        while (*p == ' ' || *p == ',' || *p == '\t')
            p++;
        if (*p == '\0')
            return NULL;

        ParsedMove chain[PARSE_MOVES_MAX];
        int nchain = 0;
        int src = parse_point(&p);
        if (src < 1)
            return "a move starts at a point, 1 to 24, or the bar";
        /* A source on its own: the search says where it goes. */
        if (*p != '/')
            chain[nchain++] = (ParsedMove){(int8_t)src, PARSE_BARE, false};
        while (*p == '/') {
            p++;
            int dst = parse_point(&p);
            if (dst < 0 || dst == BAR)
                return "a move ends at a point, 1 to 24, or off";
            if (dst >= src)
                return "a move goes from a higher point to a lower one";
            bool hit = *p == '*';
            if (hit && dst == 0)
                return "nothing is hit when bearing off";
            if (hit)
                p++;
            if (nchain == PARSE_MOVES_MAX)
                return "that is more moves than the roll has";
            chain[nchain++] = (ParsedMove){(int8_t)src, (int8_t)dst, hit};
            if (dst == 0)
                break;
            src = dst;
        }
        int times = 1;
        if (*p == '(') {
            p++;
            if (*p < '1' || *p > '4' || p[1] != ')')
                return "a count is written (2), (3) or (4)";
            times = *p - '0';
            p += 2;
        }
        if (*p != '\0' && *p != ' ' && *p != ',' && *p != '\t')
            return "moves are written as in 13/8 or bar/22*, apart";

        for (int t = 0; t < times; t++)
            for (int i = 0; i < nchain; i++) {
                if (q->nmoves == PARSE_MOVES_MAX)
                    return "that is more moves than the roll has";
                q->moves[q->nmoves++] = chain[i];
            }
    }
}

/* All moves made: find the position among the plays. */
static void parse_finish(Parse *q, const int8_t c[BAR + 1], int ndice) {
    if (ndice > q->most_dice)
        q->most_dice = ndice;

    GameState after = *q->parent;
    memcpy(after.checkers, c, BAR + 1);
    after = state_next(&after);
    for (int i = 0; i < roll_plays(q->e, q->roll); i++) {
        const GameState *s = roll_state(q->e, q->roll, i);
        if (memcmp(s->checkers, after.checkers, BAR + 1) != 0)
            continue;
        int bar = s->checkers[BAR];
        if (q->found < 0 || bar < q->found_bar) {
            q->found = i;
            q->found_bar = bar;
            q->ambiguous = false;
        } else if (bar == q->found_bar && i != q->found) {
            q->ambiguous = true;
        }
        return;
    }
}

static void parse_search(Parse *q, const int8_t c[BAR + 1], unsigned done,
                         unsigned used);

/* True if die d is free and no equal die before it is: equal dice give
 * equal branches, so only the first one left is tried. */
static bool parse_die_free(const Parse *q, unsigned used, int d) {
    if (used & (1u << d))
        return false;
    for (int x = 0; x < d; x++)
        if (!(used & (1u << x)) && q->dice[x] == q->dice[d])
            return false;
    return true;
}

/* Move k is a source on its own: plays one die from it to a point on the
 * board, whichever die, then goes on to the other moves. */
static void parse_bare(Parse *q, const int8_t c[BAR + 1], unsigned done,
                       unsigned used, int k) {
    int src = q->moves[k].src;
    for (int d = 0; d < q->ndice; d++) {
        int to = src - q->dice[d];
        if (!parse_die_free(q, used, d) || to <= 0 || c[to] <= -2)
            continue;
        int8_t n[BAR + 1];
        memcpy(n, c, sizeof n);
        n[src]--;
        if (n[to] == -1) {
            n[to] = 1;
            n[OPP_BAR]--;
        } else {
            n[to]++;
        }
        parse_search(q, n, done | (1u << k), used | (1u << d));
    }
}

/* Moves the checker at "at" on toward move k's destination, one die at a
 * time, then goes on to the other moves. A source on its own goes off. */
static void parse_step(Parse *q, const int8_t c[BAR + 1], unsigned done,
                       unsigned used, int k, int at) {
    const ParsedMove *m = &q->moves[k];
    int dst = m->dst == PARSE_BARE ? 0 : m->dst;
    for (int d = 0; d < q->ndice; d++) {
        if (!parse_die_free(q, used, d))
            continue;

        int to = at - q->dice[d];
        int8_t n[BAR + 1];
        memcpy(n, c, sizeof n);
        n[at]--;
        if (to <= 0) {
            if (dst == 0)
                parse_search(q, n, done | (1u << k), used | (1u << d));
            continue;
        }
        if (to < dst || n[to] <= -2)
            continue;
        bool hit = n[to] == -1;
        if (hit) {
            n[to] = 1;
            n[OPP_BAR]--;
        } else {
            n[to]++;
        }
        if (to == dst) {
            if (m->hit && !hit)
                continue;
            parse_search(q, n, done | (1u << k), used | (1u << d));
        } else {
            parse_step(q, n, done, used | (1u << d), k, to);
        }
    }
}

/* Makes each move not yet done next, in turn. */
static void parse_search(Parse *q, const int8_t c[BAR + 1], unsigned done,
                         unsigned used) {
    if (done == (1u << q->nmoves) - 1) {
        int ndice = 0;
        for (int d = 0; d < q->ndice; d++)
            ndice += (used >> d) & 1;
        parse_finish(q, c, ndice);
        return;
    }
    for (int k = 0; k < q->nmoves; k++) {
        if (done & (1u << k))
            continue;
        /* Equal moves give equal branches; take the first one left. */
        bool repeat = false;
        for (int x = 0; x < k; x++)
            if (!(done & (1u << x)) && q->moves[x].src == q->moves[k].src &&
                q->moves[x].dst == q->moves[k].dst &&
                q->moves[x].hit == q->moves[k].hit)
                repeat = true;
        if (repeat || c[q->moves[k].src] <= 0)
            continue;
        /* A source on its own plays one die, wherever that lands; from a
         * home point it may instead bear off, with as many dice as that
         * takes, as in "6" for 6/off with 4-2. */
        if (q->moves[k].dst == PARSE_BARE)
            parse_bare(q, c, done, used, k);
        if (q->moves[k].dst != PARSE_BARE || q->moves[k].src <= 6)
            parse_step(q, c, done, used, k, q->moves[k].src);
    }
}

int play_parse(const Expansion *e, const GameState *parent, int roll,
               const char *text, char *err, size_t size) {
    Parse q = {.e = e, .parent = parent, .roll = roll, .found = -1};
    const char *why = parse_moves(&q, text);

    if (why == NULL && roll_passes(e, roll))
        why = q.nmoves == 0 ? NULL : "there is no legal move";
    else if (why == NULL && q.nmoves == 0)
        why = "enter a play, such as 13/8 6/5";
    if (why != NULL || roll_passes(e, roll)) {
        if (why != NULL)
            snprintf(err, size, "%s", why);
        return why != NULL ? -1 : 0;
    }

    int hi = ROLL_DICE[roll][0], lo = ROLL_DICE[roll][1];
    q.ndice = hi == lo ? 4 : 2;
    for (int d = 0; d < q.ndice; d++)
        q.dice[d] = d == 1 && hi != lo ? lo : hi;

    parse_search(&q, parent->checkers, 0, 0);
    if (q.found >= 0 && !q.ambiguous)
        return q.found;

    int need = path_nsteps(e->path[e->roll_start[roll]]);
    if (q.found >= 0)
        snprintf(err, size, "that can be played more than one way; give "
                            "each step, as in 24/18/13");
    else if (q.most_dice == 0)
        snprintf(err, size, "that cannot be played with %d-%d", hi, lo);
    else if (q.most_dice < need)
        snprintf(err, size, "that leaves part of the %d-%d unplayed", hi, lo);
    else
        snprintf(err, size, "that is not a legal play of %d-%d", hi, lo);
    return -1;
}
