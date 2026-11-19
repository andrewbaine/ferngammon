/* Rollout benchmark files, fernbm 2 (docs/rollouts.md): the header that
 * says everything that made a file, and its records, one decision a line.
 *
 * A sample file lists hard decisions met in self-play: cube decisions, and
 * move decisions with their candidate plays. A benchmark is a sample file
 * with every decision rolled out: the same header with a rollout part, and
 * each record with its equities and their standard errors.
 *
 * The reader is strict. It refuses a missing, unknown, repeated or
 * out-of-order key, a value that does not parse or that version 2 fixes
 * otherwise, and any record that is not a decision of the file's rules:
 * every candidate must be a distinct legal play of its roll, and a
 * benchmark's candidates must come best first and then by ascending loss. */
#ifndef FERN_BENCH_H
#define FERN_BENCH_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

#include "expand.h"
#include "game.h"
#include "net.h"
#include "state.h"

/* The values version 2 fixes. They are written in every header, so a later
 * version that lets them vary needs no new format. Version 1 decided the
 * cube at 1-ply, in the screen and in the rollout player; its files are
 * refused. */
enum {
    BENCH_CANDIDATE_PLY = 0,
    BENCH_CUBE_SCREEN_PLY = 0,
    BENCH_STRATIFIED_ROLLS = 2,
    BENCH_CHECKER_PLY = 0,
    BENCH_CUBE_PLY = 0,
    BENCH_START_CUBE_TURNS = 0,
    BENCH_BLOCK = 1296, /* rollout games come in blocks of every two rolls */
    BENCH_TEXT_MAX = 1024
};

typedef struct {
    bool rolled; /* a benchmark: the header has its rollout part */

    /* The net. */
    char net_file[BENCH_TEXT_MAX]; /* as the sampler was given it */
    uint64_t net_hash;             /* FNV-1a 64 of the checkpoint's bytes */
    uint64_t net_games;
    Rules rules;
    NetShape shape;

    /* The sample. */
    int ply;
    int play_candidates;
    double play_delta;
    int candidates;
    double delta;
    double cube_delta;
    uint64_t sample_seed;
    long games, plies;
    long cube_met, cube_kept, move_met, move_kept;
    long records;
    /* The bearoff database the sampler searched with, if any: decisions in
     * the races it covers were skipped. checkers 0 if none, and then the
     * header has no sample.bearoff. */
    int sample_bearoff_checkers, sample_bearoff_points;
    uint64_t sample_bearoff_hash;

    /* The rollout, when rolled. */
    uint64_t sample_hash; /* of the whole sample file */
    long rollout_games;
    bool vr;
    int truncate; /* plies, or 0 for off */
    uint64_t rollout_seed;
    uint64_t build; /* bench_build_hash of the three below */
    int build_lanes;
    char build_cc[BENCH_TEXT_MAX];
    char build_cpu[BENCH_TEXT_MAX];
    int shard, shards; /* shard of shards; shards is 0 if not a shard */
    /* The bearoff database the rollout ended games with, if any: its
     * checkers, points and hash (bearoff.h). bearoff_checkers is 0 if
     * none, and then the header has no rollout.bearoff. */
    int bearoff_checkers, bearoff_points;
    uint64_t bearoff_hash;

    /* The sample part as read: every line from the first through
     * sample.records. A benchmark copies it byte for byte. NULL in a header
     * that was not read, which writes the part from the fields. */
    char *sample_part;
} BenchHeader;

/* Frees what bench_read_header allocated. */
void bench_header_free(BenchHeader *h);

typedef enum { BENCH_CUBE = 'c', BENCH_MOVE = 'm' } BenchType;

/* What the sampler did with the cube. */
typedef enum { BENCH_ND, BENCH_DT, BENCH_DP } BenchAction;

/* One decision. The mover is P1 and on turn in state, which is rebuilt as
 * the spec says: the cube's location from the record, cube_turns 0, and
 * can_double true for a cube decision and false for a move decision. Each
 * candidate is the state expand gives for its play, turn handed over. */
