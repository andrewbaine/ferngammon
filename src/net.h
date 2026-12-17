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
 * The input is speedy's tesauro encoding (encode.h), 196 features of the
 * points, bars and borne-off counts, followed by the cube's position as 5
 * more. The first layer is a dense layer over the
 * features that are not zero. Then dense layers, each with its own
 * activation, and one linear output:
 *
 *   input layer -> act -> dense -> act -> ... -> one linear output
 */
#ifndef FERN_NET_H
#define FERN_NET_H

#include <stdalign.h>

#include "expand.h"
#include "game.h"
#include "rng.h"
#include "state.h"
#include "encode.h"

/* Floats per vector: 8 suits AVX2 and 16 suits AVX-512. It only sets how the
 * work is grouped, so other hardware runs any width, if not always well. */
#ifndef NET_LANES
#define NET_LANES 8
#endif

enum {
    NET_MAX_LAYERS = 8,            /* hidden layers */
    NET_MAX_UNITS = 4096,          /* hidden units in all */
    NET_WIDTH_STEP = 16,           /* widths are multiples of this */
    NET_CUBE_INPUTS = 5,           /* the cube's position, one-hot */
    NET_GATHER_MAX = TESAURO_ACTIVE_MAX + 1 /* input rows a state selects, at most */
};

/* The values are what checkpoints store. Retired values are refused and
 * never reused: 0 was a learned table per point and count, and 1 was
 * tesauro+derived, which added gnubg's hand-crafted contact features. */
typedef enum { ENC_TESAURO = 2, ENC_PURETD = 3 } Encoding;
enum { ENC_RETIRED_TABLE = 0, ENC_RETIRED_TPD = 1 };

/* "tesauro", or "puretd" for a PureTD net loaded as the net (net_puretd),
 * which no checkpoint holds and no run trains. */
const char *encoding_name(Encoding e);

/* Reads "tesauro" or "puretd". */
bool encoding_parse(const char *name, Encoding *e);

typedef enum { ACT_RELU, ACT_SIGMOID, ACT_TANH } Activation;

const char *activation_name(Activation a);
bool activation_parse(const char *name, Activation *a);

/* The hidden layers, and the input encoding feeding the first, whose width is
 * width[0]. */
typedef struct {
    int layers;
    int width[NET_MAX_LAYERS];
    Activation act[NET_MAX_LAYERS];
    Encoding encoding;
} NetShape;

extern const NetShape NET_DEFAULT_SHAPE; /* 128, 64; relu; tesauro */

/* NULL if the shape can be built, else what is wrong with it. */
const char *shape_check(const NetShape *shape);

/* Writes the shape as "128,64 relu,relu tesauro". */
void shape_format(const NetShape *shape, char *buf, size_t size);

typedef float NetVec
    __attribute__((vector_size(NET_LANES * sizeof(float)), may_alias));

/* All weights live in one 64-byte aligned block, in this order: the input
 * layer's rows (table), then
 * for each layer its bias and (from layer 1) its weights by input unit, then
 * the output weights and bias. Rows start on 64-byte boundaries because widths
 * are multiples of 16. */
/* A bearoff database a net cannot play without: one of at least checkers
 * checkers on at least points points (bearoff.h). A net trained with its
 * games ended at a database never learned the races the database covers,
 * so without one its play there is noise. Both 0 for none. */
typedef struct {
    uint8_t checkers, points;
} NetRequirement;

struct PuretdNet;

typedef struct {
    Rules rules;
    NetShape shape;
    NetRequirement requires; /* stored in its checkpoint */
    /* A PureTD net standing in for fern's (net_puretd), or NULL. Its
     * values replace the layers below, which are empty. */
    struct PuretdNet *puretd;
    float *table;                  /* [net_input_rows][width[0]] */
    float *bias[NET_MAX_LAYERS];   /* [width[k]] */
    float *weight[NET_MAX_LAYERS]; /* [width[k-1]][width[k]], k >= 1 */
    float *output;                 /* [width[layers-1]] */
    float *bias_out;
    float *blob;
    size_t nfloats;
} Net;

/* The rows of the input layer: the encoding's features, then the cube's. */
int net_input_rows(const NetShape *shape);

