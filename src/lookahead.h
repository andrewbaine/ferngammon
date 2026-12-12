/* The n-ply search of search.h for many positions at once, as training
 * needs it: a tree level at a time, every position of a level through the
 * net in one batch, and the expansions shared among a pool's threads.
 *
 * For each root x it gives what search.h's would: En(x), and the backups
 * a turn at x is decided and trained by, Hn(x) and, where the rules have a
 * cube and the player on turn at x may double, Hn(x^), and the same at
 * 1-ply, which a 2-ply search makes on its way. Each is the same
 * to the bit as search_value, search_hold and search_cube's, given an
 * evaluator with net_values' bits: the sums are made in the same order,
 * and every position's value does not depend on its batch. A finished
 * game is worth what the rules score it, and a position a bearoff
 * database covers its exact values, at any depth. */
#ifndef FERN_LOOKAHEAD_H
#define FERN_LOOKAHEAD_H

#include "game.h"
#include "net.h"
#include "state.h"

enum { LOOKAHEAD_MAX_PLY = 2 };

/* Sets values[i] to the net's value of states[i], for i below n. */
typedef void LookaheadEval(void *ctx, const GameState *states, int n,
                           float *values);

/* What a root is worth to the player on turn at it, per unit of the cube:
 * value is En(x); hold is Hn(x), their rolling without doubling; owned is
 * Hn(x^), the cube turned and in the opponent's hands, so that DT is
 * 2 * owned. owned is 0 where the rules have no cube or x has no double
 * available. Where x ends the game all three are what the rules score it.
 * Where the database covers x they are its exact values: value
 * bearoff_value's, hold and owned bearoff_cube_equities', or with no
 * double available hold the value of x with none. hold1 and owned1 are
 * H1(x) and H1(x^), the same as hold and owned at n = 1 and where x is
 * settled. */
typedef struct {
    float value, hold, owned, hold1, owned1;
} LookaheadResult;

typedef struct Lookahead Lookahead;

/* For positions under rules, expanded across at most threads threads. */
Lookahead *lookahead_new(Rules rules, int threads);
void lookahead_free(Lookahead *la);

/* The results of count roots at depth n, 1 <= n <= LOOKAHEAD_MAX_PLY, into
 * out. eval values each level's positions, then b's exact values replace
 * them where it covers one (b may be NULL; it must be of the rules). With
 * pool not NULL the expansions are shared among its threads, at most the
 * lookahead's; the results do not depend on how. */
void lookahead_run(Lookahead *la, int n, const struct Bearoff *b,
                   NetPool *pool, LookaheadEval *eval, void *ctx,
                   const GameState *roots, int count, LookaheadResult *out);

/* The positions the last lookahead_run evaluated. */
long lookahead_states(const Lookahead *la);

#endif
