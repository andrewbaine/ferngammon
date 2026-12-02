/* Checks a GPU VM end to end: the driver answers, nvcc builds, a kernel
 * runs, and a matrix product of the size a 512-wide layer makes over a
 * big batch runs at a measured rate. tools/sky/gpu-check.yaml runs it.
 *
 *   nvcc -O2 -o gpu-check tools/sky/gpu-check.cu && ./gpu-check */
#include <stdio.h>
#include <stdlib.h>

#define CHECK(call)                                                       \
    do {                                                                  \
        cudaError_t e = (call);                                           \
        if (e != cudaSuccess) {                                           \
            fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__,            \
                    cudaGetErrorString(e));                               \
            exit(1);                                                      \
        }                                                                 \
    } while (0)

enum { TILE = 16 };

/* C = A B, A m by k, B k by n, row major: the plainest tiled product,
 * enough to show the GPU does arithmetic, not a tuned kernel. */
__global__ void matmul(const float *a, const float *b, float *c, int m,
                       int n, int k) {
    __shared__ float as[TILE][TILE], bs[TILE][TILE];
    int row = blockIdx.y * TILE + threadIdx.y;
    int col = blockIdx.x * TILE + threadIdx.x;
    float sum = 0;
    for (int t = 0; t < k; t += TILE) {
        as[threadIdx.y][threadIdx.x] = a[row * k + t + threadIdx.x];
        bs[threadIdx.y][threadIdx.x] = b[(t + threadIdx.y) * n + col];
        __syncthreads();
        for (int j = 0; j < TILE; j++)
            sum += as[threadIdx.y][j] * bs[j][threadIdx.x];
        __syncthreads();
    }
    c[row * n + col] = sum;
}

int main(void) {
    int devices;
    CHECK(cudaGetDeviceCount(&devices));
    for (int d = 0; d < devices; d++) {
        cudaDeviceProp p;
        CHECK(cudaGetDeviceProperties(&p, d));
        printf("device %d: %s, sm_%d%d, %d SMs, %.1f GB\n", d, p.name,
               p.major, p.minor, p.multiProcessorCount,
               (double)p.totalGlobalMem / (1 << 30));
    }

    /* A batch of 65,536 positions through a 512 by 512 layer. */
    int m = 65536, n = 512, k = 512;
    size_t sa = (size_t)m * k, sb = (size_t)k * n, sc = (size_t)m * n;
    float *a = (float *)malloc(sa * sizeof *a);
    float *b = (float *)malloc(sb * sizeof *b);
    float *c = (float *)malloc(sc * sizeof *c);
    for (size_t i = 0; i < sa; i++)
        a[i] = (float)(i % 7) - 3;
    for (size_t i = 0; i < sb; i++)
        b[i] = (float)(i % 5) - 2;
    float *da, *db, *dc;
    CHECK(cudaMalloc(&da, sa * sizeof *da));
    CHECK(cudaMalloc(&db, sb * sizeof *db));
    CHECK(cudaMalloc(&dc, sc * sizeof *dc));
    CHECK(cudaMemcpy(da, a, sa * sizeof *a, cudaMemcpyHostToDevice));
    CHECK(cudaMemcpy(db, b, sb * sizeof *b, cudaMemcpyHostToDevice));

    dim3 block(TILE, TILE), grid(n / TILE, m / TILE);
    matmul<<<grid, block>>>(da, db, dc, m, n, k); /* warm up */
    CHECK(cudaGetLastError());
    CHECK(cudaDeviceSynchronize());
    cudaEvent_t start, stop;
    CHECK(cudaEventCreate(&start));
    CHECK(cudaEventCreate(&stop));
    int reps = 20;
    CHECK(cudaEventRecord(start));
    for (int r = 0; r < reps; r++)
        matmul<<<grid, block>>>(da, db, dc, m, n, k);
    CHECK(cudaEventRecord(stop));
    CHECK(cudaEventSynchronize(stop));
    float ms;
    CHECK(cudaEventElapsedTime(&ms, start, stop));
    CHECK(cudaMemcpy(c, dc, sc * sizeof *c, cudaMemcpyDeviceToHost));

    /* Spot checks against the CPU, exact since the inputs are small
     * integers. */
    int bad = 0;
    for (int s = 0; s < 64; s++) {
        int i = (s * 7919) % m, j = (s * 104729) % n;
        float want = 0;
        for (int t = 0; t < k; t++)
            want += a[(size_t)i * k + t] * b[(size_t)t * n + j];
        bad += want != c[(size_t)i * n + j];
    }
    double flops = 2.0 * m * n * k * reps;
    printf("matmul %dx%dx%d: %.2f ms each, %.2f TFLOP/s (naive kernel), "
           "%s\n", m, n, k, ms / reps, flops / (ms * 1e-3) / 1e12,
           bad ? "WRONG" : "correct");
    return bad != 0;
}
