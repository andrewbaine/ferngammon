/* gpu_dev.h for a build without CUDA: there is no device. make CUDA=1
 * builds src/gpu.cu in its place. */
#include "gpu_dev.h"

#include <stdio.h>

bool gpu_dev_built(void) {
    return false;
}

GpuDev *gpu_dev_new(const GpuLayout *layout, char *err, size_t size) {
    (void)layout;
    snprintf(err, size, "this fern was built without CUDA; make CUDA=1");
    return NULL;
}

/* Never called: gpu_dev_new never makes a device. */
void gpu_dev_free(GpuDev *d) {
    (void)d;
}

void gpu_dev_upload(GpuDev *d, const float *blob, int wins) {
    (void)d;
    (void)blob;
    (void)wins;
}

void gpu_dev_values(GpuDev *d, const GameState *states, int count,
                    float *values) {
    (void)d;
    (void)states;
    (void)count;
    (void)values;
}

const char *gpu_dev_name(const GpuDev *d) {
    (void)d;
    return "none";
}

GpuTimes gpu_dev_times(const GpuDev *d) {
    (void)d;
    return (GpuTimes){0};
}
