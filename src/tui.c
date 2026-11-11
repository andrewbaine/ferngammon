/* The board is always drawn the same way up: X's home is bottom right and O's
 * top right, X moves anticlockwise and O clockwise. Only the point numbers
 * change, to those of the player on turn, since plays are written in their
 * numbering. Input is a line at a time, so the game can also be scripted. */
#define _POSIX_C_SOURCE 200809L
#include "tui.h"

#include <errno.h>
#include <signal.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "expand.h"
#include "state.h"

/* The dice as the panel shows them, as gnubg does, on the side on turn. */
typedef enum {
    DICE_HIDDEN,  /* the game is over */
    DICE_ON_ROLL, /* to roll, or double first: the dice are not shown yet */
    DICE_ROLLED   /* thrown: "Rolled 62" */
} Dice;

typedef struct {
    Rules rules;
    FILE *in, *out;
    bool term;          /* out is a terminal: redraw in place, in colour */
    bool computer[2];   /* the side is not at the keyboard */
    Player player[2];   /* how a computer side decides; move NULL is random */
    Rng pick;           /* the random mover's choices, apart from the dice */
    char status[2][96]; /* what happened last, one line per side */
    Dice dice;          /* what the panel shows of the side on turn's dice */
    int rolled[2][2];   /* each side's last roll, 0 before its first */
    char error[96];     /* why the last input was refused */
} Tui;

static volatile sig_atomic_t interrupted;

static void on_interrupt(int sig) {
    (void)sig;
    interrupted = 1;
}

static const char NAME[2] = {'X', 'O'};

static const char *colour(const Tui *t, int side) {
    if (!t->term)
        return "";
    return side == P1 ? "\033[1;31m" : "\033[1;36m";
}

static const char *plain(const Tui *t) {
    return t->term ? "\033[0m" : "";
}

/* One cell of a point: a checker, the count where there are more than fit, or
 * nothing. n is the count from X's side, height counts out from the edge. An
 * empty point is marked at the edge: on the top row by a dot that sits high
 * in the line, U+02D9, so both marks hug the board's border. */
static void cell(const Tui *t, int n, int height, bool top) {
    enum { ROWS = 5 };
    int side = n > 0 ? P1 : P2, count = abs(n);
    FILE *f = t->out;

    if (count < height)
        fputs(height > 1 ? "   "
              : !top    ? "  ."
              : t->term ? "  \033[1m\u02d9\033[0m" /* bold, as big as a . */
                        : "  \u02d9",
              f);
    else if (height == ROWS && count > ROWS)
        fprintf(f, "%s%3d%s", colour(t, side), count, plain(t));
    else
        fprintf(f, "  %s%c%s", colour(t, side), NAME[side], plain(t));
}

/* One cell of the bar, between the two pipes: a side's checkers there stand
 * in a column like a point's, but growing from the middle of the board, by
 * the word BAR, out to the border. from_middle counts rows out from the
 * middle, 1 to 5; the row by the border shows the count when more than 5
 * are waiting. */
static void bar_cell(const Tui *t, int side, int count, int from_middle) {
    enum { ROWS = 5 };
    FILE *f = t->out;

    if (count < from_middle)
        fputs("   ", f);
    else if (from_middle == ROWS && count > ROWS)
        fprintf(f, "%s%2d%s ", colour(t, side), count, plain(t));
    else
        fprintf(f, " %s%c%s ", colour(t, side), NAME[side], plain(t));
}

/* A point's label in the numbering of the player on turn. x is the point in
 * X's numbering. */
static int label(const GameState *s, int x) {
    return s->turn == P1 ? x : BAR - x;
}

static void label_row(const Tui *t, const GameState *s, int first, int dir) {
    fputs("   ", t->out);
    for (int i = 0; i < 12; i++) {
        fprintf(t->out, "%3d", label(s, first + dir * i));
        if (i == 5)
            fputs("      ", t->out);
    }
    fputs("\n", t->out);
}

