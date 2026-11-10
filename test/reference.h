/* A deliberately plain one-roll move generator, kept only to check expand
 * against. This is the generator that was verified directly against gnubg. */
#ifndef FERN_REFERENCE_H
#define FERN_REFERENCE_H

#include <stddef.h>

#include "state.h"

/* A play is fixed by how many of the 4 steps each of the 15 checkers takes,
 * so a roll has at most C(18,4) distinct results. */
enum { MOVES_MAX = 3060, STEPS_MAX = 4 };

typedef struct {
    int8_t src; /* 1..25 */
    int8_t dst; /* 1..24, or 0 for borne off */
    bool hit;
} Step;

typedef struct {
    GameState after; /* the successor, with the turn already handed over */
    int8_t nsteps;
    Step steps[STEPS_MAX];
} Move;

typedef struct {
    int n;
    Move moves[MOVES_MAX];
} MoveList;

/* Fills list with the legal plays of dice d1, d2 and returns how many there
 * are. Zero means the player has to pass, by state_next. Order is deterministic. */
int movegen(const GameState *s, int d1, int d2, MoveList *list);

/* Writes standard notation such as "bar/22 13/8*" into buf. */
void move_format(const Move *m, char *buf, size_t size);

#endif
