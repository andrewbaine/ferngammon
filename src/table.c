/* The board is drawn as gnubg draws it, always the same way up: X, gnubg's
 * player 1, at the bottom with its home on the right, and O, player 0, at the
 * top. Only the point numbers change, to those of the player on roll. The
 * messages are gnubg's, word for word, so that a session reads like one. */
#define _POSIX_C_SOURCE 200809L
#include "table.h"

#include <errno.h>
#include <limits.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "bearoff.h"
#include "expand.h"
#include "judge.h"
#include "rng.h"
#include "search.h"
#include "state.h"

const char TABLE_UNKNOWN[] = "unknown command";

static const char NO_GAME_MSG[] =
    "No game in progress (type `new game' to start one).";
static const char WHICH_MOVE[] =
    "You must specify a move (type `help move' for instructions).";
static const char ILLEGAL_MOVE[] = "Illegal or unparsable move.";
static const char IN_QUIZ[] =
    "You are in the quiz: answer, `give up' or `end quiz'.";
static const char NOT_ASKING[] = "You are not in the quiz.";
static const char COMPUTER_TURN[] =
    "It is the computer's turn -- type `play' to force it to move immediately.";

/* A question of the quiz as the browser lists it, kept by the table from
 * when the errors are listed, so that the list is read without the judge,
 * whose search may be changing a choice's values. */
typedef enum { ANSWER_OPEN, ANSWER_PASSED, ANSWER_GIVEN_UP } Answer;

typedef struct {
    Game g;           /* the position asked, with its dice */
    ChoiceKind kind;
    int side;         /* who chose */
    char played[64];  /* what was chosen in the game */
    long lost;        /* what it lost, in thousandths */
    Answer answer;
    int misses;
    char now[64];     /* the answer that passed */
    long now_lost;
    char best[64];    /* once answered */
} Question;

typedef enum {
    NO_GAME,
    ON_ROLL, /* the side on roll may double before rolling */
    DOUBLED, /* the side on roll has doubled; the other must answer */
    ROLLED   /* the dice are thrown; the side on roll must move */
} Phase;

struct Table {
    FILE *out;
    bool colour;
    const StopFlag *stop;
    Phase phase;
    Game g;            /* while DOUBLED, the state from before the double */
    bool end;          /* end game: the computer plays both sides */
    char name[2][32];  /* by side: P1 is X, gnubg's player 1 */
    bool human[2];
    int score[2];      /* of the session, by side */
    int games;
    Rng dice, pick;    /* the dice, and the random mover's choices */
    const Net *net;
    const Bearoff *bearoff;
    NetPlayer *np;
    Expansion *e;
    TableBoard board;  /* boards go here instead of out, when set */
    void *board_ctx;
    TableWait wait;    /* told of a long wait, when set, and may end it */
    void *wait_ctx;
    double tutor;      /* tell of a human's choice losing this much; <0 off */
    double quiz;       /* the quiz asks of a choice losing this much; <0 off */
    int quiz_ply;      /* the depth it judges at */
    bool quiz_chosen;  /* set quiz has said, so a person's default is not
                          taken */
    Judge *judge;      /* the human's choices in the game */
    bool hold;         /* the quiz was offered: no new game until asked */
    int asking;        /* the question, from 1, or 0 when not in the quiz.
                          While it is asked, g and phase are its position, so
                          that it is drawn and shown as a game's is */
    int *errors;       /* the choices the quiz asks about, as judge has them */
    Question *questions; /* the same, as the browser lists them */
    int nerrors;       /* 0 once the list no longer stands */
    int misses;        /* at this question */
    int passed, first; /* questions passed, and those without a miss */
    char question[160];
    Game over;         /* the game as it ended, put back after the quiz */
    int resign;        /* 1 to 3, a single game to a backgammon, offered by
                          resigner and waiting for an answer; 0 for none */
    int resigner;
    int declined;      /* the offer last declined, until the game moves
                          on: no smaller one may follow it, from either side,
                          as in gnubg */
    char msg[160];     /* a refusal that needs a name in it */
};

static const char NAME[2] = {'X', 'O'};

static const char *const RESIGN_KIND[] = {"", "single game", "gammon",
                                          "backgammon"};
static const char RESOLVE_FIRST[] = "Please resolve the resignation first.";

/* gnubg numbers its players 0 for O and 1 for X. */
static int player_of(int side) {
    return side == P1 ? 1 : 0;
}

static int side_of(int player) {
    return player == 1 ? P1 : P2;
}

static void say(const Table *t, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vfprintf(t->out, fmt, ap);
    va_end(ap);
    fputc('\n', t->out);
}

static const char *plural(int n) {
    return n == 1 ? "" : "s";
}

static bool stopped(const Table *t) {
    return stop_requested(t->stop);
}

/* The side that must act next: the one on roll, or while a double waits, the
 * one that must answer it; while a resignation waits, the one that must
 * answer that. */
static int acting(const Table *t) {
    if (t->resign > 0)
        return !t->resigner;
    return t->phase == DOUBLED ? !t->g.state.turn : t->g.state.turn;
}

/* ---- drawing ---- */

static const char *colour(const Table *t, int side) {
    if (!t->colour)
        return "";
    return side == P1 ? "\033[1;31m" : "\033[1;36m";
}

static const char *plain(const Table *t) {
    return t->colour ? "\033[0m" : "";
}

/* One cell of a point or the bar, three columns wide: a checker, or in the
 * row nearest the middle the count where there are more than fit, as gnubg
 * writes it, 6 to 9 and then A for 10 up to F for 15. n is the count from X's
 * side; height counts out from where the stack starts: the border for a
 * point, the middle of the board for the bar. */
static void cell(const Table *t, int n, int height) {
    enum { ROWS = 5 };
    int side = n > 0 ? P1 : P2, count = abs(n);
    FILE *f = t->out;

    if (count < height)
        fputs("   ", f);
    else if (height == ROWS && count > ROWS)
        fprintf(f, " %s%c%s ", colour(t, side),
                count < 10 ? '0' + count : 'A' + count - 10, plain(t));
    else
        fprintf(f, " %s%c%s ", colour(t, side), NAME[side], plain(t));
}

/* A point's label in the numbering of the player on roll. x is the point in
 * X's numbering. */
static int label(const GameState *s, int x) {
    return s->turn == P1 ? x : BAR - x;
}

/* A border with the point numbers set into it:
 * +13-14-15-16-17-18------19-20-21-22-23-24-+ */
static void border(const Table *t, const GameState *s, int first, int dir) {
    fputs(" +", t->out);
    for (int i = 0; i < 12; i++) {
        char num[8];
        snprintf(num, sizeof num, "%2d", label(s, first + dir * i));
        if (num[0] == ' ')
            num[0] = '-';
        fprintf(t->out, "%s-", num);
        if (i == 5)
            fputs("-----", t->out);
    }
    fputs("+", t->out);
}

/* The right margin of a row, counted out from the side's border. First the
 * tray: the side's borne-off checkers in 5 rows of 3, each row filled
 * before the next, starting by the border.
 * Then, in a game, the text: name and cube, score, then the dice, "On roll"
 * or the cube offered. Nothing trails a row with neither. */
static void margin(const Table *t, const GameState *x, bool game, int side,
                   int row) {
    enum { TRAY = 3 };
    GameState own = side == P1 ? *x : state_next(x);
    FILE *f = t->out;
    int off = CHECKERS - state_checkers(&own);
    int tray = row == 0 ? 0 : off - (row - 1) * TRAY;

    tray = tray < 0 ? 0 : tray > TRAY ? TRAY : tray;
    char text[96] = "";
    const GameState *s = &t->g.state;
    bool cube = game && rules_has_cube(t->g.rules) && t->phase != DOUBLED;

    if (!game)
        ;
    else if (row == 0 && cube && s->cube == side)
        snprintf(text, sizeof text, "%c: %s (Cube: %d)", NAME[side],
                 t->name[side], 1 << s->cube_turns);
    else if (row == 0)
        snprintf(text, sizeof text, "%c: %s", NAME[side], t->name[side]);
    else if (row == 1)
        snprintf(text, sizeof text, "%d point%s", t->score[side],
                 plural(t->score[side]));
    else if (row == 2 && t->phase == DOUBLED && side == acting(t))
        /* by the side that must answer, the double or a resignation */
        snprintf(text, sizeof text, "Cube offered at %d",
                 2 << s->cube_turns);
    else if (row == 2 && side == s->turn && t->phase == ON_ROLL)
        snprintf(text, sizeof text, "On roll");
    else if (row == 2 && side == s->turn && t->phase == ROLLED)
        snprintf(text, sizeof text, "Rolled %d%d", /* the higher die first */
                 t->g.dice[0] > t->g.dice[1] ? t->g.dice[0] : t->g.dice[1],
                 t->g.dice[0] > t->g.dice[1] ? t->g.dice[1] : t->g.dice[0]);
    if (row == 2 && t->resign > 0 && t->phase != DOUBLED && side == s->turn) {
        size_t len = strlen(text);
        snprintf(text + len, sizeof text - len, ", resigns %s",
                 RESIGN_KIND[t->resign]);
    }

    if (tray == 0 && text[0] == '\0')
        return;
    fputs(" ", f);
    if (tray > 0) {
        fputs(colour(t, side), f);
        for (int i = 0; i < tray; i++)
            fputc(NAME[side], f);
        fputs(plain(t), f);
    }
    if (text[0] != '\0')
        fprintf(f, "%*s %s", TRAY - tray, "", text);
}

/* Appends n bits of v to key, lowest first, as gnubg packs its IDs. */
static void put_bits(uint8_t *key, int *bit, unsigned v, int n) {
    for (int i = 0; i < n; i++, (*bit)++)
        if ((v >> i) & 1)
            key[*bit / 8] |= (uint8_t)(1u << (*bit % 8));
}

static const char BASE64[] =
    "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

/* Takes the next n bits of key, lowest first, as put_bits packs them. */
static unsigned get_bits(const uint8_t *key, int *bit, int n) {
    unsigned v = 0;
    for (int i = 0; i < n; i++, (*bit)++)
        v |= (unsigned)((key[*bit / 8] >> (*bit % 8)) & 1) << i;
    return v;
}

/* gnubg's match ID: the cube, who is on roll, the dice and the score, packed
 * into 9 bytes and written in base64. A money session has match length 0. */