/* The right margin of a row, counted out from the side's border: who sits on
 * that side and their pips, their borne-off checkers, then their dice as
 * gnubg shows them, and the cube if it is theirs. The side on turn shows
 * "On roll" until the cube is settled, then its roll; the other side shows
 * the roll it last played, since a computer side moves without stopping and
 * its dice would otherwise never be seen. The
 * labels stand 5 columns clear of the board, room for a tray of borne-off
 * checkers in rows of 3. */
static void margin(const Tui *t, const Game *g, const GameState *x, int side,
                   int row) {
    GameState own = side == P1 ? *x : state_next(x);
    int cube_owner = x->cube; /* absolute */

    if (row == 0)
        fprintf(t->out, "     %s%c%s  pips %3d", colour(t, side), NAME[side],
                plain(t), state_pips(&own));
    else if (row == 1)
        fprintf(t->out, "        off %3d", CHECKERS - state_checkers(&own));
    else if (row == 2 && side == g->state.turn && t->dice == DICE_ON_ROLL)
        fputs("        On roll", t->out);
    else if (row == 2 && t->rolled[side][0] != 0)
        fprintf(t->out, "        Rolled %d%d", t->rolled[side][0],
                t->rolled[side][1]);
    else if (row == 3 && rules_has_cube(t->rules) && cube_owner == side)
        fprintf(t->out, "        cube %d", 1 << x->cube_turns);
}

static void draw(const Tui *t, const Game *g) {
    enum { ROWS = 5 };
    const GameState *s = &g->state;
    GameState x = s->turn == P1 ? *s : state_next(s); /* from X's side */
    FILE *f = t->out;

    if (t->term)
        fputs("\033[H\033[2J", f);
    else
        fputs("\n", f);
    fprintf(f, "  %s\n", rules_name(t->rules));

    label_row(t, s, 13, 1);
    fputs("  +-------------------+---+-------------------+", f);
    margin(t, g, &x, P2, 0); /* each side's pips sit level with its border */
    fputs("\n", f);
    for (int h = 1; h <= ROWS; h++) {
        fputs("  |", f);
        for (int p = 13; p <= 24; p++) {
            cell(t, x.checkers[p], h, true);
            if (p == 18) {
                /* O waits on the top half; row h is ROWS + 1 - h from the
                 * middle. */
                fputs(" |", f);
                bar_cell(t, P2, -x.checkers[OPP_BAR], ROWS + 1 - h);
                fputs("|", f);
            }
        }
        fputs(" |", f);
        margin(t, g, &x, P2, h);
        fputs("\n", f);
    }
    fputs("  |                   |BAR|                   |", f);
    if (rules_has_cube(t->rules) && x.cube == CUBE_CENTERED)
        fprintf(f, "        cube %d", 1 << x.cube_turns);
    fputs("\n", f);
    for (int h = ROWS; h >= 1; h--) {
        fputs("  |", f);
        for (int p = 12; p >= 1; p--) {
            cell(t, x.checkers[p], h, false);
            if (p == 7) {
                /* X waits on the bottom half, drawn from the middle out. */
                fputs(" |", f);
                bar_cell(t, P1, x.checkers[BAR], ROWS + 1 - h);
                fputs("|", f);
            }
        }
        fputs(" |", f);
        margin(t, g, &x, P1, h);
        fputs("\n", f);
    }
    fputs("  +-------------------+---+-------------------+", f);
    margin(t, g, &x, P1, 0);
    fputs("\n", f);
    label_row(t, s, 12, -1);

    char id[STATE_ID_LEN + 1];
    state_to_id(s, id);
    fprintf(f, "  position %s\n\n", id);
    for (int side = 0; side < 2; side++)
        if (t->status[side][0] != '\0')
            fprintf(f, "  %s%c%s %s\n", colour(t, side), NAME[side], plain(t),
                    t->status[side]);
    if (t->error[0] != '\0')
        fprintf(f, "  %s\n", t->error);
}

/* Reads a line, trimmed of its newline and surrounding blanks. Returns false
 * at end of input or on an interrupt. */
