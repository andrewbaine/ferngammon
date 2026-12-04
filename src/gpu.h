/* The net's values on a GPU, for batches too big for the CPU: the
 * evaluator of a lockstep step's successors (lockstep.h).
 *
 * The GPU holds a copy of the weights, which gpu_upload refreshes after
 * they change. A batch goes up as states, 32 bytes each, is encoded on the
 * device, and comes back as one value a state, as net_values would give
 * them: V(s), or the result if s ends the game. The sums run in another
 * order than the CPU's, so values agree with net_values to rounding, not
 * to the bit; on one device the same batch always gives the same values.
 *
 * A build without CUDA (the default; make CUDA=1 for one with it) has
 * these functions too, and gpu_new always fails, saying so. */
#ifndef FERN_GPU_H
#define FERN_GPU_H

#include <stdbool.h>
#include <stddef.h>

#include "net.h"

typedef struct Gpu Gpu;

/* True if this build has CUDA. */
bool gpu_built(void);

/* A copy of n on the first GPU, or NULL with err set: no CUDA in this
 * build, no device, or not enough memory. */
Gpu *gpu_new(const Net *n, char *err, size_t size);
void gpu_free(Gpu *g);

/* Copies n's weights to the device. n must have the shape gpu_new had. */
void gpu_upload(Gpu *g, const Net *n);

/* values[i] = V(states[i]) by the uploaded weights, for i below count. */
void gpu_values(Gpu *g, const GameState *states, int count, float *values);

/* The device's name, as "NVIDIA L4". */
const char *gpu_name(const Gpu *g);

#include "gpu_dev.h"

/* Where the device's time has gone (gpu_dev.h). */
GpuTimes gpu_times(const Gpu *g);

/* The learner. From gpu_learn on, the device's weights are the net's: it
 * takes the optimizer's steps itself, as net.h's trainer takes them with
 * a batch, the gradients of a batch at the weights of its start averaged
 * into one step, and gpu_upload must not be called again. gpu_download
 * copies them back, as before a checkpoint. False with err set if the
 * device has not the memory for batches of cfg->batch. */
bool gpu_learn(Gpu *g, const Net *n, const NetTraining *cfg, char *err,
               size_t size);

/* One step from n updates, n at most the batch: states and their targets.
 * before gets each V(s) before the step and after each after it, from
 * which the trainer's statistics are made. */
void gpu_learn_step(Gpu *g, const GameState *states, const float *targets,
                    int n, float *before, float *after);

void gpu_download(Gpu *g, Net *n);

/* The rates the learner steps at from now on, as trainer_set_rates. */
void gpu_set_rates(Gpu *g, const NetRates *rates);

/* The learner's moments and steps to and from a trainer's, which keeps
 * them for a checkpoint (net.h): get copies the device's into t, put
 * copies t's into the device. t must be of g's net and settings. */
void gpu_get_state(Gpu *g, Trainer *t);
void gpu_put_state(Gpu *g, const Trainer *t);

#endif