static void match_id(const Table *t, char *out) {
    enum { MAX_SCORE = (1 << 15) - 1 };
    uint8_t key[9] = {0};
    int bit = 0;
    bool game = t->phase != NO_GAME;
    const GameState *s = &t->g.state;
    int roller = game ? player_of(s->turn) : 1;
    int actor = game ? player_of(acting(t)) : roller;
    bool rolled = t->phase == ROLLED;

    put_bits(key, &bit, game ? s->cube_turns : 0, 4);
    put_bits(key, &bit, !game || s->cube == CUBE_CENTERED ? 3
                                                          : player_of(s->cube),
             2);
    put_bits(key, &bit, (unsigned)roller, 1);
    put_bits(key, &bit, 0, 1);       /* Crawford */
    put_bits(key, &bit, game, 3);    /* 1 is a game in play */
    put_bits(key, &bit, (unsigned)actor, 1);
    put_bits(key, &bit, t->phase == DOUBLED, 1);
    put_bits(key, &bit, (unsigned)t->resign, 2);
    put_bits(key, &bit, rolled ? (unsigned)t->g.dice[0] : 0, 3);
    put_bits(key, &bit, rolled ? (unsigned)t->g.dice[1] : 0, 3);
    put_bits(key, &bit, 0, 15);      /* match length */
    for (int p = 0; p < 2; p++) {
        int sc = t->score[side_of(p)];
        put_bits(key, &bit, (unsigned)(sc > MAX_SCORE ? MAX_SCORE : sc), 15);
    }

    for (int i = 0; i < 3; i++) {
        unsigned v = (unsigned)key[3 * i] << 16 |
                     (unsigned)key[3 * i + 1] << 8 | key[3 * i + 2];
        for (int j = 0; j < 4; j++)
            out[4 * i + j] = BASE64[(v >> (18 - 6 * j)) & 63];
    }
    out[12] = '\0';
}

/* The board with gnubg's header and margins. s is the position, from the side
 * of the player on roll; game says whether it is the game's, with names,
 * score, dice and cube, or a bare position. */
static void draw_position(const Table *t, const GameState *s, bool game) {
    enum { ROWS = 5 };
    if (t->board != NULL) {
        t->board(t->board_ctx, t, s, game);
        return;
    }
    GameState x = s->turn == P1 ? *s : state_next(s); /* from X's side */
    FILE *f = t->out;
    char id[STATE_ID_LEN + 1], mid[13];

    state_to_id(s, id);
    match_id(t, mid);
    fprintf(f, " ferngammon      Position ID: %s\n", id);
    fprintf(f, "                 Match ID   : %s\n", mid);

    border(t, s, 13, 1);
    margin(t, &x, game, P2, 0);
    fputs("\n", f);
    for (int h = 1; h <= ROWS; h++) {
        fputs(" |", f);
        for (int p = 13; p <= 24; p++) {
            cell(t, x.checkers[p], h);
            if (p == 18) {
                /* O's bar, on the top half, stacked from the middle of
                 * the board, by the word BAR, out to the border. */
                fputs("|", f);
                cell(t, x.checkers[OPP_BAR], ROWS + 1 - h);
                fputs("|", f);
            }
        }
        fputs("|", f);
        margin(t, &x, game, P2, h);
        fputs("\n", f);
    }
    /* The arrow points to the side on roll. */
    fprintf(f, "%c|                  |BAR|                  |",
            s->turn == P1 ? 'v' : '^');
    if (game && rules_has_cube(t->g.rules) && t->phase != DOUBLED &&
        s->cube == CUBE_CENTERED)
        fprintf(f, "     (Cube: %d)", 1 << s->cube_turns);
    fputs("\n", f);
    for (int h = ROWS; h >= 1; h--) {
        fputs(" |", f);
        for (int p = 12; p >= 1; p--) {
            cell(t, x.checkers[p], h);
            if (p == 7) {
                fputs("|", f);
                cell(t, x.checkers[BAR], ROWS + 1 - h); /* likewise */
                fputs("|", f);
            }
        }
        fputs("|", f);
        margin(t, &x, game, P1, h);
        fputs("\n", f);
    }
    border(t, s, 12, -1);
    margin(t, &x, game, P1, 0);
    fputs("\n\n", f);
}

static void draw(const Table *t) {
    draw_position(t, &t->g.state, true);
}

/* ---- the turn loop ---- */

static bool computer(const Table *t, int side) {
    return t->end || !t->human[side];
}

static int random_move(const Game *g, const Expansion *e, int roll,
                       void *ctx) {
    (void)g;
    return (int)rng_below(ctx, (uint32_t)roll_plays(e, roll));
}

/* The net if one is loaded for these rules, else the random mover, which
 * never doubles and always takes. */
static bool net_fits(const Table *t) {
    return t->np != NULL && t->net->rules == t->g.rules;
}

static Player computer_player(Table *t) {
    if (net_fits(t))
        return net_player(t->np);
    return (Player){.move = random_move, .ctx = &t->pick};
}

static void throw_dice(Table *t) {
    t->g.dice[0] = rng_die(&t->dice);
    t->g.dice[1] = rng_die(&t->dice);
    t->phase = ROLLED;
    t->declined = 0;
}

static void show_score(const Table *t) {
    static const char *const RULES[] = {
        [CUBELESS] = "money session, without the cube",
        [DMP] = "money session, without the cube or gammons",
        [JACOBY] = "money session, with Jacoby rule",
        [CUBEFUL] = "money session, without Jacoby rule"};
    say(t, "The score (after %d game%s) is: %s %d, %s %d (%s).", t->games,
        plural(t->games), t->name[P2], t->score[P2], t->name[P1],
        t->score[P1], RULES[t->g.rules]);
}

static void quiz_offer(Table *t);

/* The game is over: kind is 1, 2 or 3 for a single game, a gammon or a
 * backgammon. */
static void finish(Table *t, int kind) {
    static const char *const KIND[] = {"", "single game", "gammon",
                                       "backgammon"};
    int winner = t->g.winner, points = t->g.points;
    t->score[winner] += points;
    t->games++;
    say(t, "%s wins a %s and %d point%s.", t->name[winner], KIND[kind],
        points, plural(points));
    show_score(t);
    t->phase = NO_GAME;
    t->end = false;
    t->resign = t->declined = 0;
    quiz_offer(t);
}

/* Plays play i of the roll in t->e, which must hold the state's roll. */
static void play(Table *t, int i) {
    int roll = roll_index(t->g.dice[0], t->g.dice[1]);
    t->declined = 0;
    if (game_play(&t->g, roll_state(t->e, roll, i)) > 0)
        finish(t, state_win_value(&t->g.state));
    else
        t->phase = ON_ROLL;
}

static void offer(Table *t) {
    say(t, "%s doubles.", t->name[t->g.state.turn]);
    t->phase = DOUBLED;
    t->declined = 0;
    draw(t);
}

static void tutor_take(Table *t, bool takes);

/* Keeps a human's choice for the quiz, before it is carried out: the play
 * leads to play, and yes says a double or a take was chosen. What a human
 * types for fern's side is not theirs. */
static void record(Table *t, ChoiceKind kind, bool yes,
                   const GameState *play) {
    int side = kind == CHOICE_TAKE ? !t->g.state.turn : t->g.state.turn;
    if (computer(t, side))
        return;
    Choice c = {.kind = kind, .g = t->g, .side = side, .yes = yes};
    if (play != NULL)
        c.play = *play;
    judge_add(t->judge, &c);
}

/* The side not on roll takes; a human's take is told to the tutor. */
static void take(Table *t, bool human) {
    say(t, "%s accepts the cube at %d.", t->name[!t->g.state.turn],
        2 << t->g.state.cube_turns);
    if (human) {
        tutor_take(t, true);
        record(t, CHOICE_TAKE, true, NULL);
    }
    game_double(&t->g);
    t->phase = ON_ROLL;
}

static void drop(Table *t, bool human) {
    int points = 1 << t->g.state.cube_turns;
    say(t, "%s refuses the cube and gives up %d point%s.",
        t->name[!t->g.state.turn], points, plural(points));
    if (human) {
        tutor_take(t, false);
        record(t, CHOICE_TAKE, false, NULL);
    }
    game_drop(&t->g);
    finish(t, 1);
}

static void quiz_tend(Table *t);

/* The opening roll: each side throws a die, O first, until they differ, and
 * the higher plays both, its own die first. */
static void opening(Table *t, Rules rules) {
    judge_clear(t->judge); /* the last game's choices go, and its quiz */
    t->asking = t->nerrors = 0;
    t->hold = false;
    int o, x;
    do {
        o = rng_die(&t->dice);
        x = rng_die(&t->dice);
        say(t, "%s rolls %d, %s rolls %d.", t->name[P2], o, t->name[P1], x);
    } while (o == x);
    int turn = x > o ? P1 : P2;
    t->g = (Game){.rules = rules,
                  .state = state_start(turn),
                  .dice = {turn == P1 ? x : o, turn == P1 ? o : x},
                  .winner = -1};
    t->phase = ROLLED;
    t->resign = t->declined = 0;
    quiz_tend(t); /* the rules may have changed */
}

/* ---- resignation ---- */

/* What the side on roll expects from the game as it stands, by the net at
 * 0-ply, with the cube at 1: the best play of the dice when they are
 * thrown, the cube decision before them, and while a double waits, the
 * doubler's double. */
static double turn_equity(Table *t) {
    const GameState *s = &t->g.state;
    float v;
    if (t->phase == ROLLED) {
        int roll = roll_index(t->g.dice[0], t->g.dice[1]);
        expand_roll(s, roll, t->e);
        int n = roll_plays(t->e, roll);
        v = -2;
        for (int i = 0; i < n; i++) {
            float w;
            net_values_exact(t->net, t->np->bearoff,
                             roll_state(t->e, roll, i), 1, &w);
            if (-w > v)
                v = -w;
        }
    } else if (rules_has_cube(t->g.rules) &&
               (t->phase == DOUBLED || s->can_double)) {
        float hold, owned, value;
        net_cube_equities(t->np, s, &hold, &owned);
        if (t->phase == DOUBLED)
            v = 2 * owned < 1 ? 2 * owned : 1;
        else
            cube_action(hold, 2 * owned, &value), v = value;
    } else {
        net_values_exact(t->net, t->np->bearoff, s, 1, &v);
    }
    /* A net may overshoot what the game can be worth: a certain
     * backgammon is worth 3, and resigning one must be accepted. */
    return net_clamp_target(t->g.rules, v);
}

/* What the side that must answer the resignation expects from the game. */
static double resign_equity(Table *t) {
    double v = turn_equity(t);
    return t->resigner != t->g.state.turn ? v : -v;
}

/* What the resignation on offer is worth to the side that wins it, with the
 * cube at 1: every win is a point at dmp, and under jacoby until the cube
 * is turned. */
static int resign_value(const Table *t) {
    return rules_resign_points(t->g.rules, &t->g.state, t->resign);
}

/* The answering side takes the resignation, or refuses it. */
static void resign_answer(Table *t, bool accepts) {
    int winner = !t->resigner;
    if (accepts) {
        say(t, "%s accepts and wins a %s.", t->name[winner],
            RESIGN_KIND[t->resign]);
        int kind = resign_value(t);
        game_resign(&t->g, t->resigner, t->resign);
        finish(t, kind);
        return;
    }
    say(t, "%s declines the %s.", t->name[winner], RESIGN_KIND[t->resign]);
    t->declined = t->resign;
    t->resign = 0;
    draw(t);
}

/* fern answers: it accepts what is at least what it expects, by the net if
 * one fits, and without one accepts everything, as it takes every double. */
static void resign_decide(Table *t) {
    resign_answer(t, !net_fits(t) || resign_value(t) >= resign_equity(t));
}

/* fern, on roll before the cube and dice against a human, offers the
 * smallest resignation that gives up no more than it expects to lose, by
 * the net at 0-ply and the bearoff database where it covers the race,
 * within a margin for the net's error. Returns whether it offered. Without
 * a net it never resigns. As gnubg, it offers nothing while that smallest
 * one is no more than the offer last declined. */
