#include "state.h"

#include <string.h>

static const char BASE64[] =
    "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

enum { KEY_BYTES = 10, KEY_BITS = 80, WINNER_HOME = BAR - HOME };

GameState state_start(int turn) {
    return (GameState){
        .checkers = {[24] = 2, [13] = 5, [8] = 3, [6] = 5,
                     [19] = -5, [17] = -3, [12] = -5, [1] = -2},
        .turn = (int8_t)turn,
        .cube = CUBE_CENTERED,
    };
}

GameState state_next(const GameState *s) {
    GameState r = *s;
    for (int i = 0; i <= BAR; i++)
        r.checkers[i] = (int8_t)-s->checkers[BAR - i];
    r.turn = (int8_t)!s->turn;
    r.can_double = (r.cube == CUBE_CENTERED || r.cube == r.turn) &&
                   r.cube_turns < CUBE_TURNS_MAX;
    return r;
}

GameState state_double(const GameState *s) {
    GameState r = *s;
    r.cube = (int8_t)!s->turn;
    r.can_double = false;
    r.cube_turns++;
    return r;
}

bool state_equal(const GameState *a, const GameState *b) {
    return memcmp(a, b, sizeof *a) == 0;
}

int state_checkers(const GameState *s) {
    int n = 0;
    for (int i = 1; i <= BAR; i++)
        if (s->checkers[i] > 0)
            n += s->checkers[i];
    return n;
}

int state_pips(const GameState *s) {
    int n = 0;
    for (int i = 1; i <= BAR; i++)
        if (s->checkers[i] > 0)
            n += i * s->checkers[i];
    return n;
}

bool state_valid(const GameState *s) {
    GameState opp = state_next(s);
    return (s->turn == P1 || s->turn == P2) && s->cube >= CUBE_P1 &&
           s->cube <= CUBE_CENTERED && s->checkers[BAR] >= 0 &&
           s->checkers[OPP_BAR] <= 0 && state_checkers(s) <= CHECKERS &&
           state_checkers(&opp) <= CHECKERS;
}

int state_win_value(const GameState *s) {
    for (int i = OPP_BAR; i < BAR; i++)
        if (s->checkers[i] < 0)
            return 0;

    /* The opponent is off, so the player on turn is the loser. */
    if (state_checkers(s) < CHECKERS)
        return 1;

    /* They have borne off nothing; a backgammon needs one of their checkers
     * on the bar or in the winner's home. */
    for (int i = WINNER_HOME; i <= BAR; i++)
        if (s->checkers[i] > 0)
            return 3;
    return 2;
}

/* The ID packs both sides as unary runs, opponent first: for each of that
 * side's points from ace to bar, one 1 bit per checker and then a 0. Bits fill
 * each key byte from the low end. The 80-bit key is then plain base64. */
void state_to_id(const GameState *s, char *out) {
    uint8_t key[KEY_BYTES] = {0};
    int bit = 0;

    for (int side = 0; side < 2; side++) {
        for (int i = 1; i <= BAR; i++) {
            int n = side == 0 ? -s->checkers[BAR - i] : s->checkers[i];
            for (; n > 0; n--, bit++)
                key[bit / 8] |= (uint8_t)(1u << (bit % 8));
            bit++;
        }
    }

    for (int i = 0; i < STATE_ID_LEN; i++) {
        int v = 0;
        for (int j = 0; j < 6; j++) {
            int pos = i * 6 + j;
            int on = pos < KEY_BITS ? (key[pos / 8] >> (7 - pos % 8)) & 1 : 0;
            v = v * 2 + on;
        }
        out[i] = BASE64[v];
    }
    out[STATE_ID_LEN] = '\0';
}

bool state_from_id(const char *id, GameState *s) {
    if (strlen(id) != STATE_ID_LEN)
        return false;

    uint8_t key[KEY_BYTES] = {0};
    for (int i = 0; i < STATE_ID_LEN; i++) {
        const char *c = strchr(BASE64, id[i]);
        if (c == NULL)
            return false;
        int v = (int)(c - BASE64);
        for (int j = 0; j < 6; j++) {
            int pos = i * 6 + j;
            if (pos < KEY_BITS && (v >> (5 - j)) & 1)
                key[pos / 8] |= (uint8_t)(1u << (7 - pos % 8));
        }
    }

    /* counts[0] is the opponent, in the opponent's own numbering. */
    int8_t counts[2][BAR + 1] = {{0}};
    int side = 0, i = 1;
    for (int bit = 0; bit < KEY_BITS && side < 2; bit++) {
        if ((key[bit / 8] >> (bit % 8)) & 1) {
            if (++counts[side][i] > CHECKERS)
                return false;
        } else if (++i > BAR) {
            side++;
            i = 1;
        }
    }

    GameState r = {.turn = P1, .cube = CUBE_CENTERED, .can_double = true};
    for (int p = 0; p <= BAR; p++) {
        int mine = counts[1][p], theirs = counts[0][BAR - p];
        if (mine != 0 && theirs != 0)
            return false; /* both sides on one point */
        r.checkers[p] = (int8_t)(mine - theirs);
    }

    *s = r;
    return state_valid(s);
}

static void print_row(const GameState *s, int point, int height, FILE *f) {
    int n = s->checkers[point];
    int abs = n < 0 ? -n : n;
    char c = n > 0 ? 'X' : 'O';

    if (abs < height)
        fprintf(f, height == 1 ? "  ." : "   ");
    else if (height == 5 && abs > 5)
        fprintf(f, "%3d", abs);
    else
        fprintf(f, "  %c", c);
}

void state_print(const GameState *s, FILE *f) {
    GameState opp = state_next(s);
    enum { ROWS = 5 };

    fprintf(f, " 13 14 15 16 17 18   19 20 21 22 23 24\n");
    for (int h = 1; h <= ROWS; h++) {
        for (int p = 13; p <= 24; p++) {
            print_row(s, p, h, f);
            if (p == 18)
                fprintf(f, "  ");
        }
        fprintf(f, "\n");
    }
    fprintf(f, "\n");
    for (int h = ROWS; h >= 1; h--) {
        for (int p = 12; p >= 1; p--) {
            print_row(s, p, h, f);
            if (p == 7)
                fprintf(f, "  ");
        }
        fprintf(f, "\n");
    }
    fprintf(f, " 12 11 10  9  8  7    6  5  4  3  2  1\n");
    fprintf(f, " X: bar %d  off %2d  pips %3d\n", s->checkers[BAR],
            CHECKERS - state_checkers(s), state_pips(s));
    fprintf(f, " O: bar %d  off %2d  pips %3d\n", opp.checkers[BAR],
            CHECKERS - state_checkers(&opp), state_pips(&opp));
}
