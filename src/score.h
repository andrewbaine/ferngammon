/* The scorer of docs/rollouts.md: how much equity an engine gives up on a
 * rollout benchmark's decisions.
 *
 * The engine is a net at n-ply (search.h), of the benchmark's rules but not
 * necessarily its net, or a PureTD net (puretd.h), which decides as it
 * does in play, at 0-ply. On a move decision it plays the legal play with the
 * highest n-ply value among those its play filter keeps by 0-ply, and loses
 * the rollout's best equity less its pick's; a pick outside the record's
 * candidates was not rolled out, so it is charged the record's worst loss
 * and counted as a miss. On a cube decision it doubles and takes by its own
 * equities at n-ply, and loses what the rollout says the right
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
#include "puretd.h"

typedef struct {
    const Net *net;         /* the engine, or NULL for puretd */
    const PuretdNet *puretd; /* used when net is NULL */
    int ply;             /* the engine's search depth, cube and checkers */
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

/* A benchmark read once, to score many engines on: what score_file does in
 * three parts, so that engines can be compared decision by decision. */
typedef struct ScoreBench ScoreBench;

/* Reads the benchmark at path, and its provenance games or NULL. NULL with
 * err set if either is bad. */
ScoreBench *score_bench_load(const char *path, const char *games, char *err,
                             size_t size);
void score_bench_free(ScoreBench *b);

/* The benchmark's rules, and its number of records. */
Rules score_bench_rules(const ScoreBench *b);
long score_bench_records(const ScoreBench *b);

/* What one engine did on every record. */
typedef struct ScoreRun ScoreRun;

/* Plays the engine on every record of the benchmark, whose rules it must
 * have been trained under (or, for PureTD, play under). NULL with err set
 * otherwise. */
ScoreRun *score_bench_run(const ScoreBench *b, const ScoreSettings *set,
                          char *err, size_t size);
void score_run_free(ScoreRun *r);

/* The engine's score, as score_file gives it. */
void score_run_result(const ScoreBench *b, const ScoreRun *r,
                      ScoreResult *result);

/* Two engines on the same benchmark: a's mean loss less b's for each kind,
 * with the standard error of that difference, from the per-decision
 * differences grouped as score_file groups losses. A negative loss is a
 * better than b. The decisions, best and misses are a's, and differ counts
 * the decisions where the two chose differently.
 *
 * A miss is charged the record's worst loss, which understates it, and the
 * benchmark's own net never misses, so a foreign engine's misses bias the
 * comparison against it by an unknown amount. hits is a's move loss less
 * b's on only the move decisions where neither missed, which is free of
 * that bias, though not of the candidates' having been chosen by the
 * benchmark's net; hits_a and hits_b are each one's mean loss on them.
 * charge_a and charge_b are what each one's misses were charged, per move
 * decision: the most its move loss would fall if every play it missed were
 * in truth the best. With cap above 0, each side's loss on a decision
 * counts as at most cap in hits, hits_a, hits_b and the classes', so that a
 * few blunders cannot carry them; cap is 0 for none. */
/* Classes of position, from the mover's side, that split the move decisions
 * where neither missed. Five by the board: no contact, else whether the
 * mover trails the race by 11 pips or more (behind) and has 2 or more
 * checkers in the opponent's home board or on the bar (2+ back). Three by
 * where the cube lies. Each decision falls in one class of each. */
enum {
    SCORE_NO_CONTACT,
    SCORE_AHEAD_FEW_BACK,
    SCORE_AHEAD_BACK,
    SCORE_BEHIND_FEW_BACK,
    SCORE_BEHIND_BACK,
    SCORE_CUBE_CENTRED,
    SCORE_CUBE_MOVER,
    SCORE_CUBE_OPPONENT,
    SCORE_CLASSES
};

/* The class's name in score's log lines. */
const char *score_class_name(int cls);

typedef struct {
    ScoreKind kind[SCORE_KINDS];
    long differ[SCORE_KINDS];
    ScoreKind hits;
    double hits_a, hits_b;
    double charge_a, charge_b;
    /* hits, hits_a and hits_b again for each class's decisions alone. */
    ScoreKind cls[SCORE_CLASSES];
    double cls_a[SCORE_CLASSES], cls_b[SCORE_CLASSES];
    double cap; /* as given, 0 for none */
    bool by_games;
} ScorePair;

void score_run_pair(const ScoreBench *bench, const ScoreRun *a,
                    const ScoreRun *b, double cap, ScorePair *pair);

#endif
