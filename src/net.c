#define _POSIX_C_SOURCE 200809L

#include "net.h"
#include "bearoff.h"
#include "log.h"
#include "hash.h"
#include "puretd.h"

#include <errno.h>
#include <math.h>
#include <stddef.h>
#include <pthread.h>
#include <sched.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

typedef int32_t NetMask
    __attribute__((vector_size(NET_LANES * sizeof(float)), may_alias));

#define SPLAT(c) ((NetVec){0} + (c))

/* Unrolls a loop of a compile-time count, so that arrays of sums indexed by
 * it stay in registers. GCC at -O2 otherwise keeps them in memory, a load
 * and a store per multiply-add. Clang reads the same pragma. */
#define UNROLL _Pragma("GCC unroll 16")
#define VEC(p) (*(NetVec *)(p))
#define CVEC(p) (*(const NetVec *)(p))

static const char *const ACT_NAMES[] = {"relu", "sigmoid", "tanh"};
const NetShape NET_DEFAULT_SHAPE = {2, {128, 64}, {ACT_RELU, ACT_RELU},
                                    ENC_TESAURO};

static bool encoding_valid(uint32_t e) {
    return e == ENC_TESAURO;
}

const char *encoding_name(Encoding e) {
    return e == ENC_PURETD ? "puretd" : "tesauro";
}

bool encoding_parse(const char *name, Encoding *e) {
    if (strcmp(name, "tesauro") == 0)
        *e = ENC_TESAURO;
    else if (strcmp(name, "puretd") == 0)
        *e = ENC_PURETD;
    else
        return false;
    return true;
}

int net_input_rows(const NetShape *shape) {
    (void)shape;
    return TESAURO_FEATURES + NET_CUBE_INPUTS;
}

const char *activation_name(Activation a) {
    return ACT_NAMES[a];
}

bool activation_parse(const char *name, Activation *a) {
    for (int i = 0; i < 3; i++) {
        if (strcmp(name, ACT_NAMES[i]) == 0) {
            *a = (Activation)i;
            return true;
        }
    }
    return false;
}

const char *shape_check(const NetShape *shape) {
    if (shape->layers < 1 || shape->layers > NET_MAX_LAYERS)
        return "between 1 and 8 hidden layers";
    int units = 0;
    for (int k = 0; k < shape->layers; k++) {
        /* fern's layers run in vectors of 16; PureTD's own code runs its. */
        if (shape->encoding != ENC_PURETD &&
            (shape->width[k] < NET_WIDTH_STEP ||
             shape->width[k] % NET_WIDTH_STEP))
            return "widths are positive multiples of 16";
        if ((unsigned)shape->act[k] > ACT_TANH)
            return "unknown activation";
        if (shape->width[k] > NET_MAX_UNITS - units)
            return "at most 4096 hidden units in all";
        units += shape->width[k];
    }
    if (!encoding_valid((uint32_t)shape->encoding) &&
        shape->encoding != ENC_PURETD)
        return "unknown encoding";
    return NULL;
}

void shape_format(const NetShape *shape, char *buf, size_t size) {
    size_t used = 0;
    for (int k = 0; k < shape->layers && used < size; k++)
        used += (size_t)snprintf(buf + used, size - used, "%s%d", k ? "," : "",
                                 shape->width[k]);
    for (int k = 0; k < shape->layers && used < size; k++)
        used += (size_t)snprintf(buf + used, size - used, "%s%s", k ? "," : " ",
                                 ACT_NAMES[shape->act[k]]);
    if (used < size)
        snprintf(buf + used, size - used, " %s", encoding_name(shape->encoding));
}

static void *alloc_aligned(size_t size) {
    void *p = aligned_alloc(64, (size + 63) / 64 * 64);
    if (p == NULL) {
        log_line(stderr, "out of memory");
        abort();
    }
    return p;
}

/* Lays the weights out in the blob; with blob NULL only counts them. */
static size_t layout(Net *n) {
    const NetShape *sh = &n->shape;
    size_t at = 0;
#define PLACE(field, count)                                                 \
    do {                                                                    \
        n->field = n->blob == NULL ? NULL : n->blob + at;                   \
        at += (count);                                                      \
    } while (0)
    PLACE(table, (size_t)net_input_rows(sh) * (size_t)sh->width[0]);
    PLACE(bias[0], (size_t)sh->width[0]);
    for (int k = 1; k < sh->layers; k++) {
        PLACE(weight[k], (size_t)sh->width[k - 1] * (size_t)sh->width[k]);
        PLACE(bias[k], (size_t)sh->width[k]);
    }
    PLACE(output, (size_t)sh->width[sh->layers - 1]);
    PLACE(bias_out, 16); /* keeps the total a multiple of 16 */
#undef PLACE
    return at;
}

static Net *net_alloc(Rules rules, const NetShape *shape) {
    Net *n = alloc_aligned(sizeof *n);
    memset(n, 0, sizeof *n);
    n->rules = rules;
    n->shape = *shape;
    n->nfloats = layout(n);
    n->blob = alloc_aligned(n->nfloats * sizeof(float));
    memset(n->blob, 0, n->nfloats * sizeof(float));
    layout(n);
    return n;
}

/* Uniform on -scale..scale. */
static float uniform(Rng *r, float scale) {
    return scale * ((float)rng_next(r) * (2.0f / 4294967296.0f) - 1.0f);
}

static void randomize(float *p, size_t count, Rng *r, float scale) {
    for (size_t i = 0; i < count; i++)
        p[i] = uniform(r, scale);
}

const NetInit NET_DEFAULT_INIT = {INIT_UNIFORM, 0.1f};

bool init_parse(const char *text, NetInit *init) {
    if (strcmp(text, "he") == 0) {
        *init = (NetInit){INIT_HE, 0};
        return true;
    }
    if (strcmp(text, "xavier") == 0) {
        *init = (NetInit){INIT_XAVIER, 0};
        return true;
    }
    char *end;
    errno = 0;
    double scale = strtod(text, &end);
    if (errno != 0 || end == text || *end != '\0' ||
        !((float)scale > 0) || scale > 1)
        return false;
    *init = (NetInit){INIT_UNIFORM, (float)scale};
    return true;
}

void init_format(const NetInit *init, char *buf, size_t size) {
    if (init->kind == INIT_HE)
        snprintf(buf, size, "he");
    else if (init->kind == INIT_XAVIER)
        snprintf(buf, size, "xavier");
    else {
        snprintf(buf, size, "%g", (double)init->scale);
        if ((float)strtod(buf, NULL) != init->scale)
            snprintf(buf, size, "%.9g", (double)init->scale);
    }
}

/* The scale of a layer's weights, from its fan in and fan out. */
static float init_scale(const NetInit *init, int in, int out) {
    switch (init->kind) {
    case INIT_HE:
        return sqrtf(6.0f / (float)in);
    case INIT_XAVIER:
        return sqrtf(6.0f / (float)(in + out));
    default:
        return init->scale;
    }
}

Net *net_new(uint64_t seed, Rules rules, const NetShape *shape) {
    return net_new_init(seed, rules, shape, &NET_DEFAULT_INIT);
}

Net *net_new_init(uint64_t seed, Rules rules, const NetShape *shape,
                  const NetInit *init) {
    if (shape_check(shape) != NULL) {
        log_line(stderr, "bad net shape: %s", shape_check(shape));
        abort();
    }
    Net *n = net_alloc(rules, shape);
    Rng r = rng_seed(seed);
    const NetShape *sh = &n->shape;
    int rows = net_input_rows(sh), last = sh->width[sh->layers - 1];

    randomize(n->table, (size_t)rows * (size_t)sh->width[0], &r,
              init_scale(init, rows, sh->width[0]));
    for (int k = 1; k < sh->layers; k++)
        randomize(n->weight[k], (size_t)sh->width[k - 1] * (size_t)sh->width[k],
                  &r, init_scale(init, sh->width[k - 1], sh->width[k]));
    randomize(n->output, (size_t)last, &r, init_scale(init, last, 1));
    return n;
}

void net_free(Net *n) {
    if (n != NULL) {
        free(n->blob);
        puretd_free(n->puretd);
    }
    free(n);
}

Net *net_puretd(PuretdNet *p, Rules rules, char *err, size_t size) {
    const char *bad = puretd_rules_check(p, rules);
    if (bad == NULL && p->layers > NET_MAX_LAYERS)
        bad = "a PureTD net of more hidden layers than fern's 8";
    if (bad == NULL && p->activation > ACT_TANH)
        bad = "a PureTD net of an activation fern does not name";
    NetShape shape = {.layers = p->layers, .encoding = ENC_PURETD};
    for (int k = 0; bad == NULL && k < p->layers; k++) {
        shape.width[k] = p->width[k];
        shape.act[k] = (Activation)p->activation; /* the same numbering */
    }
    if (bad == NULL)
        bad = shape_check(&shape);
    if (bad != NULL) {
        snprintf(err, size, "%s", bad);
        return NULL;
    }
    Net *n = alloc_aligned(sizeof *n);
    memset(n, 0, sizeof *n);
    n->rules = rules;
    n->shape = shape;
    n->puretd = p;
    /* PureTD's weights in fern's layout, for its batched kernels: each
     * layer [in][out] with its widths padded to vectors by zeros, which a
     * relu, or a sigmoid or tanh whose next weights are zero, leaves
     * without effect. The input layer is a table of a row an input. The
     * output layer, up to five units, stays PureTD's own. */
    int pad[NET_MAX_LAYERS], units = 0;
    size_t floats = 0;
    for (int k = 0; k < p->layers; k++) {
        pad[k] = (p->width[k] + NET_LANES - 1) / NET_LANES * NET_LANES;
        units += pad[k];
        floats += (size_t)(k == 0 ? p->inputs : pad[k - 1]) * pad[k] + pad[k];
    }
    if (units > NET_MAX_UNITS || p->width[p->layers] > 5) {
        free(n);
        snprintf(err, size, "a PureTD net larger than fern's limits");
        return NULL;
    }
    n->blob = alloc_aligned(floats * sizeof *n->blob);
    memset(n->blob, 0, floats * sizeof *n->blob);
    float *at = n->blob;
    for (int k = 0; k < p->layers; k++) {
        int in = k == 0 ? p->inputs : p->width[k - 1];
        int rows = k == 0 ? p->inputs : pad[k - 1];
        float *w = at;
        at += (size_t)rows * pad[k];
        for (int i = 0; i < in; i++)
            memcpy(w + (size_t)i * pad[k], p->weight[k] + (size_t)i * p->width[k],
                   (size_t)p->width[k] * sizeof *w);
        if (k == 0)
            n->table = w;
        else
            n->weight[k] = w;
        n->bias[k] = at;
        memcpy(at, p->bias[k], (size_t)p->width[k] * sizeof *at);
        at += pad[k];
    }
    return n;
}

