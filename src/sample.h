/* The sampler of docs/rollouts.md: self-play by one net at n-ply that
 * writes down the hard decisions it meets, as a fernbm 2 sample file.
 *
 * Every ply is examined. A cube decision is kept when its 0-ply equities
 * are close, a move decision when it has at least two candidates: plays
 * within delta of the best by 0-ply, at most N of them. What is kept is
 * judged on the decision's state as a record rebuilds it, so a decision
 * met twice always makes the same record. The sampler plays with its own
 * filter, so the recording settings never change the games.
 *
 * Game g's dice come from the seed and g alone, and the games are merged in
 * order, so the file does not depend on the thread count, and a run of more
 * games writes every decision of a shorter one. */
#ifndef FERN_SAMPLE_H
#define FERN_SAMPLE_H

#include <stdbool.h>
#include <stdio.h>

#include "bearoff.h"
#include "bench.h"
#include "net.h"

typedef struct {
    const Net *net;
    int ply;             /* the sampler's search depth */
    int play_candidates; /* its play filter */
    double play_delta;
    int candidates; /* the recording filters, N and delta */
    double delta;
    double cube_delta;
    uint64_t seed;
    long games; /* games to play; with decisions, the most to play */
    /* If positive, play games in order until their records number at least
     * this many, finishing the game that gets there: the file is then the
     * one a run of that many games writes. */
    long decisions;
    int threads;
    /* A bearoff database of the net's rules, or NULL. The sampler searches
     * with it, and skips the decisions of the races it covers: it answers
     * them exactly, so they would only make a benchmark easier. They are
     * counted as neither met nor kept. */
    const Bearoff *bearoff;
    bool progress; /* log a line now and then */
    const StopFlag *stop; /* cancellation between plies; NULL to run to the end */
} SampleSettings;

/* Plays the games and writes the sample file to out and its provenance,
 * a line "<record> <game>" each time a decision is met and kept, to games.
 * h has the net's part filled in; the rest is filled in here. Returns false
 * with err set if nothing was kept, since a file with no records says
 * nothing, or if set->games games did not reach set->decisions. Cancellation
 * returns false; the caller discards both output files. */
bool sample_run(const SampleSettings *set, BenchHeader *h, FILE *out,
                FILE *games, char *err, size_t size);

#endif
