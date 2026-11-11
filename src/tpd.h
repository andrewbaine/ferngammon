/* The net's input encodings, both from the sibling project speedy.
 *
 * tesauro: speedy's TesauroEncoder, 196 features: the 194 below, then the
 * borne-off counts / 15, the player on turn's and the opponent's negated.
 *
 * tesauro+derived: a
 * Tesauro-style block per point, the bars, and for each side gnubg's
 * borne-off thermometer and the 22 hand-crafted contact features of
 * gnubg-1.08.003 eval.c CalculateHalfInputs, all from the side of the player
 * on turn. 244 features in speedy's order:
 *
 *   0..191    per point 1..24 of the player on turn, 8 slots: their count n
 *             as n==1, n==2, n==3, n-3 if n>3; then the opponent's as -1,
 *             -1, -1 and 3-n
 *   192, 193  the bar of the player on turn / 2, the opponent's bar / -2
 *   194..218  the player on turn's 25: I_OFF1..3, then CalculateHalfInputs
 *   219..243  the opponent's 25, the same
 *
 * Most features are zero, so a state is given as its nonzero ones. */
#ifndef FERN_TPD_H
#define FERN_TPD_H

#include <stdint.h>

#include "state.h"

enum {
    TESAURO_FEATURES = 196,
    TESAURO_OFF = 194,        /* the player on turn's off; the opponent's next */
    TESAURO_ACTIVE_MAX = 24 + 4, /* nonzero features at most: 28 */
    TPD_FEATURES = 244,
    TPD_MORE = 25,            /* per side: 3 borne-off, 22 derived */
    TPD_BAR = 192,            /* the player on turn's bar; the opponent's next */
    TPD_MORE_ON_TURN = 194,
    TPD_MORE_OPP = 219,
    TPD_ACTIVE_MAX = 24 + 2 + 2 * TPD_MORE /* nonzero features at most: 76 */
};

/* gnubg's order within a side's block, kept so it can be read against
 * eval.c. */
enum {
    I_OFF1, I_OFF2, I_OFF3, I_BREAK_CONTACT, I_BACK_CHEQUER, I_BACK_ANCHOR,
    I_FORWARD_ANCHOR, I_PIPLOSS, I_P1, I_P2, I_BACKESCAPES, I_ACONTAIN,
    I_ACONTAIN2, I_CONTAIN, I_CONTAIN2, I_MOBILITY, I_MOMENT2, I_ENTER,
    I_ENTER2, I_TIMING, I_BACKBONE, I_BACKG, I_BACKG1, I_FREEPIP,
    I_BACKRESCAPES
};

/* Write the nonzero features of s, ascending, and return how many. */
int tesauro_encode(const GameState *s, uint16_t idx[TESAURO_ACTIVE_MAX],
                   float val[TESAURO_ACTIVE_MAX]);
int tpd_encode(const GameState *s, uint16_t idx[TPD_ACTIVE_MAX],
               float val[TPD_ACTIVE_MAX]);

/* All the features of s. */
void tesauro_encode_dense(const GameState *s, float out[TESAURO_FEATURES]);
void tpd_encode_dense(const GameState *s, float out[TPD_FEATURES]);

/* One side's 25: own and opp index each side from its own ace (0) to its
 * 24-point (23), with [24] the bar, as gnubg's anBoard does. */
void tpd_side(const unsigned own[25], const unsigned opp[25],
              float out[TPD_MORE]);

#endif