static bool resign_offer(Table *t) {
    static const double MARGIN = 0.01;
    int side = t->g.state.turn;
    if (t->end || !t->human[!side] || !net_fits(t))
        return false;
    double v = turn_equity(t);
    for (int kind = 1; kind <= 3; kind++) {
        if (rules_resign_points(t->g.rules, &t->g.state, kind) >
            -v + MARGIN)
            continue;
        if (kind <= t->declined)
            return false;
        t->resign = kind;
        t->resigner = side;
        say(t, "%s offers to resign a %s.", t->name[side], RESIGN_KIND[kind]);
        draw(t);
        return true;
    }
    return false;
}

/* Plays on until a human must act, the game ends with nobody at the
 * keyboard, or an interrupt. A new game follows the end of one, as gnubg
 * starts one, while someone is at the keyboard, unless the quiz has been
 * offered. */
static void advance(Table *t) {
    for (;;) {
        if (t->phase == NO_GAME) {
            if (t->hold || (!t->human[P1] && !t->human[P2]))
                return;
            opening(t, t->g.rules);
        }
        GameState *s = &t->g.state;
        int side = s->turn;
        if (t->resign > 0) {
            if (!computer(t, acting(t)))
                return;
            resign_decide(t);
            continue;
        }
        if (t->phase != ROLLED && computer(t, acting(t)) && stopped(t))
            return;

        if (t->phase == ON_ROLL) {
            if (computer(t, side) && resign_offer(t))
                continue;
            if (!rules_has_cube(t->g.rules) || !s->can_double) {
                throw_dice(t);
                continue;
            }
            draw(t);
            if (!computer(t, side))
                return;
            Player p = computer_player(t);
            if (p.offer != NULL && p.offer(&t->g, p.ctx))
                offer(t);
            else
                throw_dice(t);
            continue;
        }

        if (t->phase == DOUBLED) {
            if (!computer(t, !side))
                return;
            Player p = computer_player(t);
            if (p.take == NULL || p.take(&t->g, p.ctx))
                take(t, false);
            else
                drop(t, false);
            continue;
        }

        int roll = roll_index(t->g.dice[0], t->g.dice[1]);
        expand_roll(s, roll, t->e);
        draw(t);
        if (roll_passes(t->e, roll)) {
            say(t, "%s cannot move.", t->name[side]);
            play(t, 0);
            continue;
        }
        if (!computer(t, side))
            return;
        if (stopped(t))
            return;
        Player p = computer_player(t);
        int i = p.move(&t->g, t->e, roll, p.ctx);
        char text[64];
        play_format(t->e, s, roll, i, text, sizeof text);
        say(t, "%s moves %s.", t->name[side], text);
        play(t, i);
    }
}

/* ---- the table ---- */

Table *table_new(FILE *out, bool colour, const StopFlag *stop,
                 const char *human) {
    /* GameState's alignment applies to the containing table too. */
    Table *t = aligned_alloc(alignof(Table), sizeof *t);
    if (t == NULL)
        abort();
    memset(t, 0, sizeof *t);
    t->out = out;
    t->colour = colour;
    t->stop = stop;
    t->phase = NO_GAME;
    t->g.rules = CUBELESS;
    snprintf(t->name[P2], sizeof t->name[P2], "fern");
    snprintf(t->name[P1], sizeof t->name[P1], "%s",
             human != NULL && human[0] != '\0' ? human : "you");
    if (strcmp(t->name[P1], t->name[P2]) == 0)
        snprintf(t->name[P1], sizeof t->name[P1], "you");
    t->human[P1] = true;
    t->tutor = t->quiz = -1;
    t->judge = judge_new();
    t->e = expansion_new();
    table_seed(t, 0);
    return t;
}

void table_free(Table *t) {
    if (t == NULL)
        return;
    judge_free(t->judge);
    free(t->errors);
    free(t->questions);
    if (t->np != NULL)
        net_player_free(t->np);
    expansion_free(t->e);
    free(t);
}

void table_seed(Table *t, uint64_t seed) {
    t->dice = rng_seed(seed);
    /* The random mover's choices have their own stream, so the dice of a seed
     * are the same whoever plays. */
    t->pick = rng_seed(seed ^ 0x5851f42d4c957f2dULL);
}

void table_use_net(Table *t, const Net *net) {
    if (net == t->net)
        return;
    if (t->np != NULL)
        net_player_free(t->np);
    t->net = net;
    t->np = net != NULL ? net_player_new(net) : NULL;
    if (t->np != NULL)
        net_player_use_bearoff(t->np, t->bearoff);
    quiz_tend(t);
}

bool table_game_rules(const Table *t, Rules *rules) {
    if (t->phase == NO_GAME || t->asking > 0)
        return false;
    *rules = t->g.rules;
    return true;
}

void table_use_bearoff(Table *t, const Bearoff *b) {
    t->bearoff = b;
    if (t->np != NULL)
        net_player_use_bearoff(t->np, b);
    quiz_tend(t);
}

void table_new_game(Table *t, Rules rules, bool session) {
    if (session) {
        t->score[P1] = t->score[P2] = 0;
        t->games = 0;
        say(t, "A new session has been started.");
    }
    t->end = false;
    opening(t, rules);
    advance(t);
}

void table_prompt(const Table *t, char *buf, size_t size) {
    if (t->asking > 0)
        snprintf(buf, size, "(quiz %d/%d) ", t->asking, t->nerrors);
    else if (t->phase == NO_GAME)
        snprintf(buf, size, "(No game) ");
    else
        snprintf(buf, size, "(%s) ", t->name[acting(t)]);
}

void table_on_board(Table *t, TableBoard board, void *ctx) {
    t->board = board;
    t->board_ctx = ctx;
}

void table_on_wait(Table *t, TableWait wait, void *ctx) {
    t->wait = wait;
    t->wait_ctx = ctx;
}

/* text as a JSON string, quoted. Names are the only text, and short. */
static int json_string(const char *text, char *out, size_t size) {
    int n = snprintf(out, size, "\"");
    for (const unsigned char *c = (const unsigned char *)text; *c; c++) {
        size_t left = (size_t)n < size ? size - (size_t)n : 0;
        if (*c == '"' || *c == '\\')
            n += snprintf(out + n, left, "\\%c", *c);
        else if (*c < 0x20)
            n += snprintf(out + n, left, "\\u%04x", *c);
        else
            n += snprintf(out + n, left, "%c", *c);
    }
    return n + snprintf(out + n, (size_t)n < size ? size - (size_t)n : 0,
                        "\"");
}

int table_json(const Table *t, const GameState *s, bool game, char *out,
               size_t size) {
    static const char *const PHASE[] = {
        [NO_GAME] = "none", [ON_ROLL] = "on roll", [DOUBLED] = "doubled",
        [ROLLED] = "rolled"};
    GameState start = state_start(P1);
    if (s == NULL) {
        s = &t->g.state;
        game = t->phase != NO_GAME;
        GameState opp = state_next(s);
        if (state_checkers(s) == 0 && state_checkers(&opp) == 0)
            s = &start; /* no game yet */
    }
    game = game && t->phase != NO_GAME;
    GameState x = s->turn == P1 ? *s : state_next(s), o = state_next(&x);
    char id[STATE_ID_LEN + 1];
    state_to_id(s, id);
    size_t n = 0;
#define PUT(...)                                                        \
    (n += (size_t)snprintf(out + (n < size ? n : size),                 \
                           n < size ? size - n : 0, __VA_ARGS__))
    PUT("{\"id\":\"%s\",\"game\":%s,\"turn\":%d,\"checkers\":[", id,
        game ? "true" : "false", player_of(s->turn));
    for (int i = 0; i <= BAR; i++)
        PUT("%s%d", i ? "," : "", x.checkers[i]);
    PUT("],\"pips\":[%d,%d]", state_pips(&o), state_pips(&x));
    if (game) {
        bool rolled = t->phase == ROLLED;
        char mid[13];
        match_id(t, mid);
        PUT(",\"matchid\":\"%s\",\"phase\":\"%s\",\"acting\":%d", mid,
            PHASE[t->phase], player_of(acting(t)));
        if (t->resign > 0)
            PUT(",\"resign\":%d", t->resign);
        if (rolled)
            PUT(",\"dice\":[%d,%d]", t->g.dice[0], t->g.dice[1]);
        if (rules_has_cube(t->g.rules))
            PUT(",\"cube\":%d,\"owner\":%d", 1 << s->cube_turns,
                s->cube == CUBE_CENTERED ? -1 : player_of(s->cube));
        PUT(",\"score\":[%d,%d],\"names\":[", t->score[P2], t->score[P1]);
        n += (size_t)json_string(t->name[P2], out + (n < size ? n : size),
                                 n < size ? size - n : 0);
        PUT(",");
        n += (size_t)json_string(t->name[P1], out + (n < size ? n : size),
                                 n < size ? size - n : 0);
        PUT("]");
        if (t->asking > 0) {
            PUT(",\"quiz\":{\"question\":");
            n += (size_t)json_string(t->question,
                                     out + (n < size ? n : size),
                                     n < size ? size - n : 0);
            PUT("}");
        }
    }
    PUT("}");
#undef PUT
    return (int)n;
}

/* A player by gnubg's number or by name: the side, or -1. */
static int find_player(const Table *t, const char *word) {
    if (strcmp(word, "0") == 0)
        return P2;
    if (strcmp(word, "1") == 0)
        return P1;
    for (int side = 0; side < 2; side++)
        if (strcmp(word, t->name[side]) == 0)
            return side;
    return -1;
}

/* Each play's equity for the side on roll, by the net at 0-ply: t->e must
 * hold the roll's plays. The caller frees it. */
static float *play_equities(const Table *t, int roll) {
    int n = roll_plays(t->e, roll);
    float *eq = malloc((size_t)n * sizeof *eq);
    if (eq == NULL)
        abort();
    for (int i = 0; i < n; i++) {
        float v;
        net_values_exact(t->net, t->np->bearoff, roll_state(t->e, roll, i),
                         1, &v);
        eq[i] = -v;
    }
    return eq;
}

/* ---- the tutor ---- */

/* The named levels of set tutor: a blunder is the usual 0.08, and each
 * level below is half the one above. */
static const struct {
    const char *name;
    double loss;
} TUTOR_LEVEL[] = {{"blunder", 0.08}, {"bad", 0.04}, {"doubtful", 0.02}};

static const double QUIZ_DEFAULT = 0.02; /* doubtful, for a person */

/* Losses are compared as they are written, to the thousandth, so that a
 * loss shown as 0.080 is told at a threshold of 0.08. */
static long thousandths(double x) {
    return (long)(x * 1000 + (x < 0 ? -0.5 : 0.5));
}

/* Whether a loss reaches a threshold of the tutor or the quiz, as both are
 * written. A threshold below 0 is off. */
static bool loses(double loss, double threshold) {
    long lost = thousandths(loss);
    return threshold >= 0 && lost > 0 && lost >= thousandths(threshold);
}

