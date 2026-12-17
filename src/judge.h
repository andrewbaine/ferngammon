/* Judges the choices made in a game, for the quiz after it (docs/quiz.md):
 * what each lost by the net at n-ply. A thread of its own takes them in the
 * order they were made, so that the game goes on while it works. What it
 * finds depends only on the choices, the net, the bearoff database and the
 * depth, never on timing.
 *
 * The plays of a roll are ranked at 0-ply, and above 0-ply those a filter
 * keeps are searched, as score does it, and always the one chosen. Equities
 * are for the side that chooses, with the cube at 1.
 *
 * One thread, the table's, calls these. */
#ifndef FERN_JUDGE_H
#define FERN_JUDGE_H

#include <stdbool.h>

#include "game.h"
#include "net.h"
#include "stop.h"

/* ---- what a choice loses ---- */

/* A double or no double, by search_cube's nd and dt: a double is worth what
 * the opponent's right answer leaves, as score values it. Below 0 if it was
 * right and the other choice is worse. */
double double_loss(float nd, float dt, bool doubles);

/* A take or a drop of that double, by the side that answers it. */
double take_loss(float dt, bool takes);

/* ---- the choices of a game ---- */

typedef enum { CHOICE_PLAY, CHOICE_DOUBLE, CHOICE_TAKE } ChoiceKind;

typedef struct {
    ChoiceKind kind;
    Game g;         /* before the choice; for a take, before the double */
    int side;       /* who chose */
    bool yes;       /* doubled, or took */
    GameState play; /* where the play chosen leads */

    /* The judge's, to be read once judge_wait says it is done. */
    int count;         /* the roll's plays, best first at 0-ply */
    GameState *plays;
    float *values;     /* each one's equity, NAN where not searched */
    int best;          /* the first of the highest the judge found */
    float nd, dt;      /* a cube decision's, as search_cube's */
    double loss;       /* of the choice made, never below 0 */
} Choice;

typedef struct Judge Judge;

Judge *judge_new(void);
void judge_free(Judge *j);

struct Bearoff;

/* What to judge by: the net and the bearoff database, or NULL, and the
 * depth. With net NULL it judges nothing. If any of them is new, every
 * choice is judged again. The thread has stopped using the old net and
 * database when this returns. */
void judge_use(Judge *j, const Net *net, const struct Bearoff *b, int ply);

/* Whether those are what it judges by now. */
bool judge_uses(const Judge *j, const Net *net, const struct Bearoff *b,
                int ply);

/* Adds a choice, of which the fields before the judge's are read. */
void judge_add(Judge *j, const Choice *c);

/* Forgets every choice, dropping any search under way. */
void judge_clear(Judge *j);

int judge_count(const Judge *j);
const Choice *judge_choice(const Judge *j, int i);

typedef enum { JUDGE_DONE, JUDGE_LATE, JUDGE_STOPPED } JudgeWait;

/* Waits until every choice is judged and every play asked for has its
 * value, but no longer than ms milliseconds if ms is not negative, and not
 * once *stop is set. The judging goes on either way. It needs a net. */
JudgeWait judge_wait(Judge *j, int ms, const StopFlag *stop);

/* Has play k of choice i searched, if it has not been. judge_wait must be
 * done before this, and again before the value is read. */
void judge_ask(Judge *j, int i, int k);

#endif
