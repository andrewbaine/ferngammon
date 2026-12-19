/* TD self-play in lockstep: S games at once, in S slots, each a ply further
 * every step. A game that ends starts again in its slot, so every step has
 * S plies to evaluate together.
 *
 * A step, in order:
 *
 *   1. The cube. The positions of every slot whose player may double go
 *      through one batch, and each decides at 0-ply as trainer_ply does.
 *   2. In slot order, each cube update, toward the value of the action
 *      taken. A drop ends that slot's game there, and it has no ply this
 *      step.
 *   3. The rolls. Each other slot draws its backup's rolls (the sextet's
 *      faces, from its own dice) and is expanded, the slots shared among
 *      the threads.
 *   4. The successors of every slot go through the net together, the
 *      positions shared evenly among the threads, and covered ones take a
 *      bearoff database's exact values. So every ply's target is made on
 *      the weights after the cube's updates.
 *   5. In slot order, each ply: its update, then its best move by those
 *      values, then its dice.
 *
 * A slot at its game's opening (state_is_opening) is neither evaluated
 * nor trained, as in trainer_ply: it has no cube, draws no rolls, expands
 * only the thrown roll and makes no update.
 *
 * A game ends by a win, a drop, or reaching a database that ends games.
 * It is reported the moment it ends, before the next slot's update, and
 * its slot starts a new game, which plays from the next step. So the
 * caller can stop at an exact game: at its report the weights have learned
 * from every update before it and from none after.
 *
 * Updates go through trainer_update, so the trainer's optimizer and batch
 * are as with one game. Each is measured from V(s) on the weights as they
 * are when it is made, toward a target made earlier in the step.
 *
 * Each slot throws its own dice, from the seed and its number: slot 0's are
 * those of a single game of that seed. So the weights after any number of
 * steps do not depend on the thread count, and one slot trains exactly as
 * trainer_ply does, to the bit, the cube and a bearoff database included. */
#ifndef FERN_LOCKSTEP_H
#define FERN_LOCKSTEP_H

#include <stdint.h>

#include "net.h"

typedef struct Lockstep Lockstep;

/* S slots of games under rules, trained by t, each slot's dice from seed
 * and its number. Every slot starts a game. */
Lockstep *lockstep_new(Trainer *t, Rules rules, int slots, uint64_t seed);
void lockstep_free(Lockstep *l);

/* Called for each game that ends, in slot order, with the game as it ended,
 * the points won, and whether it ended at the trainer's database
 * (trainer_stops_at) rather than by a win or a drop. Returning false stops
 * the step there, a hard stop: no later update is made and no later slot
 * plays, and the lockstep is done with. The callback may save the weights
 * and flush the trainer, but must not otherwise change them. */
typedef bool LockstepEnd(void *ctx, const Game *g, int points, bool covered);

/* Plays a step. Returns false if end stopped it, else true. Plies played,
 * one a slot that decided or played, are added to *plies. */
bool lockstep_step(Lockstep *l, LockstepEnd *end, void *ctx, long *plies);

/* Where a lockstep's time has gone since it was made, in seconds: the
 * cube's evaluation and updates, the expansions, gathering them into one
 * batch, evaluating it, and the plies' updates and plays. */
typedef struct {
    double cube_eval, cube_update, expand, gather, eval, update;
    long steps, states; /* steps taken, successors evaluated */
} LockstepTimes;

LockstepTimes lockstep_times(const Lockstep *l);

struct Gpu;

/* Evaluates the step's batches on g instead of the trainer's pool, or on
 * the pool again with g NULL. The weights are copied to g before each
 * batch whose weights have changed since the last copy. The GPU's sums
 * round otherwise than the CPU's, so a run on it is its own run: the same
 * at any thread count, and on any one kind of device, but not the CPU's. */
void lockstep_use_gpu(Lockstep *l, struct Gpu *g);

/* As lockstep_use_gpu, and g learns too: gpu_learn must have readied it
 * with the trainer's settings. Updates are no longer made one after
 * another through the trainer. They are kept, in slot order, and each
 * time the trainer's batch of them is full, g takes one step from their
 * mean gradient at the weights as they stand, as the trainer does with a
 * batch. Every target of a step is made on the weights as the step began,
 * so with S slots and a batch of B, a target is up to S / B - 1 of the
 * GPU's steps behind the weights it trains. The trainer's statistics
 * count every update. */
void lockstep_use_gpu_learner(Lockstep *l, struct Gpu *g);

