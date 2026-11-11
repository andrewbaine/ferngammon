/* A game in the terminal: X at the keyboard against O, which is a net or,
 * without one, a random mover that never doubles and always takes. */
#ifndef FERN_TUI_H
#define FERN_TUI_H

#include <stdio.h>

#include "game.h"
#include "rng.h"

/* Plays one game under rules, X against O, reading X's plays and cube actions
 * from in and drawing to out. O is the player given, or with move NULL the
 * random mover. When out is a terminal, the board is redrawn in
 * place and in colour; otherwise each screen is printed after the last, which
 * is what scripts and tests want. Returns the points won, or 0 if the game
 * was abandoned with q, end of input or an interrupt. */
int tui_play(Rules rules, Rng *r, const Player *o, FILE *in, FILE *out);

#endif
