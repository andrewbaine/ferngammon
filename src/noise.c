#include "noise.h"

#include <math.h>
#include <pthread.h>
#include <stdlib.h>
#include <string.h>

#include "log.h"

/* ---- the dice ---- */

double noise_dice(const Expansion *e, const float *values,
                  double var[NOISE_BACKUPS]) {
    /* Each roll's best value for the player moving. */
    double best[ROLLS];
    for (int r = 0; r < ROLLS; r++) {
        int from = e->roll_start[r], n = roll_plays(e, r);
        float top = -values[e->idx[from]];
        for (int i = 1; i < n; i++) {
            float v = -values[e->idx[from + i]];
            if (v > top)
                top = v;
        }
        best[r] = top;
    }
    double t = 0;
    for (int hi = 1; hi <= 6; hi++)
        for (int lo = 1; lo <= hi; lo++)
            t += (hi == lo ? 1.0 : 2.0) / 36 * best[roll_index(hi, lo)];

    double sampled = 0;
    for (int hi = 1; hi <= 6; hi++)
        for (int lo = 1; lo <= hi; lo++) {
            double d = best[roll_index(hi, lo)] - t;
            sampled += (hi == lo ? 1.0 : 2.0) / 36 * d * d;
        }

    /* The sextet over every order of the faces, which the trainer draws
     * uniformly: Heap's algorithm visits all 720. */
    int faces[6] = {1, 2, 3, 4, 5, 6}, c[6] = {0};
    double sextet = 0;
    int orders = 0;
    for (int i = 0;;) {
        int rolls[6];
        net_sextet_rolls(faces, rolls);
        double m = 0;
        for (int k = 0; k < 6; k++)
            m += best[rolls[k]];
        double d = m / 6 - t;
        sextet += d * d;
        orders++;
        while (i < 6 && c[i] >= i) {
            c[i] = 0;
            i++;
        }
        if (i == 6)
            break;
        int j = i % 2 == 0 ? 0 : c[i];
        int f = faces[j];
        faces[j] = faces[i];
        faces[i] = f;
        c[i]++;
        i = 1;
    }
    var[BACKUP_BELLMAN] = 0;
    var[BACKUP_SEXTET] = sextet / orders;
    var[BACKUP_SAMPLED] = sampled;
    return t;
}

/* ---- one game ---- */

/* What one game adds, folded into the totals in the order of the games. */
typedef struct {
    const NoiseSettings *set;
    long game;     /* which game, for its dice */
    Expansion *e;
    float *values; /* one per successor */
    float *grad;   /* dV/dw of one sample, times about 1 */
    double *sum;   /* the game's summed gradient, c_j */
    size_t end[NET_MAX_LAYERS + 1];
    long samples, cube;
    double td_sq, dice_sq[NOISE_BACKUPS];
    double g_sq[NET_MAX_LAYERS + 1]; /* sum of |g_i|^2 per layer */
    double dice_u[NOISE_BACKUPS][NET_MAX_LAYERS + 1];
    bool stopped;
} Worker;

/* The sample of s trained toward target: its gradient into the game's sum,
 * and its squares by layer. */
static void sample(Worker *w, const GameState *s, double target,
                   const double var[NOISE_BACKUPS]) {
    const Net *n = w->set->net;
    int layers = n->shape.layers;
    memset(w->grad, 0, n->nfloats * sizeof *w->grad);
    /* A target one above V(s) gives the gradient of V itself, times the
     * delta that rounding leaves, which is divided out. */
    float v = net_value(n, s);
    double unit = net_gradient(n, s, v + 1.0f, w->grad);
    double delta = target - v, scale = 1.0 / unit;

    size_t from = 0;
    for (int k = 0; k <= layers; k++) {
        double u = 0;
        for (size_t i = from; i < w->end[k]; i++) {
            double gi = w->grad[i] * scale;
            u += gi * gi;
            w->sum[i] += delta * gi;
        }
        w->g_sq[k] += delta * delta * u;
        for (int b = 0; b < NOISE_BACKUPS; b++)
            w->dice_u[b][k] += var[b] * u;
        from = w->end[k];
    }
    w->samples++;
    w->td_sq += delta * delta;
    for (int b = 0; b < NOISE_BACKUPS; b++)
        w->dice_sq[b] += var[b];
}