/* How a new net's weights are drawn: uniform on -scale..scale for every
 * layer, or uniform with each layer's own scale, He's sqrt(6 / fan in) or
 * Glorot and Bengio's sqrt(6 / (fan in + fan out)). The input layer's fan
 * in counts every input row, not just the ones a position uses. Biases
 * start at zero. */
typedef enum { INIT_UNIFORM, INIT_HE, INIT_XAVIER } InitKind;

typedef struct {
    InitKind kind;
    float scale; /* INIT_UNIFORM only */
} NetInit;

extern const NetInit NET_DEFAULT_INIT; /* uniform 0.1 */

/* Reads "he", "xavier" or a scale in (0, 1]; writes them back the same. */
bool init_parse(const char *text, NetInit *init);
void init_format(const NetInit *init, char *buf, size_t size);

/* A net of random weights from seed, drawn by NET_DEFAULT_INIT or init. */
Net *net_new(uint64_t seed, Rules rules, const NetShape *shape);
Net *net_new_init(uint64_t seed, Rules rules, const NetShape *shape,
                  const NetInit *init);
void net_free(Net *n);
bool net_equal(const Net *a, const Net *b);

/* A requirement is none, or 1..15 checkers on 1..12 points. */
bool net_requirement_valid(NetRequirement r);

/* True if a database of checkers on points meets r: it covers every race
 * r's does. Where two databases overlap their values agree to the bit, so
 * a bigger one plays the required races exactly as the required one. */
bool net_requirement_met(NetRequirement r, int checkers, int points);

/* Puts n under other rules, so that a run can start from a net trained under
 * simpler ones. Its bearoff requirement is cleared: it was for a database
 * of the old rules. Without the cube it is always centered, and the three
 * inputs of an owned cube keep their random weights. When the new rules have
 * the cube, those three get the weights of the centered cube with a double
 * available, so at first who owns the cube changes nothing. */
void net_set_rules(Net *n, Rules rules);

/* Net2Net (Chen, Goodfellow and Shlens, 2015): a bigger net that computes
 * what n does, so that a big net can be grown from a trained small one
 * rather than trained from random weights. Each returns NULL and sets *out,
 * or a message saying why it cannot, and leaves n as it was.
 *
 * net_widen gives the hidden layers the widths in width, each at least what
 * it was. A new unit copies a unit of its layer chosen by seed: the same
 * weights in, so the same output. Each unit's weights out are shared among
 * it and its copies in random proportions that sum to 1, so the next layer
 * sees the same sums to within rounding, and the copies' gradients differ,
 * so they do not stay copies. Any activation is preserved.
 *
 * net_deepen inserts a layer after hidden layer after (1 to layers), as
 * wide as that layer, with identity weights, zero biases and relu. That is
 * exact only when the layer before is relu, whose outputs relu leaves as
 * they are, so other activations are refused.
 *
 * net_deepen_to is net_deepen with the new layer width units wide, 0
 * meaning as wide as layer after. A narrower one, at least 16 and a multiple of 16,
 * goes only before the output (after is layers): its units each sum a
 * group of the last layer's units of one sign of output weight, which is
 * exact since the output is linear. */
const char *net_widen(const Net *n, const int width[], uint64_t seed,
                      Net **out);
const char *net_deepen(const Net *n, int after, Net **out);
const char *net_deepen_to(const Net *n, int after, int width, Net **out);

/* A checkpoint: the weights, the rules, the shape with its encoding and how
 * many games trained them. Checkpoints of a retired encoding, the table or
 * tesauro+derived, are refused. The file is written whole and renamed into
 * place, so a crash cannot leave a torn one. Both return false and set errno
 * on failure; a file that is not a checkpoint gives EINVAL, and one of a
 * retired encoding ENOTSUP. Lane width does not matter. */
bool net_save(const Net *n, const char *path, uint64_t games);
Net *net_load(const char *path, uint64_t *games);

/* FNV-1a of the bytes net_save would write for n at games: what
 * net_load_hashed gives for that file. */
uint64_t net_file_hash(const Net *n, uint64_t games);

/* Also returns FNV-1a of the exact checkpoint bytes loaded, so replacing
 * the path concurrently cannot give these weights another net's identity. */
