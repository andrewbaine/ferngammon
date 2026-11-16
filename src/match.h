/* Head-to-head play between two nets, to tell whether training is still
 * making progress once a random mover is beaten every time.
 *
 * Games come in pairs on the same dice: one seed per pair, with the nets
 * swapping sides between its two games. The dice then stay the same until
 * the plays differ, so luck cancels out to that extent. Pairs are spread
 * across threads, and every pair's dice come from the seed and its index
 * alone, so the result does not depend on the thread count. */
#ifndef FERN_MATCH_H
#define FERN_MATCH_H

#include <stdint.h>

#include "bearoff.h"
#include "game.h"
#include "net.h"

typedef struct {
    long games;
    long wins;     /* by a */
    long points;   /* a's points less b's */
    double se;     /* standard error of a's points per game, by pairs */
} MatchResult;

/* NULL if the counts fit the score and allocation arithmetic. */
const char *match_check(long pairs, int threads);

/* Plays pairs * 2 games of a against b under rules, which both must have
 * been trained under, on threads threads. Returns games == 0 and sets
 * errno if the counts are invalid or storage cannot be allocated. */
MatchResult match_play(const Net *a, const Net *b, Rules rules, long pairs,
                       uint64_t seed, int threads);

/* As match_play, but both sides play with the bearoff database b, which may
 * be NULL, so that the match measures the nets as they are used; and
 * cancellation between plies returns games == 0 and errno == EINTR. No
 * partial match is reported as a complete one. */
MatchResult match_play_stop(const Net *a, const Net *b, Rules rules,
                            long pairs, uint64_t seed, int threads,
                            const Bearoff *bearoff, const StopFlag *stop);

#endif
