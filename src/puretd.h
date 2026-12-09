/* PureTD's nets as a side, to measure fern against another engine trained
 * by self-play alone (github.com/alexstrehl/puretd, MIT).
 *
 * A net is read from PureTD's flat export, BGNV format 2 (or the legacy
 * BGNN, format 1), as its export_weights.py writes it, or as
 * tools/puretd-export.py writes it without torch. The header names the
 * encoder, the layer sizes, one activation for every hidden layer and the
 * output: a sigmoid P(win) (dmp), a linear cubeless equity, five sigmoid
 * probabilities (prob5), or, after the cubeful encoder, a linear equity per
 * unit of the cube. Weights follow as float32 [out][in] rows and a bias per
 * layer.
 *
 * The encoding is PureTD's perspective196: per point of the player on
 * turn, numbered from their side, a thermometer of their checkers (n >= 1,
 * n >= 2, n >= 3, (n - 3) / 2) at 4 * (point - 1), the opponent's at 98 +
 * 4 * (point - 1), then each side's bar / 2 and borne-off / 15. The cubeful
 * encoder adds the cube's place from the side of the player on turn,
 * centered, theirs or the opponent's, one-hot, and whether this is a cube
 * decision.
 *
 * Decisions are PureTD's own at 0-ply (its c_api/puretd.c): the play whose
 * successor the net values least for the opponent, game-ending plays
 * scored by their result; a double when 2 V(cube turned) beats V(holding),
 * or when the opponent would pass and holding is worth no more than a
 * point, and under Jacoby always when they would pass a centered cube; a
 * take when 2 V(cube turned) is at most 1. Ties may break differently,
 * since fern lists the plays in another order and sums in another order. */
#ifndef FERN_PURETD_H
#define FERN_PURETD_H

#include <stddef.h>

#include "game.h"

enum { PURETD_MAX_LAYERS = 16, PURETD_MAX_WIDTH = 4096 };

/* What a net computes, from its encoder and output. */
typedef enum {
    PURETD_DMP,      /* sigmoid P(win) */
    PURETD_CUBELESS, /* linear cubeless equity */
    PURETD_PROB5,    /* five probabilities, cubeless equity */
    PURETD_CUBEFUL   /* linear equity per unit of the cube */
} PuretdKind;

typedef struct PuretdNet {
    PuretdKind kind;
    int inputs; /* 196, or 200 with the cube */
    int layers; /* hidden */
    int width[PURETD_MAX_LAYERS + 1]; /* the hidden layers, then the output */
    int activation; /* PureTD's: relu, sigmoid, tanh, leaky relu, hardsigmoid */
    float *weight[PURETD_MAX_LAYERS + 1]; /* [in][out], transposed on load */
    float *bias[PURETD_MAX_LAYERS + 1];
} PuretdNet;

/* Reads an export. NULL with the reason in err if it cannot. */
PuretdNet *puretd_load(const char *path, char *err, size_t size);
void puretd_free(PuretdNet *n);

const char *puretd_kind_name(PuretdKind k);

/* NULL if the net plays under rules, else why not: dmp nets play dmp,
 * cubeless and prob5 nets cubeless, and cubeful nets jacoby or cubeful. */
const char *puretd_rules_check(const PuretdNet *n, Rules rules);

/* The net's value of s for the player on turn, per unit of the cube: a
 * probability for dmp nets, an equity for the rest. ica is the cubeful
 * encoder's cube decision input; other nets ignore it. */
float puretd_value(const PuretdNet *n, const GameState *s, bool ica);

/* The pieces of puretd_value, for an evaluator of its own (net.c's,
 * batched): the inputs of s, n->inputs of them, and the value from the
 * output layer's sums, before any activation, n->width[n->layers] of
 * them. */
void puretd_encode(const PuretdNet *n, const GameState *s, bool ica,
                   float *x);
float puretd_head(const PuretdNet *n, const float *out);

/* PureTD's choices at 0-ply, as its side makes them, for scoring it on a
 * benchmark as well as for play. puretd_pick returns the position in the
 * roll of its play from the expanded state; puretd_offers is whether the
 * player on turn of s doubles, and puretd_takes whether the opponent takes
 * that double, s still having the doubler on turn. */
int puretd_pick(const PuretdNet *n, Rules rules, const Expansion *e,
                int roll);
bool puretd_offers(const PuretdNet *n, Rules rules, const GameState *s);
bool puretd_takes(const PuretdNet *n, const GameState *s);

/* A side of one thread. */
typedef struct PuretdPlayer PuretdPlayer;

PuretdPlayer *puretd_player_new(const PuretdNet *n, Rules rules);
void puretd_player_free(PuretdPlayer *p);
Player puretd_player(PuretdPlayer *p);

#endif
