/* The scorer of docs/rollouts.md: how much equity an engine gives up on a
 * rollout benchmark's decisions.
 *
 * The engine is a net at n-ply (search.h), of the benchmark's rules but not
 * necessarily its net. On a move decision it plays the legal play with the
 * highest n-ply value among those its play filter keeps by 0-ply, and loses
 * the rollout's best equity less its pick's; a pick outside the record's
 * candidates was not rolled out, so it is charged the record's worst loss
 * and counted as a miss. On a cube decision it doubles and takes by its own
 * n-ply equities (1-ply at n = 0), and loses what the rollout says the right
 * action is worth over its own: the double on every cube record, the take
 * on those where the sampler doubled, so that takes come in the proportion
 * play produces them.
 *
 * Every decision counts as often as sampling met it. With the sample's
 * provenance (<sample>.games) the standard errors resample whole games, so
 * the many decisions of one game count as what they are; without it each
 * record is its own unit. The result does not depend on the thread count. */
#ifndef FERN_SCORE_H
#define FERN_SCORE_H

#include <stdbool.h>
#include <stdio.h>

#include "bearoff.h"
#include "net.h"

typedef struct {
    const Net *net;
    int ply;             /* the engine's search depth */
    int play_candidates; /* its play filter */
    double play_delta;
    int threads;
    const Bearoff *bearoff; /* the engine searches with it; NULL for none */
} ScoreSettings;

enum { SCORE_MOVE, SCORE_DOUBLE, SCORE_TAKE, SCORE_ALL, SCORE_KINDS };

/* One kind of decision's score. Counts are of decisions as met, each record
 * counting its weight. */
typedef struct {
    long decisions;
    long best;   /* the engine's choice was the rollout's */
    long misses; /* move decisions only: picks outside the candidates */
    double loss; /* mean equity lost per decision */
    double se;   /* its standard error */
    long units;  /* games, or records without provenance */
} ScoreKind;

typedef struct {
    ScoreKind kind[SCORE_KINDS];
    bool by_games; /* the standard errors resample games */
} ScoreResult;

/* Scores the engine on the benchmark at path. games is its sample's
 * provenance or NULL. With details not NULL, writes a line a decision:
 * "<record> <type> <choice> <loss> <best> <miss>". False with err set. */
bool score_file(const ScoreSettings *set, const char *path, const char *games,
                FILE *details, ScoreResult *result, char *err, size_t size);

#endif
