/* Rollouts of docs/rollouts.md: every alternative of a decision played out
 * many times by the net, both sides, to measure its equity.
 *
 * The rollout player plays checkers at 0-ply and decides the cube at 1-ply.
 * Game g of a decision throws two fixed rolls, from g mod 1296, so that
 * every block of 1296 games throws every pair of opening rolls once; after
 * them its dice come from the seed, the decision's key and g. Every
 * alternative of a decision so throws the same dice in game g, and a game's
 * result depends on nothing else: not on the threads, the other
 * alternatives, the number of games or where the decision sits in its file.
 *
 * Results are the mover's, per unit of the cube at the decision. With
 * variance reduction, the net's estimate of each roll's luck is taken out:
 * the value of the roll's best play less the mean over the 21 rolls, scaled
 * by the cube. A truncated game is scored by the net after T plies.
 *
 * With a bearoff database of the net's rules, a game stops at the first
 * position the database covers and is scored by its exact value. That is
 * unbiased: the player uses the database's values for its plays and its
 * cube, so from there on it plays perfectly, and the game's expected result
 * is the database's value. */
#ifndef FERN_ROLLOUT_H
#define FERN_ROLLOUT_H

#include <signal.h>
#include <stdbool.h>
#include <stdint.h>

#include "bearoff.h"
#include "bench.h"
#include "net.h"

typedef struct {
    const Net *net;
    long games;   /* G, a positive multiple of 1296 */
    int truncate; /* T, at least 2, or 0 to play to the end */
    bool vr;      /* variance reduction */
    uint64_t seed;
    int threads;
    bool quiet; /* no log line for each record */
    const Bearoff *bearoff; /* NULL, or of the net's rules */
    /* When set and nonzero, rollout_file stops after the record it is on,
     * as a signal handler asks; the file is complete to that record. */
    const volatile sig_atomic_t *stop;
} RolloutSettings;

typedef struct Rollout Rollout;

/* NULL if the settings fit the result storage and work counters. */
const char *rollout_check(const RolloutSettings *set);

/* NULL with errno EINVAL for invalid settings. */
Rollout *rollout_new(const RolloutSettings *set);
void rollout_free(Rollout *r);

/* Game g's result from start, the mover's: mover_on_roll says whether the
 * mover or the opponent is on roll in start. key is the decision's
 * (bench_decision_key). Single-threaded; worker is below threads. */
double rollout_game(Rollout *r, int worker, const GameState *start,
                    bool mover_on_roll, uint64_t key, long g);

/* All G games of one alternative into results, across the threads. */
void rollout_alternative(Rollout *r, const GameState *start,
                         bool mover_on_roll, uint64_t key, double *results);

/* The rollout player's values of states: the net's, and the bearoff
 * database's wherever it covers a state. */
void rollout_values(const RolloutSettings *set, const GameState *states,
                    int n, float *values);

/* Rolls out a record of a sample file and fills in its numbers: for a move
 * decision the candidates reordered best first, then by loss, with value
 * and se; for a cube decision nd, dt and their errors. */
void rollout_record(Rollout *r, BenchRecord *rec);

/* The rollout command: rolls out the records of sample, or of its shard
 * shard of shards (shards 0 for all), into out, appending each record when
 * it is done. A whole rollout, when finished, copies <sample>.games to
 * <out>.games if it exists, as merge does. An out that exists is continued
 * if its header is the one this would write and every completed record is
 * valid and has the sample's alternatives; it is refused otherwise. The
 * header names the bearoff database, if there is one, by its hash. net_hash
 * must be the loaded
 * net's checkpoint's. False with err set on failure, and when stopped
 * before the end, which running the same again continues. */
bool rollout_file(const RolloutSettings *set, uint64_t net_hash,
                  const char *sample, const char *out, int shard, int shards,
                  char *err, size_t size);

/* The merge command: the shards' records back in the sample's order, as
 * one benchmark without rollout.shard. Refuses shards that disagree, are
 * missing, repeated, unfinished or not of this sample. The output is
 * written to a temporary file and renamed into place. */
bool rollout_merge(const char *out, const char *sample, char *const *shards,
                   int nshards, char *err, size_t size);

/* The build as the header records it: source/options identity, compiler
 * version, floating-point mode and CPU. */
void rollout_build(char *cc, size_t cc_size, char *cpu, size_t cpu_size);

#endif
