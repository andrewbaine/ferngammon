/* Checks the successor generator against goldens recorded by the sibling
 * project speedy (test/data/README.md has where they come from). Reads the
 * decompressed JSONL on stdin:
 *
 *   gzip -dc test/data/successors-golden.10-games.jsonl.gz | build/test-successors
 *
 * Each line is one position and roll:
 *
 *   {"version":2,"game":G,"position":P,"board":[32 ints],"dice":[d1,d2],
 *    "successors":[{"move":"...","board":[32 ints]}, ...]}
 *
 * For each, the distinct successors of expand_roll must be exactly the
 * recorded boards, and each recorded move must parse with play_parse to the
 * play that reaches its board. Speedy writes one entry per move, so a board
 * can appear more than once; boards are compared as sets. Its moves give one
 * hop per die and never mark hits, which play_parse accepts. */
#define _POSIX_C_SOURCE 200809L
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "expand.h"
#include "state.h"

/* Speedy's board: 32 cells, positive for player 1 and negative for player 2,
 * absolute rather than from the mover's side. */
enum {
    CELLS = 32,
    CELL_TURN = 1,  /* +1 player 1 on move, -1 player 2 */
    CELL_OFF1 = 2,  /* player 1 borne off, positive */
    CELL_BAR2 = 3,  /* player 2 bar, negative */
    CELL_POINT = 4, /* points 1..24 of player 1 are cells 4..27 */
    CELL_BAR1 = 28, /* player 1 bar, positive */
    CELL_OFF2 = 29  /* player 2 borne off, negative */
};

enum { MAX_REPORTS = 10 };

static long cases, failed, failures, moves_checked; /* failed: positions */

/* Reports a failure, up to MAX_REPORTS of them. Returns false. */
static bool fail(long line, const char *detail) {
    failures++;
    if (failures <= MAX_REPORTS)
        printf("line %ld: %s\n", line, detail);
    return false;
}

/* Reads a JSON array of ints at *p, which points just past the '['. */
static int read_ints(const char **p, int *out, int max) {
    int n = 0;
    char *end;
    while (**p != ']' && **p != '\0') {
        if (**p == ',') {
            (*p)++;
            continue;
        }
        long v = strtol(*p, &end, 10);
        if (end == *p)
            return -1;
        if (n < max)
            out[n] = (int)v;
        n++;
        *p = end;
    }
    if (**p == ']')
        (*p)++;
    return n;
}

/* Speedy's board as a GameState, seen from the player on move. False if the
 * board is not one fern can hold, or its borne-off counts disagree. */
static bool to_state(const int *c, GameState *s) {
    if (c[CELL_TURN] != 1 && c[CELL_TURN] != -1)
        return false;
    bool p1 = c[CELL_TURN] == 1;

    *s = (GameState){.turn = p1 ? P1 : P2, .cube = CUBE_CENTERED};
    for (int p = 1; p <= 24; p++) {
        int v = p1 ? c[CELL_POINT + p - 1] : -c[CELL_POINT + 24 - p];
        s->checkers[p] = (int8_t)v;
    }
    s->checkers[BAR] = (int8_t)(p1 ? c[CELL_BAR1] : -c[CELL_BAR2]);
    s->checkers[OPP_BAR] = (int8_t)(p1 ? c[CELL_BAR2] : -c[CELL_BAR1]);
    if (!state_valid(s))
        return false;

    GameState opp = state_next(s);
    int off_mine = p1 ? c[CELL_OFF1] : -c[CELL_OFF2];
    int off_theirs = p1 ? -c[CELL_OFF2] : c[CELL_OFF1];
    return off_mine == CHECKERS - state_checkers(s) &&
           off_theirs == CHECKERS - state_checkers(&opp);
}

static bool same_checkers(const GameState *a, const GameState *b) {
    return memcmp(a->checkers, b->checkers, sizeof a->checkers) == 0;
}

/* The play of the roll that reaches s, or -1. */
static int find_play(const Expansion *e, int roll, const GameState *s) {
    for (int i = 0; i < roll_plays(e, roll); i++)
        if (same_checkers(roll_state(e, roll, i), s))
            return i;
    return -1;
}