/* The level that is just this threshold, or NULL. */
static const char *level_of(double threshold) {
    for (size_t i = 0; i < sizeof TUTOR_LEVEL / sizeof *TUTOR_LEVEL; i++)
        if (thousandths(threshold) == thousandths(TUTOR_LEVEL[i].loss))
            return TUTOR_LEVEL[i].name;
    return NULL;
}

/* A threshold as typed: off, which is -1, a level's name, or a loss. */
static bool parse_threshold(const char *word, double *out) {
    if (strcmp(word, "off") == 0) {
        *out = -1;
        return true;
    }
    for (size_t i = 0; i < sizeof TUTOR_LEVEL / sizeof *TUTOR_LEVEL; i++)
        if (strcmp(word, TUTOR_LEVEL[i].name) == 0) {
            *out = TUTOR_LEVEL[i].loss;
            return true;
        }
    char *end;
    errno = 0;
    *out = strtod(word, &end);
    return errno == 0 && end != word && *end == '\0' && *out >= 0.001 &&
           *out <= 3;
}

/* What a cube choice is called, by the cube of the position before it. */
static const char *cube_name(const GameState *s, ChoiceKind kind, bool yes) {
    if (kind == CHOICE_TAKE)
        return yes ? "take" : "drop";
    if (s->cube != CUBE_CENTERED)
        return yes ? "redouble" : "no redouble";
    return yes ? "double" : "no double";
}

/* Tells of a human's choice that lost at least the tutor's threshold: what
 * it was, what it lost, and what was best. The net must fit the rules. */
static void tutor_tell(const Table *t, double loss, const char *mine,
                       const char *what, const char *best) {
    long lost = thousandths(loss);
    if (!loses(loss, t->tutor))
        return;
    const char *level = NULL;
    for (size_t i = 0; i < sizeof TUTOR_LEVEL / sizeof *TUTOR_LEVEL; i++)
        if (level == NULL && lost >= thousandths(TUTOR_LEVEL[i].loss))
            level = TUTOR_LEVEL[i].name;
    const char *on = t->colour ? "\033[1;33m" : "", *off = plain(t);
    if (level != NULL)
        say(t, "%sTutor (%s): %s loses %.3f; the best %s was %s.%s", on,
            level, mine, (double)lost / 1000, what, best, off);
    else
        say(t, "%sTutor: %s loses %.3f; the best %s was %s.%s", on, mine,
            (double)lost / 1000, what, best, off);
}

/* The tutor's threshold, and why it is silent if it is. */
static void show_tutor(const Table *t) {
    if (t->tutor < 0) {
        say(t, "The tutor is off.");
        return;
    }
    const char *name = level_of(t->tutor);
    if (name != NULL)
        say(t, "The tutor tells of every choice of yours that loses %.3f "
            "or more (%s).", t->tutor, name);
    else
        say(t, "The tutor tells of every choice of yours that loses %.3f "
            "or more.", t->tutor);
    if (t->np == NULL)
        say(t, "It needs a net to judge by (see `load weights').");
}

static bool tutoring(const Table *t) {
    return t->tutor >= 0 && net_fits(t);
}

/* The side on roll's play i of the roll in t->e, against the best. */
static void tutor_move(Table *t, int roll, int i) {
    if (!tutoring(t) || roll_plays(t->e, roll) < 2)
        return;
    float *eq = play_equities(t, roll);
    int best = 0;
    for (int k = 1; k < roll_plays(t->e, roll); k++)
        if (eq[k] > eq[best])
            best = k;
    char mine[64], top[64];
    play_format(t->e, &t->g.state, roll, i, mine, sizeof mine);
    play_format(t->e, &t->g.state, roll, best, top, sizeof top);
    tutor_tell(t, (double)eq[best] - eq[i], mine, "play", top);
    free(eq);
}

/* The side on roll doubles, or rolls without doubling. */
static void tutor_double(Table *t, bool doubles) {
    if (!tutoring(t))
        return;
    const GameState *s = &t->g.state;
    float hold, owned;
    net_cube_equities(t->np, s, &hold, &owned);
    tutor_tell(t, double_loss(hold, 2 * owned, doubles),
               cube_name(s, CHOICE_DOUBLE, doubles), "action",
               cube_name(s, CHOICE_DOUBLE, !doubles));
}

/* The side not on roll takes or drops the double of the side on roll. */
static void tutor_take(Table *t, bool takes) {
    if (!tutoring(t))
        return;
    const GameState *s = &t->g.state;
    float hold, owned;
    net_cube_equities(t->np, s, &hold, &owned);
    tutor_tell(t, take_loss(2 * owned, takes),
               cube_name(s, CHOICE_TAKE, takes), "action",
               cube_name(s, CHOICE_TAKE, !takes));
}

/* ---- the quiz ---- */

/* docs/quiz.md. The judge holds what the human chose in the game and what
 * each choice lost. At the end of the game its errors are offered, and quiz
 * asks them again one by one. */

/* Goes back to the end of the game, from a question. */
static void quiz_close(Table *t) {
    t->asking = 0;
    t->g = t->over;
    t->phase = NO_GAME;
}

static void quiz_leave(Table *t) {
    if (t->asking == 0)
        return;
    quiz_close(t);
    say(t, "You have left the quiz.");
}

/* Keeps the judge on the net, database and depth in use now. A change
 * leaves the quiz, as the losses it asks about no longer stand. */
static void quiz_tend(Table *t) {
    const Net *net = t->quiz >= 0 && net_fits(t) ? t->net : NULL;
    if (judge_uses(t->judge, net, t->bearoff, t->quiz_ply))
        return;
    quiz_leave(t);
    t->nerrors = 0; /* their losses no longer stand */
    judge_use(t->judge, net, t->bearoff, t->quiz_ply);
}

/* Why nothing can be judged, or NULL if it can. */
static const char *quiz_lacks(const Table *t) {
    if (t->quiz < 0)
        return "The quiz is off (see `set quiz').";
    if (t->np == NULL)
        return "The quiz needs a net to judge by (see `load weights').";
    if (!net_fits(t))
        return "The quiz needs a net of the game's rules.";
    return NULL;
}

/* Waits for the judge, saying so if it takes a while. False if the wait was
 * interrupted. */
static bool quiz_wait(Table *t) {
    enum { QUIET_MS = 1000, ASK_MS = 50 };
    JudgeWait how = judge_wait(t->judge, QUIET_MS, t->stop);
    if (how == JUDGE_LATE) {
        char what[64];
        snprintf(what, sizeof what, "Judging your choices at %d-ply",
                 t->quiz_ply);
        say(t, "%s%s...", what,
            t->wait == NULL ? " (Ctrl-C stops the wait)" : "");
        fflush(t->out);
        if (t->wait == NULL)
            how = judge_wait(t->judge, -1, t->stop);
        while (how == JUDGE_LATE && t->wait(t->wait_ctx, what))
            how = judge_wait(t->judge, ASK_MS, t->stop);
    }
    return how == JUDGE_DONE;
}

/* The play of c's roll that leads to play, as written. */
static void play_name(Table *t, const Choice *c, const GameState *play,
                      char *buf, size_t size) {
    int roll = roll_index(c->g.dice[0], c->g.dice[1]), i = 0;
    expand_roll(&c->g.state, roll, t->e);
    while (i < roll_plays(t->e, roll) - 1 &&
           !state_equal(roll_state(t->e, roll, i), play))
        i++;
    play_format(t->e, &c->g.state, roll, i, buf, size);
}

/* Lists the choices that are errors, in the order they were made, once all
 * are judged, each with its question as yet unanswered. Returns how many
 * there are. */
static int quiz_errors(Table *t) {
    int n = judge_count(t->judge);
    free(t->errors);
    free(t->questions);
    t->errors = malloc((size_t)(n + 1) * sizeof *t->errors);
    /* A Question holds a GameState, so is 32-byte aligned, as its size is
     * a multiple of. */
    size_t bytes = (size_t)(n + 1) * sizeof *t->questions;
    t->questions = aligned_alloc(32, bytes);
    if (t->errors == NULL || t->questions == NULL)
        abort();
    memset(t->questions, 0, bytes);
    t->nerrors = 0;
    for (int i = 0; i < n; i++) {
        const Choice *c = judge_choice(t->judge, i);
        if (!loses(c->loss, t->quiz))
            continue;
        Question *q = &t->questions[t->nerrors];
        t->errors[t->nerrors++] = i;
        q->g = c->g;
        q->kind = c->kind;
        q->side = c->side;
        q->lost = thousandths(c->loss);
        if (c->kind == CHOICE_PLAY)
            play_name(t, c, &c->play, q->played, sizeof q->played);
        else
            snprintf(q->played, sizeof q->played, "%s",
                     cube_name(&c->g.state, c->kind, c->yes));
    }
    return t->nerrors;
}

/* Who made a choice, as the quiz says it: you, or a name if both sides had
 * a human. */
static const char *quiz_who(const Table *t, int side) {
    for (int i = 0; i < judge_count(t->judge); i++)
        if (judge_choice(t->judge, i)->side != side)
            return t->name[side];
    return "you";
}

/* At the end of a game: how many errors there were and what they lost, and
 * the next game waits. Says nothing if there are none. */
static void quiz_offer(Table *t) {
    if (quiz_lacks(t) != NULL || judge_count(t->judge) == 0)
        return;
    if (!quiz_wait(t)) {
        t->hold = true;
        say(t, "Your choices are not all judged yet. Type `quiz' to wait for "
            "them, or `new game' to play on.");
        return;
    }
    if (quiz_errors(t) == 0)
        return;
    t->hold = true;
    for (int p = 1; p >= 0; p--) {
        int side = side_of(p), n = 0;
        long lost = 0; /* the sum of the losses as they are shown */
        for (int i = 0; i < t->nerrors; i++) {
            const Choice *c = judge_choice(t->judge, t->errors[i]);
            if (c->side != side)
                continue;
            n++;
            lost += thousandths(c->loss);
        }
        if (n == 0)
            continue;
        const char *who = quiz_who(t, side);
        fprintf(t->out, "%s made %d error%s of %.3f or more, losing %.3f%s. ",
                strcmp(who, "you") == 0 ? "You" : who, n, plural(n),
                (double)thousandths(t->quiz) / 1000, (double)lost / 1000,
                n == 1 ? "" : " in all");
    }
    say(t, "Type `quiz' to go over %s, or `new game' to play on.",
        t->nerrors == 1 ? "it" : "them");
}

/* The quiz's threshold and depth, and why there is no quiz if there is
 * none. */
static void show_quiz(const Table *t) {
    if (t->quiz < 0) {
        say(t, "The quiz is off. It judges at %d-ply.", t->quiz_ply);
        return;
    }
    const char *name = level_of(t->quiz);
    fprintf(t->out, "The quiz after a game goes over every choice of yours "
            "that loses %.3f or more", t->quiz);
    if (name != NULL)
        fprintf(t->out, " (%s)", name);
    say(t, ", judged at %d-ply.", t->quiz_ply);
    /* Before any game the net's rules have nothing to fit. */
    const char *lacks = quiz_lacks(t);
    if (lacks != NULL &&
        (t->np == NULL || t->phase != NO_GAME || judge_count(t->judge) > 0))
        say(t, "%s", lacks);
    else if (t->phase == NO_GAME && judge_count(t->judge) == 0)
        say(t, "There is no game to go over.");
}