static bool read_line(Tui *t, char *buf, size_t size) {
    fflush(t->out);
    for (;;) {
        if (interrupted)
            return false;
        if (fgets(buf, (int)size, t->in) != NULL)
            break;
        if (ferror(t->in) && errno == EINTR && !interrupted) {
            clearerr(t->in);
            continue;
        }
        return false;
    }
    if (!t->term)
        fputs(buf, t->out); /* echo, so a transcript reads as a dialogue */
    if (strchr(buf, '\n') == NULL) {
        if (!t->term)
            fputs("\n", t->out);
        int c;
        while ((c = fgetc(t->in)) != EOF && c != '\n')
            ;
    }
    buf[strcspn(buf, "\r\n")] = '\0';

    char *p = buf;
    while (*p == ' ' || *p == '\t')
        p++;
    memmove(buf, p, strlen(p) + 1);
    size_t n = strlen(buf);
    while (n > 0 && (buf[n - 1] == ' ' || buf[n - 1] == '\t'))
        buf[--n] = '\0';
    return true;
}

static bool is_quit(const char *s) {
    return strcmp(s, "q") == 0 || strcmp(s, "quit") == 0;
}

/* Asks the side a question with two answers, given by their first letters.
 * An empty line gives the first. Returns the answer's index, or -1 to quit. */
static int choose(Tui *t, const Game *g, int side, const char *question,
                  const char *a, const char *b) {
    char line[64];
    for (;;) {
        draw(t, g);
        fprintf(t->out, "  %s%c%s %s [%s/%s, q quits] ", colour(t, side),
                NAME[side], plain(t), question, a, b);
        if (!read_line(t, line, sizeof line) || is_quit(line))
            return -1;
        t->error[0] = '\0';
        if (line[0] == '\0' || strncmp(line, a, strlen(line)) == 0)
            return 0;
        if (strncmp(line, b, strlen(line)) == 0)
            return 1;
        snprintf(t->error, sizeof t->error, "answer %s or %s", a, b);
    }
}

static void list_plays(Tui *t, const Game *g, const Expansion *e, int roll) {
    char text[64];
    int n = roll_plays(e, roll);
    snprintf(t->error, sizeof t->error, "%d legal plays:", n);
    draw(t, g);
    for (int i = 0; i < n; i++) {
        play_format(e, &g->state, roll, i, text, sizeof text);
        fprintf(t->out, "    %s\n", text);
    }
    t->error[0] = '\0';
}

/* The side on turn types a play in from/to notation, the only way to give
 * one. Returns its position in the roll, or -1 to quit. */
static int ask_play(Tui *t, const Game *g, const Expansion *e, int roll) {
    int side = g->state.turn;
    bool listed = false;
    char line[128];

    for (;;) {
        if (!listed)
            draw(t, g);
        listed = false;
        fprintf(t->out, "  %s%c%s to play (? lists them, q quits): ",
                colour(t, side), NAME[side], plain(t));
        if (!read_line(t, line, sizeof line) || is_quit(line))
            return -1;
        t->error[0] = '\0';
        if (strcmp(line, "?") == 0 || strcmp(line, "list") == 0) {
            list_plays(t, g, e, roll);
            listed = true;
            continue;
        }
        int i = play_parse(e, &g->state, roll, line, t->error,
                           sizeof t->error);
        if (i >= 0)
            return i;
    }
}

/* Records a side's play for the status line. The roll is not told: the
 * panel showed it. */
static void said(Tui *t, const Game *g, const char *text, const char *note) {
    snprintf(t->status[g->state.turn], sizeof t->status[0], "plays %s%s",
             text, note);
}