Net *net_load_hashed(const char *path, uint64_t *games, uint64_t *hash);

/* A PureTD net (puretd.h) as a fern net of rules, which it must fit, to
 * play, search, sample and roll out with: its value of a position is
 * PureTD's, in fern's terms, an equity for the player on turn with the cube
 * at 1 (2 P(win) - 1 for a dmp net), its cube decision input set when the
 * player on turn may double, as PureTD sets it. The cube is decided by
 * fern's 0-ply rule on those values. The net takes p over; it has no
 * weights of fern's, so it cannot be trained, grown, saved or put on a GPU.
 * shape is PureTD's widths and activation with encoding ENC_PURETD. NULL
 * with the reason in err if it cannot stand in. */
Net *net_puretd(struct PuretdNet *p, Rules rules, char *err, size_t size);

/* V(s), or the actual result if s ends the game. */
float net_value(const Net *n, const GameState *s);

struct Bearoff;

/* The values everything that plays or searches uses: the net's, and the
 * exact value of a bearoff database wherever it covers a state. b may be
 * NULL, which gives net_values; it must be of the net's rules. */
void net_values_exact(const Net *n, const struct Bearoff *b,
                      const GameState *states, int count, float *values);

/* values[i] = net_value(n, &states[i]) for i below count, the same to the
 * bit. The positions go through each dense layer together, which is several
 * times faster for a net too big for the cache. */
void net_values(const Net *n, const GameState *states, int count,
                float *values);

/* Learning rates, one per weight layer: rate[k] moves hidden layer k's
 * weights and bias (rate[0] the input layer's rows), and rate[layers] the
 * output's. Layers past that are unused. */
typedef struct {
    float rate[NET_MAX_LAYERS + 1];
} NetRates;

/* The same rate for every layer. */
NetRates net_rates(float alpha);

/* One gradient step of V(s) toward target, each layer at its own rate.
 * Returns delta, target minus the old V(s). If step is not NULL it gets how
 * far the update moves V(s), as a fraction of delta, to first order: the sum
 * over layers of rate * |dV/dw|^2. 1 lands on the target, and past 2 the
 * position is left further off than it was. */
float net_update(Net *n, const GameState *s, float target,
                 const NetRates *alpha, float *step);

/* Adds delta * dV(s)/dw to grad, which has n->nfloats floats and 64-byte
 * alignment, laid out as n->blob, without moving any weight: the step
 * net_update would take at rate 1. Returns
 * delta, target minus V(s). */
float net_gradient(const Net *n, const GameState *s, float target,
                   float *grad);

/* The end of each weight layer's range in the blob: layer k (0 the input
 * layer, n->shape.layers the output) runs from end[k - 1], or 0, to end[k]. A
 * layer's range holds its weights and its bias. */
void net_layer_ends(const Net *n, size_t end[NET_MAX_LAYERS + 1]);

/* How the trainer turns TD errors into weight changes. Each update's
 * gradient (net_gradient) is summed over batch updates, and their mean
 * takes one step of the optimizer, at each layer's rate:
 *
 *   sgd       w += rate * g
 *   momentum  v = momentum * v + g;  w += rate * v
 *   adam      m = beta1 * m + (1 - beta1) g, and the same for g^2 by
 *             beta2; w += rate * m' / (sqrt(v') + epsilon), where m' and
 *             v' are corrected for starting at zero (Kingma and Ba)
 *
 * momentum and beta1 are kept apart: heavy-ball momentum sums the whole
 * gradient into v, while beta1 averages it, so the same number means a
 * step about 1 / (1 - beta1) times larger in one than the other.
 *
 * weight_decay then shrinks every weight by rate * weight_decay times
 * itself, decoupled from the gradient as in AdamW. sgd with batch 1 and no
 * decay is net_update, sparse and in place. */
typedef enum { OPT_SGD, OPT_MOMENTUM, OPT_ADAM } Optimizer;

const char *optimizer_name(Optimizer o);
bool optimizer_parse(const char *name, Optimizer *o);

