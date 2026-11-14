/* Bearoff databases: the exact equity of every race in which each side has
 * at most C checkers left, all of them on its own points 1 to P, under one
 * of the four rules.
 *
 * The positions covered are those where an invariant holds, for both sides:
 *
 *   no checker on the bar or above point P, and at most C on the board.
 *
 * P is at most 12, so the two sides' checkers never meet and the race has no
 * contact. Every move keeps the invariant, since checkers only move down
 * and off, so the successors of a covered position are covered or end the
 * game. The database is thus solved from nothing but its own values and the
 * rules: no net, no guess at its edge.
 *
 * A side's position is ranked by the combinatorial number system over its
 * counts on points 1 to P, and a pair is stored at mover * N + opponent,
 * where N is the number of a side's positions, C(C + P, P). Without the cube
 * a pair holds one value; with it, five, by the cube's position and whether
 * the player on turn may double before rolling:
 *
 *   BEAROFF_CENTRE       centred, may double
 *   BEAROFF_OWNED        theirs, may double
 *   BEAROFF_OPPONENT     the opponent's
 *   BEAROFF_CENTRE_HOLD  centred, may not double now (the dice are thrown,
 *                        or they chose not to)
 *   BEAROFF_OWNED_HOLD   theirs, may not double now
 *
 * Values are as the net's: the equity of the player on turn, before they
 * roll, per unit of the cube. Like the net, they do not depend on the cube's
 * level, so at the 4096 cap they are those of a cube still alive.
 *
 * Lookup is the part that must be fast: one vector test for the invariant,
 * one table read per point for each side's rank, and one read of the value.
 * A database is read from its file with mmap, so the pages a run never
 * touches are never read. */
#ifndef FERN_BEAROFF_H
#define FERN_BEAROFF_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "game.h"
#include "state.h"

enum {
    BEAROFF_POINTS_MAX = 12, /* any more and the sides could meet */
    BEAROFF_CENTRE = 0,
    BEAROFF_OWNED,
    BEAROFF_OPPONENT,
    BEAROFF_CENTRE_HOLD,
    BEAROFF_OWNED_HOLD,
    BEAROFF_CUBE_VALUES
};

typedef int8_t BearoffVec __attribute__((vector_size(32), aligned(32)));

typedef struct Bearoff {
    Rules rules;
    int checkers;      /* C */
    int points;        /* P */
    int nvalues;       /* per pair: 1, or BEAROFF_CUBE_VALUES with the cube */
    uint64_t positions; /* N, a side's */
    uint64_t hash;     /* FNV-1a 64 of the parameters and the values */
    const float *values; /* [N][N][nvalues] */

    /* rank[i][s][c]: what c checkers on point i + 1 add to a side's rank,
     * with s on the points below it. */
    uint32_t rank[BEAROFF_POINTS_MAX][CHECKERS + 1][CHECKERS + 1];
    /* Lanes of the state where a checker breaks the invariant: the mover's
     * above P and on their bar, the opponent's likewise. */
    BearoffVec far_mine, far_theirs;

    /* Ownership of values: mapped from a file, or allocated by a build. */
    void *map;
    size_t map_size;
    float *owned;
} Bearoff;

/* NULL if a database of c checkers on p points can be built, else why not. */
const char *bearoff_check(int checkers, int points);

/* N, the positions of one side: C(c + p, p). */
uint64_t bearoff_positions(int checkers, int points);

/* Solves the database, across threads. The result does not depend on the
 * thread count. NULL with err set if the parameters are refused or memory
 * runs out. */
Bearoff *bearoff_build(Rules rules, int checkers, int points, int threads,
                       char *err, size_t size);

/* Writes the database to a temporary file and renames it into place. False
 * with errno set on failure. */
bool bearoff_save(const Bearoff *b, const char *path);

/* Maps a database from its file. NULL with err set if it cannot be read or
 * is not a database. */
Bearoff *bearoff_load(const char *path, char *err, size_t size);

void bearoff_free(Bearoff *b);

/* A side's rank, from its counts on points 1 to P. The counts must sum to
 * at most C. */
static inline uint64_t bearoff_rank(const Bearoff *b, const int8_t *counts) {
    uint64_t r = 0;
    int below = 0;
    for (int i = 0; i < b->points; i++) {
        r += b->rank[i][below][counts[i]];
        below += counts[i];
    }
    return r;
}

/* Where in values the pair of s is, or -1 if s is not covered: if it breaks
 * the invariant or is over, the opponent having no checkers left. b may be
 * NULL, which covers nothing. */
static inline int64_t bearoff_index(const Bearoff *b, const GameState *s) {
    if (b == NULL)
        return -1;
    BearoffVec v;
    memcpy(&v, s, sizeof v);
    BearoffVec far = ((v > 0) & b->far_mine) | ((v < 0) & b->far_theirs);
    uint64_t lanes[4];
    memcpy(lanes, &far, sizeof lanes);
    if ((lanes[0] | lanes[1] | lanes[2] | lanes[3]) != 0)
        return -1;

    uint64_t x = 0, y = 0;
    int mine = 0, theirs = 0;
    for (int i = 1; i <= b->points; i++) {
        int c = s->checkers[i], d = -s->checkers[BAR - i];
        if (mine + c > b->checkers || theirs + d > b->checkers)
            return -1;
        x += b->rank[i - 1][mine][c];
        y += b->rank[i - 1][theirs][d];
        mine += c;
        theirs += d;
    }
    if (theirs == 0 || mine == 0)
        return -1;

    int k = 0;
    if (b->nvalues > 1) {
        if (s->cube == CUBE_CENTERED)
            k = s->can_double ? BEAROFF_CENTRE : BEAROFF_CENTRE_HOLD;
        else if (s->cube == s->turn)
            k = s->can_double ? BEAROFF_OWNED : BEAROFF_OWNED_HOLD;
        else
            k = BEAROFF_OPPONENT;
    }
    return (int64_t)((x * b->positions + y) * (uint64_t)b->nvalues) + k;
}

/* The exact value of s into *value, if the database covers it. b may be
 * NULL. */
static inline bool bearoff_value(const Bearoff *b, const GameState *s,
                                 float *value) {
    int64_t i = bearoff_index(b, s);
    if (i < 0)
        return false;
    *value = b->values[i];
    return true;
}

/* Replaces values[i] with the exact value of states[i] wherever b covers
 * it. b may be NULL, which changes nothing. Returns how many it replaced. */
int bearoff_values(const Bearoff *b, const GameState *states, int n,
                   float *values);

/* The exact cube equities of s, as net_cube_equities gives the net's: hold
 * without doubling, and owned with the cube in the opponent's hands. False
 * if b is NULL, has no cube, or does not cover s. */
bool bearoff_cube_equities(const Bearoff *b, const GameState *s, float *hold,
                           float *owned);

#endif