static int game(Tui *t, Rng *r) {
    Expansion *e = expansion_new();
    Game g;
    char text[64];
    int points = 0;

    game_new(&g, r, t->rules);
    snprintf(t->status[g.state.turn], sizeof t->status[0],
             "wins the opening roll");

    for (;;) {
        int side = g.state.turn;

        /* The dice are thrown already, but not shown until the cube is
         * settled, as at the board. */
        bool cube = rules_has_cube(t->rules) && g.state.can_double;
        t->dice = cube ? DICE_ON_ROLL : DICE_ROLLED;
        t->rolled[side][0] = g.dice[0];
        t->rolled[side][1] = g.dice[1];
        if (cube) {
            const Player *p = &t->player[side];
            int c = !t->computer[side]
                        ? choose(t, &g, side, "Roll or double?", "roll", "double")
                    : p->offer != NULL && p->offer(&g, p->ctx) ? 1
                                                                : 0;
            if (c < 0)
                break;
            if (c == 1) {
                int stake = 2 << g.state.cube_turns;
                snprintf(t->status[side], sizeof t->status[0],
                         "doubles to %d", stake);
                const Player *q = &t->player[!side];
                c = !t->computer[!side]
                        ? choose(t, &g, !side, "Take or drop?", "take", "drop")
                    : q->take == NULL || q->take(&g, q->ctx) ? 0
                                                             : 1;
                if (c < 0)
                    break;
                if (c == 1) {
                    snprintf(t->status[!side], sizeof t->status[0], "drops");
                    points = game_drop(&g);
                    break;
                }
                snprintf(t->status[!side], sizeof t->status[0], "takes");
                game_double(&g);
            }
            t->dice = DICE_ROLLED;
        }

        int roll = roll_index(g.dice[0], g.dice[1]);
        expand_roll(&g.state, roll, e);

        int i;
        if (roll_passes(e, roll)) {
            i = 0;
            snprintf(t->status[side], sizeof t->status[0], "cannot move");
        } else if (roll_plays(e, roll) == 1) {
            i = 0;
            play_format(e, &g.state, roll, 0, text, sizeof text);
            said(t, &g, text, " (forced)");
        } else if (t->computer[side]) {
            const Player *p = &t->player[side];
            i = p->move != NULL
                    ? p->move(&g, e, roll, p->ctx)
                    : (int)rng_below(&t->pick, (uint32_t)roll_plays(e, roll));
            play_format(e, &g.state, roll, i, text, sizeof text);
            said(t, &g, text, "");
        } else {
            i = ask_play(t, &g, e, roll);
            if (i < 0)
                break;
            play_format(e, &g.state, roll, i, text, sizeof text);
            said(t, &g, text, "");
        }

        points = game_play(&g, roll_state(e, roll, i));
        if (points > 0)
            break;
        g.dice[0] = rng_die(r);
        g.dice[1] = rng_die(r);
    }

    t->dice = DICE_HIDDEN;
    draw(t, &g);
    if (g.winner >= 0) {
        int kind = points >> g.state.cube_turns; /* 1, 2 or 3 */
        const char *what = kind == 3 ? " with a backgammon"
                           : kind == 2 ? " with a gammon"
                                       : "";
        fprintf(t->out, "\n  %s%c%s wins %d point%s%s.\n", colour(t, g.winner),
                NAME[g.winner], plain(t), points, points > 1 ? "s" : "", what);
    } else {
        fputs("\n  Game abandoned.\n", t->out);
    }
    fflush(t->out);
    expansion_free(e);
    return g.winner >= 0 ? points : 0;
}

int tui_play(Rules rules, Rng *r, const Player *o, FILE *in, FILE *out) {
    Tui t = {.rules = rules,
             .in = in,
             .out = out,
             .term = isatty(fileno(out)) && isatty(fileno(in)),
             .computer = {[P2] = true},
             .player = {[P2] = o != NULL ? *o : (Player){0}},
             /* Seeded from r without drawing from it, so the dice of a seed
              * are the same whoever plays. */
             .pick = rng_seed(r->state ^ 0x5851f42d4c957f2dULL)};

    /* Ctrl-C ends the game rather than the program. Without SA_RESTART, a
     * read waiting for a line returns at once. */
    struct sigaction act = {.sa_handler = on_interrupt}, old;
    sigemptyset(&act.sa_mask);
    sigaction(SIGINT, &act, &old);
    interrupted = 0;

    int points = game(&t, r);

    sigaction(SIGINT, &old, NULL);
    if (interrupted)
        clearerr(in);
    interrupted = 0;
    return points;
}