typedef struct {
    NetRates alpha;
    Optimizer optimizer;
    int batch;          /* updates per step, at least 1 */
    float momentum;     /* momentum only; in [0, 1) */
    float beta1, beta2; /* adam only; each in [0, 1) */
    float epsilon;      /* adam; positive */
    float weight_decay; /* non-negative */
} NetTraining;

/* sgd at alpha, batch 1, no decay; momentum 0.9, and adam's beta1 0.9,
 * beta2 0.999 and epsilon 1e-8, for the optimizers that use them. */
NetTraining net_training(float alpha);

/* NULL if the settings can be trained with, else what is wrong. */
const char *training_check(const NetTraining *t);

/* A learning-rate schedule: a factor on every layer's rate, a function of
 * the games trained only, so that a run resumed at a game count trains at
 * the rate it would have had. Over a run's games from..to:
 *
 *   constant  1
 *   linear    from 1 down to end, in a straight line
 *   cosine    from 1 down to end, along half a cosine
 *
 * then, for the first warmup games, times a ramp from 0.1 up to 1, as a
 * new head on a trained net wants. Past to, the factor stays at its end. */
typedef enum { SCHED_CONSTANT, SCHED_LINEAR, SCHED_COSINE } ScheduleKind;

typedef struct {
    ScheduleKind kind;
    float end;       /* the factor at to, in [0, 1] */
    uint64_t warmup; /* games */
} NetSchedule;

const char *schedule_name(ScheduleKind k);
bool schedule_parse(const char *name, ScheduleKind *k);

/* The factor at games, for a run from..to. */
double net_schedule_factor(const NetSchedule *s, uint64_t from, uint64_t to,
                           uint64_t games);

/* Threads that evaluate a batch together. The caller is one of them, and the
 * others spin between batches, since a ply is too short to sleep through. */
typedef struct NetPool NetPool;

NetPool *net_pool_new(const Net *n, int threads);
void net_pool_free(NetPool *p);

/* Sets values[i] to the value of states[i], for i below n. The weights must not
 * change during the call, and the result does not depend on the thread count. */
void net_pool_eval(NetPool *p, const GameState *states, int n, float *values);

/* Runs fn(ctx, index, threads) once for each index below threads and returns
 * when all are done. Index 0 is the caller's. The others go to whichever
 * threads are free, so one thread may do several, one after another, and fn
 * may keep scratch by index but not by thread. What fn writes is visible to
 * the caller afterwards. The weights must not change during the call. */
typedef void NetPoolFn(void *ctx, int index, int threads);
void net_pool_run(NetPool *p, NetPoolFn *fn, void *ctx);
int net_pool_threads(const NetPool *p);

/* The roll's best play, given the value of every state in e. */
int net_best_play(const Expansion *e, const float *values, int roll);

/* The right side of the Bellman equation above. */
float net_backup(const Expansion *e, const float *values);

/* net_best_play and net_backup_rolls for successors kept apart from their
 * Expansion: roll_start and idx as its, and values one per state of it.
 * With n 0 the backup is over all 21 rolls, as net_backup's. The sums are
 * the same to the bit. */
int net_best_play_index(const uint16_t *roll_start, const uint16_t *idx,
                        const float *values, int roll);
float net_backup_index(const uint16_t *roll_start, const uint16_t *idx,
                       const float *values, const int *rolls, int n);

/* How a ply's target for V(s) is estimated, by its rolls. All three are
 * unbiased estimates of net_backup's expectation; they differ in variance
 * and cost.
 *
 * BACKUP_BELLMAN takes all 21 rolls: exact, about 350 evaluations a ply.
 * BACKUP_SEXTET takes six: for a uniform order ABCDEF of the six faces,
 * the rolls AA BC CD DE EF FB, each weighing 1/6. Each double is AA with
 * chance 1/6, and each non-double is one of the five edges with chance
 * 1/15, so a double weighs 1/36 and a non-double 2/36, as they should.
 * Every face is on exactly two of the twelve dice and there is always one
 * double, so how good each face is, and the bonus of a double, cancel in
 * every draw rather than on average. The design was speedy's.
 * BACKUP_SAMPLED takes one roll: the thrown one, as TD-Gammon did.
 *
 * The values are what config.json's "backup" names. */
typedef enum { BACKUP_BELLMAN, BACKUP_SEXTET, BACKUP_SAMPLED } Backup;