static Rng game_rng(uint64_t seed, long game) {
    return rng_seed(seed ^ ((uint64_t)(game + 1) * 0x9E3779B97F4A7C15ULL));
}

/* Plays a game as training does: the cube at 0-ply, toward the value of
 * the action taken, then the ply by the Bellman backup. */
static void play(Worker *w) {
    const NoiseSettings *set = w->set;
    const Net *n = set->net;
    Expansion *e = w->e;
    static const double none[NOISE_BACKUPS] = {0};

    memset(w->sum, 0, n->nfloats * sizeof *w->sum);
    w->samples = w->cube = 0;
    w->td_sq = 0;
    memset(w->dice_sq, 0, sizeof w->dice_sq);
    memset(w->g_sq, 0, sizeof w->g_sq);
    memset(w->dice_u, 0, sizeof w->dice_u);
    w->stopped = false;

    Rng r = game_rng(set->seed, w->game);
    Game g;
    game_new(&g, &r, n->rules);
    for (;;) {
        if (stop_requested(set->stop)) {
            w->stopped = true;
            return;
        }
        if (rules_has_cube(g.rules) && g.state.can_double) {
            float hold, owned, target;
            net_cube_0ply(n, set->bearoff, &g.state, &hold, &owned);
            CubeAction action = cube_action(hold, 2 * owned, &target);
            sample(w, &g.state, target, none);
            w->cube++;
            if (action == CUBE_DROPPED) {
                game_drop(&g);
                return;
            }
            if (action == CUBE_TAKEN)
                game_double(&g);
            else
                g.state.can_double = false;
        }
        expand(&g.state, e);
        net_values(n, e->states, e->nstates, w->values);
        bearoff_values(set->bearoff, e->states, e->nstates, w->values);
        double var[NOISE_BACKUPS];
        double target = noise_dice(e, w->values, var);
        sample(w, &g.state, target, var);

        int roll = roll_index(g.dice[0], g.dice[1]);
        int best = net_best_play(e, w->values, roll);
        if (game_play(&g, &e->states[roll_state_index(e, roll, best)]) > 0)
            return;
        g.dice[0] = rng_die(&r);
        g.dice[1] = rng_die(&r);
    }
}

static void *worker_main(void *arg) {
    play(arg);
    return NULL;
}

/* ---- the totals ---- */

/* aligned_alloc wants a size that is a multiple of the alignment. */
static void *alloc64(size_t size) {
    return aligned_alloc(64, (size + 63) / 64 * 64);
}

typedef struct {
    double *s1, *sm; /* sum of c_j, and of m_j c_j */
    double c_sq[NET_MAX_LAYERS + 1]; /* sum of |c_j|^2 per layer */
    double m_sq;                     /* sum of m_j^2 */
    long games, samples, cube;
    double td_sq, dice_sq[NOISE_BACKUPS];
    double g_sq[NET_MAX_LAYERS + 1];
    double dice_u[NOISE_BACKUPS][NET_MAX_LAYERS + 1];
} Totals;

static void fold(Totals *t, const Worker *w, int layers) {
    double m = (double)w->samples;
    size_t from = 0;
    for (int k = 0; k <= layers; k++) {
        double sq = 0;
        for (size_t i = from; i < w->end[k]; i++) {
            double c = w->sum[i];
            sq += c * c;
            t->s1[i] += c;
            t->sm[i] += m * c;
        }
        t->c_sq[k] += sq;
        t->g_sq[k] += w->g_sq[k];
        for (int b = 0; b < NOISE_BACKUPS; b++)
            t->dice_u[b][k] += w->dice_u[b][k];
        from = w->end[k];
    }
    t->m_sq += m * m;
    t->games++;
    t->samples += w->samples;
    t->cube += w->cube;
    t->td_sq += w->td_sq;
    for (int b = 0; b < NOISE_BACKUPS; b++)
        t->dice_sq[b] += w->dice_sq[b];
}

