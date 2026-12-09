#include "game.h"

const char *rules_name(Rules rules) {
    static const char *const names[] = {"cubeless", "dmp", "jacoby", "cubeful"};
    return names[rules];
}

bool rules_has_cube(Rules rules) {
    return rules == JACOBY || rules == CUBEFUL;
}

int rules_stage(Rules rules) {
    static const int stage[] = {[DMP] = 0, [CUBELESS] = 1, [CUBEFUL] = 2,
                                [JACOBY] = 3};
    return stage[rules];
}

int rules_points(Rules rules, const GameState *s) {
    int points = state_win_value(s);
    bool single = rules == DMP || (rules == JACOBY && s->cube == CUBE_CENTERED);
    return single && points > 0 ? 1 : points;
}

void game_new(Game *g, Rng *r, Rules rules) {
    int a, b;
    do {
        a = rng_die(r);
        b = rng_die(r);
    } while (a == b);

    *g = (Game){.rules = rules,
                .state = state_start(a > b ? P1 : P2),
                .dice = {a, b},
                .winner = -1};
}

int game_play(Game *g, const GameState *next) {
    g->state = *next;
    g->plies++;

    int points = rules_points(g->rules, &g->state) << g->state.cube_turns;
    if (points > 0) {
        g->winner = !g->state.turn;
        g->points = points;
    }
    return points;
}

void game_double(Game *g) {
    g->state = state_double(&g->state);
}

int game_drop(Game *g) {
    g->winner = g->state.turn;
    g->points = 1 << g->state.cube_turns;
    return g->points;
}

int rules_resign_points(Rules rules, const GameState *s, int kind) {
    bool single = rules == DMP || (rules == JACOBY && s->cube == CUBE_CENTERED);
    return single ? 1 : kind;
}

int game_resign(Game *g, int side, int kind) {
    g->winner = !side;
    g->points = rules_resign_points(g->rules, &g->state, kind)
                << g->state.cube_turns;
    return g->points;
}

int game_run(Game *g, Rng *r, const Player players[2], Expansion *e) {
    return game_run_stop(g, r, players, e, NULL);
}

int game_run_stop(Game *g, Rng *r, const Player players[2], Expansion *e,
                  const StopFlag *stop) {
    return game_run_watch(g, r, players, e, stop, NULL, NULL);
}

int game_run_watch(Game *g, Rng *r, const Player players[2], Expansion *e,
                   const StopFlag *stop, GameWatch *watch, void *ctx) {
    while (!stop_requested(stop)) {
        int turn = g->state.turn;
        const Player *p = &players[turn], *opp = &players[!turn];

        if (rules_has_cube(g->rules) && g->state.can_double && p->offer != NULL &&
            p->offer(g, p->ctx)) {
            if (opp->take != NULL && !opp->take(g, opp->ctx))
                return game_drop(g);
            game_double(g);
        }

        if (watch != NULL)
            watch(g, ctx);
        int roll = roll_index(g->dice[0], g->dice[1]);
        expand_roll(&g->state, roll, e);

        int i = p->move(g, e, roll, p->ctx);
        int points = game_play(g, roll_state(e, roll, i));
        if (points > 0)
            return points;

        g->dice[0] = rng_die(r);
        g->dice[1] = rng_die(r);
    }
    return 0;
}