static const Choice *asked(const Table *t) {
    return judge_choice(t->judge, t->errors[t->asking - 1]);
}

/* Puts question k, from 1, on the table. */
static void quiz_ask(Table *t, int k) {
    t->asking = k;
    t->misses = 0;
    const Choice *c = asked(t);
    bool re = c->g.state.cube != CUBE_CENTERED;
    char what[96];
    if (c->kind == CHOICE_PLAY) {
        snprintf(what, sizeof what, "moved %s",
                 t->questions[k - 1].played);
    } else if (c->kind == CHOICE_TAKE) {
        snprintf(what, sizeof what, "%s the cube",
                 c->yes ? "took" : "dropped");
    } else if (c->yes) {
        snprintf(what, sizeof what, "%s", re ? "redoubled" : "doubled");
    } else {
        snprintf(what, sizeof what, "rolled without %s",
                 re ? "redoubling" : "doubling");
    }
    snprintf(t->question, sizeof t->question,
             "Error %d of %d: %s %s, which loses %.3f.", k, t->nerrors,
             quiz_who(t, c->side), what, (double)thousandths(c->loss) / 1000);
    t->g = c->g;
    t->phase = c->kind == CHOICE_PLAY   ? ROLLED
               : c->kind == CHOICE_TAKE ? DOUBLED
                                        : ON_ROLL;
    draw(t);
    say(t, "%s", t->question);
}

/* The answer to the question: what was chosen in the game, now if it
 * passed, as now, and what is best if now is not it. Then the next one. */
static void quiz_answer(Table *t, const char *now, double loss, bool best) {
    const Choice *c = asked(t);
    char mine[64], top[64];
    if (c->kind == CHOICE_PLAY) {
        play_name(t, c, &c->play, mine, sizeof mine);
        play_name(t, c, &c->plays[c->best], top, sizeof top);
    } else {
        snprintf(mine, sizeof mine, "%s",
                 cube_name(&c->g.state, c->kind, c->yes));
        snprintf(top, sizeof top, "%s",
                 cube_name(&c->g.state, c->kind, !c->yes));
    }
    Question *q = &t->questions[t->asking - 1];
    q->answer = now != NULL ? ANSWER_PASSED : ANSWER_GIVEN_UP;
    snprintf(q->now, sizeof q->now, "%s", now != NULL ? now : "");
    q->now_lost = now != NULL && loss > 0 ? thousandths(loss) : 0;
    snprintf(q->best, sizeof q->best, "%s", best ? q->now : top);
    const char *passed = now != NULL ? "Passed. " : "";
    int in = (int)strlen(passed);
    say(t, "%sIn the game: %s, loses %.3f.", passed, mine,
        (double)thousandths(c->loss) / 1000);
    if (now != NULL && best)
        say(t, "%*sNow:         %s, the best.", in, "", now);
    else if (now != NULL)
        say(t, "%*sNow:         %s, loses %.3f.", in, "", now,
            (double)thousandths(loss) / 1000);
    if (!best)
        say(t, "%*sBest:        %s.", in, "", top);

    if (t->asking < t->nerrors) {
        quiz_ask(t, t->asking + 1);
        return;
    }
    quiz_close(t);
    say(t, "The quiz is over: %d of %d passed, %d at the first try.",
        t->passed, t->nerrors, t->first);
}

/* A try at the question, which loses loss. */
static void quiz_try(Table *t, const char *now, double loss) {
    if (loses(loss, t->quiz)) {
        t->misses++;
        t->questions[t->asking - 1].misses = t->misses;
        say(t, "%s loses %.3f. Try again, or `give up'.", now,
            (double)thousandths(loss) / 1000);
        return;
    }
    t->passed++;
    t->first += t->misses == 0;
    quiz_answer(t, now, loss, loss <= 0);
}

static const char *give_up(Table *t) {
    quiz_answer(t, NULL, 0, false);
    return NULL;
}

static const char *cmd_quiz(Table *t) {
    const char *lacks = quiz_lacks(t);
    if (lacks != NULL)
        return lacks;
    if (t->phase != NO_GAME && t->asking == 0)
        return "The quiz comes after the game.";
    if (judge_count(t->judge) == 0)
        return "There is no game to go over.";
    if (!quiz_wait(t))
        return "Your choices are not all judged yet.";
    if (t->asking > 0)
        quiz_close(t); /* from the top */
    if (quiz_errors(t) == 0) {
        snprintf(t->msg, sizeof t->msg, "There are no errors of %.3f or more.",
                 t->quiz);
        return t->msg;
    }
    t->over = t->g;
    t->passed = t->first = 0;
    quiz_ask(t, 1);
    return NULL;
}

/* The play of the roll in t->e that words name, or -1. */
static int read_play(const Table *t, int roll, char **words, int n) {
    char text[128] = "", err[96];
    for (int i = 0; i < n; i++) {
        if (strlen(text) + strlen(words[i]) + 2 > sizeof text)
            return -1;
        if (i > 0)
            strcat(text, " ");
        strcat(text, words[i]);
    }
    return play_parse(t->e, &t->g.state, roll, text, err, sizeof err);
}

static const char *quiz_play(Table *t, char **words, int n) {
    const Choice *c = asked(t);
    if (n == 0)
        return WHICH_MOVE;
    int roll = roll_index(t->g.dice[0], t->g.dice[1]);
    expand_roll(&t->g.state, roll, t->e);
    int i = read_play(t, roll, words, n);
    if (i < 0)
        return ILLEGAL_MOVE;
    char now[64];
    play_format(t->e, &t->g.state, roll, i, now, sizeof now);
    int k = 0;
    while (k < c->count - 1 &&
           !state_equal(&c->plays[k], roll_state(t->e, roll, i)))
        k++;
    /* The first wait is for a play asked for before an interrupt. */
    bool judged = quiz_wait(t);
    if (judged) {
        judge_ask(t->judge, t->errors[t->asking - 1], k);
        judged = quiz_wait(t);
    }
    if (!judged) {
        snprintf(t->msg, sizeof t->msg,
                 "%s is not judged yet: try it again, or `give up'.", now);
        return t->msg;
    }
    quiz_try(t, now, (double)c->values[c->best] - c->values[k]);
    return NULL;
}

static const char *quiz_cube(Table *t, bool yes) {
    const Choice *c = asked(t);
    quiz_try(t, cube_name(&c->g.state, c->kind, yes),
             c->kind == CHOICE_DOUBLE ? double_loss(c->nd, c->dt, yes)
                                      : take_loss(c->dt, yes));
    return NULL;
}

/* Whether a set subcommand changes the position in play. */
static bool sets_position(char **words, int n) {
    const char *key = words[0];
    return strcmp(key, "board") == 0 || strcmp(key, "turn") == 0 ||
           strcmp(key, "matchid") == 0 || strcmp(key, "dice") == 0 ||
           (strcmp(key, "cube") == 0 && n >= 2 &&
            strcmp(words[1], "use") != 0);
}

/* A command while a question is asked: an answer to it, or one that has no
 * place in the quiz. TABLE_UNKNOWN for those that do what they always do,
 * such as show. */
static const char *quiz_command(Table *t, const char *cmd, char **rest,
                                int m) {
    static const char *const GAME[] = {"play",    "resign", "agree",
                                       "decline", "redouble", "beaver"};
    static const struct {
        const char *cmd;
        ChoiceKind kind;
        bool yes;
    } CUBE[] = {{"double", CHOICE_DOUBLE, true}, {"roll", CHOICE_DOUBLE, false},
                {"take", CHOICE_TAKE, true},     {"accept", CHOICE_TAKE, true},
                {"drop", CHOICE_TAKE, false},    {"pass", CHOICE_TAKE, false},
                {"reject", CHOICE_TAKE, false}};
    ChoiceKind kind = asked(t)->kind;
    const char *wants =
        kind == CHOICE_PLAY   ? "The question is which play to make."
        : kind == CHOICE_TAKE ? "The question is whether to `take' or `drop'."
                              : "The question is whether to `double', or to "
                                "`roll' without doubling.";
    if (strcmp(cmd, "move") == 0)
        return kind == CHOICE_PLAY ? quiz_play(t, rest, m) : wants;
    for (size_t i = 0; i < sizeof CUBE / sizeof *CUBE; i++)
        if (strcmp(cmd, CUBE[i].cmd) == 0)
            return m > 0                  ? IN_QUIZ
                   : kind != CUBE[i].kind ? wants
                                          : quiz_cube(t, CUBE[i].yes);
    if (strcmp(cmd, "hint") == 0)
        return "`hint' would give the answer away; `give up' shows it.";
    if (strcmp(cmd, "end") == 0) {
        if (m != 1 || strcmp(rest[0], "quiz") != 0)
            return IN_QUIZ;
        quiz_leave(t);
        return NULL;
    }
    for (size_t i = 0; i < sizeof GAME / sizeof *GAME; i++)
        if (strcmp(cmd, GAME[i]) == 0)
            return IN_QUIZ;
    return TABLE_UNKNOWN;
}

void table_quiz_default(Table *t) {
    if (t->quiz_chosen || t->quiz >= 0)
        return;
    t->quiz = QUIZ_DEFAULT;
    quiz_tend(t);
}

int table_quiz_json(const Table *t, char *out, size_t size) {
    static const char *const KIND[] = {
        [CHOICE_PLAY] = "play", [CHOICE_DOUBLE] = "double",
        [CHOICE_TAKE] = "take"};
    static const char *const PHASE[] = {
        [CHOICE_PLAY] = "rolled", [CHOICE_DOUBLE] = "on roll",
        [CHOICE_TAKE] = "doubled"};
    static const char *const ANSWER[] = {
        [ANSWER_OPEN] = "open", [ANSWER_PASSED] = "passed",
        [ANSWER_GIVEN_UP] = "given up"};
    size_t n = 0;
#define PUT(...)                                                        \
    (n += (size_t)snprintf(out + (n < size ? n : size),                 \
                           n < size ? size - n : 0, __VA_ARGS__))
#define STR(text)                                                       \
    (n += (size_t)json_string((text), out + (n < size ? n : size),      \
                              n < size ? size - n : 0))
    if (t->nerrors == 0) {
        PUT("null");
        return (int)n;
    }
    PUT("{\"asking\":%d,\"threshold\":%.3f,\"questions\":[", t->asking,
        (double)thousandths(t->quiz) / 1000);
    for (int i = 0; i < t->nerrors; i++) {
        const Question *q = &t->questions[i];
        const GameState *s = &q->g.state;
        GameState x = s->turn == P1 ? *s : state_next(s);
        int acting = q->kind == CHOICE_TAKE ? !s->turn : s->turn;
        PUT("%s{\"kind\":\"%s\",\"turn\":%d,\"phase\":\"%s\","
            "\"acting\":%d,\"checkers\":[",
            i ? "," : "", KIND[q->kind], player_of(s->turn), PHASE[q->kind],
            player_of(acting));
        for (int p = 0; p <= BAR; p++)
            PUT("%s%d", p ? "," : "", x.checkers[p]);
        PUT("]");
        if (q->kind == CHOICE_PLAY)
            PUT(",\"dice\":[%d,%d]", q->g.dice[0], q->g.dice[1]);
        if (rules_has_cube(q->g.rules))
            PUT(",\"cube\":%d,\"owner\":%d", 1 << s->cube_turns,
                s->cube == CUBE_CENTERED ? -1 : player_of(s->cube));
        PUT(",\"who\":");
        STR(quiz_who(t, q->side));
        PUT(",\"played\":");
        STR(q->played);
        PUT(",\"loss\":%.3f,\"answer\":\"%s\",\"misses\":%d",
            (double)q->lost / 1000, ANSWER[q->answer], q->misses);
        if (q->answer == ANSWER_PASSED) {
            PUT(",\"now\":");
            STR(q->now);
            PUT(",\"nowloss\":%.3f", (double)q->now_lost / 1000);
        }
        if (q->answer != ANSWER_OPEN) {
            PUT(",\"best\":");
            STR(q->best);
        }
        PUT("}");
    }
    PUT("]}");
#undef STR
#undef PUT
    return (int)n;
}
/* ---- commands ---- */