const char *backup_name(Backup b);
bool backup_parse(const char *name, Backup *b);

/* The sextet's rolls for faces, an order of 1 to 6, into rolls. */
void net_sextet_rolls(const int faces[6], int rolls[6]);

/* The mean over n rolls of the best play of each, the estimate a backup
 * of those rolls gives. Each roll must have been expanded. */
float net_backup_rolls(const Expansion *e, const float *values,
                       const int *rolls, int n);

/* What the player on turn does with the cube. hold is their equity if they do
 * not double, and doubled their equity if they double and are taken: twice
 * the equity with the cube in the opponent's hands. The opponent drops when
 * that would cost more than a point. value gets the equity of the action. */
typedef enum { CUBE_HOLD, CUBE_TAKEN, CUBE_DROPPED } CubeAction;

CubeAction cube_action(float hold, float doubled, float *value);

/* The cube at 0-ply, as every part of fern decides it: hold is the net's
 * value of s with the double declined, the same checkers and cube with no
 * double available, and owned its value of state_double(s), the cube
 * turned and in the opponent's hands, which is half the equity of a double
 * that is taken. Where b covers s, b's exact ones; b may be NULL. The
 * player on turn of s must be allowed to double. */
void net_cube_0ply(const Net *n, const struct Bearoff *b, const GameState *s,
                   float *hold, float *owned);

/* The net as a side in game_run: the best play by value, and the cube at
 * 0-ply, as training decides it. With a bearoff database of the net's
 * rules, its exact values replace the net's wherever it covers a position,
 * so the side plays the races it covers perfectly. */
typedef struct {
    const Net *net;
    const struct Bearoff *bearoff; /* NULL, or of the net's rules */
    Expansion *e;
    GameState *plays; /* one roll's plays */
    float *values;
    float *batch; /* one roll's values, in the order of its plays */
} NetPlayer;

NetPlayer *net_player_new(const Net *n);
void net_player_free(NetPlayer *p);

/* Gives the player a bearoff database, or takes it away with NULL. One of
 * other rules than the net's is ignored. b must outlive its use. */
void net_player_use_bearoff(NetPlayer *p, const struct Bearoff *b);
Player net_player(NetPlayer *p);

/* The player's cube equities of s, net_cube_0ply's with its database. */
void net_cube_equities(NetPlayer *p, const GameState *s, float *hold,
                       float *owned);

enum { TRAINER_RECENT = 12 };

/* A forward pass kept for the update that follows it. */
typedef struct NetForward NetForward;

/* What a ply of TD self-play needs. Each thread of training has one. */
typedef struct {
    Net *net;
    NetPool *pool;
    Expansion *e;
    float *values; /* one per state in e */
    NetTraining cfg;
    NetForward *fwd; /* the next update's forward pass */
    Backup backup; /* BACKUP_BELLMAN unless set after trainer_new */
    /* Clamps every TD target to what the net's rules can be worth,
     * net_target_bound. False unless set after trainer_new. */
    bool clamp;
    /* The optimizer's state, unless sgd with batch 1 and no decay updates
     * in place: the summed gradient, the velocity or adam's first moment,
     * adam's second moment, and the steps taken. A run saves the moments
     * and steps beside each checkpoint (lockstep_save). */
    float *grad, *moment1, *moment2;
    long steps;
    /* The updates in the batch so far: their states, V(s), delta and
     * targets. A checkpoint's state keeps the states and targets, from
     * which a resumed run makes the summed gradient again. */
    int pending;
    GameState *pending_states;
    float *pending_before, *pending_delta, *pending_target;
    /* Since the last trainer_stats_reset: every update's delta and step,
     * and the last few of them, oldest first from recent_at, to show how a
     * run diverged. The step is net_update's, to first order, when it
     * updates in place; otherwise it is measured once the batch's step is
     * taken, the same for every update of the batch: the sum of how far
     * each V(s) moved times its delta, over the sum of delta^2. */
    long updates, clamped; /* clamped: targets moved by the clamp */
    double td_sq, step_sum, step_max;
    float recent_td[TRAINER_RECENT], recent_step[TRAINER_RECENT];
    int recent_at;
    const struct Bearoff *bearoff; /* NULL unless training with one */
    int bearoff_training;          /* a BearoffTraining */
} Trainer;

