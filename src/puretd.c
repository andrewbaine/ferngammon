#include "puretd.h"

#include <errno.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "log.h"

enum {
    BASE_INPUTS = 196,
    CUBE_INPUTS = 4,
    ENCODER_NAME_MAX = 64,
    OPP_BLOCK = 98,
    MY_BAR_IN = 96,
    MY_OFF_IN = 97,
    OPP_BAR_IN = 194,
    OPP_OFF_IN = 195
};

/* PureTD's output modes, as its export writes them. */
enum { OUT_PROBABILITY = 0, OUT_EQUITY = 1, OUT_PROB5 = 2 };

/* Its activations. */
enum { ACT_RELU_, ACT_SIGMOID_, ACT_TANH_, ACT_LEAKY_RELU_, ACT_HARDSIGMOID_ };

/* Its cube perspectives: the cube's place from the side of the player on
 * turn. */
enum { PERSP_CENTERED = 0, PERSP_MINE = 1, PERSP_THEIRS = 2 };

const char *puretd_kind_name(PuretdKind k) {
    static const char *const names[] = {"dmp", "cubeless", "prob5",
                                        "cubeful"};
    return names[k];
}

void puretd_free(PuretdNet *n) {
    if (n == NULL)
        return;
    for (int k = 0; k <= n->layers; k++) {
        free(n->weight[k]);
        free(n->bias[k]);
    }
    free(n);
}

static bool read_i32(FILE *f, int32_t *v) {
    unsigned char b[4];
    if (fread(b, 1, 4, f) != 4)
        return false;
    *v = (int32_t)((uint32_t)b[0] | (uint32_t)b[1] << 8 |
                   (uint32_t)b[2] << 16 | (uint32_t)b[3] << 24);
    return true;
}

/* count little-endian float32s. */
static bool read_floats(FILE *f, float *out, size_t count) {
    if (fread(out, sizeof *out, count, f) != count)
        return false;
    const uint16_t probe = 1;
    if (*(const unsigned char *)&probe != 1) {
        for (size_t i = 0; i < count; i++) {
            unsigned char *b = (unsigned char *)&out[i], t;
            t = b[0], b[0] = b[3], b[3] = t;
            t = b[1], b[1] = b[2], b[2] = t;
        }
    }
    return true;
}

PuretdNet *puretd_load(const char *path, char *err, size_t size) {
    FILE *f = fopen(path, "rb");
    if (f == NULL) {
        snprintf(err, size, "cannot open %s: %s", path, strerror(errno));
        return NULL;
    }
    PuretdNet *n = calloc(1, sizeof *n);
    if (n == NULL) {
        log_line(stderr, "out of memory");
        abort();
    }
    const char *why = NULL;
    char magic[4], name[ENCODER_NAME_MAX + 1] = "";
    int32_t version = 1, layers = 0, inputs = 0, act = 0, mode = 0;
    if (fread(magic, 1, 4, f) != 4)
        why = "not a PureTD export";
    else if (memcmp(magic, "BGNV", 4) == 0) {
        if (!read_i32(f, &version) || version != 2 ||
            fread(name, 1, ENCODER_NAME_MAX, f) != ENCODER_NAME_MAX)
            why = "a PureTD export of an unknown version";
        name[ENCODER_NAME_MAX] = '\0';
    } else if (memcmp(magic, "BGNN", 4) != 0)
        why = "not a PureTD export";
    if (why == NULL && (!read_i32(f, &layers) || !read_i32(f, &inputs) ||
                        !read_i32(f, &act) || !read_i32(f, &mode)))
        why = "a truncated PureTD export";
    if (why == NULL && (layers < 1 || layers > PURETD_MAX_LAYERS ||
                        act < ACT_RELU_ || act > ACT_HARDSIGMOID_ ||
                        mode < OUT_PROBABILITY || mode > OUT_PROB5))
        why = "a PureTD export of a net fern cannot run";
    /* The encoder: format 2 names it, format 1 goes by the width. */
    bool cubeful = false;
    if (why == NULL) {
        if (version == 1 && (inputs == BASE_INPUTS ||
                             inputs == BASE_INPUTS + CUBE_INPUTS))
            cubeful = inputs != BASE_INPUTS;
        else if (strcmp(name, "perspective196") == 0 && inputs == BASE_INPUTS)
            cubeful = false;
        else if (strcmp(name, "cubeful_perspective196") == 0 &&
                 inputs == BASE_INPUTS + CUBE_INPUTS)
            cubeful = true;
        else
            why = "a PureTD export of an encoder fern does not know";
    }
    if (why == NULL) {
        if (cubeful && mode == OUT_EQUITY)
            n->kind = PURETD_CUBEFUL;
        else if (!cubeful)
            n->kind = mode == OUT_PROBABILITY ? PURETD_DMP
                      : mode == OUT_EQUITY    ? PURETD_CUBELESS
                                              : PURETD_PROB5;
        else
            why = "a PureTD export of a net fern cannot run";
    }
    n->inputs = inputs;
    n->layers = why == NULL ? layers : 0;
    n->activation = act;
    for (int k = 0; why == NULL && k < layers; k++) {
        int32_t w;
        if (!read_i32(f, &w))
            why = "a truncated PureTD export";
        else if (w < 1 || w > PURETD_MAX_WIDTH)
            why = "a PureTD export of a net fern cannot run";
        else
            n->width[k] = w;
    }
    n->width[n->layers] = mode == OUT_PROB5 ? 5 : 1;
    /* Each layer as its export has it, [out][in], then transposed, so that
     * an input's weights are contiguous: the first layer then sums only
     * the inputs that are not zero, and every layer skips the units a relu
     * left at zero. */
    int in = inputs;
    for (int k = 0; why == NULL && k <= n->layers; k++) {
        int out = n->width[k];
        float *rows = malloc((size_t)out * in * sizeof *rows);
        n->weight[k] = malloc((size_t)out * in * sizeof(float));
        n->bias[k] = malloc((size_t)out * sizeof(float));
        if (rows == NULL || n->weight[k] == NULL || n->bias[k] == NULL) {
            log_line(stderr, "out of memory");
            abort();
        }
        if (!read_floats(f, rows, (size_t)out * in) ||
            !read_floats(f, n->bias[k], (size_t)out))
            why = "a truncated PureTD export";
        for (int o = 0; why == NULL && o < out; o++)
            for (int i = 0; i < in; i++)
                n->weight[k][(size_t)i * out + o] = rows[(size_t)o * in + i];
        free(rows);
        in = out;
    }
    if (why == NULL && fgetc(f) != EOF)
        why = "a PureTD export with more weights than its header says";
    fclose(f);
    if (why != NULL) {
        snprintf(err, size, "%s is %s", path, why);
        puretd_free(n);
        return NULL;
    }
    return n;
}

