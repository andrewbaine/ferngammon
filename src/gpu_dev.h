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
    int layers;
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

/* Seconds spent since the device was made: copying weights up, states up,
 * running the kernels, and values back; and the batches and positions. */
typedef struct {
    double upload, to_device, kernels, to_host;
    long batches, positions;
} GpuTimes;

GpuTimes gpu_dev_times(const GpuDev *d);

#endif
