/* The turn loop: opening roll, cube actions, alternating plays, scoring. */
#ifndef FERN_GAME_H
#define FERN_GAME_H

#include "expand.h"
#include "rng.h"
#include "state.h"
#include "stop.h"

/* What a game is worth. Equities are always for the player on turn with the
 * cube at 1; the cube's level only scales the final score. */
typedef enum {
    CUBELESS, /* no cube; gammons and backgammons count */
    DMP,      /* double match point: no cube, every win is 1 point */
    JACOBY,   /* money play; gammons count only once the cube is turned */
    CUBEFUL   /* money play; gammons always count. No beavers. */
} Rules;

const char *rules_name(Rules rules);
bool rules_has_cube(Rules rules);

/* Where the rules stand in the curriculum dmp, cubeless, cubeful, jacoby,
 * each adding to what the one before must learn: 0 to 3. A run may start
 * from a net trained at an earlier stage. */
int rules_stage(Rules rules);

/* What the move that produced s won, before the cube: 0 if the game goes on. */
int rules_points(Rules rules, const GameState *s);

typedef struct {
    Rules rules;
    GameState state;
    int dice[2];
    int plies;
    int winner; /* -1 until the game ends */
    int points; /* what the winner won, cube included */
} Game;

/* A side. Only move is required: with offer NULL the side never doubles, and
 * with take NULL it always takes. */
typedef struct {
    /* Picks one of the roll's plays and returns its position in the roll. */
    int (*move)(const Game *g, const Expansion *e, int roll, void *ctx);
    /* Asked only when the rules and the cube allow a double. */
    bool (*offer)(const Game *g, void *ctx);
    /* Asked when the other side has doubled. */
    bool (*take)(const Game *g, void *ctx);
    void *ctx;
} Player;

/* Sets up the start position and makes the opening roll: each side throws one
 * die, doubles are rethrown, and the higher die moves first using both. */
void game_new(Game *g, Rng *r, Rules rules);

/* Moves to the successor next. Returns the points won if that ended the game,
 * otherwise 0. */
int game_play(Game *g, const GameState *next);

/* The player on turn doubles and is taken. */
void game_double(Game *g);

/* The player on turn doubles and is refused: they win the cube's value. */
int game_drop(Game *g);

/* What resigning kind, 1 to 3 for a single game, a gammon or a backgammon,
 * is worth under the rules as the game stands, before the cube: what that
 * win at the end would score (rules_points). */
int rules_resign_points(Rules rules, const GameState *s, int kind);

/* side resigns kind and the other accepts. Returns the points won. */
int game_resign(Game *g, int side, int kind);

/* Plays g to the end and returns the points won. e is scratch space. */
int game_run(Game *g, Rng *r, const Player players[2], Expansion *e);

/* As game_run, but returns 0 without declaring a winner if cancelled
 * between plies. */
int game_run_stop(Game *g, Rng *r, const Player players[2], Expansion *e,
                  const StopFlag *stop);

/* Called before each roll is played, with the cube settled for the turn
 * and g->dice the roll; g->plies is 0 on the opening roll. */
typedef void GameWatch(const Game *g, void *ctx);

/* As game_run_stop, calling watch (which may be NULL) before each roll. */
int game_run_watch(Game *g, Rng *r, const Player players[2], Expansion *e,
                   const StopFlag *stop, GameWatch *watch, void *ctx);

#endif