static const char *cmd_roll(Table *t) {
    if (t->phase == NO_GAME)
        return NO_GAME_MSG;
    if (t->resign > 0 && t->phase != DOUBLED)
        return RESOLVE_FIRST;
    if (t->phase == DOUBLED) {
        snprintf(t->msg, sizeof t->msg,
                 "Please wait for %s to consider the cube before moving.",
                 t->name[acting(t)]);
        return t->msg;
    }
    if (computer(t, t->g.state.turn))
        return COMPUTER_TURN;
    if (t->phase == ROLLED)
        return "You have already rolled the dice.";
    if (rules_has_cube(t->g.rules) && t->g.state.can_double) {
        tutor_double(t, false);
        record(t, CHOICE_DOUBLE, false, NULL);
    }
    throw_dice(t);
    advance(t);
    return NULL;
}

/* move with the play as words, or a play typed on its own. A bare move plays
 * the only legal play. */
static const char *cmd_move(Table *t, char **words, int n) {
    if (t->phase == NO_GAME)
        return NO_GAME_MSG;
    if (t->phase == DOUBLED) {
        snprintf(t->msg, sizeof t->msg,
                 "Please wait for %s to consider the cube before moving.",
                 t->name[acting(t)]);
        return t->msg;
    }
    if (t->phase == ON_ROLL)
        return computer(t, t->g.state.turn)
                   ? COMPUTER_TURN
                   : "You must roll the dice before you can move.";
    if (t->resign > 0) {
        snprintf(t->msg, sizeof t->msg,
                 "Please wait for %s to consider the resignation before "
                 "moving.",
                 t->name[acting(t)]);
        return t->msg;
    }
    if (computer(t, t->g.state.turn))
        return COMPUTER_TURN;

    int roll = roll_index(t->g.dice[0], t->g.dice[1]);
    expand_roll(&t->g.state, roll, t->e);
    int i;
    if (n == 0) {
        if (roll_plays(t->e, roll) != 1)
            return WHICH_MOVE;
        i = 0;
        char said[64];
        play_format(t->e, &t->g.state, roll, 0, said, sizeof said);
        say(t, "%s moves %s.", t->name[t->g.state.turn], said);
    } else {
        i = read_play(t, roll, words, n);
        if (i < 0)
            return ILLEGAL_MOVE;
    }
    tutor_move(t, roll, i);
    if (roll_plays(t->e, roll) > 1)
        record(t, CHOICE_PLAY, false, roll_state(t->e, roll, i));
    play(t, i);
    advance(t);
    return NULL;
}

static const char *cmd_double(Table *t) {
    const GameState *s = &t->g.state;
    if (t->phase == NO_GAME)
        return NO_GAME_MSG;
    if (!rules_has_cube(t->g.rules))
        return "The cube is not in use (see `set cube use').";
    if (t->phase == DOUBLED || t->resign > 0 || computer(t, s->turn))
        return "You are only allowed to double if you are on roll.";
    if (t->phase == ROLLED)
        return "You can't double after rolling the dice -- wait until your "
               "next turn.";
    if (s->cube != CUBE_CENTERED && s->cube != s->turn)
        return "You do not own the cube.";
    if (s->cube_turns >= CUBE_TURNS_MAX)
        return "The cube is already at its highest supported value ; you "
               "can't double any more.";
    offer(t);
    tutor_double(t, true);
    record(t, CHOICE_DOUBLE, true, NULL);
    advance(t);
    return NULL;
}

static const char *cmd_take(Table *t) {
    if (t->phase != DOUBLED)
        return "The cube must have been offered before you can take it.";
    if (t->resign > 0)
        return RESOLVE_FIRST;
    take(t, true);
    advance(t);
    return NULL;
}

static const char *cmd_drop(Table *t) {
    if (t->phase != DOUBLED)
        return "The cube must have been offered before you can drop it.";
    if (t->resign > 0)
        return RESOLVE_FIRST;
    drop(t, true);
    advance(t);
    return NULL;
}

/* accept and reject answer a resignation if one is offered, else the cube;
 * agree and decline answer only a resignation. */
static const char *cmd_answer(Table *t, bool accepts, bool cube) {
    if (t->resign > 0) {
        if (computer(t, acting(t)))
            return COMPUTER_TURN;
        resign_answer(t, accepts);
        advance(t);
        return NULL;
    }
    if (cube && t->phase == DOUBLED)
        return accepts ? cmd_take(t) : cmd_drop(t);
    if (cube)
        return accepts ? "You can only accept if the cube or a resignation "
                         "has been offered."
                       : "You can only reject if the cube or a resignation "
                         "has been offered.";
    if (t->phase == NO_GAME)
        return NO_GAME_MSG;
    return "No resignation was offered.";
}

/* resign [single|normal|gammon|backgammon|1|2|3], by the side that must
 * act: a single game when not said. */
static const char *cmd_resign(Table *t, char **words, int n) {
    static const char *const KEY[] = {"normal", "single", "gammon",
                                      "backgammon"};
    static const int KIND[] = {1, 1, 2, 3};
    if (t->phase == NO_GAME)
        return "You must be playing a game if you want to resign it.";
    if (n > 1)
        return "usage: resign [single|gammon|backgammon]";
    int kind = n == 0 ? 1 : 0;
    if (n == 1) {
        const char *w = words[0];
        if (w[0] >= '0' && w[0] <= '9') {
            long v = strtol(w, NULL, 10); /* as gnubg reads it: 2x is 2 */
            kind = v >= 1 && v <= 3 ? (int)v : 0;
        } else {
            size_t len = strlen(w);
            for (int i = 0; i < 4 && kind == 0; i++)
                if (len <= strlen(KEY[i]) && strncasecmp(w, KEY[i], len) == 0)
                    kind = KIND[i];
        }
        if (kind == 0) {
            snprintf(t->msg, sizeof t->msg,
                     "Unknown keyword `%.64s' (see `help resign').", w);
            return t->msg;
        }
    }
    int side = acting(t);
    if (computer(t, side))
        return COMPUTER_TURN;
    if (t->declined > 0 && kind <= t->declined) {
        snprintf(t->msg, sizeof t->msg,
                 "%s has already declined your offer of a %s.",
                 t->name[!side], RESIGN_KIND[t->declined]);
        return t->msg;
    }
    t->resign = kind;
    t->resigner = side;
    say(t, "%s offers to resign a %s.", t->name[side], RESIGN_KIND[kind]);
    draw(t);
    advance(t);
    return NULL;
}

/* While a resignation waits, says so: show turn and set turn. */
static void say_resigned(const Table *t) {
    say(t, "%s has offered to resign a %s.", t->name[t->resigner],
        RESIGN_KIND[t->resign]);
}

static const char *cmd_play(Table *t) {
    if (t->phase == NO_GAME)
        return NO_GAME_MSG;
    if (!computer(t, acting(t)))
        return "It's not the computer's turn to play.";
    advance(t);
    return NULL;
}

static const char *cmd_end(Table *t, char **words, int n) {
    if (n == 1 && strcmp(words[0], "quiz") == 0)
        return NOT_ASKING;
    if (n != 1 || strcmp(words[0], "game") != 0)
        return "usage: end game|quiz";
    if (t->phase == NO_GAME)
        return NO_GAME_MSG;
    t->end = true;
    advance(t);
    return NULL;
}

/* The plays of the roll, best first by the net, as gnubg lists them. */
static void hint_moves(Table *t, int count) {
    const GameState *s = &t->g.state;
    int roll = roll_index(t->g.dice[0], t->g.dice[1]);
    expand_roll(s, roll, t->e);
    if (roll_passes(t->e, roll)) {
        say(t, "There are no legal moves.");
        return;
    }
    int n = roll_plays(t->e, roll);
    int *order = malloc((size_t)n * sizeof *order);
    float *eq = play_equities(t, roll);
    if (order == NULL)
        abort();
    for (int i = 0; i < n; i++)
        order[i] = i;
    /* An insertion sort keeps equal plays in the generator's order. */
    for (int i = 1; i < n; i++)
        for (int j = i; j > 0 && eq[order[j]] > eq[order[j - 1]]; j--) {
            int k = order[j];
            order[j] = order[j - 1];
            order[j - 1] = k;
        }
    const char *how = rules_has_cube(t->g.rules) ? "Cubeful 0-ply"
                                                  : "Cubeless 0-ply";
    for (int r = 0; r < n && r < count; r++) {
        char text[64];
        play_format(t->e, s, roll, order[r], text, sizeof text);
        fprintf(t->out, "%5d. %-17s%-29sEq.: %+.3f", r + 1, how, text,
                (double)eq[order[r]]);
        if (r > 0)
            fprintf(t->out, " (%+.3f)", (double)(eq[order[r]] - eq[order[0]]));
        fputc('\n', t->out);
    }
    free(order);
    free(eq);
}

/* The cube decision of the side on roll, as gnubg's cube analysis: the
 * proper action's equity first, then the others against it. */
static void hint_cube(Table *t) {
    enum { ND, DT, DP };
    const GameState *s = &t->g.state;
    bool re = s->cube != CUBE_CENTERED;
    float hold, owned;
    net_cube_equities(t->np, s, &hold, &owned);
    float eq[3] = {[ND] = hold, [DT] = 2 * owned, [DP] = 1};
    const char *label[3] = {[ND] = re ? "No redouble" : "No double",
                            [DT] = re ? "Redouble, take" : "Double, take",
                            [DP] = re ? "Redouble, pass" : "Double, pass"};
    bool takes = eq[DT] < eq[DP];
    float doubled = takes ? eq[DT] : eq[DP];
    char proper[64];
    int order[3];

    if (doubled > hold) {
        snprintf(proper, sizeof proper, "%s", label[takes ? DT : DP]);
        order[0] = takes ? DT : DP;
        order[1] = takes ? DP : DT;
        order[2] = ND;
    } else {
        if (hold >= eq[DP])
            snprintf(proper, sizeof proper, "Too good to %s, %s",
                     re ? "redouble" : "double", takes ? "take" : "pass");
        else
            snprintf(proper, sizeof proper, "%s, take", label[ND]);
        order[0] = ND;
        order[1] = DP;
        order[2] = DT;
    }

    say(t, "\nCube analysis");
    say(t, "Cubeful equities:");
    for (int r = 0; r < 3; r++) {
        fprintf(t->out, "%d. %-20s%+.3f", r + 1, label[order[r]],
                (double)eq[order[r]]);
        if (r > 0)
            fprintf(t->out, "  (%+.3f)",
                    (double)(eq[order[r]] - eq[order[0]]));
        fputc('\n', t->out);
    }
    say(t, "Proper cube action: %s\n", proper);
}