typedef struct {
    BenchType type;
    GameState state;
    int dice[2]; /* a move decision's roll, high die first */
    long weight;
    BenchAction action; /* a cube decision's */
    int legal;          /* a move decision's legal plays */
    int ncand;
    GameState *cand; /* [ROLL_PLAYS_MAX] */

    /* A benchmark record's numbers. For a move decision value[0] is the best
     * candidate's equity and value[i] the loss of candidate i, each with its
     * standard error in se[i]. */
    bool rolled;
    double *value; /* [ROLL_PLAYS_MAX] */
    double *se;    /* [ROLL_PLAYS_MAX] */
    double nd, nd_se, dt, dt_se, diff_se;
} BenchRecord;

/* A record with room for any number of candidates, over 100 KB. */
BenchRecord *bench_record_new(void);
void bench_record_free(BenchRecord *r);

/* Writes the header, from "fernbm 2" through "end": the sample part, the
 * rollout part if h->rolled, and the comment on the records of that kind of
 * file. */
void bench_write_header(FILE *f, const BenchHeader *h);

/* Writes one record as a line, with its numbers if r->rolled. */
void bench_write_record(FILE *f, const BenchRecord *r);

/* Reads a file line by line, keeping count for error messages. */
typedef struct {
    FILE *f;
    long line; /* lines read */
    char *text;
    size_t size;
    char **fields;
    Expansion *e;
    char (*ids)[STATE_ID_LEN + 1]; /* of the plays of a roll */
    uint8_t *used;                 /* a play already named by a candidate */
    long nrecords;                 /* records read */
    long cube_weights, move_weights;
} BenchReader;

void bench_reader_init(BenchReader *r, FILE *f);
void bench_reader_free(BenchReader *r);

/* Reads and checks the header through "end". On failure err gets
 * "line N: what is wrong". */
bool bench_read_header(BenchReader *r, BenchHeader *h, char *err,
                       size_t size);

/* Reads and checks the next record of a file with header h: 1 for a record,
 * 0 at the end of the file, -1 with err set. */
int bench_read_record(BenchReader *r, const BenchHeader *h, BenchRecord *rec,
                      char *err, size_t size);

/* At the end of the file: checks the records against the header's counts. */
bool bench_reader_finish(const BenchReader *r, const BenchHeader *h,
                         char *err, size_t size);

/* FNV-1a 64 of n bytes, continuing from hash; start from BENCH_FNV_OFFSET. */
#define BENCH_FNV_OFFSET 0xcbf29ce484222325ULL
uint64_t bench_fnv1a(uint64_t hash, const void *data, size_t n);

/* FNV-1a 64 of a file's bytes. False if it cannot be read. */
bool bench_file_hash(const char *path, uint64_t *hash);

/* A decision's leading fields as a record writes them, what identifies it:
 * "c <id> <cube>", or "m <id> <cube> <dice>" with dice high die first. s is
 * from the mover's side, as the game has it; dice is NULL for a cube
 * decision. Returns the length. */
int bench_decision_text(BenchType type, const GameState *s, const int *dice,
                        char *buf, size_t size);

/* The key a decision's rollout dice are seeded by: FNV-1a 64 of its
 * leading fields, bench_decision_text. */
uint64_t bench_decision_key(const BenchRecord *r);

/* splitmix64's finalizer over a + b times the golden ratio: a well mixed
 * seed for stream b of seed a. The sampler's game g is seeded by
 * bench_mix(seed, g), and a rollout's game g of a decision by
 * bench_mix(bench_mix(seed, key), g). */
uint64_t bench_mix(uint64_t a, uint64_t b);

/* FNV-1a 64 of "<lanes>\n<cc>\n<cpu>", the header's rollout.build. */
uint64_t bench_build_hash(int lanes, const char *cc, const char *cpu);

#endif