/* The figures of the weights from..to, layer k's or (k < 0) all of them. */
static void figures(const Totals *t, size_t from, size_t to, int k,
                    int layers, NoiseLayer *out) {
    double n = (double)t->samples, j = (double)t->games;
    double gg = 0, gm = 0;
    for (size_t i = from; i < to; i++) {
        double g = t->s1[i] / n;
        gg += g * g;
        gm += g * t->sm[i];
    }
    double c_sq = 0, g_sq = 0, dice_u[NOISE_BACKUPS] = {0};
    for (int l = 0; l <= layers; l++) {
        if (k >= 0 && l != k)
            continue;
        c_sq += t->c_sq[l];
        g_sq += t->g_sq[l];
        for (int b = 0; b < NOISE_BACKUPS; b++)
            dice_u[b] += t->dice_u[b][l];
    }
    /* The variance of the mean, with each game a cluster of its positions:
     * the ratio estimator's, sum |c_j - m_j G|^2 over n^2, times j/(j-1). */
    double resid = c_sq - 2 * gm + gg * t->m_sq;
    double var = j > 1 ? j / (j - 1) * resid / (n * n) : NAN;
    out->weights = to - from;
    out->mean_var = var;
    out->mean_sq = gg - var;
    double bellman = n > 1 ? (g_sq - n * gg) / (n - 1) : NAN;
    for (int b = 0; b < NOISE_BACKUPS; b++)
        out->trace[b] = bellman + dice_u[b] / n;
}

bool noise_measure(const NoiseSettings *set, NoiseResult *r, char *err,
                   size_t size) {
    const Net *n = set->net;
    int layers = n->shape.layers, threads = set->threads;
    size_t end[NET_MAX_LAYERS + 1];
    net_layer_ends(n, end);

    Totals t;
    memset(&t, 0, sizeof t);
    t.s1 = calloc(n->nfloats, sizeof *t.s1);
    t.sm = calloc(n->nfloats, sizeof *t.sm);
    Worker *w = calloc((size_t)threads, sizeof *w);
    pthread_t *tid = calloc((size_t)threads, sizeof *tid);
    bool ok = t.s1 != NULL && t.sm != NULL && w != NULL && tid != NULL;
    for (int i = 0; ok && i < threads; i++) {
        w[i].set = set;
        memcpy(w[i].end, end, sizeof end);
        w[i].e = expansion_new();
        w[i].values = alloc64(PLAYS_MAX * sizeof(float));
        w[i].grad = alloc64(n->nfloats * sizeof(float));
        w[i].sum = malloc(n->nfloats * sizeof(double));
        ok = w[i].values != NULL && w[i].grad != NULL && w[i].sum != NULL;
    }
    if (!ok)
        snprintf(err, size, "out of memory");

    /* Games in waves of one a thread, folded in their order, so the totals
     * do not depend on how many threads played them. */
    long next = 0;
    /* The noise of the mean is estimated between games, so it takes two. */
    while (ok && (t.samples < set->positions || t.games < 2)) {
        /* Threads that fail to start leave their games to the next wave. */
        int played = 1;
        w[0].game = next;
        for (int i = 1; i < threads; i++) {
            w[i].game = next + i;
            if (pthread_create(&tid[i], NULL, worker_main, &w[i]) != 0)
                break;
            played++;
        }
        play(&w[0]);
        for (int i = 1; i < played; i++)
            pthread_join(tid[i], NULL);
        for (int i = 0; i < played; i++) {
            if (w[i].stopped) {
                snprintf(err, size, "noise stopped by signal");
                ok = false;
                break;
            }
            fold(&t, &w[i], layers);
            next++;
            if (t.samples >= set->positions && t.games >= 2)
                break;
        }
    }
    if (ok) {
        memset(r, 0, sizeof *r);
        r->positions = t.samples;
        r->cube = t.cube;
        r->games = t.games;
        r->layers = layers + 1;
        r->td_sq = t.td_sq / (double)t.samples;
        for (int b = 0; b < NOISE_BACKUPS; b++)
            r->dice_sq[b] = t.dice_sq[b] / (double)t.samples;
        size_t from = 0;
        for (int k = 0; k <= layers; k++) {
            figures(&t, from, end[k], k, layers, &r->layer[k]);
            from = end[k];
        }
        figures(&t, 0, end[layers], -1, layers, &r->all);
        double independent = r->all.trace[BACKUP_BELLMAN] /
                             (double)t.samples;
        r->design = r->all.mean_var / independent;
    }

    for (int i = 0; w != NULL && i < threads; i++) {
        if (w[i].e != NULL)
            expansion_free(w[i].e);
        free(w[i].values);
        free(w[i].grad);
        free(w[i].sum);
    }
    free(w);
    free(tid);
    free(t.s1);
    free(t.sm);
    return ok;
}
