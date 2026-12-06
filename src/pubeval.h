/* Tesauro's pubeval as a side: the benchmark opponent of the TD-Gammon era
 * and of much published work since, a linear evaluation of the board after
 * the move, one set of weights for races and one for contact. It plays
 * checkers only: it never doubles and always takes. */
#ifndef FERN_PUBEVAL_H
#define FERN_PUBEVAL_H

#include "game.h"

/* True if no checker of either side can meet one of the other's again. */
bool pubeval_race(const GameState *s);

/* pubeval's score of the play from before to after, a successor of before
 * with the turn handed over: higher is better for the player who moved. */
float pubeval_score(const GameState *before, const GameState *after);

/* The side. It needs no state, so one serves every thread. */
Player pubeval_player(void);

#endif