/* With a GPU learner, copies the weights back into the trainer's net:
 * before a checkpoint, and at a game's end that stops the run. Otherwise
 * nothing. A partial batch is not stepped, so that where a run checkpoints
 * does not change how it trains: the weights have learned from every
 * full batch so far, and the state keeps the rest (lockstep_save). */
void lockstep_sync(Lockstep *l);

/* A lockstep between its steps, or where a game's end stopped one, is
 * saved with its slots' games and dice, where the step stands, and the
 * trainer's optimizer state: the moments, the steps taken and the partial
 * batch's states and targets, from the GPU's learner where it learns. The
 * weights are not in it: they are the checkpoint's, saved after
 * lockstep_sync, and net_hash, the checkpoint's net_file_hash, ties the
 * two together. A lockstep made with the same settings, on that
 * checkpoint's weights, then loaded from the state, makes the partial
 * batch's updates again on those weights and goes on exactly as the saved
 * one would have, to the bit: the same dice, targets, moments and steps.
 *
 * A run may change its backup, rates, batch or gpu between a save and a
 * load, as a schedule of phases does; its optimizer and slots it may not.
 * A partial batch carries over either way, and steps at once if the new
 * batch is no larger than it.
 *
 * Both false with err set: save if the file cannot be written, load if it
 * is not a state of this lockstep's optimizer, slots and net, with nothing
 * changed. A state is written whole and renamed into place, as checkpoints
 * are. Bit for bit means on the same build and the same kind of CPU or
 * GPU: NET_LANES and the device change how sums round. */
bool lockstep_save(Lockstep *l, const char *path, uint64_t net_hash,
                   char *err, size_t size);
bool lockstep_load(Lockstep *l, const char *path, uint64_t net_hash,
                   char *err, size_t size);

/* Sets the rates updates step at from now on, the trainer's and the GPU
 * learner's alike: as a schedule moves them, at a game's end. */
void lockstep_set_rates(Lockstep *l, const NetRates *rates);

/* Trains at train ply n, 0 to LOOKAHEAD_MAX_PLY, with the play filter's
 * candidates and delta (search_filter). At 0, the default, every turn is
 * decided at 0-ply as above. At n >= 1 every turn after the opening is
 * decided at n-ply, as sample decides it, by lookahead:
 *
 *   1. The cube, by Hn and Hn(^) of each slot's position (lookahead.h),
 *      carried from the search that chose the move to it, so evaluated
 *      for nothing; or searched now if they were not carried, as after
 *      a resume or a change of ply. The cube update is toward En.
 *   3. Only the thrown roll is expanded: there is no backup to draw.
 *   4. Its plays ranked by 0-ply, the filter's candidates kept, and every
 *      slot's candidates searched together. The ply's update is toward
 *      the carried Hn of the position the cube left, held or turned, and
 *      its play is the candidate of highest -En, whose Hn and Hn(^) the
 *      slot keeps for its next turn. The backup setting is not used.
 *
 * At n = 2 both updates are toward the target lockstep_set_target
 * chooses from the 2-ply backup and the 1-ply one the search makes on its
 * way, E1 or H1. The decisions are still made at 2-ply.
 *
 * A run may change its ply between a save and a load. */
void lockstep_set_ply(Lockstep *l, int ply, int candidates, double delta);

/* What both updates train toward at train ply 2, from the backups the
 * search has made: the mean of the 2-ply and 1-ply ones, the default;
 * the 1-ply one alone, H1 and E1, which is 0-ply's Bellman backup; or the
 * 2-ply one alone. H2 alone cannot see an error common to every value,
 * which passes through its two negations unchanged, while H1 pulls it
 * back and the mean holds none of it (docs/train-ply.md). At ply 1 the
 * two are one and the choice changes nothing. */
typedef enum {
    LOCKSTEP_TARGET_MEAN,
    LOCKSTEP_TARGET_H1,
    LOCKSTEP_TARGET_H2,
    LOCKSTEP_TARGETS
} LockstepTarget;

/* Sets the target from now on; a run may change it between a save and a
 * load, since every slot carries both backups. */
void lockstep_set_target(Lockstep *l, LockstepTarget target);

/* "mean", "h1" or "h2", as set train target takes them. */
const char *lockstep_target_name(LockstepTarget target);

/* The target named name, or -1. */
int lockstep_target_parse(const char *name);

/* Puts g in slot i to go on from, between steps, its backups not carried:
 * for tests and positions set up by hand. */
void lockstep_set_game(Lockstep *l, int i, const Game *g);

/* The seed of slot i's dice: slot 0's is seed itself. */
uint64_t lockstep_slot_seed(uint64_t seed, int slot);

#endif
