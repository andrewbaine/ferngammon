/* gpu.h on CUDA: the net's forward pass over a batch of states.
 *
 * A batch goes through in chunks of at most GPU_CHUNK positions:
 *
 *   1. input    one block a position encodes its state (tesauro, as
 *               encode.c) and sums the rows of its nonzero features into
 *               the first layer, in the CPU's order, then activates.
 *   2. dense    each dense layer is one SGEMM of the chunk's activations by
 *               the layer's weights, then a kernel adds the bias and
 *               activates.
 *   3. output   one warp a position takes the dot with the output weights,
 *               adds the bias, and puts the result in place of V if the
 *               state ends the game.
 *
 * cuBLAS runs in its default math mode, plain fp32 without tensor cores,
 * and its results are the same on every run on one kind of device. */
#include <cublas_v2.h>
#include <cuda_runtime.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

extern "C" {
#include "gpu_dev.h"
}

/* As encode.h and net.h, which this C++ cannot include. */
enum {
    TESAURO_FEATURES = 196,
    TESAURO_BAR = 192,
    TESAURO_OFF = 194,
    GATHER_MAX = 24 + 4 + 1
};
enum { ACT_RELU, ACT_SIGMOID, ACT_TANH };

enum {
    GPU_CHUNK = 1 << 16, /* positions a pass */
    INPUT_THREADS = 128,
    OUTPUT_WARPS = 8,
    DENSE_THREADS = 256
};

struct GpuDev {
    GpuLayout l;
    int wins;     /* a GPU_WINS_ */
    float *blob;  /* the weights, laid out as the Net's */
    GameState *states;
    float *act[2]; /* ping-pong activations, GPU_CHUNK by the widest */
    float *values;
    cublasHandle_t blas;
    /* The learner's, once gpu_dev_learn_setup has run. */
    bool learning;
    GpuLearn cfg;
    float *grad, *m1, *m2;     /* laid out as blob */
    GameState *lstates;        /* the batch */
    float *targets, *v, *err;  /* its targets, V(s), and (T - V) / n */
    float *x;                  /* its dense inputs, batch by rows */
    float *lact[GPU_MAX_LAYERS], *ld[GPU_MAX_LAYERS]; /* by layer */
    float *ones;               /* batch ones, for column sums */
    GpuTimes times;
    char name[256];
};

static double now(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)t.tv_sec + (double)t.tv_nsec * 1e-9;
}

/* A device that fails mid-run cannot be worked around. */
static void die(const char *what, const char *why) {
    fprintf(stderr, "gpu: %s: %s\n", what, why);
    abort();
}