/* PureTD's value from its output layer's sums, in fern's terms. */
static float puretd_net_head(const Net *n, const float *last) {
    const PuretdNet *p = n->puretd;
    int k = p->layers, w = p->width[k - 1];
    float out[5];
    for (int o = 0; o < p->width[k]; o++) {
        float sum = p->bias[k][o];
        for (int i = 0; i < w; i++)
            sum += last[i] * p->weight[k][(size_t)i * p->width[k] + o];
        out[o] = sum;
    }
    float v = puretd_head(p, out);
    return p->kind == PURETD_DMP ? 2.0f * v - 1.0f : v;
}

bool net_requirement_valid(NetRequirement r) {
    if (r.checkers == 0 && r.points == 0)
        return true;
    return r.checkers >= 1 && r.checkers <= CHECKERS && r.points >= 1 &&
           r.points <= 12;
}

bool net_requirement_met(NetRequirement r, int checkers, int points) {
    return r.checkers == 0 || (checkers >= r.checkers && points >= r.points);
}

bool net_equal(const Net *a, const Net *b) {
    return a->rules == b->rules &&
           a->requires.checkers == b->requires.checkers &&
           a->requires.points == b->requires.points &&
           memcmp(&a->shape, &b->shape, sizeof a->shape) == 0 &&
           memcmp(a->blob, b->blob, a->nfloats * sizeof(float)) == 0;
}

/* ---- growing a net ---- */

const char *net_widen(const Net *n, const int width[], uint64_t seed,
                      Net **out) {
    static char msg[96];
    const NetShape *sh = &n->shape;
    NetShape wide = *sh;
    for (int k = 0; k < sh->layers; k++) {
        if (width[k] < sh->width[k]) {
            snprintf(msg, sizeof msg, "layer %d is %d wide; widen cannot "
                     "narrow it", k + 1, sh->width[k]);
            return msg;
        }
        wide.width[k] = width[k];
    }
    const char *bad = shape_check(&wide);
    if (bad != NULL)
        return bad;

    /* For each layer, the unit each new unit copies, and the share of its
     * source's weights out that each unit takes. */
    Rng r = rng_seed(seed);
    int *src[NET_MAX_LAYERS];
    float *share[NET_MAX_LAYERS];
    for (int k = 0; k < sh->layers; k++) {
        int w = sh->width[k], ww = wide.width[k];
        src[k] = malloc((size_t)ww * sizeof *src[k]);
        share[k] = malloc((size_t)ww * sizeof *share[k]);
        float *total = calloc((size_t)w, sizeof *total);
        if (src[k] == NULL || share[k] == NULL || total == NULL) {
            log_line(stderr, "out of memory");
            abort();
        }
        for (int j = 0; j < ww; j++)
            src[k][j] = j < w ? j : (int)rng_below(&r, (uint32_t)w);
        /* A unit with copies splits its weights out in proportions drawn
         * from 1/2 to 3/2 and then scaled to sum to 1; one without keeps
         * them whole. */
        int *copies = calloc((size_t)w, sizeof *copies);
        if (copies == NULL)
            abort();
        for (int j = 0; j < ww; j++)
            copies[src[k][j]]++;
        for (int j = 0; j < ww; j++) {
            share[k][j] = copies[src[k][j]] == 1
                              ? 1.0f
                              : 0.5f + (float)rng_next(&r) / 4294967296.0f;
            total[src[k][j]] += share[k][j];
        }
        for (int j = 0; j < ww; j++)
            share[k][j] /= total[src[k][j]];
        free(copies);
        free(total);
    }

    Net *m = net_alloc(n->rules, &wide);
    m->requires = n->requires;
    int rows = net_input_rows(sh);
    for (int i = 0; i < rows; i++)
        for (int j = 0; j < wide.width[0]; j++)
            m->table[(size_t)i * (size_t)wide.width[0] + (size_t)j] =
                n->table[(size_t)i * (size_t)sh->width[0] +
                         (size_t)src[0][j]];
    for (int k = 0; k < sh->layers; k++)
        for (int j = 0; j < wide.width[k]; j++)
            m->bias[k][j] = n->bias[k][src[k][j]];
    for (int k = 1; k < sh->layers; k++)
        for (int i = 0; i < wide.width[k - 1]; i++)
            for (int j = 0; j < wide.width[k]; j++)
                m->weight[k][(size_t)i * (size_t)wide.width[k] + (size_t)j] =
                    n->weight[k][(size_t)src[k - 1][i] * (size_t)sh->width[k] +
                                 (size_t)src[k][j]] *
                    share[k - 1][i];
    int last = sh->layers - 1;
    for (int i = 0; i < wide.width[last]; i++)
        m->output[i] = n->output[src[last][i]] * share[last][i];
    *m->bias_out = *n->bias_out;

    for (int k = 0; k < sh->layers; k++) {
        free(src[k]);
        free(share[k]);
    }
    *out = m;
    return NULL;
}

/* Fills m's layer t, of w units after the last hidden layer of n, and m's
 * output, so that m computes what n does. The output is linear, so it is
 * the sum of n's last units times their output weights: units of positive
 * weight and units of negative weight are dealt into groups apart, and
 * each new unit sums its group, scaled by the weights' magnitudes. A sum
 * of relu outputs is not negative, so relu leaves it as it is. The new
 * units are shared between the signs as the old ones are, each sign that
 * has units getting at least one. */
static void deepen_narrow(const Net *n, Net *m, int t, int w) {
    int last = n->shape.layers - 1, old = n->shape.width[last];
    int pos = 0;
    for (int i = 0; i < old; i++)
        pos += n->output[i] >= 0;
    int wpos = (int)(((long)w * pos + old / 2) / old);
    if (pos > 0 && wpos == 0)
        wpos = 1;
    if (pos < old && wpos == w)
        wpos = w - 1;
    double *mass = calloc((size_t)w, sizeof *mass);
    int *group = malloc((size_t)old * sizeof *group);
    if (mass == NULL || group == NULL)
        abort();
    for (int i = 0, p = 0, q = 0; i < old; i++) {
        group[i] = n->output[i] >= 0 ? p++ % wpos : wpos + q++ % (w - wpos);
        mass[group[i]] += fabsf(n->output[i]);
    }
    /* Unit j's weights in are |v| / a and its weight out is a, with a the
     * square root of its group's total |v|, so that neither is far from
     * the sizes training gives. */
    for (int j = 0; j < w; j++)
        mass[j] = mass[j] > 0 ? sqrt(mass[j]) : 1;
    for (int i = 0; i < old; i++)
        m->weight[t][(size_t)i * (size_t)w + (size_t)group[i]] =
            (float)(fabsf(n->output[i]) / mass[group[i]]);
    for (int j = 0; j < w; j++)
        m->output[j] = (float)(j < wpos ? mass[j] : -mass[j]);
    free(group);
    free(mass);
}

const char *net_deepen(const Net *n, int after, Net **out) {
    return net_deepen_to(n, after, 0, out);
}

const char *net_deepen_to(const Net *n, int after, int width, Net **out) {
    static char msg[96];
    const NetShape *sh = &n->shape;
    if (after < 1 || after > sh->layers) {
        snprintf(msg, sizeof msg, "the net has hidden layers 1 to %d",
                 sh->layers);
        return msg;
    }
    if (sh->act[after - 1] != ACT_RELU) {
        snprintf(msg, sizeof msg, "layer %d is %s; a layer can be added "
                 "exactly only after relu", after,
                 activation_name(sh->act[after - 1]));
        return msg;
    }
    if (sh->layers == NET_MAX_LAYERS)
        return "between 1 and 8 hidden layers";
    int prev = sh->width[after - 1];
    if (width == 0)
        width = prev;
    if (width > prev) {
        snprintf(msg, sizeof msg, "the new layer is at most %d wide, as "
                 "layer %d", prev, after);
        return msg;
    }
    if (width < prev && after != sh->layers)
        return "a narrower layer can be added exactly only before the output";
    NetShape deep = *sh;
    deep.layers++;
    for (int k = deep.layers - 1; k > after; k--) {
        deep.width[k] = sh->width[k - 1];
        deep.act[k] = sh->act[k - 1];
    }
    deep.width[after] = width;
    deep.act[after] = ACT_RELU;
    const char *bad = shape_check(&deep);
    if (bad != NULL)
        return bad;

    Net *m = net_alloc(n->rules, &deep);
    m->requires = n->requires;
    memcpy(m->table, n->table,
           (size_t)net_input_rows(sh) * (size_t)sh->width[0] * sizeof(float));
    for (int t = 0; t < deep.layers; t++) {
        size_t w = (size_t)deep.width[t];
        if (t == after && width < prev) {
            deepen_narrow(n, m, t, width);
            continue;
        }
        if (t == after) {
            /* net_alloc zeroed the blob: only the diagonal is set. */
            for (size_t i = 0; i < w; i++)
                m->weight[t][i * w + i] = 1.0f;
            continue;
        }
        int old = t < after ? t : t - 1;
        memcpy(m->bias[t], n->bias[old], w * sizeof(float));
        if (t >= 1)
            memcpy(m->weight[t], n->weight[old],
                   (size_t)deep.width[t - 1] * w * sizeof(float));
    }
    if (width == prev)
        memcpy(m->output, n->output,
               (size_t)sh->width[sh->layers - 1] * sizeof(float));
    *m->bias_out = *n->bias_out;
    *out = m;
    return NULL;
}

/* Version 3 added the encoding. A version 2 file, and a version 3 or 4 one
 * with encoding 0, is a net of the retired table encoding; encoding 1 is the
 * retired tesauro+derived. Both are refused. requires holds the net's
 * bearoff requirement, checkers in the low byte and points in the next, in
 * what was reserved and always written 0: a checkpoint from before it has
 * no requirement. Version 4 has the same header and five cube inputs where
 * version 3 had six: a version 3 file loads with its sixth, which no state
 * used, dropped. Files are written as version 4. */
typedef struct {
    char magic[8];
    uint32_t rules, layers;
    int32_t width[NET_MAX_LAYERS];
    uint32_t act[NET_MAX_LAYERS];
    uint64_t games;
    uint32_t encoding; /* version 3 on */
    uint32_t requires;
} NetHeader;

enum { NET_HEADER_V2_SIZE = offsetof(NetHeader, encoding) };

static const char NET_MAGIC[8] = {
    'f', 'e', 'r', 'n', 'n', 'e', 't', '4'};
static const char NET_MAGIC_V3[8] = {
    'f', 'e', 'r', 'n', 'n', 'e', 't', '3'};
enum { NET_CUBE_INPUTS_V3 = 6 };

