/* How noisy a TD gradient is, and so what batch it wants (`noise`).
 *
 * A net plays itself as training does, and at each position the update
 * would train, the gradient (T - V(s)) dV/dw is measured with the Bellman
 * target T over all 21 rolls. The sextet's and the sampled roll's targets
 * scatter about T by dice alone, and that scatter is exact from the one
 * full expansion: the sampled roll's variance is the spread of the 21
 * rolls' best values, weighted 1 or 2 of 36, and the sextet's is the
 * spread of its mean over all 720 orders of the faces. Since the dice
 * part of a gradient has mean zero at each position, a backup's gradient
 * variance is the Bellman one's plus E[dice variance * |dV/dw|^2].
 *
 * From those, per weight layer and for the whole net, the simple noise
 * scale of McCandlish et al. (2018), B = tr(Sigma) / |G|^2: G the mean
 * gradient and Sigma the covariance of one sample's. Below about B,
 * doubling a batch nearly doubles what a step can do; above it, little.
 * |G|^2 is corrected for the noise in its own estimate, with the
 * positions of each game kept together, since they are correlated. How
 * correlated is the design effect: the variance of the mean gradient over
 * what as many independent positions would give. A batch of n plies of
 * one game is worth about n / design independent ones, at best.
 *
 * Cube decisions are samples too, trained toward the value of the action
 * as training does; their targets have no dice in them. */
#ifndef FERN_NOISE_H
#define FERN_NOISE_H

#include <stddef.h>
#include <stdint.h>

#include "bearoff.h"
#include "net.h"
#include "stop.h"

enum { NOISE_BACKUPS = 3 }; /* indexed by Backup */

typedef struct {
    const Net *net;
    const Bearoff *bearoff; /* of the net's rules, or NULL */
    int threads;
    uint64_t seed;
    long positions; /* backup samples to take; cube samples come extra */
    const StopFlag *stop;
} NoiseSettings;

/* One weight layer's figures, or the whole net's. */
typedef struct {
    size_t weights;
    double mean_sq;             /* |G|^2, corrected for its estimate's noise */
    double mean_var;            /* that noise: the variance of the mean */
    double trace[NOISE_BACKUPS]; /* tr(Sigma) of one sample, per backup */
} NoiseLayer;

typedef struct {
    long positions, cube, games; /* samples, of them cube decisions */
    double td_sq;                /* mean (T - V)^2 over every sample */
    double dice_sq[NOISE_BACKUPS]; /* mean dice variance of the targets */
    int layers;                  /* weight layers, the output included */
    NoiseLayer layer[NET_MAX_LAYERS + 1];
    NoiseLayer all;
    double design; /* design effect of the positions of one game */
} NoiseResult;

/* Plays and measures. False with err set if cancelled. The result does
 * not depend on the thread count. */
bool noise_measure(const NoiseSettings *set, NoiseResult *r, char *err,
                   size_t size);

/* The Bellman target of an expanded position, given every successor's
 * value, and each backup's dice variance about it (0 for Bellman). */
double noise_dice(const Expansion *e, const float *values,
                  double var[NOISE_BACKUPS]);

#endif