#define CUDA(call)                                                        \
    do {                                                                  \
        cudaError_t e_ = (call);                                          \
        if (e_ != cudaSuccess)                                            \
            die(#call, cudaGetErrorString(e_));                           \
    } while (0)

#define BLAS(call)                                                        \
    do {                                                                  \
        cublasStatus_t s_ = (call);                                       \
        if (s_ != CUBLAS_STATUS_SUCCESS)                                  \
            die(#call, cublasGetStatusString(s_));                        \
    } while (0)

extern "C" bool gpu_dev_built(void) {
    return true;
}

/* ---- the device's view of a state ---- */

__device__ static int checkers_of(const int8_t *c) {
    int n = 0;
    for (int i = 1; i <= BAR; i++)
        if (c[i] > 0)
            n += c[i];
    return n;
}

/* The opponent's checkers on the board: state_checkers of state_next. */
__device__ static int opp_checkers_of(const int8_t *c) {
    int n = 0;
    for (int i = 0; i < BAR; i++)
        if (c[i] < 0)
            n -= c[i];
    return n;
}

__device__ static int cube_input_of(const GameState *s) {
    int position = s->cube == CUBE_CENTERED ? 0 : s->cube == s->turn ? 1 : 2;
    return 2 * position + s->can_double;
}

/* state_win_value, then rules_points. */
__device__ static int points_of(const GameState *s, int wins) {
    const int8_t *c = s->checkers;
    for (int i = OPP_BAR; i < BAR; i++)
        if (c[i] < 0)
            return 0;
    int win = 1;
    if (checkers_of(c) == CHECKERS) {
        win = 2;
        for (int i = BAR - HOME; i <= BAR; i++)
            if (c[i] > 0)
                win = 3;
    }
    bool single = wins == GPU_WINS_SINGLE ||
                  (wins == GPU_WINS_SINGLE_CENTERED &&
                   s->cube == CUBE_CENTERED);
    return single ? 1 : win;
}

/* tesauro_encode, then the cube's row as encode.c and net.c's gather. */
__device__ static int encode(const GameState *s, int *idx, float *val) {
    const int8_t *c = s->checkers;
    int n = 0;
#define EMIT(i, v)                                                        \
    do {                                                                  \
        float v_ = (v);                                                   \
        if (v_ != 0.0f) {                                                 \
            idx[n] = (i);                                                 \
            val[n++] = v_;                                                \
        }                                                                 \
    } while (0)
    for (int p = 1; p <= 24; p++) {
        int k = c[p], base = (p - 1) * 8;
        if (k > 0)
            EMIT(k <= 3 ? base + k - 1 : base + 3,
                 k <= 3 ? 1.0f : (float)(k - 3));
        else if (k < 0)
            EMIT(k >= -3 ? base + 3 - k : base + 7,
                 k >= -3 ? -1.0f : (float)(k + 3));
    }
    EMIT(TESAURO_BAR, (float)c[BAR] * 0.5f);
    EMIT(TESAURO_BAR + 1, (float)c[OPP_BAR] * 0.5f);
    EMIT(TESAURO_OFF, (float)(CHECKERS - checkers_of(c)) / 15.0f);
    EMIT(TESAURO_OFF + 1, -(float)(CHECKERS - opp_checkers_of(c)) / 15.0f);
#undef EMIT
    idx[n] = TESAURO_FEATURES + cube_input_of(s);
    val[n++] = 1.0f;
    return n;
}

__device__ static float activate(float v, int act) {
    switch (act) {
    case ACT_RELU:
        return v > 0.0f ? v : 0.0f;
    case ACT_SIGMOID:
        return 1.0f / (1.0f + expf(-v));
    default:
        return tanhf(v);
    }
}

/* ---- the kernels ---- */

/* One block a position: its first layer, from its state. */
__global__ static void input_layer(const GameState *states, int count,
                                   const float *table, const float *bias,
                                   int width, int act, float *out) {
    __shared__ int idx[GATHER_MAX];
    __shared__ float val[GATHER_MAX];
    __shared__ int n;
    int p = blockIdx.x;
    if (p >= count)
        return;
    if (threadIdx.x == 0)
        n = encode(&states[p], idx, val);
    __syncthreads();
    for (int o = threadIdx.x; o < width; o += blockDim.x) {
        float a = bias[o];
        for (int j = 0; j < n; j++)
            a += val[j] * table[(size_t)idx[j] * width + o];
        out[(size_t)p * width + o] = activate(a, act);
    }
}

/* out += bias, then the activation, over count rows of width. */
__global__ static void bias_activate(float *out, int count, int width,
                                     const float *bias, int act) {
    size_t i = (size_t)blockIdx.x * blockDim.x + threadIdx.x;
    if (i >= (size_t)count * width)
        return;
    out[i] = activate(out[i] + bias[i % width], act);
}

/* One warp a position: the output, or the result if the game is over. */
__global__ static void output_layer(const GameState *states, int count,
                                    const float *in, int width,
                                    const float *w, const float *bias,
                                    int wins, float *values) {
    int p = blockIdx.x * OUTPUT_WARPS + threadIdx.x / 32;
    int lane = threadIdx.x % 32;
    if (p >= count)
        return;
    float sum = 0;
    for (int o = lane; o < width; o += 32)
        sum += in[(size_t)p * width + o] * w[o];
    for (int d = 16; d > 0; d /= 2)
        sum += __shfl_down_sync(0xffffffffu, sum, d);
    if (lane == 0) {
        /* The player on turn here is the one who just lost. */
        int points = points_of(&states[p], wins);
        values[p] = points > 0 ? (float)-points : *bias + sum;
    }
}


/* ---- the learner's kernels ---- */

/* The slope of the activation, from its output, as net.c's slope. */
__device__ static float slope_of(float h, int act) {
    switch (act) {
    case ACT_RELU:
        return h > 0.0f ? 1.0f : 0.0f;
    case ACT_SIGMOID:
        return h * (1.0f - h);
    default:
        return 1.0f - h * h;
    }
}

/* One block a position: its inputs as a dense row of rows floats. */
__global__ static void dense_inputs(const GameState *states, int count,
                                    int rows, float *x) {
    __shared__ int idx[GATHER_MAX];
    __shared__ float val[GATHER_MAX];
    __shared__ int n;
    int p = blockIdx.x;
    if (p >= count)
        return;
    float *row = x + (size_t)p * rows;
    for (int i = threadIdx.x; i < rows; i += blockDim.x)
        row[i] = 0.0f;
    if (threadIdx.x == 0)
        n = encode(&states[p], idx, val);
    __syncthreads();
    for (int j = threadIdx.x; j < n; j += blockDim.x)
        row[idx[j]] = val[j];
}

/* err[p] = (target[p] - v[p]) * scale. */
__global__ static void td_errors(const float *targets, const float *v,
                                 int count, float scale, float *err) {
    int p = blockIdx.x * blockDim.x + threadIdx.x;
    if (p < count)
        err[p] = (targets[p] - v[p]) * scale;
}

/* The error reaching the last layer's sums: err[p] w[o] slope(h[p][o]). */
__global__ static void last_errors(const float *err, const float *w,
                                   const float *h, int count, int width,
                                   int act, float *d) {
    size_t i = (size_t)blockIdx.x * blockDim.x + threadIdx.x;
    if (i >= (size_t)count * width)
        return;
    int p = (int)(i / width), o = (int)(i % width);
    d[i] = err[p] * w[o] * slope_of(h[i], act);
}

/* d *= slope(h), elementwise. */
__global__ static void times_slope(float *d, const float *h, size_t n,
                                   int act) {
    size_t i = (size_t)blockIdx.x * blockDim.x + threadIdx.x;
    if (i < n)
        d[i] *= slope_of(h[i], act);
}

/* *out = the sum of v, in a fixed order: one block. */
__global__ static void sum_of(const float *v, int n, float *out) {
    __shared__ float part[256];
    float a = 0;
    for (int i = threadIdx.x; i < n; i += blockDim.x)
        a += v[i];
    part[threadIdx.x] = a;
    __syncthreads();
    for (int s = blockDim.x / 2; s > 0; s /= 2) {
        if (threadIdx.x < s)
            part[threadIdx.x] += part[threadIdx.x + s];
        __syncthreads();
    }
    if (threadIdx.x == 0)
        *out = part[0];
}

__device__ static float flush_small(float x) {
    return fabsf(x) < 1e-30f ? 0.0f : x;
}

/* One layer's share of the optimizer's step, as net.c's trainer_step, from
 * a gradient that is already the batch's mean. */
__global__ static void optimize(float *w, const float *g, float *m, float *v,
                                size_t from, size_t to, int optimizer,
                                float rate, float decay, float momentum,
                                float beta1, float beta2, float epsilon,
                                float fix1, float fix2) {
    size_t i = from + (size_t)blockIdx.x * blockDim.x + threadIdx.x;
    if (i >= to)
        return;
    float gi = g[i];
    switch (optimizer) {
    case 0: /* sgd */
        w[i] = w[i] * decay + rate * gi;
        break;
    case 1: /* momentum */
        m[i] = flush_small(momentum * m[i] + gi);
        w[i] = w[i] * decay + rate * m[i];
        break;
    default: /* adam */
        m[i] = flush_small(beta1 * m[i] + (1 - beta1) * gi);
        v[i] = flush_small(beta2 * v[i] + (1 - beta2) * gi * gi);
        w[i] = w[i] * decay +
               rate * (m[i] / fix1) / (sqrtf(v[i] / fix2) + epsilon);
        break;
    }
}

/* ---- the host side ---- */

extern "C" GpuDev *gpu_dev_new(const GpuLayout *l, char *err, size_t size) {
    int devices = 0;
    cudaError_t e = cudaGetDeviceCount(&devices);
    if (e != cudaSuccess || devices == 0) {
        snprintf(err, size, "no CUDA device: %s",
                 e != cudaSuccess ? cudaGetErrorString(e) : "none found");
        return NULL;
    }
    GpuDev *d = (GpuDev *)calloc(1, sizeof *d);
    if (d == NULL) {
        snprintf(err, size, "out of memory");
        return NULL;
    }
    cudaDeviceProp prop;
    CUDA(cudaGetDeviceProperties(&prop, 0));
    snprintf(d->name, sizeof d->name, "%s", prop.name);
    d->l = *l;
    int widest = 0;
    for (int k = 0; k < l->layers; k++)
        if (l->width[k] > widest)
            widest = l->width[k];
    size_t act = (size_t)GPU_CHUNK * (size_t)widest * sizeof(float);
    if (cudaMalloc(&d->blob, l->nfloats * sizeof(float)) != cudaSuccess ||
        cudaMalloc(&d->states, GPU_CHUNK * sizeof(GameState)) !=
            cudaSuccess ||
        cudaMalloc(&d->act[0], act) != cudaSuccess ||
        cudaMalloc(&d->act[1], act) != cudaSuccess ||
        cudaMalloc(&d->values, GPU_CHUNK * sizeof(float)) != cudaSuccess) {
        snprintf(err, size, "not enough device memory on %s", d->name);
        gpu_dev_free(d);
        return NULL;
    }
    BLAS(cublasCreate(&d->blas));
    BLAS(cublasSetMathMode(d->blas, CUBLAS_DEFAULT_MATH));
    return d;
}

extern "C" void gpu_dev_free(GpuDev *d) {
    if (d == NULL)
        return;
    if (d->blas != NULL)
        cublasDestroy(d->blas);
    cudaFree(d->blob);
    cudaFree(d->states);
    cudaFree(d->act[0]);
    cudaFree(d->act[1]);
    cudaFree(d->values);
    cudaFree(d->grad);
    cudaFree(d->m1);
    cudaFree(d->m2);
    cudaFree(d->lstates);
    cudaFree(d->targets);
    cudaFree(d->v);
    cudaFree(d->err);
    cudaFree(d->x);
    cudaFree(d->ones);
    for (int k = 0; k < GPU_MAX_LAYERS; k++) {
        cudaFree(d->lact[k]);
        cudaFree(d->ld[k]);
    }
    free(d);
}

extern "C" void gpu_dev_upload(GpuDev *d, const float *blob, int wins) {
    double start = now();
    d->wins = wins;
    CUDA(cudaMemcpy(d->blob, blob, d->l.nfloats * sizeof(float),
                    cudaMemcpyHostToDevice));
    d->times.upload += now() - start;
}

extern "C" GpuTimes gpu_dev_times(const GpuDev *d) {
    return d->times;
}

/* One chunk of at most GPU_CHUNK positions. */
static void chunk(GpuDev *d, const GameState *states, int count,
                  float *values) {
    const GpuLayout *l = &d->l;
    double t0 = now();
    CUDA(cudaMemcpy(d->states, states, (size_t)count * sizeof(GameState),
                    cudaMemcpyHostToDevice));
    double t1 = now();
    input_layer<<<count, INPUT_THREADS>>>(d->states, count,
                                          d->blob + l->table,
                                          d->blob + l->bias[0], l->width[0],
                                          l->act[0], d->act[0]);
    CUDA(cudaGetLastError());
    int cur = 0;
    for (int k = 1; k < l->layers; k++) {
        int nin = l->width[k - 1], nout = l->width[k];
        const float one = 1.0f, zero = 0.0f;
        /* out (count by nout) = in (count by nin) W (nin by nout), all row
         * major: as cuBLAS's column major, out' = W' in'. */
        BLAS(cublasSgemm(d->blas, CUBLAS_OP_N, CUBLAS_OP_N, nout, count, nin,
                         &one, d->blob + l->weight[k], nout, d->act[cur],
                         nin, &zero, d->act[!cur], nout));
        size_t total = (size_t)count * (size_t)nout;
        int blocks = (int)((total + DENSE_THREADS - 1) / DENSE_THREADS);
        bias_activate<<<blocks, DENSE_THREADS>>>(d->act[!cur], count, nout,
                                                 d->blob + l->bias[k],
                                                 l->act[k]);
        CUDA(cudaGetLastError());
        cur = !cur;
    }
    int blocks = (count + OUTPUT_WARPS - 1) / OUTPUT_WARPS;
    output_layer<<<blocks, OUTPUT_WARPS * 32>>>(
        d->states, count, d->act[cur], l->width[l->layers - 1],
        d->blob + l->output, d->blob + l->bias_out, d->wins, d->values);
    CUDA(cudaGetLastError());
    CUDA(cudaDeviceSynchronize());
    double t2 = now();
    CUDA(cudaMemcpy(values, d->values, (size_t)count * sizeof(float),
                    cudaMemcpyDeviceToHost));
    double t3 = now();
    d->times.to_device += t1 - t0;
    d->times.kernels += t2 - t1;
    d->times.to_host += t3 - t2;
    d->times.batches++;
    d->times.positions += count;
}

extern "C" void gpu_dev_values(GpuDev *d, const GameState *states, int count,
                               float *values) {
    for (int i = 0; i < count; i += GPU_CHUNK) {
        int m = count - i < GPU_CHUNK ? count - i : GPU_CHUNK;
        chunk(d, states + i, m, values + i);
    }
}

extern "C" const char *gpu_dev_name(const GpuDev *d) {
    return d->name;
}

/* ---- the learner ---- */

static bool alloc_zero(float **p, size_t floats) {
    if (cudaMalloc(p, floats * sizeof(float)) != cudaSuccess)
        return false;
    return cudaMemset(*p, 0, floats * sizeof(float)) == cudaSuccess;
}

extern "C" bool gpu_dev_learn_setup(GpuDev *d, const GpuLearn *cfg,
                                    char *err, size_t size) {
    const GpuLayout *l = &d->l;
    size_t b = (size_t)cfg->batch;
    d->cfg = *cfg;
    bool ok = alloc_zero(&d->grad, l->nfloats) &&
              (cfg->optimizer == 0 || alloc_zero(&d->m1, l->nfloats)) &&
              (cfg->optimizer != 2 || alloc_zero(&d->m2, l->nfloats)) &&
              cudaMalloc(&d->lstates, b * sizeof(GameState)) ==
                  cudaSuccess &&
              alloc_zero(&d->targets, b) && alloc_zero(&d->v, b) &&
              alloc_zero(&d->err, b) &&
              alloc_zero(&d->x, b * (size_t)l->rows) &&
              alloc_zero(&d->ones, b);
    for (int k = 0; ok && k < l->layers; k++)
        ok = alloc_zero(&d->lact[k], b * (size_t)l->width[k]) &&
             alloc_zero(&d->ld[k], b * (size_t)l->width[k]);
    if (!ok) {
        snprintf(err, size, "not enough device memory on %s to learn in "
                 "batches of %d", d->name, cfg->batch);
        return false;
    }
    float *ones = (float *)malloc(b * sizeof(float));
    for (size_t i = 0; i < b; i++)
        ones[i] = 1.0f;
    CUDA(cudaMemcpy(d->ones, ones, b * sizeof(float),
                    cudaMemcpyHostToDevice));
    free(ones);
    d->learning = true;
    return true;
}

/* The learner's forward pass of its n states: every layer's outputs kept,
 * and V(s) into v. */
static void learn_forward(GpuDev *d, int n) {
    const GpuLayout *l = &d->l;
    const float one = 1.0f, zero = 0.0f;
    int threads = 256;
    dense_inputs<<<n, 64>>>(d->lstates, n, l->rows, d->x);
    /* act0 (n by w0) = x (n by rows) table (rows by w0), as above. */
    BLAS(cublasSgemm(d->blas, CUBLAS_OP_N, CUBLAS_OP_N, l->width[0], n,
                     l->rows, &one, d->blob + l->table, l->width[0], d->x,
                     l->rows, &zero, d->lact[0], l->width[0]));
    for (int k = 0; k < l->layers; k++) {
        if (k > 0)
            BLAS(cublasSgemm(d->blas, CUBLAS_OP_N, CUBLAS_OP_N, l->width[k],
                             n, l->width[k - 1], &one,
                             d->blob + l->weight[k], l->width[k],
                             d->lact[k - 1], l->width[k - 1], &zero,
                             d->lact[k], l->width[k]));
        size_t total = (size_t)n * (size_t)l->width[k];
        bias_activate<<<(unsigned)((total + threads - 1) / threads),
                        threads>>>(d->lact[k], n, l->width[k],
                                   d->blob + l->bias[k], l->act[k]);
    }
    int last = l->layers - 1;
    output_layer<<<(n + OUTPUT_WARPS - 1) / OUTPUT_WARPS, OUTPUT_WARPS * 32>>>(
        d->lstates, n, d->lact[last], l->width[last], d->blob + l->output,
        d->blob + l->bias_out, d->wins, d->v);
    CUDA(cudaGetLastError());
}

extern "C" void gpu_dev_learn_step(GpuDev *d, const GameState *states,
                                   const float *targets, int n, float fix1,
                                   float fix2, float *before, float *after) {
    const GpuLayout *l = &d->l;
    const GpuLearn *c = &d->cfg;
    const float one = 1.0f, zero = 0.0f;
    int threads = 256, last = l->layers - 1;
    double start = now();
    CUDA(cudaMemcpy(d->lstates, states, (size_t)n * sizeof(GameState),
                    cudaMemcpyHostToDevice));
    CUDA(cudaMemcpy(d->targets, targets, (size_t)n * sizeof(float),
                    cudaMemcpyHostToDevice));
    learn_forward(d, n);
    CUDA(cudaMemcpy(before, d->v, (size_t)n * sizeof(float),
                    cudaMemcpyDeviceToHost));

    /* The mean gradient of delta * V: delta / n reaching the output. */
    td_errors<<<(n + threads - 1) / threads, threads>>>(
        d->targets, d->v, n, 1.0f / (float)n, d->err);
    /* The output's weights and bias. h is n by w, row major: column major
     * it is H' (w by n), and the gradient is H' err. */
    int w = l->width[last];
    BLAS(cublasSgemv(d->blas, CUBLAS_OP_N, w, n, &one, d->lact[last], w,
                     d->err, 1, &zero, d->grad + l->output, 1));
    sum_of<<<1, 256>>>(d->err, n, d->grad + l->bias_out);
    size_t total = (size_t)n * (size_t)w;
    last_errors<<<(unsigned)((total + threads - 1) / threads), threads>>>(
        d->err, d->blob + l->output, d->lact[last], n, w, l->act[last],
        d->ld[last]);

    /* Each dense layer, back to the first: its weights' gradient in' d
     * (nin by nout, as the blob), its bias's the column sums of d, and the
     * error reaching its inputs d W', times the slope there. */
    for (int k = last; k >= 1; k--) {
        int nin = l->width[k - 1], nout = l->width[k];
        BLAS(cublasSgemm(d->blas, CUBLAS_OP_N, CUBLAS_OP_T, nout, nin, n,
                         &one, d->ld[k], nout, d->lact[k - 1], nin, &zero,
                         d->grad + l->weight[k], nout));
        BLAS(cublasSgemv(d->blas, CUBLAS_OP_N, nout, n, &one, d->ld[k],
                         nout, d->ones, 1, &zero, d->grad + l->bias[k], 1));
        BLAS(cublasSgemm(d->blas, CUBLAS_OP_T, CUBLAS_OP_N, nin, n, nout,
                         &one, d->blob + l->weight[k], nout, d->ld[k], nout,
                         &zero, d->ld[k - 1], nin));
        size_t m = (size_t)n * (size_t)nin;
        times_slope<<<(unsigned)((m + threads - 1) / threads), threads>>>(
            d->ld[k - 1], d->lact[k - 1], m, l->act[k - 1]);
    }
    /* The input layer: its rows' gradient x' d, rows by w0, and its bias's
     * the column sums of d. */
    int w0 = l->width[0];
    BLAS(cublasSgemm(d->blas, CUBLAS_OP_N, CUBLAS_OP_T, w0, l->rows, n, &one,
                     d->ld[0], w0, d->x, l->rows, &zero, d->grad + l->table,
                     w0));
    BLAS(cublasSgemv(d->blas, CUBLAS_OP_N, w0, n, &one, d->ld[0], w0,
                     d->ones, 1, &zero, d->grad + l->bias[0], 1));

    /* The optimizer, a layer at a time at its rate. */
    size_t from = 0;
    for (int k = 0; k <= l->layers; k++) {
        size_t to = c->end[k];
        float rate = c->rate[k], decay = 1.0f - rate * c->weight_decay;
        unsigned blocks = (unsigned)((to - from + threads - 1) / threads);
        optimize<<<blocks, threads>>>(d->blob, d->grad, d->m1, d->m2, from,
                                      to, c->optimizer, rate, decay,
                                      c->momentum, c->beta1, c->beta2,
                                      c->epsilon, fix1, fix2);
        from = to;
    }
    CUDA(cudaGetLastError());

    /* V(s) after the step, for the trainer's measure of it. */
    learn_forward(d, n);
    CUDA(cudaMemcpy(after, d->v, (size_t)n * sizeof(float),
                    cudaMemcpyDeviceToHost));
    d->times.learn += now() - start;
    d->times.steps++;
}

extern "C" void gpu_dev_download(GpuDev *d, float *blob) {
    CUDA(cudaMemcpy(blob, d->blob, d->l.nfloats * sizeof(float),
                    cudaMemcpyDeviceToHost));
}

extern "C" void gpu_dev_get_moments(GpuDev *d, float *m1, float *m2) {
    size_t bytes = d->l.nfloats * sizeof(float);
    if (m1 != NULL && d->m1 != NULL)
        CUDA(cudaMemcpy(m1, d->m1, bytes, cudaMemcpyDeviceToHost));
    if (m2 != NULL && d->m2 != NULL)
        CUDA(cudaMemcpy(m2, d->m2, bytes, cudaMemcpyDeviceToHost));
}

extern "C" void gpu_dev_put_moments(GpuDev *d, const float *m1,
                                    const float *m2) {
    size_t bytes = d->l.nfloats * sizeof(float);
    if (m1 != NULL && d->m1 != NULL)
        CUDA(cudaMemcpy(d->m1, m1, bytes, cudaMemcpyHostToDevice));
    if (m2 != NULL && d->m2 != NULL)
        CUDA(cudaMemcpy(d->m2, m2, bytes, cudaMemcpyHostToDevice));
}

extern "C" void gpu_dev_set_rates(GpuDev *d, const float *rate) {
    for (int k = 0; k <= d->l.layers; k++)
        d->cfg.rate[k] = rate[k];
}
