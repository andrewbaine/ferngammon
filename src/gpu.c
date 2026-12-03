#include "gpu.h"

#include <stdlib.h>

#include "gpu_dev.h"

_Static_assert((int)GPU_MAX_LAYERS == (int)NET_MAX_LAYERS,
               "the device's layers");

struct Gpu {
    GpuDev *dev;
    size_t nfloats;
};

bool gpu_built(void) {
    return gpu_dev_built();
}

static int wins_of(Rules rules) {
    return rules == DMP      ? GPU_WINS_SINGLE
           : rules == JACOBY ? GPU_WINS_SINGLE_CENTERED
                             : GPU_WINS_COUNT;
}

Gpu *gpu_new(const Net *n, char *err, size_t size) {
    GpuLayout l = {.layers = n->shape.layers, .nfloats = n->nfloats};
    for (int k = 0; k < n->shape.layers; k++) {
        l.width[k] = n->shape.width[k];
        l.act[k] = (int)n->shape.act[k];
        l.bias[k] = (size_t)(n->bias[k] - n->blob);
        if (k > 0)
            l.weight[k] = (size_t)(n->weight[k] - n->blob);
    }
    l.table = (size_t)(n->table - n->blob);
    l.output = (size_t)(n->output - n->blob);
    l.bias_out = (size_t)(n->bias_out - n->blob);
    GpuDev *dev = gpu_dev_new(&l, err, size);
    if (dev == NULL)
        return NULL;
    Gpu *g = malloc(sizeof *g);
    if (g == NULL) {
        gpu_dev_free(dev);
        snprintf(err, size, "out of memory");
        return NULL;
    }
    g->dev = dev;
    g->nfloats = n->nfloats;
    gpu_upload(g, n);
    return g;
}

void gpu_free(Gpu *g) {
    if (g == NULL)
        return;
    gpu_dev_free(g->dev);
    free(g);
}

void gpu_upload(Gpu *g, const Net *n) {
    gpu_dev_upload(g->dev, n->blob, wins_of(n->rules));
}

void gpu_values(Gpu *g, const GameState *states, int count, float *values) {
    gpu_dev_values(g->dev, states, count, values);
}

const char *gpu_name(const Gpu *g) {
    return gpu_dev_name(g->dev);
}

GpuTimes gpu_times(const Gpu *g) {
    return gpu_dev_times(g->dev);
}