static bool finite_weights(const Net *n) {
    for (size_t i = 0; i < n->nfloats; i++)
        if (!isfinite(n->blob[i]))
            return false;
    return true;
}

/* The header net_save writes for n at games. */
static NetHeader net_header(const Net *n, uint64_t games) {
    NetHeader h = {.rules = (uint32_t)n->rules,
                   .layers = (uint32_t)n->shape.layers,
                   .games = games,
                   .encoding = (uint32_t)n->shape.encoding,
                   .requires = (uint32_t)n->requires.checkers |
                               (uint32_t)n->requires.points << 8};
    memcpy(h.magic, NET_MAGIC, sizeof h.magic);
    for (int k = 0; k < n->shape.layers; k++) {
        h.width[k] = n->shape.width[k];
        h.act[k] = (uint32_t)n->shape.act[k];
    }
    return h;
}

uint64_t net_file_hash(const Net *n, uint64_t games) {
    NetHeader h = net_header(n, games);
    uint64_t h64 = hash_fnv1a(HASH_FNV_OFFSET, &h, sizeof h);
    return hash_fnv1a(h64, n->blob, n->nfloats * sizeof(float));
}

bool net_save(const Net *n, const char *path, uint64_t games) {
    if (!finite_weights(n)) {
        errno = EINVAL;
        return false;
    }
    NetHeader h = net_header(n, games);

    char tmp[4096];
    if (snprintf(tmp, sizeof tmp, "%s.tmp", path) >= (int)sizeof tmp) {
        errno = ENAMETOOLONG;
        return false;
    }
    FILE *f = fopen(tmp, "wb");
    if (f == NULL)
        return false;
    bool ok = fwrite(&h, sizeof h, 1, f) == 1 &&
              fwrite(n->blob, sizeof(float), n->nfloats, f) == n->nfloats;
    /* Synced before the rename, so that a crash cannot leave the name
     * pointing at a file whose data never reached the disk. */
    ok = ok && fflush(f) == 0 && fsync(fileno(f)) == 0;
    int saved = ok ? 0 : errno;
    if (fclose(f) != 0 && ok) {
        ok = false;
        saved = errno;
    }
    if (ok && rename(tmp, path) == 0)
        return true;
    if (ok)
        saved = errno;
    remove(tmp);
    errno = saved;
    return false;
}

Net *net_load(const char *path, uint64_t *games) {
    return net_load_hashed(path, games, NULL);
}

Net *net_load_hashed(const char *path, uint64_t *games, uint64_t *hash) {
    FILE *f = fopen(path, "rb");
    if (f == NULL)
        return NULL;

    NetHeader h = {0};
    NetShape shape = {0};
    Net *n = NULL;
    bool ok = fread(&h, NET_HEADER_V2_SIZE, 1, f) == 1;
    bool v3 = ok && memcmp(h.magic, NET_MAGIC_V3, sizeof h.magic) == 0;
    ok = ok && (v3 || memcmp(h.magic, NET_MAGIC, sizeof h.magic) == 0) &&
         fread((char *)&h + NET_HEADER_V2_SIZE,
               sizeof h - NET_HEADER_V2_SIZE, 1, f) == 1;
    if (ok && (h.encoding == ENC_RETIRED_TABLE ||
               h.encoding == ENC_RETIRED_TPD)) {
        fclose(f);
        errno = ENOTSUP;
        return NULL;
    }
    ok = ok && encoding_valid(h.encoding);
    ok = ok && h.rules <= CUBEFUL && h.layers >= 1 &&
         h.layers <= NET_MAX_LAYERS && (h.requires >> 16) == 0;
    NetRequirement req = {(uint8_t)(h.requires & 0xff),
                          (uint8_t)(h.requires >> 8 & 0xff)};
    ok = ok && net_requirement_valid(req);
    if (ok) {
        shape.encoding = (Encoding)h.encoding;
        shape.layers = (int)h.layers;
        for (int k = 0; k < shape.layers; k++) {
            shape.width[k] = h.width[k];
            shape.act[k] = (Activation)h.act[k];
        }
        ok = shape_check(&shape) == NULL;
    }
    /* The hash is of the bytes read, not of a second opening of a path
     * which a training process may already have replaced with newer
     * weights, and of the file as it is: a version 3 file keeps its hash. */
    uint64_t h64 = hash_fnv1a(HASH_FNV_OFFSET, &h, sizeof h);
    if (ok) {
        n = net_alloc((Rules)h.rules, &shape);
        n->requires = req;
        size_t width = (size_t)shape.width[0];
        /* A version 3 file's extra row sits at the end of the input
         * layer's table: read the table and that row, then the rest. */
        size_t head = (size_t)net_input_rows(&shape) * width;
        size_t extra = v3 ? (NET_CUBE_INPUTS_V3 - NET_CUBE_INPUTS) * width : 0;
        float *dropped = extra ? alloc_aligned(extra * sizeof(float)) : NULL;
        ok = fread(n->blob, sizeof(float), head, f) == head &&
             (extra == 0 || fread(dropped, sizeof(float), extra, f) == extra) &&
             fread(n->blob + head, sizeof(float), n->nfloats - head, f) ==
                 n->nfloats - head &&
             fgetc(f) == EOF && !ferror(f) && finite_weights(n);
        if (ok) {
            h64 = hash_fnv1a(h64, n->blob, head * sizeof(float));
            if (extra > 0)
                h64 = hash_fnv1a(h64, dropped, extra * sizeof(float));
            h64 = hash_fnv1a(h64, n->blob + head,
                             (n->nfloats - head) * sizeof(float));
        }
        free(dropped);
    }
    fclose(f);
    if (!ok) {
        net_free(n);
        errno = EINVAL;
        return NULL;
    }
    if (games != NULL)
        *games = h.games;
    if (hash != NULL)
        *hash = h64;
    return n;
}

/* ---- arithmetic ---- */

static inline NetVec select_vec(NetMask m, NetVec a, NetVec b) {
    return (NetVec)(((NetMask)a & m) | ((NetMask)b & ~m));
}

/* exp to about 1e-7 relative: 2^k * p(r) with |r| <= ln 2 / 2. */
static inline NetVec vec_exp(NetVec x) {
    x = select_vec(x < SPLAT(-87.0f), SPLAT(-87.0f), x);
    x = select_vec(x > SPLAT(88.0f), SPLAT(88.0f), x);
    NetVec t = x * SPLAT(1.44269504f);
    NetVec half = select_vec(t > SPLAT(0.0f), SPLAT(0.5f), SPLAT(-0.5f));
    NetMask k = __builtin_convertvector(t + half, NetMask);
    NetVec kf = __builtin_convertvector(k, NetVec);
    NetVec r = x - kf * SPLAT(0.693145751953125f) -
               kf * SPLAT(1.428606765330187e-06f);
    NetVec p = SPLAT(1.0f / 5040);
    p = p * r + SPLAT(1.0f / 720);
    p = p * r + SPLAT(1.0f / 120);
    p = p * r + SPLAT(1.0f / 24);
    p = p * r + SPLAT(1.0f / 6);
    p = p * r + SPLAT(0.5f);
    p = p * r + SPLAT(1.0f);
    p = p * r + SPLAT(1.0f);
    NetMask e = (k + 127) << 23;
    return p * (NetVec)e;
}

static inline NetVec activate(NetVec v, Activation act) {
    switch (act) {
    case ACT_RELU:
        return (NetVec)((NetMask)v & (NetMask)(v > SPLAT(0.0f)));
    case ACT_SIGMOID:
        return SPLAT(1.0f) / (SPLAT(1.0f) + vec_exp(-v));
    default:
        return SPLAT(2.0f) / (SPLAT(1.0f) + vec_exp(SPLAT(-2.0f) * v)) -
               SPLAT(1.0f);
    }
}

/* The slope of the activation, from its output. */
static inline NetVec slope(NetVec h, Activation act) {
    switch (act) {
    case ACT_RELU:
        return (NetVec)((NetMask)SPLAT(1.0f) & (NetMask)(h > SPLAT(0.0f)));
    case ACT_SIGMOID:
        return h * (SPLAT(1.0f) - h);
    default:
        return SPLAT(1.0f) - h * h;
    }
}

static inline float sum_lanes(NetVec v) {
    float sum = 0;
    for (int i = 0; i < NET_LANES; i++)
        sum += v[i];
    return sum;
}

/* The cube as the player on turn sees it. Five inputs occur: centered or
 * their own, each with or without a double available this turn, and the
 * opponent's, with which they can never double. Version 3 checkpoints had a
 * sixth for that, which no state used. */
static inline int cube_input(const GameState *s) {
    int position = s->cube == CUBE_CENTERED ? 0 : s->cube == s->turn ? 1 : 2;
    return 2 * position + s->can_double;
}

void net_set_rules(Net *n, Rules rules) {
    if (!rules_has_cube(n->rules) && rules_has_cube(rules)) {
        size_t width = (size_t)n->shape.width[0];
        float *cube = n->table + (size_t)TESAURO_FEATURES * width;
        /* Without the cube it is always centered, with a double available
         * in every position but the opening one, so both centered inputs
         * are trained. An owned cube starts as the centered one with a
         * double: whether the owner may double then makes no difference
         * until training finds one. */
        GameState s = state_next(&(GameState){.cube = CUBE_CENTERED});
        int seen = cube_input(&s);
        for (int i = 2; i < NET_CUBE_INPUTS; i++)
                memcpy(cube + (size_t)i * width, cube + (size_t)seen * width,
                       width * sizeof *cube);
    }
    if (n->rules != rules)
        n->requires = (NetRequirement){0, 0};
    n->rules = rules;
}

/* The input rows a state selects and how much of each: its features that are
 * not zero, then its cube. Returns how many. */
static int gather(const Net *n, const GameState *s, const float **rows,
                  float *x) {
    size_t width = (size_t)n->shape.width[0];
    uint16_t idx[TESAURO_ACTIVE_MAX];
    int m = tesauro_encode(s, idx, x);
    for (int i = 0; i < m; i++)
        rows[i] = n->table + (size_t)idx[i] * width;
    rows[m] = n->table + (size_t)(TESAURO_FEATURES + cube_input(s)) * width;
    x[m] = 1.0f;
    return m + 1;
}

/* out = act(bias + sum over inputs of in[j] * row j of W). A block of B
 * vectors of outputs is summed at once so the sums stay in registers; B is a
 * compile-time constant, so the compiler unrolls the lanes. The input layer is
 * the same sum over the rows the state's features select, each weighted by
 * its feature. */
