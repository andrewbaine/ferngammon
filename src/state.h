/* The complete state of a backgammon game at a decision, in 32 aligned bytes.
 *
 * checkers is always from the side of the player on turn. checkers[i] > 0
 * means i of that player's checkers, checkers[i] < 0 the opponent's. The player
 * on turn travels from high indices to low:
 *
 *   checkers[25]     bar of the player on turn (>= 0)
 *   checkers[1..24]  points, numbered from that player's side (1 = their ace)
 *   checkers[0]      opponent's bar (<= 0)
 *
 * With the bars at the two ends, entering is an ordinary move from 25 and
 * bearing off is any move that lands at or below 0. Checkers borne off are not
 * stored; they are whatever is missing from 15.
 *
 * turn and cube are absolute, not relative to the player on turn. There is no
 * implicit padding, so memcmp is state equality as long as reserved stays
 * zero. Heap copies need aligned_alloc(32, ...). */
#ifndef FERN_STATE_H
#define FERN_STATE_H

#include <assert.h>
#include <stdalign.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>

enum { OPP_BAR = 0, BAR = 25, CHECKERS = 15, HOME = 6 };

enum { P1 = 0, P2 = 1 };

/* Who holds the cube. The two owners share their values with the sides, so
 * cube == turn means the player on turn owns it. */
enum { CUBE_P1 = P1, CUBE_P2 = P2, CUBE_CENTERED = 2 };

/* The cube stops at 4096, as in gnubg: beyond that nobody may double. */
enum { CUBE_TURNS_MAX = 12 };

typedef struct {
    alignas(32) int8_t checkers[26];
    int8_t turn;
    int8_t cube;
    bool can_double;    /* the player on turn may double before rolling */
    uint8_t cube_turns; /* the cube stands at 1 << cube_turns */
    uint8_t reserved[2];
} GameState;

static_assert(sizeof(GameState) == 32, "GameState must be 32 bytes");
static_assert(alignof(GameState) == 32, "GameState must be 32-byte aligned");

#define STATE_ID_LEN 14 /* characters, excluding the terminator */

/* The start position, before the opening roll, with this player to move. The
 * opening roll is already thrown when they move, so no double is available. */
GameState state_start(int turn);

/* True if s is the opening position: state_start's, to the byte. No later
 * position is, since state_next gives a centred cube a double. Training
 * neither evaluates nor trains it: its roll is already thrown and never a
 * double, so its value before the roll is one the game never uses. */
bool state_is_opening(const GameState *s);

/* The same position with the turn handed over: the checkers are seen from the
 * other side, and can_double is reset for the new player. This is a pass, and
 * also how to look at a state from the opponent's side. */
GameState state_next(const GameState *s);

bool state_equal(const GameState *a, const GameState *b);

/* After the player on turn doubles and is taken: the opponent owns the cube
 * at twice the value, and the doubler is still to roll. */
GameState state_double(const GameState *s);

/* Structurally sound: fields are in range, the bars have the right signs, and
 * each side has at most 15 checkers on the board. */
bool state_valid(const GameState *s);

/* The pip count and checkers on the board of the player on turn. */
int state_pips(const GameState *s);
int state_checkers(const GameState *s);

/* 0 if the game is still going. Otherwise the player who just moved has borne
 * off their last checker and this is the value of their win before the cube:
 * 1 single, 2 gammon, 3 backgammon. */
int state_win_value(const GameState *s);

/* gnubg-compatible position ID. IDs hold only the checkers: state_to_id
 * ignores the rest, and state_from_id gives P1 on turn with a centered cube
 * and a double available. out must hold STATE_ID_LEN + 1 bytes. state_from_id
 * returns false on a malformed ID. */
void state_to_id(const GameState *s, char *out);
bool state_from_id(const char *id, GameState *s);

#endif
