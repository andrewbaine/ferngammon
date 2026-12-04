#include "gpu.h"

#include <math.h>
#include <stdlib.h>

#include "gpu_dev.h"

_Static_assert((int)GPU_MAX_LAYERS == (int)NET_MAX_LAYERS,
               "the device's layers");

struct Gpu {
    GpuDev *dev;
    size_t nfloats;
    NetTraining cfg; /* the learner's, once gpu_learn has run */
    long steps;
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
    GpuLayout l = {.layers = n->shape.layers,
                   .rows = net_input_rows(&n->shape),
                   .nfloats = n->nfloats};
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

bool gpu_learn(Gpu *g, const Net *n, const NetTraining *cfg, char *err,
               size_t size) {
    GpuLearn l = {.optimizer = (int)cfg->optimizer,
                  .batch = cfg->batch,
                  .momentum = cfg->momentum,
                  .beta1 = cfg->beta1,
                  .beta2 = cfg->beta2,
                  .epsilon = cfg->epsilon,
                  .weight_decay = cfg->weight_decay};
    net_layer_ends(n, l.end);
    for (int k = 0; k <= n->shape.layers; k++)
        l.rate[k] = cfg->alpha.rate[k];
    if (!gpu_dev_learn_setup(g->dev, &l, err, size))
        return false;
    g->cfg = *cfg;
    g->steps = 0;
    return true;
}

void gpu_learn_step(Gpu *g, const GameState *states, const float *targets,
                    int n, float *before, float *after) {
    /* Adam's corrections for moments that start at zero, as trainer_step
     * makes them. */
    g->steps++;
    float fix1 = 1.0f - powf(g->cfg.beta1, (float)g->steps);
    float fix2 = 1.0f - powf(g->cfg.beta2, (float)g->steps);
    gpu_dev_learn_step(g->dev, states, targets, n, fix1, fix2, before, after);
}

void gpu_download(Gpu *g, Net *n) {
    gpu_dev_download(g->dev, n->blob);
}

void gpu_get_state(Gpu *g, Trainer *t) {
    gpu_dev_get_moments(g->dev, t->moment1, t->moment2);
    t->steps = g->steps;
}

void gpu_put_state(Gpu *g, const Trainer *t) {
    gpu_dev_put_moments(g->dev, t->moment1, t->moment2);
    g->steps = t->steps;
}

void gpu_set_rates(Gpu *g, const NetRates *rates) {
    g->cfg.alpha = *rates;
    gpu_dev_set_rates(g->dev, rates->rate);
}
