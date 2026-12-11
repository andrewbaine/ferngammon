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
#include "rng.h"
#include "state.h"

const char TABLE_UNKNOWN[] = "unknown command";

static const char NO_GAME_MSG[] =
    "No game in progress (type `new game' to start one).";
static const char COMPUTER_TURN[] =
    "It is the computer's turn -- type `play' to force it to move immediately.";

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
    double tutor;      /* tell of a human's choice losing this much; <0 off */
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

/* The side not on roll takes; a human's take is told to the tutor. */
static void take(Table *t, bool human) {
    say(t, "%s accepts the cube at %d.", t->name[!t->g.state.turn],
        2 << t->g.state.cube_turns);
    if (human)
        tutor_take(t, true);
    game_double(&t->g);
    t->phase = ON_ROLL;
}

static void drop(Table *t, bool human) {
    int points = 1 << t->g.state.cube_turns;
    say(t, "%s refuses the cube and gives up %d point%s.",
        t->name[!t->g.state.turn], points, plural(points));
    if (human)
        tutor_take(t, false);
    game_drop(&t->g);
    finish(t, 1);
}

/* The opening roll: each side throws a die, O first, until they differ, and
 * the higher plays both, its own die first. */
static void opening(Table *t, Rules rules) {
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
 * starts one, while someone is at the keyboard. */
static void advance(Table *t) {
    for (;;) {
        if (t->phase == NO_GAME) {
            if (!t->human[P1] && !t->human[P2])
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
    t->tutor = -1;
    t->e = expansion_new();
    table_seed(t, 0);
    return t;
}

void table_free(Table *t) {
    if (t == NULL)
        return;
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
}

bool table_game_rules(const Table *t, Rules *rules) {
    if (t->phase == NO_GAME)
        return false;
    *rules = t->g.rules;
    return true;
}

void table_use_bearoff(Table *t, const Bearoff *b) {
    t->bearoff = b;
    if (t->np != NULL)
        net_player_use_bearoff(t->np, b);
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
    if (t->phase == NO_GAME)
        snprintf(buf, size, "(No game) ");
    else
        snprintf(buf, size, "(%s) ", t->name[acting(t)]);
}

void table_on_board(Table *t, TableBoard board, void *ctx) {
    t->board = board;
    t->board_ctx = ctx;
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

/* Losses are compared as they are written, to the thousandth, so that a
 * loss shown as 0.080 is told at a threshold of 0.08. */
static long thousandths(double x) {
    return (long)(x * 1000 + (x < 0 ? -0.5 : 0.5));
}

/* Tells of a human's choice that lost at least the tutor's threshold: what
 * it was, what it lost, and what was best. The net must fit the rules. */
static void tutor_tell(const Table *t, double loss, const char *mine,
                       const char *what, const char *best) {
    long lost = thousandths(loss);
    if (t->tutor < 0 || lost <= 0 || lost < thousandths(t->tutor))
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
    const char *name = NULL;
    for (size_t i = 0; i < sizeof TUTOR_LEVEL / sizeof *TUTOR_LEVEL; i++)
        if (thousandths(t->tutor) == thousandths(TUTOR_LEVEL[i].loss))
            name = TUTOR_LEVEL[i].name;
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

/* The side on roll doubles, or rolls without doubling. A double is worth
 * what the opponent's right answer leaves, as score values it. */
static void tutor_double(Table *t, bool doubles) {
    if (!tutoring(t))
        return;
    const GameState *s = &t->g.state;
    float hold, owned;
    net_cube_equities(t->np, s, &hold, &owned);
    double offered = 2 * owned < 1 ? 2 * owned : 1;
    bool re = s->cube != CUBE_CENTERED;
    const char *nd = re ? "no redouble" : "no double";
    const char *dbl = re ? "redouble" : "double";
    if (doubles)
        tutor_tell(t, hold - offered, dbl, "action", nd);
    else
        tutor_tell(t, offered - hold, nd, "action", dbl);
}

/* The side not on roll takes or drops the double of the side on roll. */
static void tutor_take(Table *t, bool takes) {
    if (!tutoring(t))
        return;
    float hold, owned;
    net_cube_equities(t->np, &t->g.state, &hold, &owned);
    double take = -2.0 * owned, drop = -1;
    if (takes)
        tutor_tell(t, drop - take, "take", "action", "drop");
    else
        tutor_tell(t, take - drop, "drop", "action", "take");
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
    if (rules_has_cube(t->g.rules) && t->g.state.can_double)
        tutor_double(t, false);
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

    char text[128] = "", err[96];
    for (int i = 0; i < n; i++) {
        if (strlen(text) + strlen(words[i]) + 2 > sizeof text)
            return "Illegal or unparsable move.";
        if (i > 0)
            strcat(text, " ");
        strcat(text, words[i]);
    }
    int roll = roll_index(t->g.dice[0], t->g.dice[1]);
    expand_roll(&t->g.state, roll, t->e);
    int i;
    if (n == 0) {
        if (roll_plays(t->e, roll) != 1)
            return "You must specify a move (type `help move' for "
                   "instructions).";
        i = 0;
        char said[64];
        play_format(t->e, &t->g.state, roll, 0, said, sizeof said);
        say(t, "%s moves %s.", t->name[t->g.state.turn], said);
    } else {
        i = play_parse(t->e, &t->g.state, roll, text, err, sizeof err);
        if (i < 0)
            return "Illegal or unparsable move.";
    }
    tutor_move(t, roll, i);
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
    if (n != 1 || strcmp(words[0], "game") != 0)
        return "usage: end game";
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
    if (n != 1)
        return USAGE;
    double loss = -1;
    if (strcmp(words[0], "off") == 0) {
        t->tutor = -1;
        say(t, "The tutor is off.");
        return NULL;
    }
    for (size_t i = 0; i < sizeof TUTOR_LEVEL / sizeof *TUTOR_LEVEL; i++)
        if (strcmp(words[0], TUTOR_LEVEL[i].name) == 0)
            loss = TUTOR_LEVEL[i].loss;
    if (loss < 0) {
        char *end;
        errno = 0;
        loss = strtod(words[0], &end);
        if (errno != 0 || end == words[0] || *end != '\0' ||
            !(loss >= 0.001 && loss <= 3))
            return USAGE;
    }
    t->tutor = loss;
    show_tutor(t);
    return NULL;
}

static const char *cmd_set(Table *t, char **words, int n) {
    const char *key = words[0];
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

    if (strcmp(cmd, "roll") == 0)
        return m == 0 ? cmd_roll(t) : "usage: roll";
    if (strcmp(cmd, "move") == 0)
        return cmd_move(t, rest, m);
    /* A play on its own, as in 13/7 8/5, or 2 3 for bearing off. */
    if (strchr(cmd, '/') != NULL ||
        (cmd[0] >= '1' && cmd[0] <= '6' && (cmd[1] == '\0' || cmd[1] == '(')))
        return cmd_move(t, words, n);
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
