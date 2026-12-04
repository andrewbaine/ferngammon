/* What gpu.c asks of the device side, src/gpu.cu or, in a build without
 * CUDA, src/gpu_none.c. Plain C with no headers past state.h, since nvcc
 * compiles gpu.cu as C++, and C++ has no <stdatomic.h>. */
#ifndef FERN_GPU_DEV_H
#define FERN_GPU_DEV_H

#include <stdbool.h>
#include <stddef.h>

#include "state.h"

enum { GPU_MAX_LAYERS = 8 };

/* When a win is worth one point whatever its kind. */
enum { GPU_WINS_COUNT, GPU_WINS_SINGLE, GPU_WINS_SINGLE_CENTERED };

/* A net as the device needs it: its shape, and where each part lies in its
 * blob, in floats. act is an Activation. */
typedef struct {
    int layers, rows; /* hidden layers; input rows, the cube's included */
    int width[GPU_MAX_LAYERS];
    int act[GPU_MAX_LAYERS];
    size_t nfloats, table, bias[GPU_MAX_LAYERS], weight[GPU_MAX_LAYERS],
        output, bias_out;
} GpuLayout;

typedef struct GpuDev GpuDev;

bool gpu_dev_built(void);
GpuDev *gpu_dev_new(const GpuLayout *layout, char *err, size_t size);
void gpu_dev_free(GpuDev *d);
void gpu_dev_upload(GpuDev *d, const float *blob, int wins);
void gpu_dev_values(GpuDev *d, const GameState *states, int count,
                    float *values);
const char *gpu_dev_name(const GpuDev *d);

/* The learner (gpu.h): an optimizer step from a batch's mean gradient, as
 * net.h's trainer_step takes one. optimizer is an Optimizer; end[k] is
 * where weight layer k's floats end in the blob and rate[k] its rate, for
 * k up to layers, the output being layer layers. */
typedef struct {
    int optimizer, batch;
    float rate[GPU_MAX_LAYERS + 1];
    size_t end[GPU_MAX_LAYERS + 1];
    float momentum, beta1, beta2, epsilon, weight_decay;
} GpuLearn;

/* Readies the device to learn, with moments at zero. False with err set if
 * it has not the memory. */
bool gpu_dev_learn_setup(GpuDev *d, const GpuLearn *cfg, char *err,
                         size_t size);

/* One step from n states and their targets, n at most cfg->batch: the
 * gradient of each at the weights as they are, averaged, then the
 * optimizer's step. fix1 and fix2 are Adam's corrections for this step.
 * before gets each V(s) before the step and after each after it. The
 * states must not end the game. */
void gpu_dev_learn_step(GpuDev *d, const GameState *states,
                        const float *targets, int n, float fix1, float fix2,
                        float *before, float *after);

/* The rates the learner steps at from now on, one per weight layer. */
void gpu_dev_set_rates(GpuDev *d, const float *rate);

/* Copies the device's weights into blob. */
void gpu_dev_download(GpuDev *d, float *blob);

/* The learner's moments, laid out as the blob: m1 the velocity or adam's
 * first moment, m2 adam's second; either NULL where the optimizer keeps
 * none. Get copies them out, put in. */
void gpu_dev_get_moments(GpuDev *d, float *m1, float *m2);
void gpu_dev_put_moments(GpuDev *d, const float *m1, const float *m2);

/* Seconds spent since the device was made: copying weights up, states up,
 * running the kernels, and values back; and the batches and positions. */
typedef struct {
    double upload, to_device, kernels, to_host, learn;
    long batches, positions, steps;
} GpuTimes;

GpuTimes gpu_dev_times(const GpuDev *d);

#endif
