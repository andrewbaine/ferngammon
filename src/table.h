/* The game at the prompt, played as gnubg plays it: commands such as
 * new game, roll, move, double and take drive one game at a time, the
 * computer answers at once, and every turn is told and drawn the way gnubg
 * tells and draws it. The computer is the loaded net, or without one a random
 * mover that never doubles and always takes. gnubg's player 0 is O, at the
 * top, and player 1 is X; by default the computer is O and X is at the
 * keyboard. With set tutor, a human's choice that loses as much as a
 * threshold by the net is told as soon as it is made. With set quiz, those
 * that lost as much as a threshold are offered as a quiz when the game ends
 * (docs/quiz.md): a thread of the table's judges them as the game goes. */
#ifndef FERN_TABLE_H
#define FERN_TABLE_H

#include <signal.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

#include "game.h"
#include "net.h"

typedef struct Table Table;

/* What table_command returns for a command that is not the table's. */
extern const char TABLE_UNKNOWN[];

/* A table with no game in progress that draws to out, in colour if colour
 * is set. The computer stops between turns once *stop is set. human is the
 * name X starts with. */
Table *table_new(FILE *out, bool colour, const StopFlag *stop,
                 const char *human);
void table_free(Table *t);

/* Starts the dice and the random mover's choices again from seed. */
void table_seed(Table *t, uint64_t seed);

/* The net the computer plays and hint uses, or NULL for the random mover.
 * The net must stay alive and unchanged until the next call: the quiz's
 * thread may be reading it. */
void table_use_net(Table *t, const Net *net);

struct Bearoff;

/* A bearoff database for the computer and hint, or NULL for none. Its
 * exact values replace the net's in the races it covers, when it is of the
 * game's rules. It must stay alive until the next call. */
void table_use_bearoff(Table *t, const struct Bearoff *b);

/* The rules of the game in progress into *rules; false if there is none. */
bool table_game_rules(const Table *t, Rules *rules);

/* new game, or with session also a new session, which clears the score: the
 * opening roll, then whatever the computer does before a human must act. A
 * game in progress is abandoned. */
void table_new_game(Table *t, Rules rules, bool session);

/* Turns the quiz on at its default threshold, 0.02, unless set quiz has
 * chosen one or turned it off: for a person, not a script, whose next game
 * an offer would hold back. */
void table_quiz_default(Table *t);

/* Runs a command of the game, given as words: roll, move or a bare play,
 * double, take, drop and their synonyms, play, hint, end game, the quiz's
 * quiz, give up and end quiz, and the table's set and show subcommands,
 * those of the tutor and the quiz among them. Returns NULL, a message for a
 * command refused, or TABLE_UNKNOWN for anything else. */
const char *table_command(Table *t, char **words, int n);

/* Called with each board the table would draw, in place of the text: s is
 * the position from the side on roll, and game says whether it is the
 * game's, with its names, score, dice and cube, or a bare position. */
typedef void (*TableBoard)(void *ctx, const Table *t, const GameState *s,
                           bool game);

/* Boards go to board instead of out, or to out again if board is NULL. */
void table_on_board(Table *t, TableBoard board, void *ctx);

/* Called about every 50 ms once a command has waited a second for the quiz's
 * judging, with what it waits for, in words. Returns false to end the wait,
 * as Ctrl-C does at the terminal. It may ask for the prompt and the board,
 * but must not run a command. */
typedef bool (*TableWait)(void *ctx, const char *what);

/* Long waits are told to wait too, or only to out again if wait is NULL. */
void table_on_wait(Table *t, TableWait wait, void *ctx);

/* A board as one JSON object, for a page to draw: s and game as for a
 * TableBoard, or with s NULL the game in progress, or the last one, or the
 * start position before any. Players are gnubg's numbers, 0 for O and 1 for
 * X, and the checkers are from X's side, as state.h has them for the player
 * on turn. A game's board has its gnubg Match ID, as drawn. A question of
 * the quiz is a game's board with "quiz" added, which holds its words.
 * Returns the length, as snprintf. */
int table_json(const Table *t, const GameState *s, bool game, char *out,
               size_t size);

/* The quiz's questions as one JSON object, for a page to list, or null when
 * there is no list: none is offered, or a new game, net, database, depth or
 * threshold has made it stale. It has "asking", the question asked, from
 * 1, or 0; "threshold"; and "questions", each with its position drawn as a
 * board is ("turn", "phase", "acting", "checkers", "dice", "cube",
 * "owner"), its "kind" (play, double or take), "who" chose, what was
 * "played" and its "loss", the "answer" so far (open, passed or given up)
 * and its "misses". A pass adds what passed, "now", and its "nowloss";
 * once answered, "best" is the best choice. The best is left out until
 * then, so that the list does not give the answer away. Returns the
 * length, as snprintf. */
int table_quiz_json(const Table *t, char *out, size_t size);

/* The prompt, as gnubg's: the name of the side to act in parentheses, or
 * "(No game)". */
void table_prompt(const Table *t, char *buf, size_t size);

#endif