const char *puretd_rules_check(const PuretdNet *n, Rules rules) {
    bool ok = n->kind == PURETD_DMP ? rules == DMP
              : n->kind == PURETD_CUBEFUL
                  ? rules == JACOBY || rules == CUBEFUL
                  : rules == CUBELESS;
    if (ok)
        return NULL;
    return n->kind == PURETD_DMP ? "a PureTD dmp net plays dmp only"
           : n->kind == PURETD_CUBEFUL
               ? "a PureTD cubeful net plays jacoby or cubeful only"
               : "a PureTD cubeless net plays cubeless only";
}

static void thermometer(float *x, int count) {
    x[0] = 1;
    if (count >= 2)
        x[1] = 1;
    if (count >= 3)
        x[2] = 1;
    if (count >= 4)
        x[3] = (float)(count - 3) * 0.5f;
}

/* perspective196, and the cube's columns for a cubeful net: its place from
 * the side of the player on turn, and ica. Points are the mover's, which is
 * how fern holds them already. */
void puretd_encode(const PuretdNet *n, const GameState *s, bool ica,
                   float *x) {
    memset(x, 0, (size_t)n->inputs * sizeof *x);
    int mine = 0, theirs = 0;
    for (int p = 1; p <= 24; p++) {
        int c = s->checkers[p];
        if (c > 0) {
            thermometer(x + 4 * (p - 1), c);
            mine += c;
        } else if (c < 0) {
            thermometer(x + OPP_BLOCK + 4 * (p - 1), -c);
            theirs -= c;
        }
    }
    mine += s->checkers[BAR];
    theirs -= s->checkers[OPP_BAR];
    x[MY_BAR_IN] = (float)s->checkers[BAR] * 0.5f;
    x[OPP_BAR_IN] = (float)-s->checkers[OPP_BAR] * 0.5f;
    x[MY_OFF_IN] = (float)(CHECKERS - mine) / 15.0f;
    x[OPP_OFF_IN] = (float)(CHECKERS - theirs) / 15.0f;
    if (n->kind == PURETD_CUBEFUL) {
        int persp = s->cube == CUBE_CENTERED ? PERSP_CENTERED
                    : s->cube == s->turn     ? PERSP_MINE
                                             : PERSP_THEIRS;
        x[BASE_INPUTS + persp] = 1;
        x[BASE_INPUTS + 3] = ica ? 1.0f : 0.0f;
    }
}

static float activate(int act, float v) {
    switch (act) {
    case ACT_SIGMOID_:
        return 1.0f / (1.0f + expf(-v));
    case ACT_TANH_:
        return tanhf(v);
    case ACT_LEAKY_RELU_:
        return v > 0 ? v : 0.01f * v;
    case ACT_HARDSIGMOID_:
        return v <= -3 ? 0.0f : v >= 3 ? 1.0f : v / 6.0f + 0.5f;
    default:
        return v > 0 ? v : 0.0f;
    }
}

