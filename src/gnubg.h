/* GNU Backgammon as a side, through its external player interface.
 *
 * Each side runs a gnubg process of its own, `gnubg -t -q -r`, reading a
 * short script on stdin that sets the evaluation and then serves
 * `external localhost:<port>`. fern connects and sends a FIBS board line
 * per decision; gnubg answers with its move, or double or roll, or take or
 * drop. Nothing of gnubg is linked into fern: it is another program, and
 * any gnubg of 1.07 or later works. A process is started per thread, so a
 * match is spread over threads as with nets.
 *
 * Positions go over as they are, from the side of the player who decides:
 * fern's checkers[0..25] are the FIBS board of the player on turn, with
 * the opponent's checkers negative and the bars at 0 and 25. Money play
 * (match length 9999) serves cubeless, jacoby and cubeful, with the cube
 * off and cubeless move choice for cubeless; dmp is a 1-point match, where
 * gnubg plays to win the game. There are no beavers, and the Crawford rule
 * does not apply. */
#ifndef FERN_GNUBG_H
#define FERN_GNUBG_H

#include <stddef.h>

#include "game.h"

enum { GNUBG_PLIES_MAX = 7 };

typedef struct GnubgPlayer GnubgPlayer;

/* Starts gnubg, the program at path or found on the PATH, evaluating at
 * plies (0..7) under rules, and connects to it. NULL with the reason in err
 * if it cannot. */
GnubgPlayer *gnubg_player_new(const char *path, int plies, Rules rules,
                              char *err, size_t size);

/* Ends the process. */
void gnubg_player_free(GnubgPlayer *p);

/* The side. If gnubg fails mid-game, the side plays on with the first play,
 * never doubles and always takes, so that the game ends, and
 * gnubg_player_error says what went wrong. */
Player gnubg_player(GnubgPlayer *p);

/* NULL, or why gnubg could not answer. */
const char *gnubg_player_error(const GnubgPlayer *p);

#endif