#define DEFINE_BLOCK(NAME, B, ROW, X)                                        \
    static void NAME(const float *in, int nin, const float *W, size_t stride,  \
                     const float *const *rows, const float *bias, int o,     \
                     Activation act, float *out) {                           \
        NetVec a[B];                                                         \
        UNROLL for (int b = 0; b < B; b++)                                   \
            a[b] = CVEC(bias + o + b * NET_LANES);                           \
        for (int j = 0; j < nin; j++) {                                      \
            const float *row = (ROW) + o;                                    \
            float x = (X);                                                   \
            UNROLL for (int b = 0; b < B; b++)                               \
                a[b] += x * CVEC(row + b * NET_LANES);                       \
        }                                                                    \
        UNROLL for (int b = 0; b < B; b++)                                   \
            VEC(out + o + b * NET_LANES) = activate(a[b], act);              \
        (void)in;                                                            \
        (void)W;                                                             \
        (void)stride;                                                        \
        (void)rows;                                                          \
    }

#define DENSE_ROW (W + (size_t)j * stride)
DEFINE_BLOCK(dense8, 8, DENSE_ROW, in[j])
DEFINE_BLOCK(dense4, 4, DENSE_ROW, in[j])
DEFINE_BLOCK(dense2, 2, DENSE_ROW, in[j])
DEFINE_BLOCK(dense1, 1, DENSE_ROW, in[j])
DEFINE_BLOCK(sparse8, 8, rows[j], in[j])
DEFINE_BLOCK(sparse4, 4, rows[j], in[j])
DEFINE_BLOCK(sparse2, 2, rows[j], in[j])
DEFINE_BLOCK(sparse1, 1, rows[j], in[j])

typedef void BlockFn(const float *, int, const float *, size_t,
                     const float *const *, const float *, int, Activation,
                     float *);

static void dense_layer(const float *in, int nin, const float *W,
                        const float *const *rows, const float *bias, int nout,
                        Activation act, float *out) {
    static BlockFn *const dense[4] = {dense8, dense4, dense2, dense1};
    static BlockFn *const sparse[4] = {sparse8, sparse4, sparse2, sparse1};
    BlockFn *const *fn = rows == NULL ? dense : sparse;

    for (int o = 0; o < nout;) {
        int left = (nout - o) / NET_LANES;
        int which = left >= 8 ? 0 : left >= 4 ? 1 : left >= 2 ? 2 : 3;
        fn[which](in, nin, W, (size_t)nout, rows, bias, o, act, out);
        o += (8 >> which) * NET_LANES;
    }
}

/* Runs the net, leaving each layer's outputs in act (layer k at act + at[k]),
 * and the input rows it used in rows and x, nin of them. */
static float forward(const Net *n, const GameState *s, float *act, int *at,
                     const float **rows, float *x, int *nin) {
    const NetShape *sh = &n->shape;
    *nin = gather(n, s, rows, x);

    at[0] = 0;
    dense_layer(x, *nin, NULL, rows, n->bias[0], sh->width[0], sh->act[0],
                act);
    for (int k = 1; k < sh->layers; k++) {
        at[k] = at[k - 1] + sh->width[k - 1];
        dense_layer(act + at[k - 1], sh->width[k - 1], n->weight[k], NULL,
                    n->bias[k], sh->width[k], sh->act[k], act + at[k]);
    }

    const float *last = act + at[sh->layers - 1];
    NetVec out = {0};
    for (int o = 0; o < sh->width[sh->layers - 1]; o += NET_LANES)
        out += CVEC(last + o) * CVEC(n->output + o);
    return *n->bias_out + sum_lanes(out);
}

/* A forward pass kept for the backward one: each layer's outputs, and the
 * input rows used. */
struct NetForward {
    alignas(64) float act[NET_MAX_UNITS];
    int at[NET_MAX_LAYERS], nin;
    const float *rows[NET_GATHER_MAX];
    float x[NET_GATHER_MAX];
    float value;
};

static void forward_keep(const Net *n, const GameState *s, NetForward *f) {
    f->value = forward(n, s, f->act, f->at, f->rows, f->x, &f->nin);
}

/* The dense layers again, for several positions at once. A layer's weights
 * are read once for a whole group of positions, which is what a net too big
 * for the cache needs: one position at a time, each weight loaded feeds a
 * single multiply-add. Each position's sums are made in the same order and
 * form as dense_layer's, so the results are the same to the bit.
 *
 * The kernel sums P positions by B vectors of outputs in registers, over a
 * stretch of at most BATCH_K inputs, for one block of outputs whose weights
 * are packed contiguously, a row of the block after another. A stretch's
 * weights fit in L1 and serve every group of positions; the sums are kept
 * in the outputs between stretches, which changes no bit of them. P by B
 * is as many sums as leave registers for B weights and a broadcast input:
 * 6 by 2 of AVX2's 16, and 8 by 3 of AVX-512's 32. */
#ifndef BATCH_P
#if NET_LANES >= 16
#define BATCH_P 8 /* positions summed together in registers */
#else
#define BATCH_P 6
#endif
#endif
#ifndef BATCH_B
#if NET_LANES >= 16
#define BATCH_B 3 /* vectors of outputs per block */
#else
#define BATCH_B 2
#endif
#endif
#ifndef BATCH_K
#define BATCH_K 128 /* inputs per stretch */
#endif
#ifndef BATCH_PACK_MIN
#define BATCH_PACK_MIN 48 /* positions from which weights are packed */
#endif
enum {
    BATCH_CHUNK = 128 /* positions taken through the layers together */
};

/* Sums inputs j0 to j0 + nj - 1 into P positions' outputs o to o + B
 * vectors. The first stretch starts from the bias, the others from the
 * outputs, and the last applies the activation. */
#define DEFINE_BATCH(NAME, P, B)                                             \
    static void NAME(const float *const *in, int j0, int nj,                 \
                     const float *panel, size_t stride, const float *bias,   \
                     int o, Activation act, float *const *out, int first,    \
                     int last) {                                             \
        NetVec a[P][B];                                                      \
        const float *x[P];                                                   \
        UNROLL for (int p = 0; p < P; p++) {                                 \
            const float *from = first ? bias + o : out[p] + o;               \
            x[p] = in[p] + j0;                                               \
            UNROLL for (int b = 0; b < B; b++)                               \
                a[p][b] = CVEC(from + b * NET_LANES);                        \
        }                                                                    \
        for (int j = 0; j < nj; j++) {                                       \
            const float *row = panel + (size_t)j * stride;                   \
            NetVec w[B];                                                     \
            UNROLL for (int b = 0; b < B; b++)                               \
                w[b] = CVEC(row + b * NET_LANES);                            \
            UNROLL for (int p = 0; p < P; p++) {                             \
                float xj = x[p][j];                                          \
                UNROLL for (int b = 0; b < B; b++)                           \
                    a[p][b] += xj * w[b];                                    \
            }                                                                \
        }                                                                    \
        if (last) {                                                          \
            UNROLL for (int p = 0; p < P; p++)                               \
                UNROLL for (int b = 0; b < B; b++)                           \
                    VEC(out[p] + o + b * NET_LANES) = activate(a[p][b], act); \
        } else {                                                             \
            UNROLL for (int p = 0; p < P; p++)                               \
                UNROLL for (int b = 0; b < B; b++)                           \
                    VEC(out[p] + o + b * NET_LANES) = a[p][b];               \
        }                                                                    \
    }

