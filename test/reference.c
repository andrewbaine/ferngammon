#include "reference.h"

#include <stdio.h>
#include <string.h>

typedef struct {
    MoveList *list;
    int dice[STEPS_MAX];
    int ndice;
    int best; /* rank of the plays currently in list */
    Step steps[STEPS_MAX];
} Search;

/* The highest point holding one of the mover's checkers, 0 if there is none. */
static int back_checker(const GameState *s) {
    for (int i = BAR; i >= 1; i--)
        if (s->checkers[i] > 0)
            return i;
    return 0;
}

static bool can_step(const GameState *s, int src, int die, int back) {
    int dst = src - die;
    if (dst > 0)
        return s->checkers[dst] >= -1;
    /* Bearing off: everyone home, and a die larger than the point only works
     * on the rearmost checker. */
    return back <= HOME && (dst == 0 || src == back);
}

/* Steps stay on the mover's side; the turn changes when the play is done. */
static GameState apply_step(const GameState *s, int src, int die, Step *step) {
    GameState r = *s;
    int dst = src - die;

    r.checkers[src]--;
    step->src = (int8_t)src;
    step->dst = (int8_t)(dst > 0 ? dst : 0);
    step->hit = dst > 0 && r.checkers[dst] == -1;

    if (step->hit) {
        r.checkers[dst] = 1;
        r.checkers[OPP_BAR]--;
    } else if (dst > 0) {
        r.checkers[dst]++;
    }
    return r;
}

/* The rules demand as many dice as possible and, when only one of two dice
 * can be played, the larger one. Ranking by dice used, then pips, says both:
 * plays below the best rank are illegal. */
static void record(Search *q, const GameState *s, int nsteps) {
    int pips = 0;
    for (int i = 0; i < nsteps; i++)
        pips += q->dice[i];

    int rank = nsteps * 100 + pips;
    if (rank < q->best)
        return;
    if (rank > q->best) {
        q->best = rank;
        q->list->n = 0;
    }

    /* Two orders of a non-double can meet at one position. Doubles cannot,
     * as they only ever step in one order (see search). */
    MoveList *list = q->list;
    GameState after = state_next(s);
    if (q->dice[0] != q->dice[1])
        for (int i = 0; i < list->n; i++)
            if (state_equal(&list->moves[i].after, &after))
                return;

    Move *m = &list->moves[list->n++];
    m->after = after;
    m->nsteps = (int8_t)nsteps;
    memcpy(m->steps, q->steps, sizeof(Step) * (size_t)nsteps);
}

/* Doubles step from rearmost to foremost: any legal play can be reordered that
 * way, since landing spots do not depend on order and moving back checkers
 * first only ever helps bearing off. So each distinct play is seen once,
 * rather than up to 4! times. */
static void search(Search *q, const GameState *s, int depth, int top) {
    if (depth == q->ndice) {
        record(q, s, depth);
        return;
    }

    int die = q->dice[depth];
    int back = back_checker(s);
    int lowest = back == BAR ? BAR : 1; /* the bar must be cleared first */
    bool doubles = q->dice[0] == q->dice[1];
    bool moved = false;

    for (int src = back < top ? back : top; src >= lowest; src--) {
        if (s->checkers[src] > 0 && can_step(s, src, die, back)) {
            GameState next = apply_step(s, src, die, &q->steps[depth]);
            search(q, &next, depth + 1, doubles ? src : BAR);
            moved = true;
        }
    }

    if (!moved && depth > 0)
        record(q, s, depth);
}

int movegen(const GameState *s, int d1, int d2, MoveList *list) {
    int hi = d1 > d2 ? d1 : d2;
    int lo = d1 > d2 ? d2 : d1;
    Search q = {.list = list, .dice = {hi, lo}, .ndice = 2};

    list->n = 0;
    if (hi == lo) {
        q.dice[2] = q.dice[3] = hi;
        q.ndice = STEPS_MAX;
        search(&q, s, 0, BAR);
    } else {
        search(&q, s, 0, BAR);
        q.dice[0] = lo;
        q.dice[1] = hi;
        search(&q, s, 0, BAR);
    }
    return list->n;
}

void move_format(const Move *m, char *buf, size_t size) {
    size_t used = 0;
    buf[0] = '\0';
    for (int i = 0; i < m->nsteps && used < size; i++) {
        const Step *st = &m->steps[i];
        char src[12], dst[12]; /* room for any int, which gcc checks */

        if (st->src == BAR)
            snprintf(src, sizeof src, "bar");
        else
            snprintf(src, sizeof src, "%d", st->src);
        if (st->dst == 0)
            snprintf(dst, sizeof dst, "off");
        else
            snprintf(dst, sizeof dst, "%d", st->dst);

        int w = snprintf(buf + used, size - used, "%s%s/%s%s",
                         i > 0 ? " " : "", src, dst, st->hit ? "*" : "");
        if (w < 0)
            return;
        used += (size_t)w;
    }
}
