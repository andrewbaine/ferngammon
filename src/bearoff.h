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
 * A side's positions are numbered by how many checkers it has, fewer first,
 * and within that by the combinatorial number system over its counts. The
 * number depends on P alone, so a side has the same rank in every database
 * of its P. Pairs are stored in blocks by the two sides' checker counts, a
 * block row by row, mover then opponent, and the blocks in shells: every
 * block whose larger count is k comes after every block whose larger count
 * is less. So for every k up to C, the database of k checkers is the start
 * of the file of C: (14,6) is the first half of (15,6), and a run that
 * keeps only that start in memory reads the rest only for the few positions
 * where a side still has all its checkers.
 *
 * Without the cube a pair holds one value. With it, three, side by side, by
 * the cube's place, each with the player on turn not doubling now (the dice
 * are thrown, or they chose not to): centred, theirs, the opponent's. Where
 * they may double, the value is the better of holding and the double, as
 * cube_action decides it, worked out from the stored values at lookup; the
 * solver works it out the same way, so the two agree to the bit.
 *
 * Values are as the net's: the equity of the player on turn, before they
 * roll, per unit of the cube. Like the net's, they do not depend on the
 * cube's level, so at the 4096 cap they are those of a cube still alive.
 *
 * Lookup is the part that must be fast: one vector test for the invariant,
 * one table read per point for each side, two for the block and one for the
 * value. A database is read from its file with mmap, so the pages a run
 * never touches are never read. */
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
    /* The values stored for a pair under the cube, by its place, with the
     * player on turn not doubling now. */
    BEAROFF_CENTRE = 0,
    BEAROFF_OWNED,
    BEAROFF_OPPONENT,
    BEAROFF_CUBE_VALUES
};

typedef int8_t BearoffVec __attribute__((vector_size(32), aligned(32)));

typedef struct Bearoff {
    Rules rules;
    int checkers;        /* C */
    int points;          /* P */
    int nvalues;         /* per pair: 1, or BEAROFF_CUBE_VALUES */
    uint64_t positions;  /* N, a side's */
    uint64_t hash;       /* FNV-1a 64 of the parameters and the values */
    const float *values; /* by pair, in the order above */

    /* within[j][s]: what a side's rank gains at point j + 1, 1 <= j + 1 < P,
     * when s checkers are on points 1 to j + 1. Their sum is the side's
     * rank among the positions of its checker count. */
    uint32_t within[BEAROFF_POINTS_MAX][CHECKERS + 1];
    uint32_t first[CHECKERS + 2]; /* the rank of the first side of k */
    uint32_t count[CHECKERS + 1]; /* the sides of exactly k checkers */
    /* block[k][l]: where the block of the mover's k and the opponent's l
     * checkers starts, in pairs. */
    uint64_t block[CHECKERS + 1][CHECKERS + 1];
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

/* The floats of b's values: one or three for every pair of sides that
 * have checkers, (N - 1)^2 pairs. */
size_t bearoff_floats(const Bearoff *b);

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

/* Asks the operating system to read the part of b that is the database of
 * k checkers into memory, without waiting for it. Returns its size in
 * bytes; 0 for a database that was built, not mapped, or for k of 0. */
size_t bearoff_warm(const Bearoff *b, int k);

void bearoff_free(Bearoff *b);

/* A side's rank, from its counts on points 1 to P. The counts must sum to
 * at most C. */
static inline uint64_t bearoff_rank(const Bearoff *b, const int8_t *counts) {
    uint64_t r = 0;
    int below = 0;
    for (int i = 0; i < b->points; i++) {
        below += counts[i];
        if (i + 1 < b->points)
            r += b->within[i + 1][below];
    }
    return b->first[below] + r;
}

/* Where in values the pair of s starts, or -1 if s is not covered: if it
 * breaks the invariant or is over, the opponent having no checkers left.
 * b may be NULL, which covers nothing. */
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

    /* Neither side has a checker off its points 1 to P, so each has at most
     * 15 there and the sums stay inside the tables. */
    uint32_t x = 0, y = 0;
    int mine = 0, theirs = 0;
    for (int i = 1; i < b->points; i++) {
        mine += s->checkers[i];
        theirs -= s->checkers[BAR - i];
        x += b->within[i][mine];
        y += b->within[i][theirs];
    }
    mine += s->checkers[b->points];
    theirs -= s->checkers[BAR - b->points];
    if (mine > b->checkers || theirs > b->checkers || mine == 0 ||
        theirs == 0)
        return -1;
    uint64_t pair = b->block[mine][theirs] +
                    (uint64_t)x * b->count[theirs] + y;
    return (int64_t)(pair * (uint64_t)b->nvalues);
}

/* The value of a player who may double: the better of holding and the
 * double, which the opponent drops when taking would cost more than a
 * point, as cube_action decides. opponent is the value with the cube in
 * the opponent's hands. */
static inline float bearoff_may_double(float hold, float opponent) {
    float doubled = 2 * opponent;
    float offered = doubled < 1 ? doubled : 1;
    return offered <= hold ? hold : offered;
}

/* The value of s from its pair's values p, by the cube's place and whether
 * the player on turn may double. */
static inline float bearoff_pick(const Bearoff *b, const float *p,
                                 const GameState *s) {
    if (b->nvalues == 1)
        return p[0];
    if (s->cube != CUBE_CENTERED && s->cube != s->turn)
        return p[BEAROFF_OPPONENT];
    float hold = p[s->cube == CUBE_CENTERED ? BEAROFF_CENTRE : BEAROFF_OWNED];
    return s->can_double ? bearoff_may_double(hold, p[BEAROFF_OPPONENT])
                         : hold;
}

/* The exact value of s into *value, if the database covers it. b may be
 * NULL. */
static inline bool bearoff_value(const Bearoff *b, const GameState *s,
                                 float *value) {
    int64_t i = bearoff_index(b, s);
    if (i < 0)
        return false;
    *value = bearoff_pick(b, b->values + i, s);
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
