/* The value net and one ply of TD self-play.
 *
 * V(s) is the equity of s for the player on turn, before they roll, under the
 * net's rules and with the cube at 1. The cube's level is not an input: it only
 * scales the score. Its position is, since under cubeful rules V(s) includes
 * the double the player on turn may offer.
 *
 * A ply expands every roll, evaluates the successors across threads, then
 * decides the cube, updates the weights and moves on one thread:
 *
 *   V(s) <- sum over rolls of w * max over the roll's plays of -V(successor)
 *
 * The input is a table: each of the 26 bytes of checkers, and the cube's
 * position, picks a learned vector and the vectors are added. Any per-point
 * input encoding is a special case. Then dense layers, each with its own
 * activation, and one linear output:
 *
 *   table sum -> act -> dense -> act -> ... -> one linear output
 */
#ifndef FERN_NET_H
#define FERN_NET_H

#include <stdalign.h>

#include "expand.h"
#include "game.h"
#include "rng.h"
#include "state.h"

/* Floats per vector: 8 suits AVX2 and 16 suits AVX-512. It only sets how the
 * work is grouped, so other hardware runs any width, if not always well. */
#ifndef NET_LANES
#define NET_LANES 8
#endif

enum {
    NET_POINTS = 26,
    NET_INPUTS = NET_POINTS + 1,   /* the checkers, then the cube */
    NET_COUNTS = 2 * CHECKERS + 1, /* -15..15 */
    NET_MAX_LAYERS = 8,            /* hidden layers */
    NET_MAX_UNITS = 4096,          /* hidden units in all */
    NET_WIDTH_STEP = 16            /* widths are multiples of this */
};

typedef enum { ACT_RELU, ACT_SIGMOID, ACT_TANH } Activation;

const char *activation_name(Activation a);
bool activation_parse(const char *name, Activation *a);

/* The hidden layers: the table's width is width[0]. */
typedef struct {
    int layers;
    int width[NET_MAX_LAYERS];
    Activation act[NET_MAX_LAYERS];
} NetShape;

extern const NetShape NET_DEFAULT_SHAPE; /* 128, 64; relu */

/* NULL if the shape can be built, else what is wrong with it. */
const char *shape_check(const NetShape *shape);

/* Writes the shape as "128,64 relu,relu". */
void shape_format(const NetShape *shape, char *buf, size_t size);

typedef float NetVec
    __attribute__((vector_size(NET_LANES * sizeof(float)), may_alias));

/* All weights live in one 64-byte aligned block, in this order: table, then
 * for each layer its bias and (from layer 1) its weights by input unit, then
 * the output weights and bias. Rows start on 64-byte boundaries because widths
 * are multiples of 16. */
typedef struct {
    Rules rules;
    NetShape shape;
    float *table;                  /* [NET_INPUTS][NET_COUNTS][width[0]] */
    float *bias[NET_MAX_LAYERS];   /* [width[k]] */
    float *weight[NET_MAX_LAYERS]; /* [width[k-1]][width[k]], k >= 1 */
    float *output;                 /* [width[layers-1]] */
    float *bias_out;
    float *blob;
    size_t nfloats;
} Net;

Net *net_new(uint64_t seed, Rules rules, const NetShape *shape);
void net_free(Net *n);
bool net_equal(const Net *a, const Net *b);

/* A checkpoint: the weights, the rules, the shape and how many games trained
 * them. The file is written whole and renamed into place, so a crash cannot
 * leave a torn one. Both return false and set errno on failure; a file that is
 * not a checkpoint gives EINVAL. Lane width does not matter. */
bool net_save(const Net *n, const char *path, uint64_t games);
Net *net_load(const char *path, uint64_t *games);

/* V(s), or the actual result if s ends the game. */
float net_value(const Net *n, const GameState *s);

/* One gradient step of V(s) toward target. Returns target minus the old V(s). */
float net_update(Net *n, const GameState *s, float target, float alpha);

/* Threads that evaluate a batch together. The caller is one of them, and the
 * others spin between batches, since a ply is too short to sleep through. */
typedef struct NetPool NetPool;

NetPool *net_pool_new(const Net *n, int threads);
void net_pool_free(NetPool *p);

/* Sets values[i] to the value of states[i], for i below n. The weights must not
 * change during the call, and the result does not depend on the thread count. */
void net_pool_eval(NetPool *p, const GameState *states, int n, float *values);

/* The roll's best play, given the value of every state in e. */
int net_best_play(const Expansion *e, const float *values, int roll);

/* The right side of the Bellman equation above. */
float net_backup(const Expansion *e, const float *values);

/* What the player on turn does with the cube. hold is their equity if they do
 * not double, and doubled their equity if they double and are taken: twice
 * the equity with the cube in the opponent's hands. The opponent drops when
 * that would cost more than a point. value gets the equity of the action. */
typedef enum { CUBE_HOLD, CUBE_TAKEN, CUBE_DROPPED } CubeAction;

CubeAction cube_action(float hold, float doubled, float *value);

/* The net as a side in game_run: the best play by value, and the cube by the
 * same one-ply backups training uses. */
typedef struct {
    const Net *net;
    Expansion *e;
    GameState *turned; /* the states of e with the cube turned */
    float *values;
} NetPlayer;

NetPlayer *net_player_new(const Net *n);
void net_player_free(NetPlayer *p);
Player net_player(NetPlayer *p);

/* What a ply of TD self-play needs. Each thread of training has one. */
typedef struct {
    Net *net;
    NetPool *pool;
    Expansion *e;
    float *values;      /* one per state in e */
    GameState *doubled; /* the states of e with the cube turned */
    float *doubled_values;
    float alpha;
} Trainer;

Trainer *trainer_new(Net *n, int threads, float alpha);
void trainer_free(Trainer *t);

/* Decides the cube, updates the net, plays the best move for g's dice and
 * throws the next ones. Returns the points won if that ended the game,
 * otherwise 0. */
int trainer_ply(Trainer *t, Game *g, Rng *r);

#endif