/* Every count of positions up to BATCH_P, for B vectors of outputs. */
#define DEFINE_BATCHES(B)                                                    \
    DEFINE_BATCH(batch1x##B, 1, B)                                           \
    DEFINE_BATCH(batch2x##B, 2, B)                                           \
    DEFINE_BATCH(batch3x##B, 3, B)                                           \
    DEFINE_BATCH(batch4x##B, 4, B)                                           \
    DEFINE_BATCH(batch5x##B, 5, B)                                           \
    DEFINE_BATCH(batch6x##B, 6, B)                                           \
    DEFINE_BATCH(batch7x##B, 7, B)                                           \
    DEFINE_BATCH(batch8x##B, 8, B)
DEFINE_BATCHES(1)
DEFINE_BATCHES(2)
DEFINE_BATCHES(3)
DEFINE_BATCHES(4)
#define BATCH_ROW(B)                                                         \
    {NULL, batch1x##B, batch2x##B, batch3x##B, batch4x##B, batch5x##B,       \
     batch6x##B, batch7x##B, batch8x##B}

enum { BATCH_P_MAX = 8, BATCH_B_MAX = 4 };
_Static_assert(BATCH_P >= 1 && BATCH_P <= BATCH_P_MAX, "BATCH_P is 1 to 8");
_Static_assert(BATCH_B >= 1 && BATCH_B <= BATCH_B_MAX, "BATCH_B is 1 to 4");

typedef void BatchFn(const float *const *, int, int, const float *, size_t,
                     const float *, int, Activation, float *const *, int,
                     int);

/* One dense layer for count positions. For each block of outputs and
 * stretch of inputs, the block's weights are first packed into panel, so
 * that the kernel walks contiguous memory: rows of a power-of-two width
 * would otherwise all fall in the same few cache sets. Every group of
 * positions then passes over the panel while it is in L1. A few positions,
 * as each thread of a pool has, would not repay the copy, and read the
 * weights where they are. */
static void dense_batch(const float *const *in, int count, int nin,
                        const float *W, const float *bias, int nout,
                        Activation act, float *const *out, float *panel) {
    static BatchFn *const fns[BATCH_B_MAX + 1][BATCH_P_MAX + 1] = {
        {NULL}, BATCH_ROW(1), BATCH_ROW(2), BATCH_ROW(3), BATCH_ROW(4)};
    bool pack = count >= BATCH_PACK_MIN;
    for (int o = 0; o < nout;) {
        int left = (nout - o) / NET_LANES;
        int b = left >= BATCH_B ? BATCH_B : left;
        size_t span = (size_t)b * NET_LANES;
        for (int j0 = 0; j0 < nin; j0 += BATCH_K) {
            int nj = nin - j0 < BATCH_K ? nin - j0 : BATCH_K;
            const float *from = W + (size_t)j0 * (size_t)nout + o;
            const float *w = from;
            size_t stride = (size_t)nout;
            if (pack) {
                for (int j = 0; j < nj; j++) {
                    const float *row = from + (size_t)j * (size_t)nout;
                    float *to = panel + (size_t)j * span;
                    for (int v = 0; v < b; v++)
                        VEC(to + v * NET_LANES) = CVEC(row + v * NET_LANES);
                }
                w = panel;
                stride = span;
            }
            int first = j0 == 0, last = j0 + nj == nin;
            for (int p = 0; p < count; p += BATCH_P) {
                int m = count - p < BATCH_P ? count - p : BATCH_P;
                fns[b][m](in + p, j0, nj, w, stride, bias, o, act, out + p,
                          first, last);
            }
        }
        o += (int)span;
    }
}

/* forward for count positions, at most BATCH_CHUNK, with act room for
 * count times the net's units and panel for a stretch of a block. */
static void forward_batch(const Net *n, const GameState *s, int count,
                          float *act, float *panel, float *values) {
    const NetShape *sh = &n->shape;
    const float *rows[NET_GATHER_MAX];
    float x[NET_GATHER_MAX];
    const float *in[BATCH_CHUNK];
    float *out[BATCH_CHUNK];
    size_t units = 0;
    for (int k = 0; k < sh->layers; k++)
        units += (size_t)sh->width[k];

    for (int p = 0; p < count; p++) {
        int nin = gather(n, &s[p], rows, x);
        dense_layer(x, nin, NULL, rows, n->bias[0], sh->width[0], sh->act[0],
                    act + (size_t)p * units);
    }
    size_t at = 0;
    for (int k = 1; k < sh->layers; k++) {
        for (int p = 0; p < count; p++) {
            in[p] = act + (size_t)p * units + at;
            out[p] = act + (size_t)p * units + at + (size_t)sh->width[k - 1];
        }
        dense_batch(in, count, sh->width[k - 1], n->weight[k], n->bias[k],
                    sh->width[k], sh->act[k], out, panel);
        at += (size_t)sh->width[k - 1];
    }
    for (int p = 0; p < count; p++) {
        const float *last = act + (size_t)p * units + at;
        NetVec sum = {0};
        for (int o = 0; o < sh->width[sh->layers - 1]; o += NET_LANES)
            sum += CVEC(last + o) * CVEC(n->output + o);
        values[p] = *n->bias_out + sum_lanes(sum);
    }
}

/* PureTD's padded width of layer k. */
static int puretd_pad(const Net *n, int k) {
    return (n->shape.width[k] + NET_LANES - 1) / NET_LANES * NET_LANES;
}

/* PureTD's inputs of s that are not zero, as the input table's rows. */
static int puretd_gather(const Net *n, const GameState *s, const float **rows,
                         float *x) {
    const PuretdNet *p = n->puretd;
    float in[200];
    puretd_encode(p, s, s->can_double, in);
    int m = 0;
    size_t width = (size_t)puretd_pad(n, 0);
    for (int i = 0; i < p->inputs; i++)
        if (in[i] != 0) {
            rows[m] = n->table + (size_t)i * width;
            x[m++] = in[i];
        }
    return m;
}

/* forward_batch for a PureTD net: its sparse input layer a position at a
 * time, its hidden layers batched by fern's kernels, its head its own. */
static void puretd_forward_batch(const Net *n, const GameState *s, int count,
                                 float *act, float *panel, float *values) {
    const NetShape *sh = &n->shape;
    const float *rows[200];
    float x[200];
    const float *in[BATCH_CHUNK];
    float *out[BATCH_CHUNK];
    size_t units = 0;
    for (int k = 0; k < sh->layers; k++)
        units += (size_t)puretd_pad(n, k);
    for (int p = 0; p < count; p++) {
        int nin = puretd_gather(n, &s[p], rows, x);
        dense_layer(x, nin, NULL, rows, n->bias[0], puretd_pad(n, 0),
                    sh->act[0], act + (size_t)p * units);
    }
    size_t at = 0;
    for (int k = 1; k < sh->layers; k++) {
        for (int p = 0; p < count; p++) {
            in[p] = act + (size_t)p * units + at;
            out[p] = act + (size_t)p * units + at + (size_t)puretd_pad(n, k - 1);
        }
        dense_batch(in, count, puretd_pad(n, k - 1), n->weight[k], n->bias[k],
                    puretd_pad(n, k), sh->act[k], out, panel);
        at += (size_t)puretd_pad(n, k - 1);
    }
    for (int p = 0; p < count; p++)
        values[p] = puretd_net_head(n, act + (size_t)p * units + at);
}

void net_values(const Net *n, const GameState *states, int count,
                float *values) {
    /* With no dense layer there is nothing to share. */
    if (n->shape.layers == 1 && n->puretd == NULL) {
        for (int i = 0; i < count; i++)
            values[i] = net_value(n, &states[i]);
        return;
    }
    size_t units = 0;
    for (int k = 0; k < n->shape.layers; k++)
        units += (size_t)(n->puretd != NULL ? puretd_pad(n, k)
                                            : n->shape.width[k]);
    int chunk = count < BATCH_CHUNK ? count : BATCH_CHUNK;
    if (chunk == 0)
        return;
    float *act = alloc_aligned((size_t)chunk * units * sizeof *act);
    float *panel = alloc_aligned((size_t)BATCH_K * BATCH_B * NET_LANES *
                                 sizeof *panel);
    for (int i = 0; i < count; i += BATCH_CHUNK) {
        int m = count - i < BATCH_CHUNK ? count - i : BATCH_CHUNK;
        if (n->puretd != NULL)
            puretd_forward_batch(n, states + i, m, act, panel, values + i);
        else
            forward_batch(n, states + i, m, act, panel, values + i);
        /* As net_value: a finished game has its real value. */
        for (int p = i; p < i + m; p++) {
            int points = rules_points(n->rules, &states[p]);
            if (points > 0)
                values[p] = (float)-points;
        }
    }
    free(act);
    free(panel);
}

float net_value(const Net *n, const GameState *s) {
    /* The player on turn here is the one who just lost. */
    int points = rules_points(n->rules, s);
    if (points > 0)
        return (float)-points;
    if (n->puretd != NULL) {
        /* One position packs no weights, so needs no panel. */
        alignas(64) float act[NET_MAX_UNITS];
        float v;
        puretd_forward_batch(n, s, 1, act, NULL, &v);
        return v;
    }

    alignas(64) float act[NET_MAX_UNITS];
    int at[NET_MAX_LAYERS], nin;
    const float *rows[NET_GATHER_MAX];
    float x[NET_GATHER_MAX];
    return forward(n, s, act, at, rows, x, &nin);
}

NetRates net_rates(float alpha) {
    NetRates r;
    for (int k = 0; k <= NET_MAX_LAYERS; k++)
        r.rate[k] = alpha;
    return r;
}

/* The sum of squares of a vector-aligned row. */
static float sum_squares(const float *v, int n) {
    NetVec acc = {0};
    for (int i = 0; i < n; i += NET_LANES)
        acc += CVEC(v + i) * CVEC(v + i);
    return sum_lanes(acc);
}

/* Weights in a dense layer from which its update is worth sharing among
 * threads: below it, waking them costs more than they save. */
enum { UPDATE_SHARED_MIN = 1 << 15 };

/* One dense layer's share of the backward pass: rows from to to of its
 * weights. Each row reads its weights' dot with the error out before any
 * moves, which is the gradient reaching that input, then adds its step to
 * dst, the weights themselves or a gradient laid out as them. The rows are
 * independent, so threads may take them in any split with the same
 * result. */
typedef struct {
    const float *weight;
    float *dst;
    const float *in, *dout;
    float *din;
    float rate;
    int nin, nout;
} RowsJob;

static void update_rows(const RowsJob *job, int from, int to) {
    for (int j = from; j < to; j++) {
        float x = job->rate * job->in[j];
        const float *row = job->weight + (size_t)j * (size_t)job->nout;
        float *drow = job->dst + (size_t)j * (size_t)job->nout;
        NetVec dot = {0};
        if (x == 0) {
            /* An input of 0, as relu makes half of them, moves nothing,
             * and leaving the row unwritten leaves it in other cores'
             * caches. */
            for (int o = 0; o < job->nout; o += NET_LANES)
                dot += CVEC(row + o) * CVEC(job->dout + o);
        } else {
            for (int o = 0; o < job->nout; o += NET_LANES) {
                dot += CVEC(row + o) * CVEC(job->dout + o);
                VEC(drow + o) += x * CVEC(job->dout + o);
            }
        }
        job->din[j] = sum_lanes(dot);
    }
}

static void pool_update_rows(NetPool *pool, const RowsJob *job);

/* The backward pass of net_update and net_gradient. With grad NULL it moves
 * the weights, each layer at its rate; otherwise it adds the gradient to
 * grad, laid out as the blob, at rate 1 and leaves the weights alone. Every
 * weight is read before it moves, so the two agree.
 *
 * s's forward pass is in f, already made if done. If pool is not NULL each
 * big dense layer's rows are shared by its threads: a core writing weights
 * the others have read must first take every line from their caches, which
 * on its own costs several times the arithmetic; shared, the lines move in
 * parallel. */
static float backprop(Net *n, const GameState *s, float target,
                      const NetRates *alpha, float *grad, float *step_out,
                      NetPool *pool, NetForward *f, bool done) {
    const NetShape *sh = &n->shape;
    alignas(64) float d[NET_MAX_UNITS]; /* delta times dV/d(layer input sum) */
    float *base = grad != NULL ? grad : n->blob;
#define DST(p) (base + ((const float *)(p) - n->blob))
#define RATE(k) (grad != NULL ? 1.0f : alpha->rate[k])
    if (!done)
        forward_keep(n, s, f);
    float *act = f->act;
    const int *at = f->at;
    int nin = f->nin;
    const float *const *rows = f->rows;
    const float *x = f->x;

    /* The gradient flows back unscaled, and each layer's rate is applied only
     * where that layer's weights move, so the rates are independent. */
    float delta = target - f->value;

    /* The step, rate * |g|^2 summed over layers, times delta^2 since d
     * carries delta. A layer's weight gradient is its input times the error
     * reaching its sums, so with the bias |g|^2 = (|in|^2 + 1) |error|^2.
     * Everything here is read before the weights it describes move. */
    float moved = 0;

    /* The output layer. */
    int last = sh->layers - 1;
    float step = RATE(sh->layers) * delta;
    float *h = act + at[last], *dl = d + at[last];
    float *dout_w = DST(n->output);
    if (step_out != NULL)
        moved += RATE(sh->layers) *
                 (sum_squares(h, sh->width[last]) + 1) * delta * delta;
    for (int o = 0; o < sh->width[last]; o += NET_LANES) {
        VEC(dl + o) = delta * CVEC(n->output + o) * slope(CVEC(h + o), sh->act[last]);
        VEC(dout_w + o) += step * CVEC(h + o);
    }
    *DST(n->bias_out) += step;

    /* Each dense layer: the gradient reaching its inputs is read from its
     * weights before they move. */
    for (int k = last; k >= 1; k--) {
        int nin = sh->width[k - 1], nout = sh->width[k];
        float rate = RATE(k);
        float *in = act + at[k - 1], *din = d + at[k - 1];
        float *dout = d + at[k];
        float *bias = DST(n->bias[k]);
        if (step_out != NULL)
            moved += rate * (sum_squares(in, nin) + 1) *
                     sum_squares(dout, nout);
        for (int o = 0; o < nout; o += NET_LANES)
            VEC(bias + o) += rate * CVEC(dout + o);
        RowsJob job = {n->weight[k], DST(n->weight[k]), in, dout, din, rate,
                       nin, nout};
        if (pool != NULL &&
            (size_t)nin * (size_t)nout >= UPDATE_SHARED_MIN)
            pool_update_rows(pool, &job);
        else
            update_rows(&job, 0, nin);
        for (int j = 0; j < nin; j += NET_LANES)
            VEC(din + j) *= slope(CVEC(in + j), sh->act[k - 1]);
    }

    /* The input layer: the rows this state used, each by its input. */
    float rate = RATE(0);
    if (step_out != NULL) {
        float xx = 1;
        for (int i = 0; i < nin; i++)
            xx += x[i] * x[i];
        moved += rate * xx * sum_squares(d, sh->width[0]);
        *step_out = delta != 0 ? moved / (delta * delta) : 0;
    }
    float *bias0 = DST(n->bias[0]);
    for (int o = 0; o < sh->width[0]; o += NET_LANES)
        VEC(bias0 + o) += rate * CVEC(d + o);
    for (int i = 0; i < nin; i++) {
        float *row = DST(rows[i]);
        float xi = rate * x[i];
        for (int o = 0; o < sh->width[0]; o += NET_LANES)
            VEC(row + o) += xi * CVEC(d + o);
    }
#undef DST
#undef RATE
    return delta;
}

float net_update(Net *n, const GameState *s, float target,
                 const NetRates *alpha, float *step_out) {
    NetForward f;
    return backprop(n, s, target, alpha, NULL, step_out, NULL, &f, false);
}

float net_gradient(const Net *n, const GameState *s, float target,
                   float *grad) {
    /* backprop writes only to grad when it is given. */
    NetForward f;
    return backprop((Net *)n, s, target, NULL, grad, NULL, NULL, &f, false);
}

/* ---- optimizers ---- */

static const char *const OPT_NAMES[] = {"sgd", "momentum", "adam"};

const char *optimizer_name(Optimizer o) {
    return OPT_NAMES[o];
}

bool optimizer_parse(const char *name, Optimizer *o) {
    for (int i = 0; i < 3; i++) {
        if (strcmp(name, OPT_NAMES[i]) == 0) {
            *o = (Optimizer)i;
            return true;
        }
    }
    return false;
}

NetTraining net_training(float alpha) {
    return (NetTraining){.alpha = net_rates(alpha),
                         .optimizer = OPT_SGD,
                         .batch = 1,
                         .momentum = 0.9f,
                         .beta1 = 0.9f,
                         .beta2 = 0.999f,
                         .epsilon = 1e-8f,
                         .weight_decay = 0};
}

const char *training_check(const NetTraining *t) {
    if ((unsigned)t->optimizer > OPT_ADAM)
        return "unknown optimizer";
    if (t->batch < 1 || t->batch > 1 << 20)
        return "batch is 1..1048576 updates";
    for (int k = 0; k <= NET_MAX_LAYERS; k++)
        if (!(t->alpha.rate[k] > 0 && t->alpha.rate[k] <= 1))
            return "alpha is in (0, 1]";
    if (!(t->momentum >= 0 && t->momentum < 1))
        return "momentum is in [0, 1)";
    if (!(t->beta1 >= 0 && t->beta1 < 1))
        return "adam beta1 is in [0, 1)";
    if (!(t->beta2 >= 0 && t->beta2 < 1))
        return "adam beta2 is in [0, 1)";
    if (!(t->epsilon > 0) || !isfinite(t->epsilon))
        return "adam epsilon is finite and positive";
    if (!(t->weight_decay >= 0) || !isfinite(t->weight_decay))
        return "weight-decay is not negative";
    return NULL;
}

/* ---- the schedule ---- */

static const char *const SCHED_NAMES[] = {"constant", "linear", "cosine"};

const char *schedule_name(ScheduleKind k) {
    return SCHED_NAMES[k];
}

bool schedule_parse(const char *name, ScheduleKind *k) {
    for (int i = 0; i <= SCHED_COSINE; i++)
        if (strcmp(name, SCHED_NAMES[i]) == 0) {
            *k = (ScheduleKind)i;
            return true;
        }
    return false;
}

/* M_PI is POSIX, not C11. */
static const double PI = 3.14159265358979323846;

double net_schedule_factor(const NetSchedule *s, uint64_t from, uint64_t to,
                           uint64_t games) {
    double done = games > from ? (double)(games - from) : 0;
    double span = to > from ? (double)(to - from) : 1;
    double p = done / span < 1 ? done / span : 1;
    double f = 1;
    if (s->kind == SCHED_LINEAR)
        f = 1 + ((double)s->end - 1) * p;
    else if (s->kind == SCHED_COSINE)
        f = s->end + (1 - (double)s->end) * (1 + cos(PI * p)) / 2;
    if (done < (double)s->warmup)
        f *= 0.1 + 0.9 * done / (double)s->warmup;
    return f;
}

/* ---- the pool ---- */

static inline void cpu_relax(void) {
#if defined(__x86_64__)
    __builtin_ia32_pause();
#elif defined(__aarch64__)
    __asm__ volatile("yield");
#endif
}

enum { SPINS_BEFORE_YIELD = 1 << 14 };

/* One turn of a wait for another thread, after spins turns before it;
 * returns the count for the next. A stalled spinner holds up the ply, but
 * if there are more threads than cores the one it is waiting for needs this
 * core, so a long wait yields it. */
static inline int spin_wait(int spins) {
    cpu_relax();
    if (spins < SPINS_BEFORE_YIELD)
        return spins + 1;
    sched_yield();
    return spins;
}

/* Does one part of a job, of p->parts. */
typedef void PoolFn(NetPool *p, int part);

/* A job is cut into parts, and the threads claim them one at a time until
 * none is left. The caller waits for the parts, never for the threads: one
 * that shares its core with a hyperthread takes fewer parts, and one the
 * system is not running takes none, where a fixed share each would have the
 * whole ply wait for the slowest.
 *
 * The ticket is the job's parts and the next one unclaimed, in one word, so
 * that a thread that comes late can claim a part of the new job but never
 * one of the old. Claiming adds 1, and each thread may add 1 too many, for
 * which the low half has room. */
enum { TICKET_PARTS = 16, TICKET_NEXT = (1 << TICKET_PARTS) - 1 };
#define TICKET_STOP (1u << 31)

struct NetPool {
    const Net *net;
    int threads;
    pthread_t *workers; /* threads - 1 of them; the caller is the other */

    /* The job, written before the ticket: fn, its parts, and the batch or
     * rows it works on. Only a thread with a part of it may read it. */
    PoolFn *fn;
    int parts;
    const GameState *states;
    float *values;
    int nstates;
    const GameState *root; /* if not NULL, forward_keep into fwd too */
    NetForward *fwd;
    const RowsJob *rows;
    NetPoolFn *user_fn; /* net_pool_run's */
    void *user_ctx;

    alignas(64) atomic_uint ticket;
    alignas(64) atomic_int left; /* parts not finished */
};

/* What a root's forward pass costs, in positions of a batch: one at a time
 * is several times slower. Part 0, which makes it, takes that many fewer. */
enum { ROOT_COST = 4 };

static int slice_start(const NetPool *p, int index) {
    int extra = p->root != NULL ? ROOT_COST : 0;
    int at = (int)((int64_t)(p->nstates + extra) * index / p->parts) - extra;
    return at < 0 ? 0 : at;
}

static void eval_slice(NetPool *p, int index) {
    if (index == 0 && p->root != NULL)
        forward_keep(p->net, p->root, p->fwd);
    int from = slice_start(p, index);
    int to = slice_start(p, index + 1);

    net_values(p->net, p->states + from, to - from, p->values + from);
}

/* A part's rows, in whole cache lines of din so that no two threads write
 * the same one. */
static void rows_slice(NetPool *p, int index) {
    enum { STEP = 64 / sizeof(float) };
    int units = (p->rows->nin + STEP - 1) / STEP;
    int from = (int)((int64_t)units * index / p->parts) * STEP;
    int to = (int)((int64_t)units * (index + 1) / p->parts) * STEP;
    if (to > p->rows->nin)
        to = p->rows->nin;
    if (from < to)
        update_rows(p->rows, from, to);
}

static bool ticket_open(unsigned ticket) {
    return (ticket & TICKET_NEXT) < ticket >> TICKET_PARTS;
}

/* Claims parts and does them until there are none to claim. */
static void do_parts(NetPool *p) {
    while (ticket_open(
        atomic_load_explicit(&p->ticket, memory_order_relaxed))) {
        unsigned got =
            atomic_fetch_add_explicit(&p->ticket, 1, memory_order_acquire);
        if (!ticket_open(got) || got & TICKET_STOP)
            return;
        p->fn(p, (int)(got & TICKET_NEXT));
        atomic_fetch_sub_explicit(&p->left, 1, memory_order_release);
    }
}

static void *worker_main(void *arg) {
    NetPool *p = arg;

    for (int spins = 0;;) {
        unsigned ticket =
            atomic_load_explicit(&p->ticket, memory_order_relaxed);
        if (ticket & TICKET_STOP)
            return NULL;
        if (ticket_open(ticket)) {
            do_parts(p);
            spins = 0;
        } else {
            spins = spin_wait(spins);
        }
    }
}

NetPool *net_pool_new(const Net *n, int threads) {
    NetPool *p = alloc_aligned(sizeof *p);

    memset(p, 0, sizeof *p);
    p->net = n;
    p->threads = threads;
    p->workers = calloc((size_t)threads, sizeof *p->workers);
    if (p->workers == NULL) {
        log_line(stderr, "out of memory");
        abort();
    }
    atomic_init(&p->ticket, 0);
    atomic_init(&p->left, 0);

    for (int i = 0; i < threads - 1; i++) {
        if (pthread_create(&p->workers[i], NULL, worker_main, p) != 0) {
            log_line(stderr, "cannot start thread");
            abort();
        }
    }
    return p;
}

void net_pool_free(NetPool *p) {
    atomic_store_explicit(&p->ticket, TICKET_STOP, memory_order_release);
    for (int i = 0; i < p->threads - 1; i++)
        pthread_join(p->workers[i], NULL);
    free(p->workers);
    free(p);
}

/* Runs fn on each of parts parts and returns when all are done. The caller
 * does part 0, then claims others as the workers do. */
static void pool_run(NetPool *p, PoolFn *fn, int parts) {
    p->fn = fn;
    p->parts = parts;
    if (p->threads == 1 || parts == 1) {
        for (int i = 0; i < parts; i++)
            fn(p, i);
        return;
    }
    atomic_store_explicit(&p->left, parts - 1, memory_order_relaxed);
    atomic_store_explicit(&p->ticket, (unsigned)parts << TICKET_PARTS | 1,
                          memory_order_release);

    fn(p, 0);
    do_parts(p);
    int spins = 0;
    while (atomic_load_explicit(&p->left, memory_order_acquire) > 0)
        spins = spin_wait(spins);
}

/* How many parts to cut n positions into: one a thread, as many as there
 * are positions. Measured, more parts a thread cost more than their evener
 * shares gained, and a least size for a part cost the small batches of the
 * sampled backup up to a fifth of their speed. */
static int eval_parts(const NetPool *p, int n) {
    return n < 1 ? 1 : n < p->threads ? n : p->threads;
}

void net_pool_eval(NetPool *p, const GameState *states, int n, float *values) {
    p->states = states;
    p->values = values;
    p->nstates = n;
    p->root = NULL;
    pool_run(p, eval_slice, eval_parts(p, n));
}

/* net_pool_eval, with root's forward pass made into f at the same time. */
static void pool_eval_root(NetPool *p, const GameState *states, int n,
                           float *values, const GameState *root,
                           NetForward *f) {
    p->states = states;
    p->values = values;
    p->nstates = n;
    p->root = root;
    p->fwd = f;
    pool_run(p, eval_slice, eval_parts(p, n));
}

static void user_slice(NetPool *p, int index) {
    p->user_fn(p->user_ctx, index, p->parts);
}

void net_pool_run(NetPool *p, NetPoolFn *fn, void *ctx) {
    p->user_fn = fn;
    p->user_ctx = ctx;
    pool_run(p, user_slice, p->threads);
}

int net_pool_threads(const NetPool *p) {
    return p->threads;
}

static void pool_update_rows(NetPool *p, const RowsJob *job) {
    if (p->threads == 1) {
        update_rows(job, 0, job->nin);
        return;
    }
    p->rows = job;
    pool_run(p, rows_slice, p->threads);
}

/* ---- decisions ---- */

/* The best value of a roll for the player moving, and where it was found:
 * roll_start and idx as an Expansion's, values one per state. */
static float best_of_roll(const uint16_t *roll_start, const uint16_t *idx,
                          const float *values, int roll, int *best) {
    int from = roll_start[roll], n = roll_start[roll + 1] - from;
    float top = -values[idx[from]];

    *best = 0;
    for (int i = 1; i < n; i++) {
        float v = -values[idx[from + i]];
        if (v > top) {
            top = v;
            *best = i;
        }
    }
    return top;
}

int net_best_play_index(const uint16_t *roll_start, const uint16_t *idx,
                        const float *values, int roll) {
    int best;
    best_of_roll(roll_start, idx, values, roll, &best);
    return best;
}

float net_backup_index(const uint16_t *roll_start, const uint16_t *idx,
                       const float *values, const int *rolls, int n) {
    float sum = 0;
    int best;
    if (n > 0) {
        for (int i = 0; i < n; i++)
            sum += best_of_roll(roll_start, idx, values, rolls[i], &best);
        return sum / (float)n;
    }
    for (int hi = 1; hi <= 6; hi++) {
        for (int lo = 1; lo <= hi; lo++) {
            float top = best_of_roll(roll_start, idx, values,
                                     roll_index(hi, lo), &best);
            sum += hi == lo ? top : 2 * top;
        }
    }
    return sum / 36;
}

int net_best_play(const Expansion *e, const float *values, int roll) {
    return net_best_play_index(e->roll_start, e->idx, values, roll);
}

float net_backup(const Expansion *e, const float *values) {
    return net_backup_index(e->roll_start, e->idx, values, NULL, 0);
}

static const char *const BACKUP_NAMES[] = {"bellman", "sextet", "sampled"};

const char *backup_name(Backup b) {
    return BACKUP_NAMES[b];
}

bool backup_parse(const char *name, Backup *b) {
    for (int i = 0; i < 3; i++)
        if (strcmp(name, BACKUP_NAMES[i]) == 0) {
            *b = (Backup)i;
            return true;
        }
    return false;
}

void net_sextet_rolls(const int faces[6], int rolls[6]) {
    rolls[0] = roll_index(faces[0], faces[0]);
    for (int i = 1; i <= 5; i++)
        rolls[i] = roll_index(faces[i], faces[i % 5 + 1]);
}

float net_backup_rolls(const Expansion *e, const float *values,
                       const int *rolls, int n) {
    return net_backup_index(e->roll_start, e->idx, values, rolls, n);
}

float net_target_bound(Rules rules) {
    return rules == DMP ? 1.0f : 3.0f;
}

float net_clamp_target(Rules rules, float target) {
    float bound = net_target_bound(rules);
    return target > bound ? bound : target < -bound ? -bound : target;
}

CubeAction cube_action(float hold, float doubled, float *value) {
    CubeAction action = doubled < 1 ? CUBE_TAKEN : CUBE_DROPPED;
    float offered = doubled < 1 ? doubled : 1;

    if (offered <= hold) {
        *value = hold;
        return CUBE_HOLD;
    }
    *value = offered;
    return action;
}

/* ---- the net as a player ---- */

NetPlayer *net_player_new(const Net *n) {
    NetPlayer *p = alloc_aligned(sizeof *p);
    p->net = n;
    p->bearoff = NULL;
    p->e = expansion_new();
    p->plays = alloc_aligned(ROLL_PLAYS_MAX * sizeof *p->plays);
    p->values = alloc_aligned(PLAYS_MAX * sizeof *p->values);
    p->batch = alloc_aligned(ROLL_PLAYS_MAX * sizeof *p->batch);
    return p;
}

void net_player_free(NetPlayer *p) {
    expansion_free(p->e);
    free(p->plays);
    free(p->values);
    free(p->batch);
    free(p);
}

void net_player_use_bearoff(NetPlayer *p, const Bearoff *b) {
    p->bearoff = b != NULL && b->rules == p->net->rules ? b : NULL;
}

void net_values_exact(const Net *n, const Bearoff *b,
                      const GameState *states, int count, float *values) {
    net_values(n, states, count, values);
    bearoff_values(b, states, count, values);
}

static void player_values(const NetPlayer *p, const GameState *states, int n,
                          float *values) {
    net_values_exact(p->net, p->bearoff, states, n, values);
}

static int net_move(const Game *g, const Expansion *e, int roll, void *ctx) {
    NetPlayer *p = ctx;
    (void)g;
    int n = roll_plays(e, roll);
    for (int i = 0; i < n; i++)
        p->plays[i] = *roll_state(e, roll, i);
    player_values(p, p->plays, n, p->batch);
    for (int i = 0; i < n; i++)
        p->values[roll_state_index(e, roll, i)] = p->batch[i];
    return net_best_play(e, p->values, roll);
}

void net_cube_0ply(const Net *n, const Bearoff *b, const GameState *s,
                   float *hold, float *owned) {
    if (bearoff_cube_equities(b, s, hold, owned))
        return;
    GameState states[2] = {*s, state_double(s)};
    states[0].can_double = false;
    float values[2];
    net_values(n, states, 2, values);
    *hold = values[0];
    *owned = values[1];
}

void net_cube_equities(NetPlayer *p, const GameState *s, float *hold,
                       float *owned) {
    net_cube_0ply(p->net, p->bearoff, s, hold, owned);
}

static bool net_offer(const Game *g, void *ctx) {
    float hold, owned, value;
    net_cube_equities(ctx, &g->state, &hold, &owned);
    return cube_action(hold, 2 * owned, &value) != CUBE_HOLD;
}

/* The doubler is on turn; this side takes when a drop would cost more. */
static bool net_take(const Game *g, void *ctx) {
    float hold, owned;
    net_cube_equities(ctx, &g->state, &hold, &owned);
    return 2 * owned < 1;
}

Player net_player(NetPlayer *p) {
    return (Player){.move = net_move, .offer = net_offer, .take = net_take,
                    .ctx = p};
}

/* ---- training ---- */

/* sgd with batch 1 and no decay needs no state: it updates in place. */
static bool trainer_in_place(const NetTraining *cfg) {
    return cfg->optimizer == OPT_SGD && cfg->batch == 1 &&
           cfg->weight_decay == 0;
}

Trainer *trainer_new(Net *n, int threads, const NetTraining *cfg) {
    Trainer *t = alloc_aligned(sizeof *t);
    memset(t, 0, sizeof *t);

    t->net = n;
    t->pool = net_pool_new(n, threads);
    t->e = expansion_new();
    t->values = alloc_aligned(PLAYS_MAX * sizeof *t->values);
    t->cfg = *cfg;
    t->fwd = alloc_aligned(sizeof *t->fwd);
    t->backup = BACKUP_BELLMAN;
    if (!trainer_in_place(cfg)) {
        size_t bytes = n->nfloats * sizeof(float);
        t->grad = alloc_aligned(bytes);
        memset(t->grad, 0, bytes);
        if (cfg->optimizer != OPT_SGD) {
            t->moment1 = alloc_aligned(bytes);
            memset(t->moment1, 0, bytes);
        }
        if (cfg->optimizer == OPT_ADAM) {
            t->moment2 = alloc_aligned(bytes);
            memset(t->moment2, 0, bytes);
        }
        size_t b = (size_t)cfg->batch;
        t->pending_states = alloc_aligned(b * sizeof *t->pending_states);
        t->pending_before = alloc_aligned(b * sizeof *t->pending_before);
        t->pending_delta = alloc_aligned(b * sizeof *t->pending_delta);
        t->pending_target = alloc_aligned(b * sizeof *t->pending_target);
    }
    trainer_stats_reset(t);
    return t;
}

void trainer_stats_reset(Trainer *t) {
    t->updates = t->clamped = 0;
    t->td_sq = t->step_sum = t->step_max = 0;
    for (int i = 0; i < TRAINER_RECENT; i++)
        t->recent_td[i] = t->recent_step[i] = 0;
    t->recent_at = 0;
}

static void trainer_record(Trainer *t, float delta, float step) {
    /* The totals describe the run up to a divergence, not the blow-up. */
    if (isfinite(delta) && isfinite(step)) {
        t->updates++;
        t->td_sq += (double)delta * delta;
        t->step_sum += step;
        if (step > t->step_max)
            t->step_max = step;
    }
    t->recent_td[t->recent_at] = delta;
    t->recent_step[t->recent_at] = step;
    t->recent_at = (t->recent_at + 1) % TRAINER_RECENT;
}

void net_layer_ends(const Net *n, size_t end[NET_MAX_LAYERS + 1]) {
    int layers = n->shape.layers;
    for (int k = 0; k < layers; k++)
        end[k] = (size_t)((k + 1 < layers ? n->weight[k + 1] : n->output) -
                          n->blob);
    end[layers] = n->nfloats;
}

/* Zero for a value too small to matter. The moments of input rows that no
 * recent position used decay geometrically, and would otherwise become
 * subnormal, which slows x86 down many times over. */
static inline float flush(float x) {
    return fabsf(x) < 1e-30f ? 0.0f : x;
}

/* One step of the optimizer from the mean of the pending gradients. */
static void trainer_step(Trainer *t) {
    const NetTraining *c = &t->cfg;
    Net *n = t->net;
    float *w = n->blob, *g = t->grad, *m = t->moment1, *v = t->moment2;
    float scale = 1.0f / (float)t->pending;
    size_t end[NET_MAX_LAYERS + 1];
    net_layer_ends(n, end);
    t->steps++;
    /* Adam's corrections for moments that start at zero. */
    float fix1 = 1.0f - powf(c->beta1, (float)t->steps);
    float fix2 = 1.0f - powf(c->beta2, (float)t->steps);

    size_t from = 0;
    for (int k = 0; k <= n->shape.layers; k++) {
        float rate = c->alpha.rate[k], decay = 1.0f - rate * c->weight_decay;
        size_t to = end[k];
        switch (c->optimizer) {
        case OPT_SGD:
            for (size_t i = from; i < to; i++)
                w[i] = w[i] * decay + rate * scale * g[i];
            break;
        case OPT_MOMENTUM:
            for (size_t i = from; i < to; i++) {
                m[i] = flush(c->momentum * m[i] + scale * g[i]);
                w[i] = w[i] * decay + rate * m[i];
            }
            break;
        case OPT_ADAM:
            for (size_t i = from; i < to; i++) {
                float gi = scale * g[i];
                m[i] = flush(c->beta1 * m[i] + (1 - c->beta1) * gi);
                v[i] = flush(c->beta2 * v[i] + (1 - c->beta2) * gi * gi);
                w[i] = w[i] * decay + rate * (m[i] / fix1) /
                                          (sqrtf(v[i] / fix2) + c->epsilon);
            }
            break;
        }
        from = to;
    }
    memset(g, 0, n->nfloats * sizeof *g);

    /* The step, measured: how far the batch's V(s) moved toward their
     * targets, as a fraction of their errors. Each V(s) is also moved by
     * the batch's other updates, so one with a small error alone would
     * give any fraction at all; weighting by the error squared, as the
     * sum of moved * delta over the sum of delta^2, gives the batch one. */
    double toward = 0, sq = 0;
    for (int i = 0; i < t->pending; i++) {
        double d = t->pending_delta[i];
        double after = net_value(n, &t->pending_states[i]);
        toward += (after - t->pending_before[i]) * d;
        sq += d * d;
    }
    float step = sq > 0 ? (float)(toward / sq) : 0;
    for (int i = 0; i < t->pending; i++)
        trainer_record(t, t->pending_delta[i], step);
    t->pending = 0;
}

void trainer_flush(Trainer *t) {
    if (t->pending > 0)
        trainer_step(t);
}

/* trainer_update, with s's forward pass in t->fwd already made if done,
 * on the weights as they are now, and the pool sharing the backward pass. */
static float update(Trainer *t, const GameState *s, float target, bool done) {
    if (trainer_in_place(&t->cfg)) {
        float step;
        float delta = backprop(t->net, s, target, &t->cfg.alpha, NULL, &step,
                               t->pool, t->fwd, done);
        trainer_record(t, delta, step);
        return delta;
    }
    float delta = backprop(t->net, s, target, NULL, t->grad, NULL, t->pool,
                           t->fwd, done);
    if (!isfinite(delta)) {
        trainer_record(t, delta, NAN);
        return delta;
    }
    int i = t->pending++;
    t->pending_states[i] = *s;
    t->pending_before[i] = target - delta;
    t->pending_delta[i] = delta;
    t->pending_target[i] = target;
    if (t->pending == t->cfg.batch)
        trainer_step(t);
    return delta;
}

float trainer_update(Trainer *t, const GameState *s, float target) {
    return update(t, s, target, false);
}

void trainer_set_rates(Trainer *t, const NetRates *rates) {
    t->cfg.alpha = *rates;
}

void trainer_note(Trainer *t, float delta, float step) {
    trainer_record(t, delta, step);
}

void trainer_eval_root(Trainer *t, const GameState *states, int n,
                       float *values, const GameState *root) {
    pool_eval_root(t->pool, states, n, values, root, t->fwd);
}

float trainer_update_root(Trainer *t, const GameState *root, float target) {
    return update(t, root, target, true);
}

void trainer_free(Trainer *t) {
    net_pool_free(t->pool);
    expansion_free(t->e);
    free(t->values);
    free(t->grad);
    free(t->moment1);
    free(t->moment2);
    free(t->pending_states);
    free(t->pending_before);
    free(t->pending_delta);
    free(t->pending_target);
    free(t->fwd);
    free(t);
}

const char *bearoff_training_name(BearoffTraining b) {
    static const char *const names[] = {"off", "backup", "stop"};
    return names[b];
}

bool bearoff_training_parse(const char *name, BearoffTraining *b) {
    for (int i = 0; i <= BEAROFF_TRAINING_STOP; i++)
        if (strcmp(name, bearoff_training_name((BearoffTraining)i)) == 0) {
            *b = (BearoffTraining)i;
            return true;
        }
    return false;
}

void trainer_use_bearoff(Trainer *t, const Bearoff *b, BearoffTraining how) {
    bool use = b != NULL && b->rules == t->net->rules &&
               how != BEAROFF_TRAINING_OFF;
    t->bearoff = use ? b : NULL;
    t->bearoff_training = use ? (int)how : BEAROFF_TRAINING_OFF;
}

bool trainer_stops_at(const Trainer *t, const GameState *s) {
    return t->bearoff_training == BEAROFF_TRAINING_STOP &&
           bearoff_index(t->bearoff, s) >= 0;
}

/* A diverged net keeps running and still beats a random mover, so stop
 * before it can overwrite anything worth keeping. */
void trainer_check_finite(const Trainer *t, float delta) {
    if (isfinite(delta))
        return;
    char recent[TRAINER_RECENT * 32] = "";
    for (int i = 0; i < TRAINER_RECENT; i++) {
        int j = (t->recent_at + i) % TRAINER_RECENT;
        snprintf(recent + strlen(recent), sizeof recent - strlen(recent),
                 " %.3g/%.3g", (double)t->recent_td[j],
                 (double)t->recent_step[j]);
    }
    double n = t->updates > 0 ? (double)t->updates : 1;
    log_line(stderr, "training diverged after %ld updates since the last "
             "checkpoint: td rms %.4f, step mean %.3f max %.3f; the last "
             "updates' td/step:%s",
             t->updates, sqrt(t->td_sq / n), t->step_sum / n, t->step_max,
             recent);
    abort();
}

float trained_target(Trainer *t, float target) {
    if (!t->clamp)
        return target;
    float c = net_clamp_target(t->net->rules, target);
    t->clamped += c != target;
    return c;
}

/* The cube at 0-ply (net_cube_0ply), the decision trained toward the
 * value of the action taken. Leaves g at the position the action leaves,
 * with no double available, and returns the points if the double was
 * dropped. */
static int decide_cube(Trainer *t, Game *g) {
    float hold, owned, target;
    net_cube_0ply(t->net, t->bearoff, &g->state, &hold, &owned);
    CubeAction action = cube_action(hold, 2 * owned, &target);
    trainer_check_finite(t, update(t, &g->state, trained_target(t, target),
                                   false));
    if (action == CUBE_DROPPED)
        return game_drop(g);
    if (action == CUBE_TAKEN)
        game_double(g);
    else
        g->state.can_double = false;
    return 0;
}

/* The opening ply: the thrown roll's best play by 0-ply, with no update
 * and no value of the start itself. */
static int opening_ply(Trainer *t, Game *g, Rng *r) {
    Expansion *e = t->e;
    int roll = roll_index(g->dice[0], g->dice[1]);
    expand_roll(&g->state, roll, e);
    net_pool_eval(t->pool, e->states, e->nstates, t->values);
    bearoff_values(t->bearoff, e->states, e->nstates, t->values);
    int best = net_best_play(e, t->values, roll);
    int points = game_play(g, &e->states[roll_state_index(e, roll, best)]);
    if (points == 0) {
        g->dice[0] = rng_die(r);
        g->dice[1] = rng_die(r);
    }
    return points;
}

int trainer_ply(Trainer *t, Game *g, Rng *r) {
    if (state_is_opening(&g->state))
        return opening_ply(t, g, r);
    if (rules_has_cube(g->rules) && g->state.can_double) {
        int points = decide_cube(t, g);
        if (points > 0)
            return points;
    }
    Expansion *e = t->e;
    const GameState *states = e->states;
    float *values = t->values;

    /* The rolls the target is estimated from, and every roll expanded:
     * those and the thrown one, which is played. Bellman draws nothing, so
     * its dice are those of every run before the other backups. */
    int roll = roll_index(g->dice[0], g->dice[1]);
    int rolls[6], nrolls = 0;
    if (t->backup == BACKUP_SEXTET) {
        int faces[6] = {1, 2, 3, 4, 5, 6};
        for (int i = 5; i > 0; i--) {
            int j = (int)rng_below(r, (uint32_t)(i + 1));
            int f = faces[i];
            faces[i] = faces[j];
            faces[j] = f;
        }
        net_sextet_rolls(faces, rolls);
        nrolls = 6;
    } else if (t->backup == BACKUP_SAMPLED) {
        rolls[0] = roll;
        nrolls = 1;
    }
    if (nrolls == 0) {
        expand(&g->state, e);
    } else {
        uint32_t mask = 1u << roll;
        for (int i = 0; i < nrolls; i++)
            mask |= 1u << rolls[i];
        expand_rolls(&g->state, mask, e);
    }
    /* The update's forward pass is made with the batch, on weights that do
     * not change until it is done. */
    pool_eval_root(t->pool, states, e->nstates, values, &g->state, t->fwd);
    /* Covered successors take their exact values, on one thread and after
     * the batch, so the result does not depend on the threads. */
    bearoff_values(t->bearoff, states, e->nstates, values);
    float target = nrolls == 0 ? net_backup(e, values)
                               : net_backup_rolls(e, values, rolls, nrolls);
    trainer_check_finite(t, update(t, &g->state, trained_target(t, target),
                                   true));

    int best = net_best_play(e, values, roll);
    int points = game_play(g, &states[roll_state_index(e, roll, best)]);
    if (points == 0) {
        g->dice[0] = rng_die(r);
        g->dice[1] = rng_die(r);
    }
    return points;
}
