/* The net's input encoding, speedy's TesauroEncoder: 196 features, all from
 * the side of the player on turn.
 *
 *   0..191    per point 1..24 of the player on turn, 8 slots: their count n
 *             as n==1, n==2, n==3, n-3 if n>3; then the opponent's as -1,
 *             -1, -1 and 3-n
 *   192, 193  the bar of the player on turn / 2, the opponent's bar / -2
 *   194, 195  the borne-off counts / 15, the player on turn's and the
 *             opponent's negated
 *
 * Most features are zero, so a state is given as its nonzero ones. */
#ifndef FERN_ENCODE_H
#define FERN_ENCODE_H

#include <stdint.h>

#include "state.h"

enum {
    TESAURO_FEATURES = 196,
    TESAURO_BAR = 192,        /* the player on turn's bar; the opponent's next */
    TESAURO_OFF = 194,        /* the player on turn's off; the opponent's next */
    TESAURO_ACTIVE_MAX = 24 + 4 /* nonzero features at most: 28 */
};

/* Writes the nonzero features of s, ascending, and returns how many. */
int tesauro_encode(const GameState *s, uint16_t idx[TESAURO_ACTIVE_MAX],
                   float val[TESAURO_ACTIVE_MAX]);

/* All the features of s. */
void tesauro_encode_dense(const GameState *s, float out[TESAURO_FEATURES]);

#endif