static bool check_line(const char *text, long line, Expansion *e) {
    int cells[CELLS], dice[2];
    GameState root;
    const char *p;

    long before = failures;
    cases++;
    if ((p = strstr(text, "\"board\":[")) == NULL)
        return fail(line, "no board");
    p += strlen("\"board\":[");
    if (read_ints(&p, cells, CELLS) != CELLS || !to_state(cells, &root))
        return fail(line, "bad root board");
    const char *d = strstr(p, "\"dice\":[");
    if (d == NULL)
        return fail(line, "no dice");
    d += strlen("\"dice\":[");
    if (read_ints(&d, dice, 2) != 2 || dice[0] < 1 || dice[0] > 6 ||
        dice[1] < 1 || dice[1] > 6)
        return fail(line, "bad dice");

    int roll = roll_index(dice[0], dice[1]);
    expand_roll(&root, roll, e);
    int n = roll_plays(e, roll);
    bool *matched = calloc((size_t)n, sizeof *matched);
    int recorded = 0, distinct = 0;
    char diag[512];

    /* Each recorded successor: its move, then its board. */
    const char *s = d;
    while ((s = strstr(s, "{\"move\":\"")) != NULL) {
        s += strlen("{\"move\":\"");
        const char *q = strchr(s, '"');
        if (q == NULL || (size_t)(q - s) >= 128) {
            fail(line, "bad move");
            break;
        }
        char move[128];
        memcpy(move, s, (size_t)(q - s));
        move[q - s] = '\0';

        const char *b = strstr(q, "\"board\":[");
        GameState want;
        if (b == NULL) {
            fail(line, "successor without a board");
            break;
        }
        b += strlen("\"board\":[");
        if (read_ints(&b, cells, CELLS) != CELLS || !to_state(cells, &want) ||
            want.turn == root.turn) {
            fail(line, "bad successor board");
            break;
        }
        s = b;
        recorded++;

        int i = find_play(e, roll, &want);
        if (i < 0) {
            char id[STATE_ID_LEN + 1];
            state_to_id(&root, id);
            snprintf(diag, sizeof diag, "%s %d-%d: recorded \"%s\" is not "
                     "among the plays", id, dice[0], dice[1], move);
            fail(line, diag);
            continue;
        }
        if (!matched[i]) {
            matched[i] = true;
            distinct++;
        }

        char err[96];
        int parsed = play_parse(e, &root, roll, move, err, sizeof err);
        moves_checked++;
        if (parsed < 0 || !same_checkers(roll_state(e, roll, parsed), &want)) {
            char id[STATE_ID_LEN + 1];
            state_to_id(&root, id);
            snprintf(diag, sizeof diag, "%s %d-%d: \"%s\" parses to %s", id,
                     dice[0], dice[1], move,
                     parsed < 0 ? err : "a different play");
            fail(line, diag);
        }
    }

    bool ok = failures == before;
    if (!ok)
        ; /* already reported */
    else if (recorded == 0)
        ok = fail(line, "no successors recorded");
    else if (distinct != n) {
        char id[STATE_ID_LEN + 1], text_play[64];
        state_to_id(&root, id);
        int extra = -1;
        for (int i = 0; i < n && extra < 0; i++)
            if (!matched[i])
                extra = i;
        play_format(e, &root, roll, extra, text_play, sizeof text_play);
        snprintf(diag, sizeof diag, "%s %d-%d: %d plays, %d recorded; "
                 "first unrecorded \"%s\"", id, dice[0], dice[1], n, distinct,
                 text_play);
        ok = fail(line, diag);
    }
    free(matched);
    return ok;
}

int main(void) {
    Expansion *e = expansion_new();
    char *text = NULL;
    size_t size = 0;
    long line = 0;

    while (getline(&text, &size, stdin) != -1) {
        line++;
        if (text[0] != '\n' && text[0] != '\0')
            failed += !check_line(text, line, e);
    }
    free(text);
    expansion_free(e);

    if (failures > MAX_REPORTS)
        printf("(%ld more failures not shown)\n", failures - MAX_REPORTS);
    printf("%ld/%ld golden positions passed, %ld moves parsed\n",
           cases - failed, cases, moves_checked);
    return failures == 0 && cases > 0 ? 0 : 1;
}