static const char *cmd_hint(Table *t, char **words, int n) {
    long count = 10;
    if (n > 1)
        return "usage: hint [count]";
    if (n == 1) {
        char *end;
        errno = 0;
        count = strtol(words[0], &end, 10);
        if (errno != 0 || end == words[0] || *end != '\0' || count < 1 ||
            count > INT_MAX)
            return "usage: hint [count]";
    }
    if (t->phase == NO_GAME)
        return NO_GAME_MSG;
    if (t->np == NULL)
        return "hint needs a net (see `load weights')";
    if (!net_fits(t))
        return "the loaded net was trained under other rules";
    if (t->resign > 0) {
        /* gnubg's resignation analysis, for the side that must answer */
        double before = resign_equity(t), after = resign_value(t);
        say(t, "Equity before resignation : %+.3f", before);
        say(t, "Equity after resignation : %+.3f (%+.3f)", after,
            after - before);
        say(t, "Correct resign decision : %s",
            after >= before ? "Accept" : "Reject");
    } else if (t->phase == ROLLED)
        hint_moves(t, (int)count);
    else if (rules_has_cube(t->g.rules) &&
             (t->phase == DOUBLED || t->g.state.can_double))
        hint_cube(t);
    else
        return "You must roll the dice before you can move.";
    return NULL;
}

/* ---- set ---- */

static const char *set_board(Table *t, char **words, int n) {
    GameState s;
    if (t->phase == NO_GAME)
        return "There must be a game in progress to set the board.";
    if (n != 1)
        return "You must specify a position (see `help set board').";
    if (!state_from_id(words[0], &s))
        return "Illegal position.";
    GameState opp = state_next(&s);
    if (state_checkers(&s) == 0 || state_checkers(&opp) == 0)
        return "Illegal position.";
    memcpy(t->g.state.checkers, s.checkers, sizeof s.checkers);
    t->resign = t->declined = 0;
    draw(t);
    return NULL;
}

/* The side on roll may double when the cube is in the middle or theirs. */
static void allow_double(GameState *s) {
    s->can_double = (s->cube == CUBE_CENTERED || s->cube == s->turn) &&
                    s->cube_turns < CUBE_TURNS_MAX;
}

static const char *set_turn(Table *t, char **words, int n) {
    if (t->phase == NO_GAME)
        return "There must be a game in progress to set a player on roll.";
    if (n != 1)
        return "Which player do you want to set on roll?";
    int side = find_player(t, words[0]);
    if (side < 0) {
        snprintf(t->msg, sizeof t->msg, "Unknown player `%s'", words[0]);
        return t->msg;
    }
    if (t->resign > 0) {
        say_resigned(t);
        return RESOLVE_FIRST;
    }
    if (side != t->g.state.turn)
        t->g.state = state_next(&t->g.state);
    allow_double(&t->g.state);
    t->phase = ON_ROLL;
    say(t, "`%s' is now on roll.", t->name[side]);
    return NULL;
}

static const char *set_dice(Table *t, char **words, int n) {
    int d[2] = {0, 0};
    if (t->phase == NO_GAME)
        return "There must be a game in progress to set the dice.";
    if (n == 1 && strlen(words[0]) == 2) {
        d[0] = words[0][0] - '0';
        d[1] = words[0][1] - '0';
    } else if (n == 2 && strlen(words[0]) == 1 && strlen(words[1]) == 1) {
        d[0] = words[0][0] - '0';
        d[1] = words[1][0] - '0';
    }
    if (d[0] < 1 || d[0] > 6 || d[1] < 1 || d[1] > 6)
        return "You must specify two numbers from 1 to 6 for the dice.";
    if (t->phase == DOUBLED) {
        snprintf(t->msg, sizeof t->msg,
                 "Please wait for %s to consider the cube before moving.",
                 t->name[acting(t)]);
        return t->msg;
    }
    t->g.dice[0] = d[0];
    t->g.dice[1] = d[1];
    t->phase = ROLLED;
    t->resign = t->declined = 0;
    say(t, "The dice have been set to %d and %d.", d[0], d[1]);
    return NULL;
}

static const char *set_cube(Table *t, char **words, int n) {
    GameState *s = &t->g.state;
    if (t->phase == NO_GAME)
        return "There must be a game in progress to set the cube.";
    if (!rules_has_cube(t->g.rules))
        return "The cube is not in use (see `set cube use').";
    if (t->phase == DOUBLED) {
        snprintf(t->msg, sizeof t->msg,
                 "Please wait for %s to consider the cube before moving.",
                 t->name[acting(t)]);
        return t->msg;
    }
    if (strcmp(words[0], "value") == 0) {
        char *end;
        long v = n == 2 ? strtol(words[1], &end, 10) : 0;
        int turns = 0;
        while (turns <= CUBE_TURNS_MAX && (1L << turns) < v)
            turns++;
        if (n != 2 || *end != '\0' || turns > CUBE_TURNS_MAX ||
            (1L << turns) != v)
            return "You must specify a legal cube value (see `help set cube "
                   "value').";
        s->cube_turns = (uint8_t)turns;
        say(t, "The cube has been set to %ld.", v);
    } else if (strcmp(words[0], "owner") == 0) {
        if (n != 2)
            return "You must specify which player owns the cube (see `help "
                   "set cube owner').";
        if (strcmp(words[1], "centre") == 0 ||
            strcmp(words[1], "center") == 0) {
            s->cube = CUBE_CENTERED;
            say(t, "The cube has been centred.");
        } else {
            int side = find_player(t, words[1]);
            if (side < 0) {
                snprintf(t->msg, sizeof t->msg, "Unknown player `%s'",
                         words[1]);
                return t->msg;
            }
            s->cube = (int8_t)side;
            say(t, "%s now owns the cube.", t->name[side]);
        }
    } else {
        if (n != 1)
            return "usage: set cube centre";
        s->cube = CUBE_CENTERED;
        say(t, "The cube has been centred.");
    }
    allow_double(s);
    t->resign = t->declined = 0;
    return NULL;
}

/* set matchid: gnubg's match ID read back, as match_id writes it. The
 * Position ID stays; the cube, who is on roll, whose decision it is, the dice,
 * a resignation and the score are taken from the ID. gnubg steps back from
 * a double to its offer; fern keeps the double waiting, so that every ID it
 * writes reads back to the same board. A match, Crawford, a game not in
 * play, fields that disagree and a cube the rules lack are refused. */
static const char *set_matchid(Table *t, char **words, int n) {
    if (t->phase == NO_GAME)
        return "There must be a game in progress to set the match ID.";
    if (n != 1)
        return "Usage: set matchid <matchid>";
    const char *id = words[0];
    snprintf(t->msg, sizeof t->msg, "Illegal match ID '%.64s'", id);
    uint8_t key[9];
    if (strlen(id) != 12)
        return t->msg;
    for (int i = 0; i < 3; i++) {
        unsigned v = 0;
        for (int j = 0; j < 4; j++) {
            const char *c = strchr(BASE64, id[4 * i + j]);
            if (c == NULL)
                return t->msg;
            v = v << 6 | (unsigned)(c - BASE64);
        }
        key[3 * i] = (uint8_t)(v >> 16);
        key[3 * i + 1] = (uint8_t)(v >> 8);
        key[3 * i + 2] = (uint8_t)v;
    }
    int bit = 0;
    unsigned turns = get_bits(key, &bit, 4);
    unsigned owner = get_bits(key, &bit, 2);
    int roller = (int)get_bits(key, &bit, 1);
    unsigned crawford = get_bits(key, &bit, 1);
    unsigned state = get_bits(key, &bit, 3);
    int actor = (int)get_bits(key, &bit, 1);
    bool doubled = get_bits(key, &bit, 1);
    int resign = (int)get_bits(key, &bit, 2);
    int d1 = (int)get_bits(key, &bit, 3), d2 = (int)get_bits(key, &bit, 3);
    unsigned length = get_bits(key, &bit, 15);
    int score[2];
    for (int p = 0; p < 2; p++)
        score[p] = (int)get_bits(key, &bit, 15);

    bool rolled = d1 != 0 || d2 != 0;
    /* Who must act: the side doubled, the side a resignation is offered
     * to, or else the one on roll. */
    if (turns > CUBE_TURNS_MAX || owner == 2 || crawford || state != 1 ||
        (rolled && (d1 < 1 || d1 > 6 || d2 < 1 || d2 > 6)) ||
        (doubled && (rolled || (owner != 3 && (int)owner != roller) ||
                     turns == CUBE_TURNS_MAX)) ||
        (resign == 0 && actor != (doubled ? !roller : roller)))
        return t->msg;
    if (length != 0) {
        snprintf(t->msg, sizeof t->msg,
                 "fern has no match play; '%.64s' is a match to %u points.",
                 id, length);
        return t->msg;
    }
    if (!rules_has_cube(t->g.rules) && (turns != 0 || owner != 3 || doubled))
        return "The cube is disabled (see `help set cube use').";

    /* As in gnubg, the checkers stay those of the side on roll, so the
     * Position ID stays the same when the roller changes. */
    GameState *s = &t->g.state;
    s->turn = (int8_t)side_of(roller);
    s->cube_turns = (uint8_t)turns;
    s->cube = owner == 3 ? CUBE_CENTERED : (int8_t)side_of((int)owner);
    allow_double(s);
    t->phase = doubled ? DOUBLED : rolled ? ROLLED : ON_ROLL;
    t->g.dice[0] = d1;
    t->g.dice[1] = d2;
    t->resign = resign;
    t->resigner = !side_of(actor);
    t->declined = 0;
    for (int p = 0; p < 2; p++)
        t->score[side_of(p)] = score[p];
    if (rolled)
        say(t, "The dice have been set to %d and %d.", d1, d2);
    if (turns > 0)
        say(t, "The cube has been set to %d.", 1 << turns);
    draw(t);
    return NULL;
}

