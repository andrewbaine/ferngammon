/* Full expansion of a position: every legal successor of all 21 rolls, which
 * is what one Bellman backup needs.
 *
 *   V(s) = sum over rolls of w * max over the roll's plays of -V(successor)
 *
 * states holds each distinct successor once, ready to evaluate as a batch.
 * Each roll has a range of plays, and idx maps a play to its state. A roll with
 * no legal play has one play, the pass, so every roll has at least one. */
#ifndef FERN_EXPAND_H
#define FERN_EXPAND_H

#include <stddef.h>

#include "state.h"

/* A play of a roll is fixed by which checkers take which dice. A double shares
 * 4 steps among 15 checkers, so at most C(18,4) = 3060 plays. A non-double
 * gives each die to one of 15 checkers, plus a second route for each checker
 * that takes both, so at most 240. */
enum {
    ROLLS = 21,
    ROLL_PLAYS_MAX = 3060,
    PLAYS_MAX = 15 * 240 + 6 * ROLL_PLAYS_MAX,
    EXPAND_TABLE_BITS = 16,
    EXPAND_TABLE_SIZE = 1 << EXPAND_TABLE_BITS
};

typedef struct {
    GameState states[PLAYS_MAX]; /* the distinct successors */
    int nstates;
    uint16_t roll_start[ROLLS + 1]; /* a roll's plays, as a range of idx */
    uint16_t idx[PLAYS_MAX];        /* play to index in states */
    uint32_t path[PLAYS_MAX];       /* how the play is made; see expand.c */

    /* Working storage. */
    GameState leaves[ROLL_PLAYS_MAX];
    uint32_t leaf_paths[ROLL_PLAYS_MAX];
    uint8_t seen_in_roll[PLAYS_MAX];
    uint32_t table[EXPAND_TABLE_SIZE];
    uint32_t generation;
} Expansion;

/* An Expansion is over a megabyte, so it lives on the heap and gets reused. */
Expansion *expansion_new(void);
void expansion_free(Expansion *e);

/* Rolls are numbered 0..20, in the order 11, 21, 22, 31, ..., 66. The order of
 * the dice does not matter. */
int roll_index(int d1, int d2);

void expand(const GameState *s, Expansion *e);

/* Expands the rolls whose bit is set in mask (bit r for roll r), for a
 * backup over some rolls only. The result reads as expand's does, except
 * that the other rolls have no plays: roll_plays is 0 for them. With every
 * bit set it is expand. */
void expand_rolls(const GameState *s, uint32_t mask, Expansion *e);

/* Expands one roll, for when no backup is wanted. The result reads as expand's
 * does, except that the other rolls have no plays. */
void expand_roll(const GameState *s, int roll, Expansion *e);

static inline int roll_plays(const Expansion *e, int roll) {
    return e->roll_start[roll + 1] - e->roll_start[roll];
}

/* The index in states of play i of a roll. */
static inline int roll_state_index(const Expansion *e, int roll, int i) {
    return e->idx[e->roll_start[roll] + i];
}

static inline const GameState *roll_state(const Expansion *e, int roll, int i) {
    return &e->states[roll_state_index(e, roll, i)];
}

/* True if this roll's only play is to pass. The roll must have been expanded. */
bool roll_passes(const Expansion *e, int roll);

/* Writes play i of a roll in standard notation, such as "bar/22 13/8*", or an
 * empty string for a pass. parent is the state that was expanded. */
void play_format(const Expansion *e, const GameState *parent, int roll, int i,
                 char *buf, size_t size);

/* The inverse of play_format: the play of a roll that text names. It takes
 * moves such as "13/8", chains such as "24/18/13" or just "24/13", "bar" or
 * "b" for the bar, "off" or "0" for bearing off, counts such as "8/5(2)",
 * and commas or spaces between moves. A source on its own plays one die
 * from there, whichever die the other moves leave it: "13(2) 6(2)" for
 * 13/10(2) 6/3(2) with 3-3, "24/18 13" for 24/18 13/8 with 6-5. From a
 * home point it may also bear off with more than one die, as in "6" for
 * 6/off with 4-2. If the dice can go either way round to different
 * positions, as in "8 6" with 3-1, it is refused as ambiguous. The order of the moves does not matter, and
 * hits need no "*": a play is found by the position it reaches. Where a move
 * could be made with or without a hit, the plain reading wins, unless only
 * one of them is legal. Returns the play's position in the roll, or -1 with
 * the reason in err. An empty text names the pass. */
int play_parse(const Expansion *e, const GameState *parent, int roll,
               const char *text, char *err, size_t size);

#endif
