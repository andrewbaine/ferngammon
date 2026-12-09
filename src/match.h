/* Head-to-head play between two engines: two nets, to tell whether training
 * is still making progress once a random mover is beaten every time, or a
 * net against a reference engine (gnubg, PureTD, pubeval) to tell how good
 * it is.
 *
 * Games come in pairs on the same dice: one seed per pair, with the sides
 * swapping between its two games. The dice then stay the same until the
 * plays differ, so luck cancels out to that extent. Pairs are spread
 * across threads, and every pair's dice come from the seed and its index
 * alone, so the result does not depend on the thread count.
 *
 * With a reference net, the luck of the dice is also taken out, as
 * PureTD's experiments/head_to_head/variance.py does with beta 1: each
 * roll but the opening one is worth, to the player on roll, the
 * reference's value of its best play less the mean of that over the 21
 * rolls, times the cube. A game's luck is the sum from a's side, and its
 * adjusted score its points less its luck. The luck has mean 0 whoever
 * plays, so the adjusted figure estimates the same ppg with a smaller
 * error, the better the reference values the positions. */
#ifndef FERN_MATCH_H
#define FERN_MATCH_H

#include <stddef.h>
#include <stdint.h>

#include "bearoff.h"
#include "game.h"
#include "net.h"
#include "puretd.h"

/* How a game ended: a double dropped, or played out to a single game, a
 * gammon or a backgammon, which the rules may score as less. */
enum { MATCH_DROP, MATCH_SINGLE, MATCH_GAMMON, MATCH_BACKGAMMON, MATCH_ENDS };

typedef struct {
    long games;
    long wins;     /* by a */
    long points;   /* a's points less b's */
    double se;     /* standard error of a's points per game, by pairs */
    /* Games and points by how they ended, [0] won by a and [1] by b; and
     * a's net points from games where the cube was turned. */
    long ends[2][MATCH_ENDS], end_points[2][MATCH_ENDS];
    long cubed_points;
    /* With a reference: a's points per game less its luck, and a's luck
     * per game, each with its standard error by pairs. */
    bool adjusted;
    double adjusted_ppg, adjusted_se, luck, luck_se;
} MatchResult;

/* A side of a match. */
typedef enum {
    ENGINE_NET,     /* a fern net, with the match's bearoff database */
    ENGINE_GNUBG,   /* gnubg at plies, the program at path (gnubg.h) */
    ENGINE_PURETD,  /* a PureTD net (puretd.h) */
    ENGINE_PUBEVAL  /* Tesauro's pubeval (pubeval.h) */
} EngineKind;

typedef struct {
    EngineKind kind;
    const Net *net;          /* ENGINE_NET */
    const PuretdNet *puretd; /* ENGINE_PURETD */
    const char *path;        /* ENGINE_GNUBG */
    int plies;               /* ENGINE_GNUBG */
} Engine;

/* Called as a match goes, with the games finished so far: by whichever
 * thread finishes them, one call at a time. Pairs finish out of order, so
 * the games so far are not the first ones and their figures depend on the
 * thread count; only the final result does not. */
typedef void MatchReport(const MatchResult *so_far, void *ctx);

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

/* As match_play_stop, between any two engines. Nets use the bearoff
 * database; the other engines have their own or none. reference, if not
 * NULL, is a net of rules, valued with the bearoff database as the sides
 * are, whose luck terms give the adjusted figures. A side that cannot
 * start or fails mid-match, as gnubg can, returns games == 0 with errno
 * EIO and the reason in err. With report not NULL, it is called each time
 * another every pairs have finished, but not for the last of them, which
 * is the result. */
MatchResult match_engines(const Engine *a, const Engine *b, Rules rules,
                          long pairs, uint64_t seed, int threads,
                          const Bearoff *bearoff, const Net *reference,
                          const StopFlag *stop, long every, MatchReport *report, void *ctx,
                          char *err, size_t size);

#endif
