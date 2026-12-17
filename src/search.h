/* The n-ply search of docs/rollouts.md: the net's value looked n plies
 * ahead, with every node deciding its own cube.
 *
 * E is the equity of the player on turn, before they roll, per unit of the
 * cube where they stand:
 *
 *   E0(t)  the net's value, which already counts the option to double;
 *   Hn(t)  holding: the mean over the 21 rolls of -E(n-1)(b), where b is
 *          the roll's best play by 0-ply;
 *   En(t)  Hn(t), unless the rules have a cube and the player on turn may
 *          double, when with ND = Hn(t) and DT = 2 Hn(state_double(t)) it is
 *          ND if min(DT, 1) <= ND, else min(DT, 1).
 *
 * A finished game is worth exactly what the rules score it, at any depth.
 * Where no double is available, E1 is the target training moves E0
 * toward, to the bit. The cube decision at 0-ply is net_cube_0ply's, the
 * one training and play make.
 *
 * Moves inside the tree are always chosen at 0-ply. A Search is for one
 * thread; give each thread its own. */
#ifndef FERN_SEARCH_H
#define FERN_SEARCH_H

#include <stdatomic.h>
#include <stdbool.h>

#include "expand.h"
#include "net.h"
#include "state.h"

enum { SEARCH_MAX_PLY = 4 };

typedef struct Search Search;

Search *search_new(const Net *n);
void search_free(Search *s);

struct Bearoff;

/* Gives the search a bearoff database of the net's rules, or none with
 * NULL. A position it covers is worth its exact value at any depth, its
 * cube decision is the database's, and plays are ranked by the exact
 * values of the positions they reach. b must outlive its use. */
void search_use_bearoff(Search *s, const struct Bearoff *b);

/* Once *cancel is set, from any thread, a search under way returns soon,
 * with a value that means nothing. NULL, the default, for none. cancel
 * must outlive its use. */
void search_use_cancel(Search *s, const atomic_bool *cancel);

/* En(t), for 0 <= n <= SEARCH_MAX_PLY. */
float search_value(Search *s, const GameState *t, int n);

/* Hn(t), for 1 <= n <= SEARCH_MAX_PLY: the player on turn rolls without
 * doubling. */
float search_hold(Search *s, const GameState *t, int n);

/* The cube decision at n-ply, 0 <= n <= SEARCH_MAX_PLY: nd = Hn(t) and
 * dt = 2 Hn(state_double(t)), per unit of the cube before the double. The
 * player on turn of t must be allowed to double. At 0-ply they are
 * net_cube_0ply's: the net's values of t with the double declined and of
 * state_double(t). */
void search_cube(Search *s, const GameState *t, int n, float *nd, float *dt);

/* Every legal play of a roll from t, best first by 0-ply, ties in expand's
 * order: plays[i] is the position it leads to and values[i] its 0-ply value,
 * -E0(plays[i]). Returns the number of plays; a roll with no legal play has
 * one, the pass. plays and values hold ROLL_PLAYS_MAX. */
int search_rank(Search *s, const GameState *t, int roll, GameState *plays,
                float *values);

/* How many of a ranking's plays a filter keeps: the best, then up to
 * max - 1 more whose value is at most delta below it. So raising max or
 * delta only ever keeps more, and what is kept is a prefix. */
int search_filter(const float *values, int count, int max, double delta);

/* The play among the first count of a ranking with the highest n-ply value,
 * -En(plays[i]), the first of any that tie. value gets that value. */
int search_best(Search *s, const GameState *plays, int count, int n,
                float *value);

#endif