float puretd_value(const PuretdNet *n, const GameState *s, bool ica) {
    float a[PURETD_MAX_WIDTH], b[PURETD_MAX_WIDTH];
    float *in = a, *out = b;
    puretd_encode(n, s, ica, in);
    int width = n->inputs;
    for (int k = 0; k <= n->layers; k++) {
        int w = n->width[k];
        memcpy(out, n->bias[k], (size_t)w * sizeof *out);
        for (int i = 0; i < width; i++) {
            float v = in[i];
            if (v == 0)
                continue;
            const float *row = n->weight[k] + (size_t)i * w;
            for (int o = 0; o < w; o++)
                out[o] += v * row[o];
        }
        if (k < n->layers)
            for (int o = 0; o < w; o++)
                out[o] = activate(n->activation, out[o]);
        float *t = in;
        in = out;
        out = t;
        width = w;
    }
    return puretd_head(n, in);
}

float puretd_head(const PuretdNet *n, const float *in) {
    if (n->kind == PURETD_CUBELESS || n->kind == PURETD_CUBEFUL)
        return in[0];
    if (n->kind == PURETD_DMP)
        return 1.0f / (1.0f + expf(-in[0]));
    /* prob5: the five sigmoids, clamped so that a backgammon is no likelier
     * than a gammon, nor a gammon than the game, then the equity in the
     * order PureTD sums it. */
    float p[5];
    for (int i = 0; i < 5; i++)
        p[i] = 1.0f / (1.0f + expf(-in[i]));
    p[1] = p[1] > p[0] ? p[0] : p[1];
    p[2] = p[2] > p[1] ? p[1] : p[2];
    p[3] = p[3] > 1.0f - p[0] ? 1.0f - p[0] : p[3];
    p[4] = p[4] > p[3] ? p[3] : p[4];
    float e = p[0] * 2.0f;
    e -= p[4];
    e += p[1];
    e += p[2];
    e -= p[3];
    return e - 1.0f;
}

struct PuretdPlayer {
    const PuretdNet *net;
    Rules rules;
};

PuretdPlayer *puretd_player_new(const PuretdNet *n, Rules rules) {
    PuretdPlayer *p = malloc(sizeof *p);
    if (p == NULL) {
        log_line(stderr, "out of memory");
        abort();
    }
    p->net = n;
    p->rules = rules;
    return p;
}

void puretd_player_free(PuretdPlayer *p) {
    free(p);
}

/* Whether the player on turn of s may double, by the cube's place alone,
 * as PureTD has it: it knows no cap on the cube. */
static bool may_offer(const GameState *s) {
    return s->cube == CUBE_CENTERED || s->cube == s->turn;
}

/* The best play: the successor the net values least for the opponent, now
 * on turn there. A play that ends the game scores its result: the
 * opponent's value is minus what it won, or 0 for a dmp net's P(win). */
int puretd_pick(const PuretdNet *net, Rules rules, const Expansion *e,
                int roll) {
    int n = roll_plays(e, roll), best = 0;
    if (n == 1)
        return 0;
    float best_v = 0;
    for (int i = 0; i < n; i++) {
        const GameState *s = roll_state(e, roll, i);
        int won = rules_points(rules, s);
        float v;
        if (won > 0)
            v = net->kind == PURETD_DMP ? 0.0f : (float)-won;
        else
            v = puretd_value(net, s,
                             net->kind == PURETD_CUBEFUL && may_offer(s));
        if (i == 0 || v < best_v) {
            best = i;
            best_v = v;
        }
    }
    return best;
}

/* Twice the doubler's value with the cube turned and in the opponent's
 * hands: what a double that is taken is worth to the player on turn. */
static double double_take(const PuretdNet *n, const GameState *s) {
    GameState turned = *s;
    turned.cube = (int8_t)!s->turn;
    return 2.0 * (double)puretd_value(n, &turned, false);
}

bool puretd_offers(const PuretdNet *n, Rules rules, const GameState *s) {
    if (n->kind != PURETD_CUBEFUL || !may_offer(s))
        return false;
    double hold = (double)puretd_value(n, s, false);
    double dt = double_take(n, s);
    if (dt > 1.0) {
        if (rules == JACOBY && s->cube == CUBE_CENTERED)
            return true;
        return 1.0 >= hold;
    }
    return dt > hold;
}

bool puretd_takes(const PuretdNet *n, const GameState *s) {
    if (n->kind != PURETD_CUBEFUL)
        return true;
    return double_take(n, s) <= 1.0;
}

static int puretd_move(const Game *g, const Expansion *e, int roll,
                       void *ctx) {
    const PuretdPlayer *p = ctx;
    return puretd_pick(p->net, g->rules, e, roll);
}

static bool puretd_offer(const Game *g, void *ctx) {
    const PuretdPlayer *p = ctx;
    return puretd_offers(p->net, g->rules, &g->state);
}

/* The doubler is on turn. */
static bool puretd_take(const Game *g, void *ctx) {
    const PuretdPlayer *p = ctx;
    return puretd_takes(p->net, &g->state);
}

Player puretd_player(PuretdPlayer *p) {
    return (Player){.move = puretd_move, .offer = puretd_offer,
                    .take = puretd_take, .ctx = p};
}