static const char *set_player(Table *t, char **words, int n) {
    if (n < 1)
        return "You must specify a player (see `help set player').";
    if (strcmp(words[0], "both") == 0) {
        if (n == 3 && strcmp(words[1], "name") == 0)
            return "You must specify two player names.";
        for (int p = 0; p < 2; p++) {
            char who[2] = {(char)('0' + p), '\0'};
            char *one[2] = {who, words[1]};
            const char *err = n == 2 ? set_player(t, one, 2)
                                     : "usage: set player both human|fern";
            if (err != NULL)
                return err;
        }
        return NULL;
    }
    int side = find_player(t, words[0]);
    if (side < 0) {
        snprintf(t->msg, sizeof t->msg,
                 "Unknown player `%s' (see `help set player').", words[0]);
        return t->msg;
    }
    int player = player_of(side);
    if (n == 2 && strcmp(words[1], "human") == 0) {
        t->human[side] = true;
        say(t, "Moves for %s must now be entered manually.", t->name[side]);
    } else if (n == 2 && (strcmp(words[1], "fern") == 0 ||
                          strcmp(words[1], "gnubg") == 0 ||
                          strcmp(words[1], "computer") == 0)) {
        t->human[side] = false;
        say(t, "Moves for %s will now be played by fern.", t->name[side]);
    } else if (n == 3 && strcmp(words[1], "name") == 0) {
        const char *name = words[2];
        if (strlen(name) >= sizeof t->name[side] ||
            strcmp(name, "0") == 0 || strcmp(name, "1") == 0 ||
            strcmp(name, "both") == 0 || strcmp(name, t->name[!side]) == 0) {
            snprintf(t->msg, sizeof t->msg, "`%s' is not a valid name.",
                     name);
            return t->msg;
        }
        snprintf(t->name[side], sizeof t->name[side], "%s", name);
        say(t, "Player %d is now known as `%s'.", player, name);
    } else {
        return "usage: set player <player> human|fern|name <name>";
    }
    return NULL;
}

static const char *set_beavers(Table *t, char **words, int n) {
    if (n != 1)
        return "usage: set beavers 0";
    if (strcmp(words[0], "0") != 0)
        return "fern does not allow beavers.";
    say(t, "No beavers allowed in money sessions.");
    return NULL;
}

/* set tutor off, a level's name, or a loss in equity. */
static const char *set_tutor(Table *t, char **words, int n) {
    static const char USAGE[] =
        "usage: set tutor off|blunder|bad|doubtful|<loss>, a loss from "
        "0.001 to 3";
    double loss;
    if (n != 1 || !parse_threshold(words[0], &loss))
        return USAGE;
    t->tutor = loss;
    show_tutor(t);
    return NULL;
}

/* set quiz off, a level's name, or a loss in equity; or set quiz ply. */
static const char *set_quiz(Table *t, char **words, int n) {
    if (n >= 1 && strcmp(words[0], "ply") == 0) {
        if (n != 2 || words[1][0] < '0' || words[1][0] > '0' + SEARCH_MAX_PLY ||
            words[1][1] != '\0')
            return "usage: set quiz ply <n>, 0 to 4";
        t->quiz_ply = words[1][0] - '0';
    } else {
        double loss;
        if (n != 1 || !parse_threshold(words[0], &loss))
            return "usage: set quiz off|blunder|bad|doubtful|<loss>, a loss "
                   "from 0.001 to 3, or set quiz ply <n>";
        if (loss != t->quiz) {
            quiz_leave(t); /* its questions are those of the old one */
            t->nerrors = 0;
        }
        t->quiz = loss;
        t->quiz_chosen = true;
    }
    quiz_tend(t);
    show_quiz(t);
    return NULL;
}

static const char *cmd_set(Table *t, char **words, int n) {
    const char *key = words[0];
    if (t->asking > 0 && sets_position(words, n))
        return IN_QUIZ;
    if (strcmp(key, "quiz") == 0)
        return set_quiz(t, words + 1, n - 1);
    if (strcmp(key, "board") == 0)
        return set_board(t, words + 1, n - 1);
    if (strcmp(key, "turn") == 0)
        return set_turn(t, words + 1, n - 1);
    if (strcmp(key, "matchid") == 0)
        return set_matchid(t, words + 1, n - 1);
    if (strcmp(key, "dice") == 0)
        return set_dice(t, words + 1, n - 1);
    if (strcmp(key, "player") == 0)
        return set_player(t, words + 1, n - 1);
    if (strcmp(key, "beavers") == 0)
        return set_beavers(t, words + 1, n - 1);
    if (strcmp(key, "tutor") == 0)
        return set_tutor(t, words + 1, n - 1);
    if (strcmp(key, "cube") == 0 && n >= 2 &&
        (strcmp(words[1], "value") == 0 || strcmp(words[1], "owner") == 0 ||
         strcmp(words[1], "centre") == 0 || strcmp(words[1], "center") == 0))
        return set_cube(t, words + 1, n - 1);
    return TABLE_UNKNOWN;
}

/* ---- show ---- */

static const char *show_board(Table *t, char **words, int n) {
    if (n == 1) {
        GameState s;
        if (!state_from_id(words[0], &s))
            return "Illegal position.";
        Phase phase = t->phase;
        t->phase = NO_GAME; /* a bare position, without the game's margins */
        draw_position(t, &s, false);
        t->phase = phase;
        return NULL;
    }
    if (n > 1)
        return "usage: show board [<position ID>]";
    if (t->phase == NO_GAME)
        return "No position specified and no game in progress.";
    draw(t);
    return NULL;
}

static const char *show_pipcount(Table *t) {
    if (t->phase == NO_GAME)
        return "No position specified and no game in progress.";
    const GameState *s = &t->g.state;
    GameState opp = state_next(s);
    say(t, "The pip counts are: %s %d, %s %d.", t->name[s->turn],
        state_pips(s), t->name[!s->turn], state_pips(&opp));
    return NULL;
}

static const char *show_cube(Table *t) {
    const GameState *s = &t->g.state;
    if (t->phase == NO_GAME)
        return "No game in progress.";
    if (!rules_has_cube(t->g.rules))
        say(t, "The cube is not in use.");
    else if (s->cube == CUBE_CENTERED)
        say(t, "The cube is at %d, and is centred.", 1 << s->cube_turns);
    else
        say(t, "The cube is at %d, and is owned by %s.", 1 << s->cube_turns,
            t->name[s->cube]);
    return NULL;
}

static const char *show_dice(Table *t) {
    if (t->phase == NO_GAME)
        return "No game in progress.";
    if (t->phase == ROLLED)
        say(t, "%s has rolled %d and %d.", t->name[t->g.state.turn],
            t->g.dice[0], t->g.dice[1]);
    else
        say(t, "%s has not rolled the dice.", t->name[t->g.state.turn]);
    return NULL;
}

static const char *show_player(Table *t) {
    for (int p = 0; p < 2; p++) {
        int side = side_of(p);
        say(t, "Player %d:\n  Name: %s\n  Type: %s\n", p, t->name[side],
            t->human[side] ? "human" : "fern");
    }
    return NULL;
}

static const char *cmd_show(Table *t, char **words, int n) {
    const char *key = words[0];
    if (strcmp(key, "board") == 0)
        return show_board(t, words + 1, n - 1);
    if (n != 1)
        return TABLE_UNKNOWN;
    if (strcmp(key, "pipcount") == 0)
        return show_pipcount(t);
    if (strcmp(key, "cube") == 0)
        return show_cube(t);
    if (strcmp(key, "dice") == 0)
        return show_dice(t);
    if (strcmp(key, "turn") == 0) {
        if (t->phase == NO_GAME)
            return "No game is being played.";
        if (t->resign > 0)
            say_resigned(t);
        else
            say(t, "%s is on move.", t->name[acting(t)]);
        return NULL;
    }
    if (strcmp(key, "score") == 0) {
        show_score(t);
        return NULL;
    }
    if (strcmp(key, "player") == 0)
        return show_player(t);
    if (strcmp(key, "tutor") == 0) {
        show_tutor(t);
        return NULL;
    }
    if (strcmp(key, "quiz") == 0) {
        show_quiz(t);
        return NULL;
    }
    if (strcmp(key, "beavers") == 0) {
        say(t, "No beavers allowed in money sessions.");
        return NULL;
    }
    return TABLE_UNKNOWN;
}

const char *table_command(Table *t, char **words, int n) {
    if (n == 0)
        return TABLE_UNKNOWN;
    const char *cmd = words[0];
    char **rest = words + 1;
    int m = n - 1;

    /* Single letters for the turn. d is double on roll and drop when
     * doubled: each is legal only where the other is not. */
    if (strcmp(cmd, "d") == 0 && t->phase == DOUBLED)
        cmd = "drop";
    else if (strcmp(cmd, "d") == 0)
        cmd = "double";
    else if (strcmp(cmd, "r") == 0)
        cmd = "roll";
    else if (strcmp(cmd, "t") == 0)
        cmd = "take";

    /* A play on its own, as in 13/7 8/5, or just its sources, 13 8. */
    size_t digits = strspn(cmd, "0123456789");
    if (strchr(cmd, '/') != NULL ||
        (digits > 0 && (cmd[digits] == '\0' || cmd[digits] == '('))) {
        cmd = "move";
        rest = words;
        m = n;
    }

    if (strcmp(cmd, "quiz") == 0)
        return m == 0 ? cmd_quiz(t) : "usage: quiz";
    if (strcmp(cmd, "give") == 0)
        return m != 1 || strcmp(rest[0], "up") != 0 ? "usage: give up"
               : t->asking > 0                      ? give_up(t)
                                                    : NOT_ASKING;
    if (t->asking > 0) {
        const char *told = quiz_command(t, cmd, rest, m);
        if (told != TABLE_UNKNOWN)
            return told;
    }
    if (strcmp(cmd, "roll") == 0)
        return m == 0 ? cmd_roll(t) : "usage: roll";
    if (strcmp(cmd, "move") == 0)
        return cmd_move(t, rest, m);
    if (strcmp(cmd, "double") == 0)
        return m == 0 ? cmd_double(t) : "usage: double";
    if (strcmp(cmd, "take") == 0)
        return m == 0 ? cmd_take(t) : "usage: take";
    if (strcmp(cmd, "drop") == 0 || strcmp(cmd, "pass") == 0)
        return m == 0 ? cmd_drop(t) : "usage: drop";
    if (strcmp(cmd, "accept") == 0)
        return m == 0 ? cmd_answer(t, true, true) : "usage: accept";
    if (strcmp(cmd, "reject") == 0)
        return m == 0 ? cmd_answer(t, false, true) : "usage: reject";
    if (strcmp(cmd, "agree") == 0)
        return m == 0 ? cmd_answer(t, true, false) : "usage: agree";
    if (strcmp(cmd, "decline") == 0)
        return m == 0 ? cmd_answer(t, false, false) : "usage: decline";
    if (strcmp(cmd, "resign") == 0)
        return cmd_resign(t, rest, m);
    if (strcmp(cmd, "redouble") == 0 || strcmp(cmd, "beaver") == 0)
        return t->phase == DOUBLED
                   ? "Beavers are disabled (see `help set beavers')."
                   : "The cube must have been offered before you can "
                     "redouble it.";
    if (strcmp(cmd, "play") == 0)
        return m == 0 ? cmd_play(t) : "usage: play";
    if (strcmp(cmd, "hint") == 0)
        return cmd_hint(t, rest, m);
    if (strcmp(cmd, "end") == 0)
        return cmd_end(t, rest, m);
    if (strcmp(cmd, "set") == 0 && m >= 1)
        return cmd_set(t, rest, m);
    if (strcmp(cmd, "show") == 0 && m >= 1)
        return cmd_show(t, rest, m);
    return TABLE_UNKNOWN;
}