/* The most a position can be worth under rules, cube at 1, either way: 1
 * under dmp, else 3, a backgammon. Under the cube a double is taken only
 * below 1, so it never lifts an equity past the bound. */
float net_target_bound(Rules rules);

/* target within net_target_bound(rules); NaN stays NaN, so a diverged net
 * is still caught. */
float net_clamp_target(Rules rules, float target);

Trainer *trainer_new(Net *n, int threads, const NetTraining *cfg);
void trainer_free(Trainer *t);
void trainer_stats_reset(Trainer *t);

/* One update of V(s) toward target by the trainer's optimizer, kept for the
 * statistics: in place, or added to the batch, whose step is taken once it
 * is full. Returns delta, target minus V(s) before the update. */
float trainer_update(Trainer *t, const GameState *s, float target);

/* net_pool_eval on the trainer's pool, with the forward pass of root made
 * alongside, for a trainer_update_root of root that follows with the
 * weights unchanged: that update then skips its own forward pass, which
 * one position at a time is several times slower than in a batch. */
void trainer_eval_root(Trainer *t, const GameState *states, int n,
                       float *values, const GameState *root);
float trainer_update_root(Trainer *t, const GameState *root, float target);

/* target as trainer_ply trains it: clamped (net_clamp_target) if t
 * clamps, and counted in t->clamped if that moved it. */
float trained_target(Trainer *t, float target);

/* Counts an update made elsewhere, as by a GPU, in the trainer's figures:
 * its delta and its step, as trainer_update keeps them. */
void trainer_note(Trainer *t, float delta, float step);

/* Sets the rates the trainer steps at from now on, as a schedule moves
 * them (net_schedule_factor); a batch part made steps at the rates of its
 * step. */
void trainer_set_rates(Trainer *t, const NetRates *rates);

/* Stops the program with the last updates' figures if delta is not
 * finite: a diverged net must not overwrite anything worth keeping. */
void trainer_check_finite(const Trainer *t, float delta);

/* Takes the step of a partial batch now, so that the weights have learned
 * from every update so far. Training never does this: a checkpoint keeps
 * the partial batch in its state instead (lockstep_save). */
void trainer_flush(Trainer *t);

/* Decides the cube, updates the net, plays the best move for g's dice and
 * throws the next ones. Returns the points won if that ended the game,
 * otherwise 0.
 *
 * The cube is decided at 0-ply (net_cube_0ply) and the decision trained
 * toward ND, DT or 1, the value of the action taken. Unless that ended
 * the game, the turn goes on from the position the action left as an
 * ordinary ply, by the trainer's backup. With t->clamp, both targets are
 * clamped (net_clamp_target); the moves and the cube are decided on the
 * net's own values.
 *
 * The opening position, the start as game_new sets it up, is neither
 * evaluated nor trained: its roll is already thrown and never a double,
 * so its value before the roll is one the game never uses. Its ply only
 * plays the thrown roll's best play. */
int trainer_ply(Trainer *t, Game *g, Rng *r);

/* How training uses a bearoff database (bearoff.h), by config.json's
 * "bearoff training": not at all; for exact targets and moves wherever a
 * successor is covered, playing on through the races it covers; or the
 * same with each game ended at its first covered position, which then
 * goes untrained, so the net comes to require the database. */
typedef enum {
    BEAROFF_TRAINING_OFF,
    BEAROFF_TRAINING_BACKUP,
    BEAROFF_TRAINING_STOP
} BearoffTraining;

const char *bearoff_training_name(BearoffTraining b);
bool bearoff_training_parse(const char *name, BearoffTraining *b);

/* Gives the trainer a database of the net's rules to train with, as how
 * says; NULL or BEAROFF_TRAINING_OFF trains as before, to the bit. */
void trainer_use_bearoff(Trainer *t, const struct Bearoff *b,
                         BearoffTraining how);

/* True if a game under BEAROFF_TRAINING_STOP ends at s: s is covered by
 * the trainer's database. */
bool trainer_stops_at(const Trainer *t, const GameState *s);

#endif
