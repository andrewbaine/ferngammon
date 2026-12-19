/* Self-contained tests. The golden constants below were captured from a build
 * whose move generator had just been checked against gnubg's GenerateMoves. */
#define _POSIX_C_SOURCE 200809L
#include <stddef.h>
#include <errno.h>
#include <limits.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <sys/stat.h>

#include "bearoff.h"
#include "bench.h"
#include "expand.h"
#include "net.h"
#include "noise.h"
#include "lockstep.h"
#include "lookahead.h"
#include "gpu.h"
#include "judge.h"
#include "game.h"
#include "match.h"
#include "pubeval.h"
#include "puretd.h"
#include "reference.h"
#include "rng.h"
#include "rollout.h"
#include "sample.h"
#include "score.h"
#include "search.h"
#include "state.h"
#include "encode.h"
#include "table.h"
#include "config.h"

static int failures, checks;
static Expansion *e, *single;
static MoveList list;

#define CHECK(cond)                                                       \
    do {                                                                  \
        checks++;                                                         \
        if (!(cond)) {                                                    \
            failures++;                                                   \
            printf("%s:%d: failed: %s\n", __FILE__, __LINE__, #cond);     \
        }                                                                 \
    } while (0)

/* Compares the plays of a roll, as "a|b|c" in generation order. */
static void expect(int line, GameState s, int d1, int d2, const char *want) {
    char got[4096] = "", text[64];
    int roll = roll_index(d1, d2);

    expand(&s, e);
    if (!roll_passes(e, roll)) {
        for (int i = 0; i < roll_plays(e, roll); i++) {
            play_format(e, &s, roll, i, text, sizeof text);
            if (i > 0)
                strcat(got, "|");
            strcat(got, text);
        }
    }
    checks++;
    if (strcmp(got, want) != 0) {
        failures++;
        printf("%s:%d: dice %d-%d\n  want %s\n  got  %s\n", __FILE__, line, d1,
               d2, want, got);
    }
}
#define EXPECT(b, d1, d2, want) expect(__LINE__, b, d1, d2, want)
#define STATE(...) ((GameState){.checkers = {__VA_ARGS__}, .cube = CUBE_CENTERED})

static void test_state(void) {
    GameState s = state_start(P1);
    GameState f = state_next(&s);

    CHECK(state_valid(&s));
    CHECK(state_pips(&s) == 167);
    CHECK(state_checkers(&s) == CHECKERS);
    CHECK(state_win_value(&s) == 0);

    /* The start position is symmetric, so only the turn and double change. */
    CHECK(memcmp(s.checkers, f.checkers, sizeof s.checkers) == 0);
    CHECK(f.turn == P2);
    CHECK(f.can_double);

    GameState b = STATE([25] = 1, [24] = 2, [5] = -2, [0] = -1);
    GameState o = state_next(&b);
    GameState back = state_next(&o);
    CHECK(memcmp(b.checkers, back.checkers, sizeof b.checkers) == 0);
    CHECK(back.turn == b.turn);
    CHECK(o.checkers[25] == 1);
    CHECK(o.checkers[20] == 2);
    CHECK(o.checkers[0] == -1);
    CHECK(state_pips(&b) == 25 + 48);

    GameState bad = s;
    bad.cube_turns = CUBE_TURNS_MAX + 1;
    CHECK(!state_valid(&bad));
    bad = s;
    bad.reserved[1] = 1;
    CHECK(!state_valid(&bad));
    bad = s;
    bad.checkers[12] = INT8_MIN;
    CHECK(!state_valid(&bad));
    bad = f;
    bad.cube = !bad.turn;
    CHECK(!state_valid(&bad));
    bad = f;
    bad.cube_turns = CUBE_TURNS_MAX;
    CHECK(!state_valid(&bad));
    bad.can_double = false;
    CHECK(state_valid(&bad));
}

static void test_position_id(void) {
    char id[STATE_ID_LEN + 1];
    GameState s = state_start(P1), r;

    state_to_id(&s, id);
    CHECK(strcmp(id, "4HPwATDgc/ABMA") == 0);
    CHECK(state_from_id(id, &r));
    CHECK(memcmp(r.checkers, s.checkers, sizeof s.checkers) == 0);
    CHECK(r.turn == P1 && r.cube == CUBE_CENTERED && r.can_double);

    /* A finished game: the opponent is off, the player on turn has 13 left. */
    CHECK(state_from_id("AAAAfj8BAAAAAA", &r));
    CHECK(state_checkers(&r) == 13);
    GameState opp = state_next(&r);
    CHECK(state_checkers(&opp) == 0);

    CHECK(!state_from_id("", &r));
    CHECK(!state_from_id("4HPwATDgc/ABM", &r));   /* too short */
    CHECK(!state_from_id("4HPwATDgc/AB!A", &r));  /* not base64 */
    CHECK(!state_from_id("//////////////", &r));  /* far too many checkers */
    CHECK(!state_from_id("4HPwATDgc/ABMB", &r));  /* nonzero base64 padding */
    CHECK(!state_from_id("AAAAAAAAAAAAgA", &r));  /* bits after the board */
}

static void test_table_alignment(void) {
    FILE *f = tmpfile();
    CHECK(f != NULL);
    for (int i = 0; i < 16; i++) {
        Table *t = table_new(f, false, NULL, "you");
        CHECK((uintptr_t)t % alignof(GameState) == 0);
        char *cmd[] = {"set", "player", "both", "human"};
        CHECK(table_command(t, cmd, 4) == NULL);
        table_new_game(t, CUBEFUL, true);
        table_free(t);
    }
    fclose(f);
}

static void test_config(void) {
    Config *c = malloc(sizeof *c);
    const char *valid = "{\"hidden\": [32,16], \"alpha\": [1e-3,0.2],"
                        "\"activation\":[\"relu\",\"tanh\"],"
                        "\"from\":\"a b\\\\c\\\"d\\u00e9\\ud83c\\udf3f\"}";
    CHECK(config_parse(c, valid));
    CHECK(c->count == 4);
    CHECK(strcmp(config_find(c, "hidden")->value, "32,16") == 0);
    CHECK(config_find(c, "hidden")->type == CONFIG_NUMBERS);
    CHECK(strcmp(config_find(c, "from")->value, "a b\\c\"dé🌿") == 0);
    CHECK(config_find(c, "missing") == NULL);
    for (size_t i = 0; i < strlen(valid); i++) {
        char copy[512];
        memcpy(copy, valid, i);
        copy[i] = '\0';
        CHECK(!config_parse(c, copy));
    }
    const char *bad[] = {
        "not json", "{} trailing", "{\"a\":1,}", "{\"a\":1 \"b\":2}",
        "{\"a\":1,\"\\u0061\":2}", "{\"a\":01}", "{\"a\":+1}",
        "{\"a\":.1}", "{\"a\":1.}", "{\"a\":1e}", "{\"a\":NaN}",
        "{\"a\":[]}", "{\"a\":[1,]}", "{\"a\":[1,,2]}",
        "{\"a\":[1,\"2\"]}", "{\"a\":{\"b\":1}}", "{\"a\":true}",
        "{\"a\":\"\\q\"}", "{\"a\":\"x\ny\"}", "{\"a\":\"\\u0000\"}",
        "{\"a\":\"\\udfff\"}", "{\"a\":\"\\ud800x\"}",
        "{\"a\":\"\\ud800\\ud800\"}", "{\"a\":\"\xc0\xaf\"}",
        "{\"a\":\"\xed\xa0\x80\"}", "{\"a\":\"\xf4\x90\x80\x80\"}"
    };
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++)
        CHECK(!config_parse(c, bad[i]));
    char huge[4096];
    memset(huge, 'x', sizeof huge);
    memcpy(huge, "{\"a\":\"", 6);
    memcpy(huge + sizeof huge - 3, "\"}", 3);
    CHECK(!config_parse(c, huge));
    FILE *f = tmpfile();
    fputs("{\"from\":", f);
    const char *path = "path with \\ and \" and\n\t\b";
    CHECK(config_string(f, path));
    fputc('}', f);
    rewind(f);
    size_t n = fread(huge, 1, sizeof huge - 1, f);
    huge[n] = '\0';
    CHECK(config_parse(c, huge));
    CHECK(strcmp(config_find(c, "from")->value, path) == 0);
    fclose(f);
    free(c);
}

static void test_count_limits(void) {
    CHECK(match_check(1, 1) == NULL);
    CHECK(match_check(0, 1) != NULL);
    CHECK(match_check(LONG_MAX, 1) != NULL);
    CHECK(match_check(1, 1025) != NULL);
    CHECK(match_play(NULL, NULL, CUBELESS, LONG_MAX, 0, 1).games == 0);
    CHECK(errno == EINVAL);
    StopFlag stop = 1;
    CHECK(match_play_stop(NULL, NULL, CUBELESS, 1, 2, 3, NULL, &stop).games ==
          0);
    CHECK(errno == EINTR);
    SampleSettings sample = {.stop = &stop};
    char err[128];
    CHECK(!sample_run(&sample, NULL, NULL, NULL, err, sizeof err));
    CHECK(strstr(err, "stopped") != NULL);
    Game game;
    Rng rng = rng_seed(1);
    game_new(&game, &rng, CUBELESS);
    CHECK(game_run_stop(&game, &rng, NULL, NULL, &stop) == 0);
    CHECK(game.winner == -1 && game.plies == 0);
    RolloutSettings set = {.games = BENCH_BLOCK, .threads = 1};
    CHECK(rollout_check(&set) == NULL);
    set.games = LONG_MAX / BENCH_BLOCK * BENCH_BLOCK;
    CHECK(rollout_check(&set) != NULL);
    CHECK(rollout_new(&set) == NULL && errno == EINVAL);
}

static void test_basic_plays(void) {
    /* A hit sends the blot to the opponent's bar. */
    GameState s = STATE([8] = 1, [5] = -1);
    expand(&s, e);
    CHECK(roll_plays(e, roll_index(3, 3)) == 1);
    CHECK(roll_state(e, roll_index(3, 3), 0)->checkers[BAR] == 1);
    EXPECT(s, 3, 3, "8/5* 5/2 2/off");

    /* Two checkers meeting on one spot by either order is a single play. */
    EXPECT(STATE([9] = 1), 2, 1, "9/7 7/6");

    /* Distinct hits on the way are distinct positions. */
    EXPECT(STATE([9] = 1, [7] = -1), 2, 1, "9/7* 7/6|9/8 8/6");

    /* A point held by two opposing checkers cannot be landed on. */
    EXPECT(STATE([9] = 1, [7] = -2), 2, 1, "9/8 8/6");
}

static void test_must_use_dice(void) {
    /* Both dice playable only one way round: 8/5 is blocked. */
    EXPECT(STATE([8] = 1, [5] = -2), 3, 2, "8/6 6/3");

    /* Either die alone but not both: the larger is compulsory. */
    EXPECT(STATE([24] = 1, [13] = -2), 6, 5, "24/18");

    /* Only the smaller can be played at all. */
    EXPECT(STATE([24] = 1, [18] = -2, [17] = -2), 6, 1, "24/23");

    /* A checker moved one way can strand the other die. Entering with the 6
     * leaves no 1 anywhere, so the entry has to use the 1. */
    EXPECT(STATE([25] = 1, [13] = 1, [18] = -2, [12] = -2), 6, 1,
           "bar/24 13/7");

    /* Doubles play as many as they can, and no more. */
    EXPECT(STATE([12] = 2, [4] = -2), 4, 4, "12/8 12/8");
}

static void test_bar(void) {
    GameState closed = STATE([25] = 1, [24] = -2, [23] = -2, [22] = -2, [21] = -2,
                             [20] = -2, [19] = -2, [6] = 5);
    EXPECT(closed, 6, 5, "");

    /* The rest of the board stays frozen until the bar is clear. */
    EXPECT(STATE([25] = 2, [19] = -2, [6] = 5), 6, 5, "bar/20");

    /* Entering, then the second die may go anywhere. */
    EXPECT(STATE([25] = 1, [6] = 1), 2, 1,
           "bar/23 23/22|bar/23 6/5|bar/24 6/4");

    /* Entering with a hit. */
    EXPECT(STATE([25] = 1, [24] = -1, [23] = -2), 1, 1, "bar/24*");
}

static void test_bearing_off(void) {
    /* Exact bear-offs; or the 4 moves inside and the 6 takes what is left. */
    EXPECT(STATE([6] = 1, [4] = 1), 6, 4, "6/off 4/off|6/2 4/off");

    /* A checker behind blocks bearing off with a larger die. */
    EXPECT(STATE([6] = 1, [4] = 1), 5, 5, "6/1 4/off 1/off");

    /* A checker outside home blocks bearing off until it comes in. */
    EXPECT(STATE([7] = 1, [1] = 1), 1, 1, "7/6 6/5 5/4 4/3|7/6 6/5 5/4 1/off");

    /* The die overshoots once nothing is behind. */
    EXPECT(STATE([5] = 1, [2] = 1), 3, 3, "5/2 2/off 2/off");

    /* The last checker may win on a single die, with the other unused. */
    GameState last = STATE([1] = 1, [24] = -1);
    expand(&last, e);
    CHECK(roll_plays(e, roll_index(6, 5)) == 1);
    CHECK(state_win_value(roll_state(e, roll_index(6, 5), 0)) == 1);
}

static void test_win_value(void) {
    /* The loser is on turn, so the winner's home is 19..24. */
    CHECK(state_win_value(&STATE([24] = 15)) == 3);          /* winner's home */
    CHECK(state_win_value(&STATE([25] = 15)) == 3);          /* on the bar */
    CHECK(state_win_value(&STATE([19] = 1, [5] = 14)) == 3);
    CHECK(state_win_value(&STATE([18] = 1, [5] = 14)) == 2);
    CHECK(state_win_value(&STATE([5] = 14)) == 1);           /* one borne off */
    CHECK(state_win_value(&STATE([24] = -1, [5] = 15)) == 0);
    CHECK(state_win_value(&STATE([0] = -1, [5] = 15)) == 0); /* opponent on bar */
}

static int random_move_test(const Game *g, const Expansion *e, int roll,
                            void *ctx) {
    (void)g;
    return (int)rng_below(ctx, (uint32_t)roll_plays(e, roll));
}

static int pass(Game *g) {
    GameState next = state_next(&g->state);
    return game_play(g, &next);
}

static void test_game_rules(void) {
    Rng r = rng_seed(1);
    for (int i = 0; i < 1000; i++) {
        Game g;
        game_new(&g, &r, CUBELESS);
        CHECK(g.dice[0] != g.dice[1]);
        CHECK(g.state.turn == (g.dice[0] > g.dice[1] ? P1 : P2));
    }

    /* Passing hands over the turn and keeps the position. */
    Game g;
    game_new(&g, &r, CUBELESS);
    GameState start = g.state;
    CHECK(pass(&g) == 0);
    CHECK(g.state.turn == !start.turn);
    CHECK(memcmp(g.state.checkers, start.checkers, sizeof start.checkers) == 0);

    /* Dice are fair. */
    long counts[7] = {0};
    for (int i = 0; i < 600000; i++)
        counts[rng_die(&r)]++;
    for (int d = 1; d <= 6; d++)
        CHECK(labs(counts[d] - 100000) < 1500);
}

static void test_game_state(void) {
    Rng r = rng_seed(3);
    Game g, same;
    game_new(&g, &r, CUBELESS);

    /* The layout is part of the contract, not just the total size. */
    CHECK(offsetof(GameState, checkers) == 0);
    CHECK(offsetof(GameState, turn) == 26);
    CHECK(offsetof(GameState, cube) == 27);
    CHECK(offsetof(GameState, can_double) == 28);
    CHECK(offsetof(GameState, cube_turns) == 29);
    CHECK((uintptr_t)&g.state % 32 == 0);

    /* The opening roll comes with a centered cube and no chance to double. */
    CHECK(g.state.cube == CUBE_CENTERED);
    CHECK(g.state.cube_turns == 0);
    CHECK(!g.state.can_double);

    /* After that a centered cube is open to whoever is on turn. */
    pass(&g);
    CHECK(g.state.can_double);
    pass(&g);
    CHECK(g.state.can_double);

    /* An owned cube is available to its owner only, on either owner. */
    for (int owner = P1; owner <= P2; owner++) {
        g.state.cube = (int8_t)owner;
        pass(&g);
        CHECK(g.state.can_double == (g.state.turn == owner));
        pass(&g);
        CHECK(g.state.can_double == (g.state.turn == owner));
    }

    /* Successors carry the whole state across, not just the checkers. */
    GameState owned = STATE([8] = 1, [24] = -1);
    owned.turn = P1;
    owned.cube = CUBE_P2;
    owned.cube_turns = 3;
    expand(&owned, e);
    const GameState *after = roll_state(e, roll_index(2, 1), 0);
    CHECK(after->turn == P2);
    CHECK(after->cube == CUBE_P2);
    CHECK(after->cube_turns == 3);
    CHECK(after->can_double);
    CHECK(after->checkers[20] == -1); /* 8/5, seen from the other side */

    /* memcmp is state equality. */
    same.state = g.state;
    CHECK(memcmp(&same.state, &g.state, sizeof g.state) == 0);
    same.state.cube = CUBE_CENTERED;
    CHECK(memcmp(&same.state, &g.state, sizeof g.state) != 0);
    for (size_t i = 0; i < sizeof g.state.reserved; i++)
        CHECK(g.state.reserved[i] == 0);
}

/* What must hold for every play in every position. */
static void check_position(const GameState *s) {
    expand(s, e);
    GameState opp_before = state_next(s);

    CHECK(e->nstates <= e->roll_start[ROLLS]);
    CHECK(e->roll_start[0] == 0);
    for (int i = 0; i < e->roll_start[ROLLS]; i++)
        CHECK(e->idx[i] < e->nstates);
    for (int i = 0; i < e->nstates && i < 50; i++)
        for (int j = 0; j < i; j++)
            CHECK(!state_equal(&e->states[i], &e->states[j]));

    /* One roll alone gives what that roll gives in a full expansion. Expanding
     * another position first stops leftovers on the stack from hiding a table
     * that expand_roll failed to build. */
    for (int roll = 0; roll < ROLLS; roll++) {
        expand(&opp_before, single);
        expand_roll(s, roll, single);
        CHECK(single->nstates == roll_plays(single, roll));
        CHECK(roll_plays(single, roll) == roll_plays(e, roll));
        for (int other = 0; other < ROLLS; other++)
            if (other != roll)
                CHECK(roll_plays(single, other) == 0);
        CHECK(roll_passes(single, roll) == roll_passes(e, roll));
        for (int i = 0; i < roll_plays(e, roll); i++) {
            CHECK(state_equal(roll_state(single, roll, i), roll_state(e, roll, i)));
            CHECK(single->path[i] == e->path[e->roll_start[roll] + i]);
        }
    }

    for (int hi = 1; hi <= 6; hi++) {
        for (int lo = 1; lo <= hi; lo++) {
            int roll = roll_index(hi, lo);
            int n = roll_plays(e, roll);
            int dice_total = hi == lo ? 4 * hi : hi + lo;

            /* The plays match the reference generator, in the same order. */
            int ref = movegen(s, hi, lo, &list);
            CHECK(ref == (roll_passes(e, roll) ? 0 : n));
            if (ref == 0) {
                CHECK(n == 1);
                CHECK(state_equal(roll_state(e, roll, 0), &opp_before));
                continue;
            }

            for (int i = 0; i < ref && i < n; i++) {
                const GameState *a = roll_state(e, roll, i);
                const Move *m = &list.moves[i];
                CHECK(state_equal(a, &m->after));

                char mine_text[64], ref_text[64];
                play_format(e, s, roll, i, mine_text, sizeof mine_text);
                move_format(m, ref_text, sizeof ref_text);
                CHECK(strcmp(mine_text, ref_text) == 0);

                /* The notation reads back as the same play. */
                char err[96];
                CHECK(play_parse(e, s, roll, mine_text, err, sizeof err) == i);

                GameState mine = state_next(a); /* back on the mover's side */
                CHECK(state_valid(a));
                CHECK(a->turn == !s->turn);
                CHECK(a->cube == s->cube && a->cube_turns == s->cube_turns);
                CHECK(mine.checkers[BAR] <= s->checkers[BAR]);
                CHECK(state_pips(a) >= state_pips(&opp_before));

                /* Pips fall by at most the dice, and by exactly the dice
                 * unless a bear-off wasted some. */
                int spent = state_pips(s) - state_pips(&mine);
                CHECK(spent > 0 && spent <= dice_total);

                /* No checker can appear from nowhere. */
                CHECK(state_checkers(&mine) <= state_checkers(s));
                CHECK(state_checkers(a) == state_checkers(&opp_before));

                char id[STATE_ID_LEN + 1];
                GameState back;
                state_to_id(a, id);
                CHECK(state_from_id(id, &back));
                CHECK(memcmp(back.checkers, a->checkers, sizeof a->checkers) ==
                      0);
            }
        }
    }
}

static void test_random_games(void) {
    Rng r = rng_seed(2);
    for (int game = 0; game < 30; game++) {
        GameState s = state_start(P1);
        for (int ply = 0; ply < 10000; ply++) {
            check_position(&s);
            int roll = roll_index(rng_die(&r), rng_die(&r));
            uint32_t n = (uint32_t)roll_plays(e, roll);
            s = *roll_state(e, roll, (int)rng_below(&r, n));
            if (state_win_value(&s) > 0)
                break;
        }
    }
}

/* Reads text as a play of d1-d2 from s: the play's notation, or the error. */
static void expect_parse(int line, GameState s, int d1, int d2,
                         const char *text, const char *want) {
    char got[96], err[96] = "";
    int roll = roll_index(d1, d2);

    expand_roll(&s, roll, single);
    int i = play_parse(single, &s, roll, text, err, sizeof err);
    if (i >= 0)
        play_format(single, &s, roll, i, got, sizeof got);
    else
        snprintf(got, sizeof got, "error: %.88s", err);
    checks++;
    if (strcmp(got, want) != 0) {
        failures++;
        printf("%s:%d: %d-%d \"%s\"\n  want %s\n  got  %s\n", __FILE__,
               line, d1, d2, text, want, got);
    }
}
#define EXPECT_PARSE(b, d1, d2, text, want)                                  \
    expect_parse(__LINE__, b, d1, d2, text, want)

static void test_play_parse(void) {
    GameState start = state_start(P1);

    EXPECT_PARSE(start, 3, 1, "8/5 6/5", "8/5 6/5");
    EXPECT_PARSE(start, 3, 1, "6/5,8/5", "8/5 6/5");
    EXPECT_PARSE(start, 3, 1, "  6/5   8/5 ", "8/5 6/5");
    EXPECT_PARSE(start, 6, 5, "24/13", "24/18 18/13");
    EXPECT_PARSE(start, 6, 5, "24/18/13", "24/18 18/13");
    EXPECT_PARSE(start, 6, 5, "24/19/13", "error: that cannot be played with 6-5");
    EXPECT_PARSE(start, 3, 3, "8/5(2) 6/3(2)", "8/5 8/5 6/3 6/3");
    EXPECT_PARSE(start, 3, 3, "13/7(2)", "13/10 13/10 10/7 10/7");
    EXPECT_PARSE(start, 3, 1, "8/5", "error: that leaves part of the 3-1 unplayed");
    EXPECT_PARSE(start, 3, 1, "8/4", "8/5 5/4");
    EXPECT_PARSE(start, 3, 1, "8/1", "error: that cannot be played with 3-1");
    EXPECT_PARSE(start, 6, 6, "24/18(2) 13/7(3)",
                 "error: that is more moves than the roll has");
    EXPECT_PARSE(start, 3, 1, "8/5*", "error: that cannot be played with 3-1");
    EXPECT_PARSE(start, 3, 1, "5/8", "error: a move goes from a higher point to a lower one");
    EXPECT_PARSE(start, 3, 1, "x", "error: a move starts at a point, 1 to 24, or the bar");
    EXPECT_PARSE(start, 3, 1, "", "error: enter a play, such as 13/8 6/5");

    /* The bar, hits, and bearing off. */
    GameState s = STATE([25] = 1, [6] = 2, [20] = -1, [22] = -1, [0] = 0);
    EXPECT_PARSE(s, 5, 3, "bar/20* 6/3", "bar/20* 6/3");
    EXPECT_PARSE(s, 5, 3, "b/20 6/3", "bar/20* 6/3");
    EXPECT_PARSE(s, 5, 3, "25/22* 6/1", "bar/22* 6/1");
    EXPECT_PARSE(s, 5, 3, "6/1 bar/22", "bar/22* 6/1");
    EXPECT_PARSE(s, 5, 3, "bar/17", "error: that can be played more than one "
                                    "way; give each step, as in 24/18/13");
    EXPECT_PARSE(s, 5, 3, "bar/22/17", "bar/22* 22/17");

    /* A chain through a blot: the plain reading unless the hit is marked. */
    GameState c = STATE([13] = 2, [10] = -1, [6] = 2, [1] = -2);
    EXPECT_PARSE(c, 3, 2, "13/8", "13/11 11/8");
    EXPECT_PARSE(c, 3, 2, "13/10*/8", "13/10* 10/8");

    GameState off = STATE([1] = 2, [24] = -1);
    EXPECT_PARSE(off, 6, 5, "1/off 1/off", "1/off 1/off");
    EXPECT_PARSE(off, 6, 5, "1/0(2)", "1/off 1/off");
    EXPECT_PARSE(off, 6, 5, "1/o 1/o", "1/off 1/off");

    /* Chains: written step by step, or from start to end, with doubles too,
     * and with a count. */
    EXPECT_PARSE(start, 4, 4, "24/20/16 13/9/5", "24/20 20/16 13/9 9/5");
    EXPECT_PARSE(start, 4, 4, "24/16 13/5", "24/20 20/16 13/9 9/5");
    EXPECT_PARSE(start, 4, 4, "24/20/16(2)", "24/20 24/20 20/16 20/16");
    EXPECT_PARSE(start, 4, 4, "24/16(2)", "24/20 24/20 20/16 20/16");
    EXPECT_PARSE(start, 2, 2, "13/11/9/7/5", "13/11 11/9 9/7 7/5");
    EXPECT_PARSE(start, 2, 2, "13/5", "13/11 11/9 9/7 7/5");
    EXPECT_PARSE(start, 6, 6, "24/18(2) 13/7(2)", "24/18 24/18 13/7 13/7");
    EXPECT_PARSE(start, 1, 1, "8/7(2) 6/5(2)", "8/7 8/7 6/5 6/5");
    EXPECT_PARSE(start, 5, 5, "13/3(2)", "13/8 13/8 8/3 8/3");

    /* b for the bar, o and 0 for off, in chains, counts, and any case. */
    GameState barred = STATE([25] = 2, [13] = 2, [6] = 5, [1] = -2);
    EXPECT_PARSE(barred, 4, 4, "b/21(2) 13/9(2)", "bar/21 bar/21 13/9 13/9");
    EXPECT_PARSE(barred, 4, 4, "b/21/17(2)", "bar/21 bar/21 21/17 21/17");
    EXPECT_PARSE(barred, 4, 4, "bar/17(2)", "bar/21 bar/21 21/17 21/17");
    EXPECT_PARSE(barred, 4, 4, "BAR/21(2) B/17(2)",
                 "error: that cannot be played with 4-4");
    EXPECT_PARSE(barred, 4, 4, "BAR/21(2) 13/9 6/2", "bar/21 bar/21 13/9 6/2");
    GameState home = STATE([6] = 2, [5] = 2, [2] = 1, [24] = -1);
    EXPECT_PARSE(home, 6, 6, "6/o(2) 5/o(2)", "6/off 6/off 5/off 5/off");
    EXPECT_PARSE(home, 6, 6, "6/0(2) 5/0(2)", "6/off 6/off 5/off 5/off");
    EXPECT_PARSE(home, 6, 6, "6/OFF(2) 5/Off(2)", "6/off 6/off 5/off 5/off");
    EXPECT_PARSE(home, 3, 3, "6/3/o(2)", "6/3 6/3 3/off 3/off");
    EXPECT_PARSE(home, 3, 3, "6/3/0 6/3/0", "6/3 6/3 3/off 3/off");
    EXPECT_PARSE(home, 3, 3, "6/0(2)", "6/3 6/3 3/off 3/off");
    EXPECT_PARSE(home, 4, 2, "6/2/o", "6/2 2/off");
    EXPECT_PARSE(home, 4, 2, "6/o", "6/2 2/off");

    /* A home point on its own bears off: 2 for 2/off. */
    GameState low = STATE([3] = 2, [2] = 2, [24] = -1);
    EXPECT_PARSE(low, 3, 2, "2 3", "3/off 2/off");
    EXPECT_PARSE(low, 3, 2, "3,2", "3/off 2/off");
    EXPECT_PARSE(low, 3, 2, "3/o 2", "3/off 2/off");
    EXPECT_PARSE(low, 2, 2, "2(2) 3/1(2)", "3/1 3/1 2/off 2/off");
    EXPECT_PARSE(home, 6, 6, "6(2) 5(2)", "6/off 6/off 5/off 5/off");
    EXPECT_PARSE(home, 4, 2, "6", "6/2 2/off");
    EXPECT_PARSE(low, 3, 2, "3 3", "3/off 3/1");
    EXPECT_PARSE(low, 3, 2, "2 2", "error: that is not a legal play of 3-2");

    /* A source on its own plays one die from there. With doubles that
     * says it all, counts too. */
    const char *const two_ways = "error: that can be played more than one "
                                 "way; give each step, as in 24/18/13";
    EXPECT_PARSE(start, 3, 3, "8 8 6 6", "8/5 8/5 6/3 6/3");
    EXPECT_PARSE(start, 3, 3, "8(2) 6 6", "8/5 8/5 6/3 6/3");
    EXPECT_PARSE(start, 3, 3, "8(2) 6(2)", "8/5 8/5 6/3 6/3");
    EXPECT_PARSE(start, 3, 3, "13(3) 6", "13/10 13/10 13/10 6/3");
    EXPECT_PARSE(start, 3, 3, "13(4)", "13/10 13/10 13/10 13/10");
    EXPECT_PARSE(start, 3, 3, "13(2) 10(2)", "13/10 13/10 10/7 10/7");
    EXPECT_PARSE(start, 2, 2, "13 11 9 7", "13/11 11/9 9/7 7/5");
    EXPECT_PARSE(start, 3, 1, "6 5", "6/3 3/2");
    EXPECT_PARSE(start, 6, 6, "24(2) 13(2)", "24/18 24/18 13/7 13/7");
    EXPECT_PARSE(start, 3, 3, "8/5(2) 6(2)", "8/5 8/5 6/3 6/3");
    EXPECT_PARSE(start, 3, 3, "13(2) 8",
                 "error: that leaves part of the 3-3 unplayed");
    EXPECT_PARSE(start, 3, 3, "8(3) 6(2)",
                 "error: that is more moves than the roll has");
    EXPECT_PARSE(start, 5, 5, "24(2) 13(2)",
                 "error: that cannot be played with 5-5");
    EXPECT_PARSE(barred, 4, 4, "b(2) 13(2)", "bar/21 bar/21 13/9 13/9");
    EXPECT_PARSE(barred, 4, 4, "25(2) 21(2)", "bar/21 bar/21 21/17 21/17");

    /* With two dice, a source on its own plays the die the others leave. */
    EXPECT_PARSE(start, 6, 5, "24/18 13", "24/18 13/8");
    EXPECT_PARSE(start, 6, 5, "13 24/18", "24/18 13/8");
    EXPECT_PARSE(start, 6, 5, "24/18 18", "24/18 18/13");
    EXPECT_PARSE(start, 3, 1, "8/5 6", "8/5 6/5");
    EXPECT_PARSE(start, 3, 1, "24/23 8", "8/5 24/23");
    EXPECT_PARSE(s, 5, 3, "bar/22 6", "bar/22* 6/1");
    EXPECT_PARSE(s, 5, 3, "bar 6/1", "bar/22* 6/1");
    /* Two of them: fine where the dice can go only one way round, or
     * either way to the same position; refused where it matters. */
    EXPECT_PARSE(start, 6, 5, "24 13", "24/18 13/8");
    EXPECT_PARSE(start, 6, 5, "13 13", "13/7 13/8");
    EXPECT_PARSE(start, 3, 1, "6 8", two_ways);
    EXPECT_PARSE(start, 6, 4, "24 13", two_ways);
    EXPECT_PARSE(start, 6, 5, "13",
                 "error: that leaves part of the 6-5 unplayed");
    EXPECT_PARSE(start, 3, 1, "8/5 5/4 6",
                 "error: that cannot be played with 3-1");
    EXPECT_PARSE(start, 3, 1, "0 6",
                 "error: a move starts at a point, 1 to 24, or the bar");

    /* Counts are 1 to 4, closed, and only after a move. */
    EXPECT_PARSE(start, 3, 3, "8/5(1) 8/5 6/3(2)", "8/5 8/5 6/3 6/3");
    EXPECT_PARSE(start, 3, 3, "8/5(5)", "error: a count is written (2), (3) or (4)");
    EXPECT_PARSE(start, 3, 3, "8/5(2", "error: a count is written (2), (3) or (4)");
    EXPECT_PARSE(start, 3, 3, "(2)", "error: a move starts at a point, 1 to 24, or the bar");

    /* A pass is the empty play. */
    GameState blocked = STATE([25] = 1, [19] = -2, [20] = -2, [21] = -2,
                              [22] = -2, [23] = -2, [24] = -2);
    EXPECT_PARSE(blocked, 6, 6, "", "");
    EXPECT_PARSE(blocked, 6, 6, "bar/19", "error: there is no legal move");
}

/* Boards no game would reach, heavy on the bar, bear-offs, and blocks. */
static GameState odd_board(Rng *r) {
    GameState s = {.cube = CUBE_CENTERED};
    int style = (int)rng_below(r, 4);
    int reach = style == 0 ? HOME : style == 1 ? 12 : 24;
    int mine = 1 + (int)rng_below(r, CHECKERS);
    int theirs = 1 + (int)rng_below(r, CHECKERS);

    for (int i = 0; i < mine; i++) {
        bool bar = style >= 2 && rng_below(r, 8) == 0;
        int p = bar ? BAR : 1 + (int)rng_below(r, (uint32_t)reach);
        if (s.checkers[p] >= 0)
            s.checkers[p]++;
    }
    for (int i = 0; i < theirs; i++) {
        bool bar = style >= 2 && rng_below(r, 8) == 0;
        int p = bar ? OPP_BAR : 1 + (int)rng_below(r, 24);
        if (s.checkers[p] <= 0)
            s.checkers[p]--;
    }
    return s;
}

static void test_odd_boards(void) {
    Rng r = rng_seed(4);
    for (int i = 0; i < 300; i++) {
        GameState s = odd_board(&r);
        check_position(&s);
    }
}

/* The number of plays from the start position, for each opening roll. */
static void test_opening_counts(void) {
    static const int want[6][6] = {
        {42, 15, 16, 14, 8, 10},
        {15, 75, 17, 18, 8, 14},
        {16, 17, 73, 17, 9, 14},
        {14, 18, 17, 52, 9, 14},
        {8, 8, 9, 9, 4, 7},
        {10, 14, 14, 14, 7, 11},
    };
    GameState s = state_start(P1);
    expand(&s, e);
    for (int d1 = 1; d1 <= 6; d1++)
        for (int d2 = 1; d2 <= 6; d2++)
            CHECK(roll_plays(e, roll_index(d1, d2)) == want[d1 - 1][d2 - 1]);
}

#define GOLDEN_DIGEST 0x5e06ff4d5cb33cd6ULL

/* A digest of every play of every roll along seeded random games. */
static uint64_t movegen_digest(int games) {
    Rng r = rng_seed(99);
    uint64_t h = 14695981039346656037ULL;

    for (int game = 0; game < games; game++) {
        GameState s = state_start(P1);
        for (;;) {
            expand(&s, e);
            for (int d1 = 1; d1 <= 6; d1++) {
                for (int d2 = d1; d2 <= 6; d2++) {
                    int roll = roll_index(d1, d2);
                    int n = roll_passes(e, roll) ? 0 : roll_plays(e, roll);
                    for (int i = 0; i < n; i++) {
                        /* The checkers from the mover's side. */
                        GameState mine = state_next(roll_state(e, roll, i));
                        const uint8_t *p = (const uint8_t *)mine.checkers;
                        for (size_t j = 0; j < sizeof mine.checkers; j++)
                            h = (h ^ p[j]) * 1099511628211ULL;
                    }
                    h = (h ^ (uint64_t)n) * 1099511628211ULL;
                }
            }
            int d1 = rng_die(&r), d2 = rng_die(&r);
            int roll = roll_index(d1, d2);
            if (roll_passes(e, roll)) {
                s = state_next(&s);
            } else {
                uint32_t n = (uint32_t)roll_plays(e, roll);
                s = *roll_state(e, roll, (int)rng_below(&r, n));
                if (state_win_value(&s) > 0)
                    break;
            }
        }
    }
    return h;
}

static void test_golden(void) {
    uint64_t h = movegen_digest(200);
    checks++;
    if (h != GOLDEN_DIGEST) {
        failures++;
        printf("movegen digest changed: 0x%016llxULL\n", (unsigned long long)h);
    }
}

/* The change an update makes to a weight is alpha * delta * slope, so the slope
 * can be compared with a numerical one. */
static float numeric_slope(Net *n, const GameState *s, float *weight,
                           float eps) {
    float saved = *weight;
    *weight = saved + eps;
    float up = net_value(n, s);
    *weight = saved - eps;
    float down = net_value(n, s);
    *weight = saved;
    return (up - down) / (2 * eps);
}

static void check_slope(Net *n, const GameState *s, float *weight) {
    float saved = *weight;
    float numeric = numeric_slope(n, s, weight, 1e-3f);
    Net *copy = net_new(0, CUBELESS, &n->shape);
    memcpy(copy->blob, n->blob, n->nfloats * sizeof(float));

    float alpha = 1e-4f;
    NetRates rates = net_rates(alpha);
    float delta = net_update(copy, s, net_value(n, s) + 1, &rates, NULL);
    float *moved = copy->blob + (weight - n->blob);
    float slope = (*moved - saved) / (alpha * delta);
    net_free(copy);

    /* Deep in the net the slopes are small, so the tolerance is relative,
     * with an allowance for the rounding in the finite difference. */
    /* A finite difference that crosses a ReLU kink is wrong; a smaller step
     * crosses one less often, at the cost of more rounding. */
    float error = fabsf(slope - numeric);
    if (!(error < 1e-4f + 0.02f * fabsf(numeric))) {
        numeric = numeric_slope(n, s, weight, 1e-4f);
        error = fabsf(slope - numeric);
    }
    CHECK(error < 1e-4f + 0.02f * fabsf(numeric));
}

static void test_net_gradient_for(const NetShape *shape, uint64_t seed) {
    GameState s = state_start(P1);
    Rng r = rng_seed(seed);
    Net *n = net_new(seed, CUBELESS, shape);
    int last = shape->layers - 1;

    uint16_t idx[TESAURO_ACTIVE_MAX];
    float val[TESAURO_ACTIVE_MAX];
    int m = tesauro_encode(&s, idx, val);
    for (int trial = 0; trial < 30; trial++) {
        int feature = idx[rng_below(&r, (uint32_t)m)];
        int h0 = (int)rng_below(&r, (uint32_t)shape->width[0]);
        check_slope(n, &s, n->table + (size_t)feature * (size_t)shape->width[0] + h0);
        check_slope(n, &s, &n->bias[0][h0]);
        for (int k = 1; k < shape->layers; k++) {
            int i = (int)rng_below(&r, (uint32_t)shape->width[k - 1]);
            int o = (int)rng_below(&r, (uint32_t)shape->width[k]);
            check_slope(n, &s, &n->weight[k][(size_t)i * (size_t)shape->width[k] + o]);
            check_slope(n, &s, &n->bias[k][o]);
        }
        check_slope(n, &s, &n->output[rng_below(&r, (uint32_t)shape->width[last])]);
    }
    check_slope(n, &s, n->bias_out);
    net_free(n);
}

static void test_net_gradient(void) {
    NetShape sigmoid = {2, {64, 32}, {ACT_SIGMOID, ACT_SIGMOID}, ENC_TESAURO};
    NetShape mixed = {3, {32, 48, 16}, {ACT_TANH, ACT_RELU, ACT_SIGMOID}, ENC_TESAURO};
    NetShape one = {1, {16}, {ACT_TANH}, ENC_TESAURO};
    test_net_gradient_for(&NET_DEFAULT_SHAPE, 3);
    test_net_gradient_for(&sigmoid, 4);
    test_net_gradient_for(&mixed, 5);
    test_net_gradient_for(&one, 6);

    /* The shape is checked. */
    NetShape bad = {2, {128, 24}, {ACT_RELU, ACT_RELU}, ENC_TESAURO};
    CHECK(shape_check(&bad) != NULL);
    bad = (NetShape){0};
    CHECK(shape_check(&bad) != NULL);
    bad = (NetShape){1, {4096 + 16}, {ACT_RELU}, ENC_TESAURO};
    CHECK(shape_check(&bad) != NULL);
    bad = (NetShape){1, {16}, {ACT_RELU}, 0}; /* the retired table */
    CHECK(shape_check(&bad) != NULL);
    CHECK(shape_check(&NET_DEFAULT_SHAPE) == NULL);
    char text[64];
    shape_format(&mixed, text, sizeof text);
    CHECK(strcmp(text, "32,48,16 tanh,relu,sigmoid tesauro") == 0);

    /* The vector sigmoid and tanh agree with the C library. */
    NetShape s1 = {1, {16}, {ACT_SIGMOID}, ENC_TESAURO}, t1 = {1, {16}, {ACT_TANH}, ENC_TESAURO};
    Net *ns = net_new(1, CUBELESS, &s1), *nt = net_new(1, CUBELESS, &t1);
    for (size_t i = 0; i < ns->nfloats; i++)
        ns->blob[i] = nt->blob[i] = 0;
    for (float x = -20; x <= 20; x += 0.37f) {
        for (int o = 0; o < 16; o++) {
            ns->bias[0][o] = x;
            nt->bias[0][o] = x;
        }
        ns->output[0] = nt->output[0] = 1;
        GameState st = state_start(P1);
        float want_s = 1 / (1 + expf(-x)), want_t = tanhf(x);
        CHECK(fabsf(net_value(ns, &st) - want_s) < 2e-6f);
        CHECK(fabsf(net_value(nt, &st) - want_t) < 4e-6f);
    }
    net_free(ns);
    net_free(nt);
}

static void test_net_update(void) {
    GameState s = state_start(P1);
    Net *n = net_new(3, CUBELESS, &NET_DEFAULT_SHAPE);

    NetRates rates = net_rates(0.01f);
    for (int i = 0; i < 200; i++)
        net_update(n, &s, 1.5f, &rates, NULL);
    float v = net_value(n, &s);
    CHECK(v > 1.49f && v < 1.51f);

    /* A finished game has its real value, whatever the weights say. */
    GameState lost = state_start(P1);
    for (int i = OPP_BAR; i < BAR; i++)
        if (lost.checkers[i] < 0)
            lost.checkers[i] = 0;
    CHECK(net_value(n, &lost) == (float)-state_win_value(&lost));
    CHECK(state_win_value(&lost) > 0);
    net_free(n);
}

/* Each layer moves at its own rate: a rate of zero holds a layer still, and
 * the others move exactly as they would with every rate the same. */
static void test_net_rates(void) {
    GameState s = state_start(P1);
    NetShape shape = {2, {32, 16}, {ACT_TANH, ACT_RELU}, ENC_TESAURO};
    Net *base = net_new(7, CUBELESS, &shape);
    size_t bytes = base->nfloats * sizeof(float);

    float target = net_value(base, &s) + 1;
    NetRates same = net_rates(0.01f);
    Net *all = net_new(7, CUBELESS, &shape);
    net_update(all, &s, target, &same, NULL);

    /* The ranges of the blob each rate moves. */
    size_t begin[3] = {0, (size_t)(base->weight[1] - base->blob),
                       (size_t)(base->output - base->blob)};
    size_t end[3] = {begin[1], begin[2], base->nfloats};
    for (int k = 0; k < 3; k++) {
        NetRates one = net_rates(0.01f);
        one.rate[k] = 0;
        Net *n = net_new(7, CUBELESS, &shape);
        net_update(n, &s, target, &one, NULL);
        for (int j = 0; j < 3; j++) {
            size_t len = (end[j] - begin[j]) * sizeof(float);
            const float *want = (j == k ? base : all)->blob + begin[j];
            CHECK(memcmp(n->blob + begin[j], want, len) == 0);
        }
        net_free(n);
    }
    CHECK(memcmp(all->blob, base->blob, bytes) != 0);
    net_free(all);

    /* The step net_update reports is how far V(s) moves as a fraction of
     * delta, to first order: at a small rate it is what really happens.
     * Rates differing by layer test that each layer is counted at its own. */
    NetShape deep = {3, {32, 48, 16}, {ACT_TANH, ACT_RELU, ACT_SIGMOID}, ENC_TESAURO};
    for (int trial = 0; trial < 2; trial++) {
        Net *n = net_new(9 + (uint64_t)trial, CUBELESS,
                         trial ? &deep : &shape);
        NetRates small = net_rates(1e-5f);
        for (int k = 0; k <= n->shape.layers; k++)
            small.rate[k] *= (float)(k + 1);
        float before = net_value(n, &s), step;
        float delta = net_update(n, &s, before + 1, &small, &step);
        float moved = (net_value(n, &s) - before) / delta;
        CHECK(step > 0);
        CHECK(fabsf(moved - step) < 0.02f * step);
        net_free(n);
    }
    net_free(base);
}

/* net_values is net_value to the bit, for every shape the kernels split
 * differently: one layer, widths that leave a single vector of outputs,
 * counts that leave a partial group of positions or chunk, and finished
 * games among the positions. */
/* Trains one state toward target through a trainer's updates, and returns
 * V(s) after. */
static float train_toward(Net *n, const NetTraining *cfg, const GameState *s,
                          float target, int updates) {
    Trainer *t = trainer_new(n, 1, cfg);
    for (int i = 0; i < updates; i++)
        trainer_update(t, s, target);
    trainer_flush(t);
    CHECK(t->steps == (updates + cfg->batch - 1) / cfg->batch);
    trainer_free(t);
    return net_value(n, s);
}

/* net_gradient is the step net_update takes at rate 1, without moving the
 * net; each optimizer brings V(s) to a target; weight decay shrinks the
 * weights by rate * decay; and a new net's weights are drawn at the scale
 * set. */
static void test_net_optimizers(void) {
    GameState s = state_start(P1);
    NetShape shape = {2, {32, 16}, {ACT_TANH, ACT_RELU}, ENC_TESAURO};
    Net *n = net_new(13, CUBELESS, &shape);
    Net *moved = net_new(13, CUBELESS, &shape);
    float *grad = aligned_alloc(64, n->nfloats * sizeof *grad);
    memset(grad, 0, n->nfloats * sizeof *grad);
    float target = net_value(n, &s) + 0.5f, alpha = 1e-3f;
    NetRates rates = net_rates(alpha);

    float d1 = net_gradient(n, &s, target, grad);
    CHECK(net_equal(n, moved));
    float d2 = net_update(moved, &s, target, &rates, NULL);
    CHECK(d1 == d2);
    for (size_t i = 0; i < n->nfloats; i++)
        CHECK(fabsf(n->blob[i] + alpha * grad[i] - moved->blob[i]) < 1e-6f);
    free(grad);
    net_free(moved);

    /* sgd that is not in place, momentum and adam all reach a target. */
    Optimizer opts[] = {OPT_SGD, OPT_MOMENTUM, OPT_ADAM};
    float rate[] = {0.01f, 0.002f, 0.003f};
    int batch[] = {3, 1, 2};
    for (int k = 0; k < 3; k++) {
        NetTraining cfg = net_training(rate[k]);
        cfg.optimizer = opts[k];
        cfg.batch = batch[k];
        Net *m = net_new(13, CUBELESS, &shape);
        float v = train_toward(m, &cfg, &s, 1.5f, 600);
        CHECK(fabsf(v - 1.5f) < 0.02f);
        net_free(m);
    }

    /* With V(s) on target the gradient is zero and only decay moves. */
    NetTraining cfg = net_training(0.1f);
    cfg.weight_decay = 0.01f;
    Net *m = net_new(13, CUBELESS, &shape);
    float w = m->weight[1][5], o = m->output[3];
    Trainer *t = trainer_new(m, 1, &cfg);
    trainer_update(t, &s, net_value(m, &s));
    trainer_free(t);
    CHECK(m->weight[1][5] == w * (1 - 0.1f * 0.01f));
    CHECK(m->output[3] == o * (1 - 0.1f * 0.01f));
    net_free(m);
    CHECK(training_check(&cfg) == NULL);
    cfg.momentum = 1;
    CHECK(training_check(&cfg) != NULL);
    cfg = net_training(0.1f);
    cfg.beta1 = 1;
    CHECK(training_check(&cfg) != NULL);
    cfg = net_training(0.1f);
    cfg.batch = 0;
    CHECK(training_check(&cfg) != NULL);

    /* Initialization: the scales by name, and the weights within them. */
    NetInit init;
    char text[32];
    CHECK(init_parse("he", &init) && init.kind == INIT_HE);
    init_format(&init, text, sizeof text);
    CHECK(strcmp(text, "he") == 0);
    CHECK(init_parse("xavier", &init) && init.kind == INIT_XAVIER);
    CHECK(init_parse("0.05", &init) && init.scale == 0.05f);
    init_format(&init, text, sizeof text);
    CHECK(strcmp(text, "0.05") == 0);
    CHECK(!init_parse("0", &init) && !init_parse("glorot", &init));
    init = (NetInit){INIT_HE, 0};
    Net *he = net_new_init(13, CUBELESS, &shape, &init);
    float lim1 = sqrtf(6.0f / 32), top = 0;
    for (int i = 0; i < 32 * 16; i++)
        top = fmaxf(top, fabsf(he->weight[1][i]));
    CHECK(top <= lim1 && top > 0.8f * lim1);
    CHECK(he->bias[1][0] == 0);
    net_free(he);
    Net *plain = net_new_init(13, CUBELESS, &shape, &NET_DEFAULT_INIT);
    CHECK(net_equal(plain, n));
    net_free(plain);
    net_free(n);
}

static void test_net_values(void) {
    NetShape shapes[] = {
        {1, {16}, {ACT_RELU}, ENC_TESAURO},
        {2, {128, 64}, {ACT_RELU, ACT_RELU}, ENC_TESAURO},
        {3, {48, 16, 32}, {ACT_TANH, ACT_SIGMOID, ACT_RELU}, ENC_TESAURO},
        {4, {256, 256, 48, 256}, {ACT_RELU, ACT_RELU, ACT_TANH, ACT_RELU},
         ENC_TESAURO},
    };
    GameState s = state_start(P1);
    expand(&s, e);
    int n = e->nstates;
    GameState *states = aligned_alloc(32, (size_t)(n + 2) * sizeof *states);
    memcpy(states, e->states, (size_t)n * sizeof *states);
    GameState lost = state_start(P1);
    for (int i = OPP_BAR; i < BAR; i++)
        if (lost.checkers[i] < 0)
            lost.checkers[i] = 0;
    states[n] = lost;
    states[n + 1] = states[0];
    float *values = malloc((size_t)(n + 2) * sizeof *values);
    for (size_t k = 0; k < sizeof shapes / sizeof shapes[0]; k++) {
        Net *net = net_new(20 + k, CUBELESS, &shapes[k]);
        int counts[] = {1, 5, 6, 7, 127, 128, 129, n + 2};
        for (size_t c = 0; c < sizeof counts / sizeof counts[0]; c++) {
            int count = counts[c];
            const GameState *from = count == n + 2 ? states : states + 3;
            net_values(net, from, count, values);
            int bad = 0;
            for (int i = 0; i < count; i++)
                bad += values[i] != net_value(net, &from[i]);
            CHECK(bad == 0);
        }
        net_free(net);
    }
    free(values);
    free(states);
}

/* The largest difference in value between two nets over the successors of
 * the start, as a fraction of the largest value. */
static float net_gap(const Net *a, const Net *b) {
    GameState s = state_start(P1);
    expand(&s, e);
    float gap = 0, top = 0;
    for (int i = 0; i < e->nstates; i++) {
        float va = net_value(a, &e->states[i]), vb = net_value(b, &e->states[i]);
        if (fabsf(va - vb) > gap)
            gap = fabsf(va - vb);
        if (fabsf(va) > top)
            top = fabsf(va);
    }
    return gap / (top > 0 ? top : 1);
}

/* Net2Net: a widened or deepened net computes what it was grown from, and
 * the copies a widening makes do not stay copies once trained. */
static void test_net_grow(void) {
    NetShape mixed = {3, {32, 48, 16}, {ACT_TANH, ACT_RELU, ACT_SIGMOID},
                      ENC_TESAURO};
    NetShape relu = {2, {32, 16}, {ACT_RELU, ACT_RELU}, ENC_TESAURO};
    Net *n = net_new(31, CUBELESS, &mixed), *m;

    int wide[] = {64, 48, 80};
    CHECK(net_widen(n, wide, 7, &m) == NULL);
    CHECK(m->shape.width[0] == 64 && m->shape.width[2] == 80);
    CHECK(m->shape.act[0] == ACT_TANH && m->shape.encoding == ENC_TESAURO);
    CHECK(net_gap(n, m) < 1e-5f);

    /* A new unit starts as an exact copy of one in its layer: the same
     * bias. Trained, the copy and its source move apart, since each gets
     * the gradient of its own share of the weights out. */
    int copies[64], sources = 0;
    for (int j = 32; j < 64; j++) {
        copies[j] = -1;
        for (int i = 0; i < 32; i++)
            if (m->bias[0][i] == m->bias[0][j])
                copies[j] = i;
        sources += copies[j] >= 0;
    }
    CHECK(sources == 32);
    GameState s = state_start(P1);
    NetRates rates = net_rates(0.01f);
    for (int i = 0; i < 20; i++)
        net_update(m, &s, 1.0f, &rates, NULL);
    int apart = 0;
    for (int j = 32; j < 64; j++)
        apart += m->bias[0][j] != m->bias[0][copies[j]];
    CHECK(apart > 16);
    net_free(m);

    /* The same widths change nothing; narrower ones are refused. */
    int same[] = {32, 48, 16};
    CHECK(net_widen(n, same, 7, &m) == NULL);
    CHECK(net_equal(n, m));
    net_free(m);
    int narrow[] = {32, 32, 16};
    CHECK(net_widen(n, narrow, 7, &m) != NULL);
    int odd[] = {40, 48, 16};
    CHECK(net_widen(n, odd, 7, &m) != NULL);

    /* A layer after relu, in the middle or before the output, is exact. */
    Net *r = net_new(32, CUBELESS, &relu);
    for (int after = 1; after <= 2; after++) {
        CHECK(net_deepen(r, after, &m) == NULL);
        CHECK(m->shape.layers == 3);
        CHECK(m->shape.width[after] == relu.width[after - 1]);
        CHECK(net_gap(r, m) == 0);
        net_free(m);
    }
    /* A narrower layer before the output is exact to rounding, as wide
     * as the given width, with output weights of both signs kept apart;
     * not narrower in the middle, nor wider, nor of a width off 16. */
    NetShape wide2 = {2, {64, 48}, {ACT_RELU, ACT_RELU}, ENC_TESAURO};
    Net *r2 = net_new(33, CUBEFUL, &wide2);
    for (int width = 16; width <= 48; width += 16) {
        CHECK(net_deepen_to(r2, 2, width, &m) == NULL);
        CHECK(m->shape.layers == 3 && m->shape.width[2] == width);
        CHECK(m->shape.act[2] == ACT_RELU);
        CHECK(net_gap(r2, m) < 1e-5f);
        int pos = 0;
        for (int j = 0; j < width; j++)
            pos += m->output[j] > 0;
        CHECK(pos > 0 && pos < width);
        net_free(m);
    }
    CHECK(net_deepen_to(r2, 1, 32, &m) != NULL);
    CHECK(net_deepen_to(r2, 2, 64, &m) != NULL);
    CHECK(net_deepen_to(r2, 2, 24, &m) != NULL);
    CHECK(net_deepen_to(r2, 2, 0, &m) == NULL && m->shape.width[2] == 48);
    net_free(m);
    net_free(r2);

    /* Not after tanh or sigmoid, nor outside the net. */
    CHECK(net_deepen(n, 1, &m) != NULL);
    CHECK(net_deepen(n, 3, &m) != NULL);
    CHECK(net_deepen(r, 0, &m) != NULL);
    CHECK(net_deepen(r, 3, &m) != NULL);

    /* Both together, as a ladder: deepen, then widen the new layer. */
    Net *d;
    CHECK(net_deepen(r, 2, &d) == NULL);
    int ladder[] = {64, 48, 32};
    CHECK(net_widen(d, ladder, 9, &m) == NULL);
    CHECK(net_gap(r, m) < 1e-5f);
    net_free(m);
    net_free(d);
    net_free(r);
    net_free(n);
}

/* Every order of the six faces, by Heap's algorithm. */
static int permutations(int out[720][6]) {
    int a[6] = {1, 2, 3, 4, 5, 6}, c[6] = {0}, n = 0;
    memcpy(out[n++], a, sizeof a);
    for (int i = 1; i < 6;) {
        if (c[i] < i) {
            int j = i % 2 == 0 ? 0 : c[i];
            int t = a[j];
            a[j] = a[i];
            a[i] = t;
            memcpy(out[n++], a, sizeof a);
            c[i]++;
            i = 1;
        } else {
            c[i++] = 0;
        }
    }
    return n;
}

/* The sextet: each face on two of its twelve dice and one double in every
 * draw; over all 720 orders, exactly the 21-roll backup; and expand_rolls
 * gives the rolls asked for as expand does. */
static void test_sextet(void) {
    static int orders[720][6];
    CHECK(permutations(orders) == 720);
    double weight[ROLLS] = {0};
    for (int p = 0; p < 720; p++) {
        int rolls[6], dice[7] = {0}, doubles = 0;
        net_sextet_rolls(orders[p], rolls);
        for (int i = 0; i < 6; i++) {
            weight[rolls[i]] += 1.0 / (720 * 6);
            for (int d1 = 1; d1 <= 6; d1++)
                for (int d2 = 1; d2 <= d1; d2++)
                    if (roll_index(d1, d2) == rolls[i]) {
                        dice[d1]++;
                        dice[d2]++;
                        doubles += d1 == d2;
                    }
        }
        bool balanced = doubles == 1;
        for (int f = 1; f <= 6; f++)
            balanced &= dice[f] == 2;
        CHECK(balanced);
    }
    for (int d1 = 1; d1 <= 6; d1++)
        for (int d2 = 1; d2 <= d1; d2++)
            CHECK(fabs(weight[roll_index(d1, d2)] -
                       (d1 == d2 ? 1.0 : 2.0) / 36) < 1e-12);

    /* On a real position with a net's values, the mean of the sextet over
     * the orders is the backup, to rounding. */
    NetShape shape = {1, {16}, {ACT_TANH}, ENC_TESAURO};
    Net *n = net_new(41, CUBELESS, &shape);
    GameState s;
    CHECK(state_from_id("4HPwATDgc/ABMA", &s));
    expand(&s, e);
    float *values = malloc(PLAYS_MAX * sizeof *values);
    net_values(n, e->states, e->nstates, values);
    double mean = 0;
    for (int p = 0; p < 720; p++) {
        int rolls[6];
        net_sextet_rolls(orders[p], rolls);
        mean += net_backup_rolls(e, values, rolls, 6) / 720.0;
    }
    CHECK(fabs(mean - net_backup(e, values)) < 1e-6);

    /* expand_rolls of some rolls: those rolls' plays as expand has them,
     * the others empty. */
    Expansion *some = expansion_new();
    uint32_t mask = 1u << roll_index(6, 6) | 1u << roll_index(3, 1) |
                    1u << roll_index(5, 2);
    expand_rolls(&s, mask, some);
    bool same = true;
    for (int r = 0; r < ROLLS; r++) {
        if (!(mask >> r & 1)) {
            same &= roll_plays(some, r) == 0;
            continue;
        }
        same &= roll_plays(some, r) == roll_plays(e, r);
        for (int i = 0; same && i < roll_plays(e, r); i++)
            same &= memcmp(roll_state(some, r, i), roll_state(e, r, i),
                           sizeof(GameState)) == 0;
    }
    CHECK(same);
    expand_rolls(&s, (1u << ROLLS) - 1, some);
    CHECK(some->nstates == e->nstates &&
          memcmp(some->states, e->states,
                 (size_t)e->nstates * sizeof(GameState)) == 0);
    expansion_free(some);
    free(values);
    net_free(n);

    CHECK(strcmp(backup_name(BACKUP_SEXTET), "sextet") == 0);
    Backup b;
    CHECK(backup_parse("sampled", &b) && b == BACKUP_SAMPLED);
    CHECK(!backup_parse("coin", &b));
}

/* Each backup trains, under every rule, the same at any thread count; and
 * the move played does not depend on the backup, only the target does, so
 * from the same weights and dice, the first ply's play agrees. */
/* noise_dice against brute force: the variance of the sextet's estimate
 * over all 720 orders, and of the one roll thrown over the 36 throws, both
 * about the backup. noise_measure gives the same at any thread count. */
static void test_noise(void) {
    static int orders[720][6];
    CHECK(permutations(orders) == 720);
    NetShape shape = {2, {32, 16}, {ACT_RELU, ACT_TANH}, ENC_TESAURO};
    Net *n = net_new(43, CUBEFUL, &shape);
    float *values = malloc(PLAYS_MAX * sizeof *values);
    const char *ids[] = {"4HPwATDgc/ABMA", "4HPhASLgc/ABMA", "jGfkASjg8wcBMA"};
    for (int k = 0; k < 3; k++) {
        GameState s;
        CHECK(state_from_id(ids[k], &s));
        expand(&s, e);
        net_values(n, e->states, e->nstates, values);
        double var[NOISE_BACKUPS];
        double t = noise_dice(e, values, var);
        CHECK(fabs(t - net_backup(e, values)) < 1e-5);
        CHECK(var[BACKUP_BELLMAN] == 0);
        double sextet = 0, sampled = 0;
        for (int p = 0; p < 720; p++) {
            int rolls[6];
            net_sextet_rolls(orders[p], rolls);
            double d = net_backup_rolls(e, values, rolls, 6) - t;
            sextet += d * d / 720;
        }
        for (int d1 = 1; d1 <= 6; d1++)
            for (int d2 = 1; d2 <= 6; d2++) {
                int roll = roll_index(d1, d2);
                double d = net_backup_rolls(e, values, &roll, 1) - t;
                sampled += d * d / 36;
            }
        CHECK(sampled > 0 && sextet > 0 && sextet < sampled);
        CHECK(fabs(var[BACKUP_SEXTET] - sextet) < 1e-6 * sampled + 1e-9);
        CHECK(fabs(var[BACKUP_SAMPLED] - sampled) < 1e-6 * sampled + 1e-9);
    }
    free(values);

    NoiseResult r[2];
    for (int i = 0; i < 2; i++) {
        NoiseSettings set = {.net = n, .threads = i == 0 ? 1 : 3,
                             .seed = 7, .positions = 300};
        char err[128];
        CHECK(noise_measure(&set, &r[i], err, sizeof err));
    }
    CHECK(memcmp(&r[0], &r[1], sizeof r[0]) == 0);
    CHECK(r[0].positions >= 300 && r[0].games > 1 && r[0].cube > 0);
    CHECK(r[0].layers == 3);
    for (int b = 0; b < NOISE_BACKUPS; b++)
        CHECK(r[0].all.trace[b] > 0);
    CHECK(r[0].all.trace[BACKUP_BELLMAN] < r[0].all.trace[BACKUP_SEXTET]);
    CHECK(r[0].all.trace[BACKUP_SEXTET] < r[0].all.trace[BACKUP_SAMPLED]);
    size_t weights = 0;
    double trace = 0;
    for (int k = 0; k < r[0].layers; k++) {
        weights += r[0].layer[k].weights;
        trace += r[0].layer[k].trace[BACKUP_SAMPLED];
    }
    CHECK(weights == n->nfloats && r[0].all.weights == n->nfloats);
    CHECK(fabs(trace - r[0].all.trace[BACKUP_SAMPLED]) <
          1e-9 * r[0].all.trace[BACKUP_SAMPLED]);
    net_free(n);
}

static void test_backups(void) {
    for (Backup b = BACKUP_BELLMAN; b <= BACKUP_SAMPLED; b++)
        for (Rules rules = CUBELESS; rules <= CUBEFUL; rules++) {
            Net *nets[2];
            int threads[2] = {1, 3};
            for (int i = 0; i < 2; i++) {
                Rng r = rng_seed(13);
                Game g;
                nets[i] = net_new(6, rules, &NET_DEFAULT_SHAPE);
                NetTraining cfg = net_training(0.01f);
                Trainer *t = trainer_new(nets[i], threads[i], &cfg);
                t->backup = b;
                game_new(&g, &r, rules);
                for (int ply = 0; ply < 400; ply++)
                    if (trainer_ply(t, &g, &r) > 0)
                        game_new(&g, &r, rules);
                CHECK(t->updates > 0);
                trainer_free(t);
            }
            CHECK(net_equal(nets[0], nets[1]));
            net_free(nets[0]);
            net_free(nets[1]);
        }

    Rng r = rng_seed(14);
    for (int trial = 0; trial < 40; trial++) {
        Game start;
        game_new(&start, &r, CUBELESS);
        GameState after[3];
        for (Backup b = BACKUP_BELLMAN; b <= BACKUP_SAMPLED; b++) {
            Net *n = net_new(8, CUBELESS, &NET_DEFAULT_SHAPE);
            NetTraining cfg = net_training(0.01f);
            Trainer *t = trainer_new(n, 1, &cfg);
            t->backup = b;
            Game g = start;
            Rng dice = rng_seed(100 + (uint64_t)trial);
            trainer_ply(t, &g, &dice);
            after[b] = g.state;
            trainer_free(t);
            net_free(n);
        }
        CHECK(memcmp(&after[0], &after[1], sizeof after[0]) == 0);
        CHECK(memcmp(&after[0], &after[2], sizeof after[0]) == 0);
    }
}

/* The opening position is neither evaluated nor trained, under any rules
 * or backup: its ply leaves the weights alone and plays the thrown roll's
 * best play by 0-ply. The ply after it trains as usual. */
static void test_trainer_opening(void) {
    GameState plays[ROLL_PLAYS_MAX];
    float values[ROLL_PLAYS_MAX];
    Rng r = rng_seed(15);
    for (Backup b = BACKUP_BELLMAN; b <= BACKUP_SAMPLED; b++)
        for (Rules rules = CUBELESS; rules <= CUBEFUL; rules++) {
            Net *n = net_new(6, rules, &NET_DEFAULT_SHAPE);
            Net *same = net_new(6, rules, &NET_DEFAULT_SHAPE);
            NetTraining cfg = net_training(0.01f);
            Trainer *t = trainer_new(n, 2, &cfg);
            t->backup = b;
            Search *s = search_new(same);
            Game g;
            game_new(&g, &r, rules);
            int roll = roll_index(g.dice[0], g.dice[1]);
            search_rank(s, &g.state, roll, plays, values);
            trainer_stats_reset(t);
            CHECK(trainer_ply(t, &g, &r) == 0);
            CHECK(t->updates == 0 && net_equal(n, same));
            CHECK(memcmp(&g.state, &plays[0], sizeof g.state) == 0);
            trainer_ply(t, &g, &r);
            CHECK(t->updates > 0 && !net_equal(n, same));
            search_free(s);
            trainer_free(t);
            net_free(n);
            net_free(same);
        }
}

/* The cube is decided at 0-ply before any roll is drawn, so every backup
 * makes the same decision and the same update. Here the net values every
 * position at 0.7, so DT is 1.4: double, and the opponent drops. */
static void test_backup_cube_0ply(void) {
    NetShape shape = {1, {16}, {ACT_RELU}, ENC_TESAURO};
    Net *reference = NULL;
    for (Backup b = BACKUP_BELLMAN; b <= BACKUP_SAMPLED; b++) {
        Net *n = net_new(1, CUBEFUL, &shape);
        memset(n->blob, 0, n->nfloats * sizeof(float));
        *n->bias_out = 0.7f;
        NetTraining cfg = net_training(0.003f);
        Trainer *t = trainer_new(n, 1, &cfg);
        t->backup = b;
        Game g = {.rules = CUBEFUL,
                  .state = {.checkers = {[7] = 1, [24] = -1},
                            .turn = P1, .cube = CUBE_CENTERED,
                            .can_double = true},
                  .dice = {3, 1}, .winner = -1};
        Rng rng = rng_seed(7);
        CHECK(trainer_ply(t, &g, &rng) == 1);
        CHECK(g.winner == P1 && g.plies == 0);
        trainer_free(t);
        if (reference != NULL) {
            CHECK(net_equal(reference, n));
            net_free(n);
        } else {
            reference = n;
        }
    }
    net_free(reference);
}

/* With clamp on, a target past what the rules allow trains as the bound
 * would: a net valuing everything at 5 backs up -5, which under cubeless
 * trains as -3, under dmp as -1, and as -5 with clamp off. NaN passes the
 * clamp, so divergence is still caught. */
static void test_clamp_target(void) {
    CHECK(net_target_bound(CUBELESS) == 3 && net_target_bound(CUBEFUL) == 3);
    CHECK(net_target_bound(JACOBY) == 3 && net_target_bound(DMP) == 1);
    CHECK(net_clamp_target(CUBELESS, 3.5f) == 3);
    CHECK(net_clamp_target(CUBELESS, -4) == -3);
    CHECK(net_clamp_target(CUBELESS, 2.5f) == 2.5f);
    CHECK(net_clamp_target(DMP, 1.5f) == 1 && net_clamp_target(DMP, -2) == -1);
    CHECK(isnan(net_clamp_target(CUBELESS, NAN)));

    NetShape shape = {1, {16}, {ACT_RELU}, ENC_TESAURO};
    Rules rules[] = {CUBELESS, DMP};
    for (int k = 0; k < 2; k++) {
        float bound = net_target_bound(rules[k]);
        Net *nets[3];
        for (int i = 0; i < 3; i++) {
            nets[i] = net_new(1, rules[k], &shape);
            memset(nets[i]->blob, 0, nets[i]->nfloats * sizeof(float));
            *nets[i]->bias_out = 5;
        }
        /* Not the opening, which is never trained: the same checkers
         * with a double available. The net is worth 5 everywhere, so
         * the target is the same. */
        GameState start = state_start(P1);
        start.can_double = true;
        NetTraining cfg = net_training(0.01f);
        /* 0 clamped by trainer_ply, 1 unclamped, 2 updated by hand
         * toward the bound. */
        for (int i = 0; i < 2; i++) {
            Trainer *t = trainer_new(nets[i], 1, &cfg);
            t->clamp = i == 0;
            Game g = {.rules = rules[k], .state = start, .dice = {3, 1},
                      .winner = -1};
            Rng rng = rng_seed(7);
            CHECK(trainer_ply(t, &g, &rng) == 0);
            CHECK(t->clamped == (i == 0));
            trainer_free(t);
        }
        Trainer *t = trainer_new(nets[2], 1, &cfg);
        trainer_update(t, &start, -bound);
        trainer_free(t);
        CHECK(net_equal(nets[0], nets[2]));
        CHECK(!net_equal(nets[0], nets[1]));
        for (int i = 0; i < 3; i++)
            net_free(nets[i]);
    }
}

static void test_net_backup(void) {
    GameState s = state_start(P1);
    float *values = malloc(PLAYS_MAX * sizeof *values);

    /* Every successor worth v to the opponent is worth -v to the mover. */
    expand(&s, e);
    for (int i = 0; i < e->nstates; i++)
        values[i] = 0.25f;
    CHECK(net_backup(e, values) > -0.2501f);
    CHECK(net_backup(e, values) < -0.2499f);

    /* The weights are 1/36 for a double and 2/36 otherwise: make every play of
     * 6-5 worth 1 to the mover and every other roll 0. */
    for (int i = 0; i < e->nstates; i++)
        values[i] = 0;
    int r = roll_index(6, 5);
    for (int i = 0; i < roll_plays(e, r); i++)
        values[e->idx[e->roll_start[r] + i]] = -1;
    float only = net_backup(e, values);
    CHECK(only >= 2.0f / 36 - 1e-6f);

    /* The mover wants the state worst for the opponent. */
    r = roll_index(3, 1);
    for (int i = 0; i < e->nstates; i++)
        values[i] = 1;
    values[e->idx[e->roll_start[r] + 2]] = -2;
    CHECK(net_best_play(e, values, r) == 2);
    free(values);
}

/* Threads must not change the result, so a run with a seed can be replayed. */
static void test_net_threads_with(Rules r0, const NetShape *shape,
                                  const NetTraining *cfg, int plies) {
    Net *nets[3];
    int threads[3] = {1, 2, 5};
    Rules rules[3] = {r0, r0, r0};
    for (int i = 0; i < 3; i++) {
        Rng r = rng_seed(9);
        Game g;

        nets[i] = net_new(4, rules[i], shape);
        Trainer *t = trainer_new(nets[i], threads[i], cfg);
        game_new(&g, &r, CUBELESS);
        for (int ply = 0; ply < plies; ply++)
            if (trainer_ply(t, &g, &r) > 0)
                game_new(&g, &r, CUBELESS);
        trainer_free(t);
    }
    CHECK(net_equal(nets[0], nets[1]));
    CHECK(net_equal(nets[0], nets[2]));
    for (int i = 0; i < 3; i++)
        net_free(nets[i]);
}

/* The schedule's factor: constant is 1; linear and cosine run from 1 at a
 * run's start to end at its last game, and stay there past it; cosine is
 * at the midpoint of the two halfway; warmup ramps from 0.1 to 1 over its
 * games on top of either. */
static void test_schedule(void) {
    NetSchedule c = {SCHED_CONSTANT, 0.1f, 0};
    NetSchedule lin = {SCHED_LINEAR, 0.1f, 0};
    NetSchedule cosine = {SCHED_COSINE, 0.1f, 0};
    CHECK(net_schedule_factor(&c, 100, 1100, 600) == 1);
    CHECK(fabs(net_schedule_factor(&lin, 100, 1100, 100) - 1) < 1e-12);
    CHECK(fabs(net_schedule_factor(&lin, 100, 1100, 600) - 0.55) < 1e-6);
    CHECK(fabs(net_schedule_factor(&lin, 100, 1100, 1100) - 0.1) < 1e-6);
    CHECK(fabs(net_schedule_factor(&lin, 100, 1100, 5000) - 0.1) < 1e-6);
    CHECK(fabs(net_schedule_factor(&cosine, 100, 1100, 100) - 1) < 1e-12);
    CHECK(fabs(net_schedule_factor(&cosine, 100, 1100, 600) - 0.55) < 1e-6);
    CHECK(fabs(net_schedule_factor(&cosine, 100, 1100, 1100) - 0.1) < 1e-6);
    /* Cosine falls slower than linear early on, and faster later. */
    CHECK(net_schedule_factor(&cosine, 0, 1000, 200) >
          net_schedule_factor(&lin, 0, 1000, 200));
    CHECK(net_schedule_factor(&cosine, 0, 1000, 800) <
          net_schedule_factor(&lin, 0, 1000, 800));
    NetSchedule warm = {SCHED_CONSTANT, 0.1f, 50};
    CHECK(fabs(net_schedule_factor(&warm, 100, 1100, 100) - 0.1) < 1e-12);
    CHECK(fabs(net_schedule_factor(&warm, 100, 1100, 125) - 0.55) < 1e-12);
    CHECK(net_schedule_factor(&warm, 100, 1100, 150) == 1);
    NetSchedule both = {SCHED_LINEAR, 0, 100};
    CHECK(fabs(net_schedule_factor(&both, 0, 1000, 50) -
               0.95 * 0.55) < 1e-12);
    for (int k = 0; k <= SCHED_COSINE; k++) {
        ScheduleKind back;
        CHECK(schedule_parse(schedule_name((ScheduleKind)k), &back) &&
              back == (ScheduleKind)k);
    }
}

/* The same weights at any thread count, by sgd and by adam in batches.
 * The big net's backward pass is shared among the threads (its first dense
 * layer has 208 rows, which do not split evenly), and a pool thread makes
 * the update's forward pass. */
static void test_net_threads(void) {
    NetTraining sgd = net_training(0.01f), adam = net_training(0.001f);
    adam.optimizer = OPT_ADAM;
    adam.batch = 7;
    adam.weight_decay = 1e-4f;
    NetShape big = {3, {208, 176, 48}, {ACT_TANH, ACT_RELU, ACT_SIGMOID},
                    ENC_TESAURO};
    Rules rules[3] = {CUBELESS, JACOBY, CUBEFUL};
    for (int i = 0; i < 3; i++) {
        test_net_threads_with(rules[i], &NET_DEFAULT_SHAPE, &sgd, 1000);
        test_net_threads_with(rules[i], &big, &sgd, 150);
    }
    test_net_threads_with(CUBEFUL, &NET_DEFAULT_SHAPE, &adam, 1000);
    test_net_threads_with(CUBEFUL, &big, &adam, 150);
}

enum { POOL_THREADS = 40 };

typedef struct {
    int job;
    int did[POOL_THREADS]; /* the last job to run each index */
    int runs[POOL_THREADS];
} PoolCount;

static void pool_count(void *ctx, int index, int threads) {
    PoolCount *c = ctx;
    (void)threads;
    c->did[index] = c->job;
    c->runs[index]++;
}

/* Jobs one straight after another, on more threads than most machines have
 * cores, so that threads come late to a job or not at all: each index is
 * run once a job, and a batch of any size has net_values' values. */
static void test_net_pool(void) {
    enum { MOST = 700 };
    static GameState states[MOST];
    static float want[MOST], got[MOST];
    NetShape shape = {2, {32, 16}, {ACT_RELU, ACT_TANH}, ENC_TESAURO};
    Net *n = net_new(6, CUBELESS, &shape);
    Rng r = rng_seed(12);
    for (int i = 0; i < MOST; i++) {
        GameState s = state_start(P1);
        for (int k = 0; k < 12; k++)
            s.checkers[1 + rng_below(&r, 24)] = (int8_t)rng_below(&r, 3);
        states[i] = s;
    }
    net_values(n, states, MOST, want);
    for (int k = 0; k < 3; k++) {
        int threads = (int[]){1, 3, POOL_THREADS}[k];
        NetPool *p = net_pool_new(n, threads);
        PoolCount c = {0};
        bool same = true, once = true;
        for (c.job = 1; c.job <= 2000; c.job++) {
            net_pool_run(p, pool_count, &c);
            for (int i = 0; i < threads; i++)
                once &= c.did[i] == c.job && c.runs[i] == c.job;
            int count = (int)rng_below(&r, c.job % 20 == 0 ? MOST + 1 : 60);
            int from = (int)rng_below(&r, (uint32_t)(MOST - count) + 1);
            memset(got, 0, sizeof got);
            net_pool_eval(p, states + from, count, got);
            same &= memcmp(got, want + from,
                           (size_t)count * sizeof *got) == 0;
            same &= count == MOST || got[count] == 0;
        }
        CHECK(once);
        CHECK(same);
        net_pool_free(p);
    }
    net_free(n);
}

/* Stops a lockstep at a game, or every so many, as a checkpoint does: the
 * weights synced, the net and the state saved, and the run then going on.
 * partial counts the saves that kept part of a trainer's batch. */
typedef struct {
    long games, at, every, wanted, partial;
    Lockstep *l;
    Trainer *t;
    const char *net_path, *state_path;
    bool saved;
} LockstepSave;

static bool lockstep_save_at(void *ctx, const Game *g, int points,
                             bool covered) {
    LockstepSave *c = ctx;
    (void)g;
    (void)points;
    (void)covered;
    c->games++;
    if (c->games == c->at || (c->every > 0 && c->games % c->every == 0)) {
        char err[256];
        c->partial += c->t->pending > 0;
        lockstep_sync(c->l);
        CHECK(net_save(c->t->net, c->net_path, (uint64_t)c->games));
        CHECK(lockstep_save(c->l, c->state_path,
                            net_file_hash(c->t->net, (uint64_t)c->games),
                            err, sizeof err));
        c->saved = true;
    }
    return c->games < c->wanted;
}

/* A run stopped at a game and resumed from its checkpoint and state goes
 * on exactly as the run that was not stopped: the same weights to the bit,
 * for each optimizer and backup, with the cube, slots ending games
 * mid-step, and a partial batch kept in the state. A state refuses
 * another checkpoint, optimizer or number of slots. */
static void test_lockstep_resume(void) {
    NetShape shape = {2, {32, 16}, {ACT_RELU, ACT_TANH}, ENC_TESAURO};
    char net_path[] = "/tmp/fern-test-XXXXXX";
    char state_path[] = "/tmp/fern-test-XXXXXX";
    char err[256];
    int fd = mkstemp(net_path);
    CHECK(fd >= 0);
    close(fd);
    fd = mkstemp(state_path);
    CHECK(fd >= 0);
    close(fd);
    for (int o = 0; o < 3; o++) {
        NetTraining cfg = net_training(o == 2 ? 0.001f : 0.01f);
        cfg.optimizer = (Optimizer)o;
        cfg.batch = o == 0 ? 1 : 5;
        Rules rules = o == 1 ? JACOBY : CUBEFUL;
        Backup backup = (Backup[]){BACKUP_SAMPLED, BACKUP_SEXTET,
                                   BACKUP_BELLMAN}[o];

        /* Unstopped, saving at game 9 as a checkpoint would, to game 20. */
        Net *a = net_new(4, rules, &shape);
        Trainer *t = trainer_new(a, 2, &cfg);
        t->backup = backup;
        Lockstep *l = lockstep_new(t, rules, 7, 9);
        LockstepSave c = {.at = 9, .wanted = 20, .l = l, .t = t,
                          .net_path = net_path, .state_path = state_path};
        long plies = 0;
        while (lockstep_step(l, lockstep_save_at, &c, &plies))
            ;
        lockstep_sync(l);
        CHECK(c.saved && c.games == 20);
        lockstep_free(l);
        trainer_free(t);

        /* Resumed from game 9's checkpoint and state, to game 20, on
         * another thread count and from a different seed: the state
         * decides the dice, not the seed. */
        uint64_t games, hash;
        Net *b = net_load_hashed(net_path, &games, &hash);
        CHECK(b != NULL && games == 9);
        t = trainer_new(b, 3, &cfg);
        t->backup = backup;
        l = lockstep_new(t, rules, 7, 12345);
        CHECK(lockstep_load(l, state_path, hash, err, sizeof err));
        LockstepSave d = {.games = 9, .wanted = 20, .l = l, .t = t};
        while (lockstep_step(l, lockstep_save_at, &d, &plies))
            ;
        lockstep_sync(l);
        CHECK(d.games == 20);
        CHECK(net_equal(a, b));

        /* Refused: another checkpoint's hash, slots, or optimizer. */
        CHECK(!lockstep_load(l, state_path, hash ^ 1, err, sizeof err) &&
              strstr(err, "another checkpoint") != NULL);
        lockstep_free(l);
        Lockstep *l8 = lockstep_new(t, rules, 8, 9);
        CHECK(!lockstep_load(l8, state_path, hash, err, sizeof err) &&
              strstr(err, "slots") != NULL);
        lockstep_free(l8);
        trainer_free(t);
        NetTraining other = cfg;
        other.optimizer = (Optimizer)((o + 1) % 3);
        t = trainer_new(b, 1, &other);
        l = lockstep_new(t, rules, 7, 9);
        CHECK(!lockstep_load(l, state_path, hash, err, sizeof err) &&
              strstr(err, "optimizer") != NULL);
        lockstep_free(l);
        trainer_free(t);
        net_free(a);
        net_free(b);
    }
    remove(net_path);
    remove(state_path);
}

/* Counts games for the train ply tests, and keeps the last that ended. */
typedef struct {
    long games;
    Game last;
} PlyEnd;

static bool ply_end(void *ctx, const Game *g, int points, bool covered) {
    PlyEnd *c = ctx;
    (void)points;
    (void)covered;
    c->games++;
    c->last = *g;
    return true;
}

/* A run to wanted games, checkpointing every so many (0 for never) to
 * the paths given, on the GPU's learner if gpu, else on the CPU. Returns
 * the net, and the saves that kept a partial batch in *partial. */
static Net *interval_run(Rules rules, const NetShape *shape,
                         const NetTraining *cfg, Backup backup, long every,
                         long wanted, bool gpu, const char *net_path,
                         const char *state_path, long *partial) {
    Net *n = net_new(4, rules, shape);
    Trainer *t = trainer_new(n, 2, cfg);
    t->backup = backup;
    Lockstep *l = lockstep_new(t, rules, 7, 9);
    char err[256];
    Gpu *g = gpu ? gpu_new(n, err, sizeof err) : NULL;
    if (gpu) {
        CHECK(g != NULL && gpu_learn(g, n, cfg, err, sizeof err));
        lockstep_use_gpu_learner(l, g);
    }
    LockstepSave c = {.every = every, .wanted = wanted, .l = l, .t = t,
                      .net_path = net_path, .state_path = state_path};
    long plies = 0;
    while (lockstep_step(l, lockstep_save_at, &c, &plies))
        ;
    lockstep_sync(l);
    CHECK(c.games == wanted);
    *partial = c.partial;
    lockstep_free(l);
    gpu_free(g);
    trainer_free(t);
    return n;
}

/* Where a run checkpoints does not change how it trains: the same seed
 * with checkpoints every 3 games, every 4, or none, gives the same weights
 * to the bit at 12 games, for each optimizer, though many checkpoints
 * fell in the middle of a batch. */
static void test_lockstep_interval(void) {
    NetShape shape = {2, {32, 16}, {ACT_RELU, ACT_TANH}, ENC_TESAURO};
    char net_path[] = "/tmp/fern-test-XXXXXX";
    char state_path[] = "/tmp/fern-test-XXXXXX";
    int fd = mkstemp(net_path);
    CHECK(fd >= 0);
    close(fd);
    fd = mkstemp(state_path);
    CHECK(fd >= 0);
    close(fd);
    for (int o = 0; o < 3; o++) {
        NetTraining cfg = net_training(o == 2 ? 0.001f : 0.01f);
        cfg.optimizer = (Optimizer)o;
        cfg.batch = 5;
        Rules rules = o == 1 ? JACOBY : CUBEFUL;
        Backup backup = o == 0 ? BACKUP_SAMPLED : BACKUP_SEXTET;
        long partial = 0, p;
        Net *a = interval_run(rules, &shape, &cfg, backup, 0, 12, false,
                              net_path, state_path, &p);
        for (long every = 3; every <= 4; every++) {
            Net *b = interval_run(rules, &shape, &cfg, backup, every, 12,
                                  false, net_path, state_path, &p);
            CHECK(net_equal(a, b));
            partial += p;
            net_free(b);
        }
        CHECK(partial >= 2);
        net_free(a);
    }

    /* The same on the GPU's learner, deterministic on its device, and a
     * run stopped at 6 games, with a partial batch, resumes there to the
     * same weights at 12; its state loads on the CPU too. */
    char err[256];
    Net *probe = net_new(1, CUBEFUL, &shape);
    Gpu *g = gpu_new(probe, err, sizeof err);
    net_free(probe);
    if (g == NULL) {
        printf("test_lockstep_interval: gpu skipped, %s\n", err);
    } else {
        gpu_free(g);
        for (int o = 0; o < 3; o++) {
            NetTraining cfg = net_training(o == 2 ? 0.001f : 0.01f);
            cfg.optimizer = (Optimizer)o;
            cfg.batch = 5;
            long p;
            Net *a = interval_run(CUBEFUL, &shape, &cfg, BACKUP_SEXTET, 0, 12,
                                  true, net_path, state_path, &p);
            Net *b = interval_run(CUBEFUL, &shape, &cfg, BACKUP_SEXTET, 3, 12,
                                  true, net_path, state_path, &p);
            CHECK(net_equal(a, b));
            net_free(b);
            b = interval_run(CUBEFUL, &shape, &cfg, BACKUP_SEXTET, 6, 6, true,
                             net_path, state_path, &p);
            net_free(b);
            for (int on = 1; on >= 0; on--) {
                uint64_t games, hash;
                Net *r = net_load_hashed(net_path, &games, &hash);
                CHECK(r != NULL && games == 6);
                Trainer *t = trainer_new(r, 2, &cfg);
                t->backup = BACKUP_SEXTET;
                Lockstep *l = lockstep_new(t, CUBEFUL, 7, 12345);
                Gpu *rg = on ? gpu_new(r, err, sizeof err) : NULL;
                if (on) {
                    CHECK(rg != NULL && gpu_learn(rg, r, &cfg, err,
                                                  sizeof err));
                    lockstep_use_gpu_learner(l, rg);
                }
                CHECK(lockstep_load(l, state_path, hash, err, sizeof err));
                LockstepSave d = {.games = 6, .wanted = 12, .l = l, .t = t};
                long plies = 0;
                while (lockstep_step(l, lockstep_save_at, &d, &plies))
                    ;
                lockstep_sync(l);
                CHECK(d.games == 12);
                if (on)
                    CHECK(net_equal(a, r));
                lockstep_free(l);
                gpu_free(rg);
                trainer_free(t);
                net_free(r);
            }
            net_free(a);
        }
    }
    remove(net_path);
    remove(state_path);
}

/* What one turn of test_lockstep_ply checks the lockstep against. */
typedef struct {
    const Net *n;
    Search *s;
    Lockstep *l;
    Trainer *t;
    int ply;
    LockstepTarget target;
    PlyEnd c;
    long plies;
    int turns, dropped, taken, covered;
} PlyCheck;

/* Plays g's turn by the search and by the lockstep's slot 0, which must
 * agree: the same updates, toward the same targets, and the same play.
 * rng follows the slot's dice. Returns true if the game ended, when the
 * slot has started another, as rng does too. */
/* The target at train ply 2 from the 2-ply and 1-ply backups, as the
 * run's target has it; the 2-ply one below 2. */
static float ply_target(const PlyCheck *k, float deep, float once) {
    if (k->ply < 2)
        return deep;
    return k->target == LOCKSTEP_TARGET_H1   ? once
           : k->target == LOCKSTEP_TARGET_H2 ? deep
                                             : (deep + once) / 2;
}

static bool ply_turn(PlyCheck *k, Game *g, Rng *rng) {
    GameState plays[ROLL_PLAYS_MAX];
    float values[ROLL_PLAYS_MAX];
    Rules rules = g->rules;
    long before = k->t->updates, games = k->c.games;
    GameState at = g->state;
    k->covered += bearoff_index(k->t->bearoff, &at) >= 0;
    int want = 0;
    float td[2];
    bool over = false;
    if (!state_is_opening(&at)) {
        float target;
        /* At ply 2 each target is the run's, of the 2-ply and 1-ply ones. */
        bool mix = k->ply >= 2;
        if (rules_has_cube(rules) && at.can_double) {
            float nd, dt, v, nd1 = 0, dt1 = 0, v1 = 0;
            search_cube(k->s, &at, k->ply, &nd, &dt);
            CubeAction a = cube_action(nd, dt, &v);
            if (mix) {
                search_cube(k->s, &at, 1, &nd1, &dt1);
                cube_action(nd1, dt1, &v1);
            }
            td[want++] = ply_target(k, v, v1) - net_value(k->n, &at);
            over = a == CUBE_DROPPED;
            k->dropped += over;
            k->taken += a == CUBE_TAKEN;
            if (a == CUBE_TAKEN) {
                at = state_double(&at);
                target = ply_target(k, dt / 2, dt1 / 2);
            } else {
                at.can_double = false;
                target = ply_target(k, nd, nd1);
            }
        } else {
            target = search_hold(k->s, &at, k->ply);
            if (mix)
                target = ply_target(k, target, search_hold(k->s, &at, 1));
        }
        if (!over)
            td[want++] = target - net_value(k->n, &at);
    }
    GameState next = at;
    if (!over) {
        int roll = roll_index(g->dice[0], g->dice[1]);
        int count = search_rank(k->s, &at, roll, plays, values);
        int kept = search_filter(values, count, 3, 0.2);
        float v;
        next = plays[search_best(k->s, plays, kept, k->ply, &v)];
    }
    CHECK(lockstep_step(k->l, ply_end, &k->c, &k->plies));
    k->turns++;
    CHECK(k->t->updates - before == want);
    for (int i = 0; i < want; i++) {
        int j = (k->t->recent_at - want + i + TRAINER_RECENT) %
                TRAINER_RECENT;
        CHECK(k->t->recent_td[j] == td[i]);
    }
    Game fresh;
    if (over) {
        CHECK(k->c.games == games + 1 && k->c.last.winner == g->state.turn);
        game_new(&fresh, rng, rules);
        return true;
    }
    if (game_play(g, &next) > 0) {
        CHECK(k->c.games == games + 1 &&
              memcmp(&k->c.last.state, &next, sizeof next) == 0);
        game_new(&fresh, rng, rules);
        return true;
    }
    CHECK(k->c.games == games);
    g->dice[0] = rng_die(rng);
    g->dice[1] = rng_die(rng);
    return false;
}

/* At train ply n, one slot plays the sampler's turns: the cube by
 * search_cube at n, the move by search_best over search_filter's
 * candidates of search_rank. With the rates at 0 the net stays put, so
 * each update's delta is exactly its target less V(s): the cube's En, and
 * the ply's Hn of the position the cube left, at n = 2 each with its
 * 1-ply one as the run's target has it: meaned, or either alone. From the
 * start, then in races set up by hand and played to their ends, where the
 * cube is turned and dropped and a database covers the last positions. */
static void test_lockstep_ply(void) {
    NetShape shape = {2, {32, 16}, {ACT_RELU, ACT_TANH}, ENC_TESAURO};
    NetTraining still = net_training(0.01f);
    still.alpha = (NetRates){{0}};
    char err[256];
    for (int i = 0; i < LOCKSTEP_TARGETS; i++)
        CHECK(lockstep_target_parse(
                  lockstep_target_name((LockstepTarget)i)) == i);
    CHECK(lockstep_target_parse("h3") == -1);
    for (int v = 0; v < 8; v++) {
        Rules rules = (Rules[]){DMP,    CUBELESS, CUBEFUL, JACOBY,
                                CUBEFUL, CUBEFUL, DMP,     JACOBY}[v];
        int ply = v == 1 ? 1 : 2;
        LockstepTarget target = (LockstepTarget[]){
            LOCKSTEP_TARGET_MEAN, LOCKSTEP_TARGET_MEAN, LOCKSTEP_TARGET_MEAN,
            LOCKSTEP_TARGET_MEAN, LOCKSTEP_TARGET_MEAN, LOCKSTEP_TARGET_H1,
            LOCKSTEP_TARGET_H1,   LOCKSTEP_TARGET_H2}[v];
        /* The other targets replay the mean's games of the same rules:
         * with the net still, the target changes no decision, and those
         * games are known to turn, take and drop the cube. */
        uint64_t seed = (uint64_t)(int[]){0, 1, 2, 3, 4, 4, 0, 3}[v];
        Bearoff *db = v == 4 || v == 5
                          ? bearoff_build(rules, 3, 6, 2, err, sizeof err)
                          : NULL;
        Net *n = net_new(50 + seed, rules, &shape);
        Trainer *t = trainer_new(n, 3, &still);
        trainer_use_bearoff(t, db, BEAROFF_TRAINING_BACKUP);
        Lockstep *l = lockstep_new(t, rules, 1, 70 + seed);
        lockstep_set_ply(l, ply, 3, 0.2);
        lockstep_set_target(l, target);
        Search *s = search_new(n);
        search_use_bearoff(s, db);
        PlyCheck k = {.n = n, .s = s, .l = l, .t = t, .ply = ply,
                      .target = target};

        Rng rng = rng_seed(lockstep_slot_seed(70 + seed, 0));
        Game g;
        game_new(&g, &rng, rules);
        for (int i = 0; i < 4; i++)
            CHECK(!ply_turn(&k, &g, &rng));
        /* The races' first dice are set by hand; the slot throws the rest
         * from its own, which rng follows. */
        Rng setup = rng_seed(90 + seed);
        for (int race = 0; race < 6; race++) {
            g = (Game){.rules = rules,
                       .dice = {rng_die(&setup), rng_die(&setup)},
                       .winner = -1};
            g.state = (GameState){.turn = P1, .cube = CUBE_CENTERED,
                                  .can_double = rules_has_cube(rules)};
            /* Every other race lopsided, the opponent's checkers further
             * back, so that some doubles are dropped. */
            int back = race % 2 ? 12 : 0;
            for (int i = 0; i < 4; i++) {
                g.state.checkers[1 + rng_below(&setup, 6)]++;
                g.state.checkers[24 - back - rng_below(&setup, 6)]--;
            }
            lockstep_set_game(l, 0, &g);
            while (!ply_turn(&k, &g, &rng))
                ;
        }
        if (rules_has_cube(rules))
            CHECK(k.dropped > 0 && k.taken > 0);
        if (db != NULL)
            CHECK(k.covered > 0);
        search_free(s);
        lockstep_free(l);
        trainer_free(t);
        net_free(n);
        bearoff_free(db);
    }
}

/* Writes to the state at from as the first version wrote it: its own
 * magic, and each of the slots without the 1-ply backups, the last 32 of
 * its 160 bytes. */
static bool first_version_state(const char *from, const char *to,
                                int slots) {
    enum { HEADER = 72, SLOT = 160, SLOT_1 = 128 };
    FILE *f = fopen(from, "rb"), *g = fopen(to, "wb");
    if (f == NULL || g == NULL)
        return false;
    unsigned char buf[SLOT];
    bool ok = fread(buf, HEADER, 1, f) == 1;
    buf[7] = '1';
    ok = ok && fwrite(buf, HEADER, 1, g) == 1;
    for (int i = 0; ok && i < slots; i++)
        ok = fread(buf, SLOT, 1, f) == 1 && fwrite(buf, SLOT_1, 1, g) == 1;
    int c;
    while (ok && (c = fgetc(f)) != EOF)
        ok = fputc(c, g) != EOF;
    fclose(f);
    return fclose(g) == 0 && ok;
}

/* At train ply 2, the same weights at any thread count, and a run saved
 * and resumed goes on exactly as one not stopped; one resumed at another
 * ply goes on, searching the backups it was not carried. */
static void test_lockstep_ply_resume(void) {
    NetShape shape = {2, {32, 16}, {ACT_RELU, ACT_TANH}, ENC_TESAURO};
    NetTraining cfg = net_training(0.01f);
    char net_path[] = "/tmp/fern-test-XXXXXX";
    char state_path[] = "/tmp/fern-test-XXXXXX";
    char err[256];
    int fd = mkstemp(net_path);
    CHECK(fd >= 0);
    close(fd);
    fd = mkstemp(state_path);
    CHECK(fd >= 0);
    close(fd);
    Net *a = NULL;
    for (int threads = 1; threads <= 3; threads += 2) {
        Net *n = net_new(4, CUBEFUL, &shape);
        Trainer *t = trainer_new(n, threads, &cfg);
        Lockstep *l = lockstep_new(t, CUBEFUL, 3, 9);
        lockstep_set_ply(l, 2, 3, 0.1);
        LockstepSave c = {.at = 2, .wanted = 4, .l = l, .t = t,
                          .net_path = net_path, .state_path = state_path};
        long plies = 0;
        while (lockstep_step(l, lockstep_save_at, &c, &plies))
            ;
        lockstep_sync(l);
        CHECK(c.saved && c.games == 4);
        lockstep_free(l);
        trainer_free(t);
        if (a == NULL) {
            a = n;
        } else {
            CHECK(net_equal(a, n));
            net_free(n);
        }
    }
    for (int ply = 2; ply >= 1; ply--) {
        uint64_t games, hash;
        Net *b = net_load_hashed(net_path, &games, &hash);
        CHECK(b != NULL && games == 2);
        Trainer *t = trainer_new(b, 2, &cfg);
        Lockstep *l = lockstep_new(t, CUBEFUL, 3, 12345);
        lockstep_set_ply(l, ply, 3, 0.1);
        CHECK(lockstep_load(l, state_path, hash, err, sizeof err));
        LockstepSave d = {.games = 2, .wanted = 4, .l = l, .t = t};
        long plies = 0;
        while (lockstep_step(l, lockstep_save_at, &d, &plies))
            ;
        lockstep_sync(l);
        CHECK(d.games == 4);
        CHECK(net_equal(a, b) == (ply == 2));
        lockstep_free(l);
        trainer_free(t);
        net_free(b);
    }
    /* A state of the first version, without the 1-ply backups, resumes at
     * ply 1 as the same state of this one does, and at ply 2 runs on. */
    char old_path[] = "/tmp/fern-test-XXXXXX";
    fd = mkstemp(old_path);
    CHECK(fd >= 0);
    close(fd);
    CHECK(first_version_state(state_path, old_path, 3));
    Net *one = NULL;
    for (int v = 0; v < 3; v++) {
        uint64_t games, hash;
        Net *b = net_load_hashed(net_path, &games, &hash);
        CHECK(b != NULL);
        Trainer *t = trainer_new(b, 2, &cfg);
        Lockstep *l = lockstep_new(t, CUBEFUL, 3, 12345);
        lockstep_set_ply(l, v == 2 ? 2 : 1, 3, 0.1);
        CHECK(lockstep_load(l, v == 0 ? state_path : old_path, hash, err,
                            sizeof err));
        LockstepSave d = {.games = 2, .wanted = 4, .l = l, .t = t};
        long plies = 0;
        while (lockstep_step(l, lockstep_save_at, &d, &plies))
            ;
        lockstep_sync(l);
        CHECK(d.games == 4);
        lockstep_free(l);
        trainer_free(t);
        if (v == 0) {
            one = b;
        } else {
            if (v == 1)
                CHECK(net_equal(one, b));
            net_free(b);
        }
    }
    net_free(one);
    net_free(a);
    remove(net_path);
    remove(state_path);
    remove(old_path);
}

/* The GPU's values against net_values, on every successor of positions
 * from real games, for each rules and activation: equal to rounding, the
 * results of finished games exactly, and the same on every run. Without
 * CUDA, or without a device, gpu_new fails and the test says why. */
static void test_gpu(void) {
    char err[256];
    NetShape relu = {3, {64, 48, 32}, {ACT_RELU, ACT_RELU, ACT_RELU},
                     ENC_TESAURO};
    Net *probe = net_new(1, CUBELESS, &relu);
    Gpu *g = gpu_new(probe, err, sizeof err);
    net_free(probe);
    if (g == NULL) {
        CHECK(!gpu_built() || strstr(err, "device") != NULL);
        printf("test_gpu: skipped, %s\n", err);
        return;
    }
    printf("test_gpu: %s\n", gpu_name(g));
    gpu_free(g);

    NetShape shapes[3] = {
        relu,
        {2, {32, 16}, {ACT_SIGMOID, ACT_TANH}, ENC_TESAURO},
        {1, {48}, {ACT_TANH}, ENC_TESAURO}};
    Rules rules[4] = {DMP, CUBELESS, CUBEFUL, JACOBY};
    GameState *states = aligned_alloc(32, PLAYS_MAX * 64 * sizeof *states);
    float *cpu = malloc(PLAYS_MAX * 64 * sizeof *cpu);
    float *gpu = malloc(PLAYS_MAX * 64 * sizeof *gpu);
    float *again = malloc(PLAYS_MAX * 64 * sizeof *again);
    for (int k = 0; k < 4; k++) {
        Net *n = net_new(11 + k, rules[k], &shapes[k % 3]);
        g = gpu_new(n, err, sizeof err);
        CHECK(g != NULL);
        /* Successors of the positions of a few games, many ending one. */
        int count = 0;
        Rng r = rng_seed(20 + k);
        for (int game = 0; game < 3; game++) {
            Game gm;
            game_new(&gm, &r, rules[k]);
            while (count < PLAYS_MAX * 60) {
                expand(&gm.state, e);
                memcpy(states + count, e->states,
                       (size_t)e->nstates * sizeof *states);
                count += e->nstates;
                int roll = roll_index(gm.dice[0], gm.dice[1]);
                int pick = (int)rng_below(&r, (uint32_t)roll_plays(e, roll));
                if (game_play(&gm, roll_state(e, roll, pick)) > 0)
                    break;
                gm.dice[0] = rng_die(&r);
                gm.dice[1] = rng_die(&r);
            }
        }
        net_values(n, states, count, cpu);
        gpu_values(g, states, count, gpu);
        gpu_values(g, states, count, again);
        double worst = 0;
        int ended = 0;
        for (int i = 0; i < count; i++) {
            int points = rules_points(rules[k], &states[i]);
            if (points > 0) {
                ended++;
                CHECK(gpu[i] == cpu[i]);
            }
            double d = fabs((double)gpu[i] - cpu[i]);
            if (d > worst)
                worst = d;
        }
        CHECK(worst < 1e-4);
        CHECK(ended > 0);
        CHECK(memcmp(gpu, again, (size_t)count * sizeof *gpu) == 0);
        printf("test_gpu: %s %d positions, %d ended, worst %.2g\n",
               rules_name(rules[k]), count, ended, worst);

        /* New weights are used once uploaded. */
        *n->bias_out += 0.5f;
        gpu_upload(g, n);
        gpu_values(g, states, 1, gpu);
        net_values(n, states, 1, cpu);
        CHECK(fabs((double)gpu[0] - cpu[0]) < 1e-4);
        gpu_free(g);
        net_free(n);
    }
    free(states);
    free(cpu);
    free(gpu);
    free(again);

    /* The learner: one step on the GPU from a batch is the trainer's step
     * from the same batch, for each optimizer, to rounding. */
    NetShape lshape = {2, {48, 32}, {ACT_RELU, ACT_TANH}, ENC_TESAURO};
    for (int o = 0; o < 3; o++) {
        NetTraining cfg = net_training(0.01f);
        cfg.optimizer = (Optimizer)o;
        cfg.batch = 40;
        cfg.weight_decay = 1e-3f;
        cfg.alpha.rate[0] = 0.02f; /* the input layer at its own rate */
        Net *a = net_new(30 + o, CUBEFUL, &lshape);
        Net *b = net_new(30 + o, CUBEFUL, &lshape);
        g = gpu_new(b, err, sizeof err);
        CHECK(g != NULL && gpu_learn(g, b, &cfg, err, sizeof err));
        Trainer *t = trainer_new(a, 1, &cfg);
        GameState bs[40];
        float targets[40], before[40], after[40];
        Rng r = rng_seed(40 + o);
        Game gm;
        game_new(&gm, &r, CUBEFUL);
        for (int i = 0; i < 40; i++) {
            bs[i] = gm.state;
            targets[i] = (float)rng_below(&r, 2001) / 1000.0f - 1.0f;
            expand_roll(&gm.state, roll_index(gm.dice[0], gm.dice[1]), e);
            int roll = roll_index(gm.dice[0], gm.dice[1]);
            if (game_play(&gm, roll_state(e, roll, 0)) > 0)
                game_new(&gm, &r, CUBEFUL);
            gm.dice[0] = rng_die(&r);
            gm.dice[1] = rng_die(&r);
        }
        /* Two steps, so that momentum and adam use their moments. */
        for (int step = 0; step < 2; step++) {
            for (int i = 0; i < 40; i++)
                trainer_update(t, &bs[i], targets[i]);
            gpu_learn_step(g, bs, targets, 40, before, after);
        }
        gpu_download(g, b);
        double worst = 0, scale = 0;
        for (size_t i = 0; i < a->nfloats; i++) {
            double d = fabs((double)a->blob[i] - b->blob[i]);
            if (d > worst)
                worst = d;
            if (fabs(a->blob[i]) > scale)
                scale = fabs(a->blob[i]);
        }
        CHECK(worst < 1e-5 * (1 + scale));
        for (int i = 0; i < 40; i++)
            CHECK(fabs((double)after[i] - net_value(a, &bs[i])) < 1e-4);
        printf("test_gpu: learner %s, worst weight %.2g\n",
               optimizer_name(cfg.optimizer), worst);

        /* The learner's moments and steps out to a trainer and back into
         * a fresh device: the next step from the same batch is the same
         * on both, to the bit, as a resumed run's must be. */
        Net *c = net_new(30 + o, CUBEFUL, &lshape);
        memcpy(c->blob, b->blob, b->nfloats * sizeof(float));
        Trainer *keep = trainer_new(c, 1, &cfg);
        gpu_get_state(g, keep);
        CHECK(keep->steps == 2);
        Gpu *g2 = gpu_new(c, err, sizeof err);
        CHECK(g2 != NULL && gpu_learn(g2, c, &cfg, err, sizeof err));
        gpu_put_state(g2, keep);
        gpu_learn_step(g, bs, targets, 40, before, after);
        gpu_learn_step(g2, bs, targets, 40, before, after);
        Net *d = net_new(30 + o, CUBEFUL, &lshape);
        gpu_download(g, b);
        gpu_download(g2, d);
        CHECK(net_equal(b, d));
        gpu_free(g2);
        trainer_free(keep);
        net_free(c);
        net_free(d);
        trainer_free(t);
        gpu_free(g);
        net_free(a);
        net_free(b);
    }
}

/* Counts the games a lockstep ends, and stops at the last one wanted. */
typedef struct {
    long games, wanted, covered;
    uint64_t hash; /* of the weights as each game ended */
    const Net *net;
} LockstepCount;

static bool lockstep_count(void *ctx, const Game *g, int points,
                           bool covered) {
    LockstepCount *c = ctx;
    CHECK(covered ? points == 0 : points > 0 && g->winner >= 0);
    c->games++;
    c->covered += covered;
    for (size_t i = 0; i < c->net->nfloats; i++) {
        uint32_t bits;
        memcpy(&bits, &c->net->blob[i], sizeof bits);
        c->hash = (c->hash ^ bits) * 0x100000001b3ULL;
    }
    return c->games < c->wanted;
}

/* Trains a net on games of S slots until the wanted game ends. */
static bool lockstep_clamp; /* the next lockstep_train clamps */

/* The net every lockstep test starts from. To clamp, it values every
 * position at 5 to start with, past any bound, as test_clamp_target's. */
static Net *lockstep_net(Rules rules, const NetShape *shape) {
    Net *n = net_new(4, rules, shape);
    if (lockstep_clamp)
        *n->bias_out = 5;
    return n;
}

static Net *lockstep_train(Rules rules, const NetShape *shape,
                           const NetTraining *cfg, Backup backup, int slots,
                           int threads, long games, const Bearoff *b,
                           BearoffTraining how, LockstepCount *c) {
    Net *n = lockstep_net(rules, shape);
    Trainer *t = trainer_new(n, threads, cfg);
    t->backup = backup;
    t->clamp = lockstep_clamp;
    trainer_use_bearoff(t, b, how);
    Lockstep *l = lockstep_new(t, rules, slots, 9);
    *c = (LockstepCount){.wanted = games, .net = n};
    long plies = 0;
    while (lockstep_step(l, lockstep_count, c, &plies))
        ;
    CHECK(c->games == games);
    trainer_flush(t);
    lockstep_free(l);
    trainer_free(t);
    return n;
}

/* One slot trains as trainer_ply did, game after game from one Rng; many
 * slots give the same weights at any thread count; and the lockstep stops
 * at exactly the game asked for, whatever the other slots were doing. */
static void test_lockstep(void) {
    NetShape shape = {2, {32, 16}, {ACT_RELU, ACT_TANH}, ENC_TESAURO};
    NetTraining sgd = net_training(0.01f), adam = net_training(0.001f);
    adam.optimizer = OPT_ADAM;
    adam.batch = 5;
    char err[256];
    Bearoff *db = bearoff_build(CUBEFUL, 6, 6, 2, err, sizeof err);
    CHECK(db != NULL);
    for (int k = 0; k < 7; k++) {
        Rules rules = (Rules[]){CUBELESS, CUBEFUL, JACOBY, DMP, CUBEFUL,
                                CUBEFUL, JACOBY}[k];
        Backup backup = (Backup[]){BACKUP_BELLMAN, BACKUP_SEXTET,
                                   BACKUP_SAMPLED, BACKUP_SEXTET,
                                   BACKUP_SAMPLED, BACKUP_BELLMAN,
                                   BACKUP_SAMPLED}[k];
        const NetTraining *cfg = k == 1 ? &adam : &sgd;
        lockstep_clamp = k == 6; /* the last clamps its targets */
        const Bearoff *b = k >= 4 ? db : NULL;
        BearoffTraining how = k == 4 ? BEAROFF_TRAINING_BACKUP
                              : k == 5 ? BEAROFF_TRAINING_STOP
                                       : BEAROFF_TRAINING_OFF;
        long games = k == 5 ? 40 : 6;

        /* trainer_ply, as train ran before the lockstep. */
        Net *want = lockstep_net(rules, &shape);
        Trainer *t = trainer_new(want, 2, cfg);
        t->backup = backup;
        t->clamp = lockstep_clamp;
        trainer_use_bearoff(t, b, how);
        Rng r = rng_seed(9);
        Game g;
        game_new(&g, &r, rules);
        for (long done = 0; done < games;) {
            bool covered = trainer_stops_at(t, &g.state);
            if (covered || trainer_ply(t, &g, &r) > 0) {
                done++;
                game_new(&g, &r, rules);
            }
        }
        trainer_flush(t);
        long clamped = t->clamped;
        trainer_free(t);
        if (k == 6)
            CHECK(clamped > 0);

        LockstepCount c;
        Net *one = lockstep_train(rules, &shape, cfg, backup, 1, 3, games, b,
                                  how, &c);
        CHECK(net_equal(want, one));
        if (k == 5)
            CHECK(c.covered > 0);
        net_free(want);
        net_free(one);

        /* Many slots: the same at 1, 2 and 5 threads, game by game. */
        LockstepCount c1, c2, c5;
        Net *a = lockstep_train(rules, &shape, cfg, backup, 7, 1, 11, b, how,
                                &c1);
        Net *m = lockstep_train(rules, &shape, cfg, backup, 7, 2, 11, b, how,
                                &c2);
        Net *z = lockstep_train(rules, &shape, cfg, backup, 7, 5, 11, b, how,
                                &c5);
        CHECK(net_equal(a, m) && net_equal(a, z));
        CHECK(c1.hash == c2.hash && c1.hash == c5.hash);
        net_free(a);
        net_free(m);
        net_free(z);
    }
    lockstep_clamp = false;
    bearoff_free(db);

    /* Every slot starts at the opening, which is not trained: the first
     * step plays each slot's best play and moves no weight. */
    for (Backup backup = BACKUP_BELLMAN; backup <= BACKUP_SAMPLED;
         backup++) {
        Net *n = net_new(4, CUBEFUL, &shape);
        Net *same = net_new(4, CUBEFUL, &shape);
        Trainer *t = trainer_new(n, 2, &sgd);
        t->backup = backup;
        Lockstep *l = lockstep_new(t, CUBEFUL, 5, 9);
        LockstepCount c = {.wanted = 1000, .net = n};
        long plies = 0;
        trainer_stats_reset(t);
        CHECK(lockstep_step(l, lockstep_count, &c, &plies));
        CHECK(plies == 5 && t->updates == 0 && net_equal(n, same));
        CHECK(lockstep_step(l, lockstep_count, &c, &plies));
        CHECK(t->updates > 0 && !net_equal(n, same));
        lockstep_free(l);
        trainer_free(t);
        net_free(n);
        net_free(same);
    }

    /* A hard stop: stopped at game N, the weights are those as game N
     * ended, a prefix of any longer run's. */
    LockstepCount c3, c4;
    Net *n3 = lockstep_train(CUBEFUL, &shape, &sgd, BACKUP_SAMPLED, 16, 2, 3,
                             NULL, BEAROFF_TRAINING_OFF, &c3);
    Net *n4 = lockstep_train(CUBEFUL, &shape, &sgd, BACKUP_SAMPLED, 16, 2, 4,
                             NULL, BEAROFF_TRAINING_OFF, &c4);
    CHECK(c3.games == 3 && c4.games == 4);
    CHECK(!net_equal(n3, n4));
    net_free(n3);
    net_free(n4);
}

static bool always(const Game *g, void *ctx) {
    (void)g;
    (void)ctx;
    return true;
}

static bool never(const Game *g, void *ctx) {
    (void)g;
    (void)ctx;
    return false;
}

static void test_cube(void) {
    Rng r = rng_seed(6);
    Game g;

    /* A double hands the cube over, doubles it, and leaves the doubler to roll. */
    game_new(&g, &r, CUBEFUL);
    pass(&g);
    int doubler = g.state.turn;
    CHECK(g.state.can_double);
    game_double(&g);
    CHECK(g.state.turn == doubler);
    CHECK(g.state.cube == !doubler);
    CHECK(g.state.cube_turns == 1);
    CHECK(!g.state.can_double);
    pass(&g);
    CHECK(g.state.can_double); /* the new owner may redouble */
    pass(&g);
    CHECK(!g.state.can_double);

    /* A drop scores the cube's value for the doubler. */
    CHECK(game_drop(&g) == 2);
    CHECK(g.winner == doubler);
    CHECK(g.points == 2);

    /* The cube stops at CUBE_TURNS_MAX. */
    g.state.cube_turns = CUBE_TURNS_MAX - 1;
    g.state.cube = (int8_t)!g.state.turn;
    pass(&g);
    CHECK(g.state.can_double);
    game_double(&g);
    pass(&g);
    CHECK(!g.state.can_double);
    CHECK(g.state.cube_turns == CUBE_TURNS_MAX);

    /* Under DMP every win is one point; the cube counts under cubeful rules
     * and a double is only offered there. */
    GameState gammon = STATE([18] = 1, [5] = 14);
    CHECK(rules_points(CUBELESS, &gammon) == 2);
    CHECK(rules_points(DMP, &gammon) == 1);
    CHECK(rules_points(CUBEFUL, &gammon) == 2);
    CHECK(rules_points(JACOBY, &gammon) == 1); /* cube still centered */
    gammon.cube = CUBE_P1;
    CHECK(rules_points(JACOBY, &gammon) == 2);
    gammon.cube = CUBE_CENTERED;
    gammon.cube_turns = 3;
    g.rules = CUBEFUL;
    CHECK(game_play(&g, &gammon) == 16);
    g.rules = DMP;
    CHECK(game_play(&g, &gammon) == 8); /* DMP never turns the cube */

    Expansion *scratch = expansion_new();
    Rng rules_rng = rng_seed(8);
    const Player doubles_and_drops[2] = {
        {.move = random_move_test, .offer = always, .take = never, .ctx = &rules_rng},
        {.move = random_move_test, .offer = always, .take = never, .ctx = &rules_rng},
    };
    for (Rules rules = CUBELESS; rules <= CUBEFUL; rules++) {
        game_new(&g, &rules_rng, rules);
        int points = game_run(&g, &rules_rng, doubles_and_drops, scratch);
        if (rules_has_cube(rules)) {
            /* The first chance to double comes on the second ply. */
            CHECK(points == 1 && g.plies == 1);
            CHECK(g.winner == g.state.turn);
        } else {
            CHECK(g.plies > 1);
            CHECK(points >= 1 && points <= (rules == DMP ? 1 : 3));
        }
    }

    /* Doubling whenever possible with every double taken runs the cube up to
     * the limit, and the final score carries it. */
    const Player doubles_and_takes[2] = {
        {.move = random_move_test, .offer = always, .ctx = &rules_rng},
        {.move = random_move_test, .offer = always, .ctx = &rules_rng},
    };
    game_new(&g, &rules_rng, CUBEFUL);
    int points = game_run(&g, &rules_rng, doubles_and_takes, scratch);
    CHECK(g.state.cube_turns == CUBE_TURNS_MAX);
    CHECK(points == state_win_value(&g.state) << CUBE_TURNS_MAX);
    expansion_free(scratch);

    /* The cube decision. Values are for the doubler. */
    float value;
    CHECK(cube_action(0.3f, 0.5f, &value) == CUBE_TAKEN && value == 0.5f);
    CHECK(cube_action(0.6f, 1.4f, &value) == CUBE_DROPPED && value == 1.0f);
    CHECK(cube_action(1.2f, 1.6f, &value) == CUBE_HOLD && value == 1.2f);
    CHECK(cube_action(-0.2f, -0.3f, &value) == CUBE_HOLD && value == -0.2f);
    CHECK(cube_action(0.5f, 0.5f, &value) == CUBE_HOLD);

    /* The net reads the cube: the same checkers differ by who holds it. */
    Net *n = net_new(2, CUBEFUL, &NET_DEFAULT_SHAPE);
    GameState s = state_start(P1);
    pass(&g);
    s = g.state;
    GameState owned = state_double(&s);
    CHECK(net_value(n, &s) != net_value(n, &owned));
    GameState lost = STATE([18] = 1, [5] = 14);
    lost.cube_turns = 5;
    CHECK(net_value(n, &lost) == -2.0f); /* equity at cube 1 */
    Net *dmp = net_new(2, DMP, &NET_DEFAULT_SHAPE);
    CHECK(net_value(dmp, &lost) == -1.0f);
    Net *jacoby = net_new(2, JACOBY, &NET_DEFAULT_SHAPE);
    CHECK(net_value(jacoby, &lost) == -1.0f);
    lost.cube = CUBE_P2;
    CHECK(net_value(jacoby, &lost) == -2.0f);
    net_free(n);
    net_free(dmp);
    net_free(jacoby);
}

/* Every ply of cubeful training leaves a state the rules allow: the mover's
 * play from their dice, with the cube either untouched or turned once, and a
 * drop scoring the cube for the doubler. */
static void test_trainer_cube_under(Rules rules) {
    Rng r = rng_seed(11);
    Net *n = net_new(5, rules, &NET_DEFAULT_SHAPE);
    NetTraining cfg = net_training(0.003f);
    Trainer *t = trainer_new(n, 2, &cfg);
    Game g;
    int turned = 0, games = 0;

    game_new(&g, &r, rules);
    for (int ply = 0; ply < 3000; ply++) {
        GameState before = g.state;
        int roll = roll_index(g.dice[0], g.dice[1]);
        int points = trainer_ply(t, &g, &r);

        if (points > 0 && state_win_value(&g.state) == 0) {
            CHECK(before.can_double);
            CHECK(g.winner == before.turn);
            CHECK(points == 1 << before.cube_turns);
        } else {
            GameState plain = state_next(&before);
            GameState doubled = state_double(&before);
            GameState up = state_next(&doubled);
            const GameState *want = g.state.cube_turns == plain.cube_turns ? &plain : &up;

            CHECK(g.state.turn == !before.turn);
            CHECK(g.state.cube == want->cube);
            CHECK(g.state.cube_turns == want->cube_turns);
            CHECK(g.state.can_double == want->can_double);
            if (want == &up) {
                CHECK(before.can_double);
                turned++;
            }

            expand_roll(&before, roll, single);
            bool found = false;
            for (int i = 0; i < roll_plays(single, roll); i++)
                found |= memcmp(roll_state(single, roll, i)->checkers,
                                g.state.checkers, sizeof g.state.checkers) == 0;
            CHECK(found);
        }
        if (points > 0) {
            if (rules == JACOBY && state_win_value(&g.state) > 1)
                CHECK(points == rules_points(JACOBY, &g.state) << g.state.cube_turns);
            games++;
            game_new(&g, &r, rules);
        }
    }
    CHECK(turned > 0);
    CHECK(games > 0);
    trainer_free(t);
    net_free(n);
}

static void test_trainer_cube(void) {
    test_trainer_cube_under(JACOBY);
    test_trainer_cube_under(CUBEFUL);

    /* Without a cube in the rules the trainer never turns it. */
    Rng r = rng_seed(12);
    NetTraining cfg = net_training(0.003f);
    Game g;
    for (Rules rules = CUBELESS; rules <= DMP; rules++) {
        Net *n = net_new(5, rules, &NET_DEFAULT_SHAPE);
        Trainer *t = trainer_new(n, 2, &cfg);
        game_new(&g, &r, rules);
        for (int ply = 0; ply < 500; ply++) {
            if (trainer_ply(t, &g, &r) > 0)
                game_new(&g, &r, rules);
            CHECK(g.state.cube_turns == 0 && g.state.cube == CUBE_CENTERED);
        }
        trainer_free(t);
        net_free(n);
    }

    /* A last checker on the 6 point against 14 on the opponent's ace, and
     * a net that values every position at 0.9, so the game is all but won
     * by its own values: the trainer doubles, centred or owned, and the
     * opponent passes before any roll is played. At 0-ply the decision is
     * the net's alone; that the dice would win it does not enter. */
    for (int owned = 0; owned < 2; owned++) {
        Net *n = net_new(5, CUBEFUL, &NET_DEFAULT_SHAPE);
        memset(n->blob, 0, n->nfloats * sizeof(float));
        *n->bias_out = 0.9f;
        Trainer *t = trainer_new(n, 1, &cfg);
        game_new(&g, &r, CUBEFUL);
        GameState *s = &g.state;
        memset(s->checkers, 0, sizeof s->checkers);
        s->checkers[6] = 1;
        s->checkers[24] = -14;
        s->cube = owned ? (int8_t)s->turn : CUBE_CENTERED;
        s->cube_turns = (uint8_t)owned;
        s->can_double = true;
        GameState before = *s;
        CHECK(trainer_ply(t, &g, &r) == 1 << owned);
        CHECK(g.winner == before.turn && g.points == 1 << owned);
        CHECK(memcmp(&g.state, &before, sizeof before) == 0);
        trainer_free(t);
        net_free(n);
    }
}

/* The cube at 0-ply. A net whose every weight is 0 but the output's bias b
 * values every position in play at b: ND is b and DT 2b. So b = -0.2 holds,
 * b = 0.3 doubles and is taken, and b = 0.7 doubles and is dropped, and the
 * first update moves the decision toward ND, DT or 1. With no rate the
 * net stays put, so each delta is exactly the target less b. */
static void test_trainer_cube_0ply(void) {
    NetShape shape = {2, {32, 16}, {ACT_RELU, ACT_RELU}, ENC_TESAURO};
    const float bias[3] = {-0.2f, 0.3f, 0.7f};
    for (int owned = 0; owned < 2; owned++)
        for (int k = 0; k < 3; k++) {
            Net *n = net_new(5, JACOBY, &shape);
            memset(n->blob, 0, n->nfloats * sizeof(float));
            *n->bias_out = bias[k];
            NetTraining still = net_training(0.01f);
            still.alpha = (NetRates){{0}};
            Trainer *t = trainer_new(n, 1, &still);
            Game g = {.rules = JACOBY, .state = state_start(P1),
                      .dice = {3, 1}, .winner = -1};
            g.state.can_double = true;
            if (owned) {
                g.state.cube = P1;
                g.state.cube_turns = 1;
            }
            GameState before = g.state;
            Rng r = rng_seed(2);
            trainer_stats_reset(t);
            int points = trainer_ply(t, &g, &r);
            float want[3] = {-0.2f, 0.6f, 1.0f};
            CHECK(t->recent_td[0] == want[k] - bias[k]);
            if (k == 2) {
                CHECK(points == 1 << owned && t->updates == 1);
                CHECK(g.winner == P1 && g.points == 1 << owned);
            } else {
                /* The turn goes on as an ordinary ply from the position
                 * the action left: the cube untouched, or turned once. */
                CHECK(points == 0 && t->updates == 2);
                CHECK(g.state.turn == P2);
                CHECK(g.state.cube_turns == before.cube_turns + (k == 1));
                CHECK(g.state.cube == (k == 1 ? P2 : before.cube));
                CHECK(g.state.can_double == (k == 1 || !owned));
            }
            trainer_free(t);
            net_free(n);
        }

    /* search_cube at 0-ply is the net's values of the double declined and
     * taken. */
    Net *n = net_new(17, JACOBY, &shape);
    Search *s = search_new(n);
    GameState t = state_start(P1);
    t.can_double = true;
    GameState held = t, doubled = state_double(&t);
    held.can_double = false;
    float nd, dt;
    search_cube(s, &t, 0, &nd, &dt);
    CHECK(nd == net_value(n, &held) && dt == 2 * net_value(n, &doubled));
    CHECK(nd != net_value(n, &t));
    search_free(s);
    net_free(n);
}

/* A net moved on to rules with the cube values every position as it did,
 * whatever the cube, until training says otherwise; one moved on without
 * the cube keeps its weights as they are. */
static void test_net_set_rules(void) {
    Rng r = rng_seed(21);
    Net *n = net_new(5, DMP, &NET_DEFAULT_SHAPE);
    Net *copy = net_new(5, DMP, &NET_DEFAULT_SHAPE);
    net_set_rules(copy, CUBELESS);
    CHECK(copy->rules == CUBELESS);
    CHECK(memcmp(n->blob, copy->blob, n->nfloats * sizeof(float)) == 0);
    net_set_rules(copy, JACOBY);
    CHECK(copy->rules == JACOBY);

    Game g;
    game_new(&g, &r, CUBEFUL);
    for (int ply = 0; ply < 40; ply++) {
        GameState s = g.state;
        if (rules_points(CUBEFUL, &s) > 0)
            break;
        /* Every position but the opening has a centered cube with a
         * double available; the owned cube starts out as that. */
        GameState centered = s;
        centered.can_double = true;
        float v = net_value(n, &centered);
        GameState owned = s, theirs = s;
        CHECK(net_value(copy, &s) == net_value(n, &s));
        owned.cube = (int8_t)s.turn;
        theirs.cube = (int8_t)!s.turn;
        theirs.can_double = false;
        CHECK(net_value(copy, &owned) == v);
        CHECK(net_value(copy, &theirs) == v);
        int roll = roll_index(g.dice[0], g.dice[1]);
        expand_roll(&g.state, roll, e);
        game_play(&g, roll_state(e, roll, 0));
        g.dice[0] = rng_die(&r);
        g.dice[1] = rng_die(&r);
    }
    CHECK(rules_stage(DMP) < rules_stage(CUBELESS));
    CHECK(rules_stage(CUBELESS) < rules_stage(CUBEFUL));
    CHECK(rules_stage(CUBEFUL) < rules_stage(JACOBY));
    net_free(n);
    net_free(copy);
}

static void test_net_file(void) {
    char path[] = "/tmp/fern-test-XXXXXX";
    int fd = mkstemp(path);
    CHECK(fd >= 0);
    close(fd);

    NetShape shape = {3, {32, 64, 16}, {ACT_SIGMOID, ACT_RELU, ACT_TANH}, ENC_TESAURO};
    Net *n = net_new(7, JACOBY, &shape);
    uint64_t games = 0;
    CHECK(net_save(n, path, 1234));
    uint64_t hash, file_hash;
    Net *back = net_load_hashed(path, &games, &hash);
    CHECK(bench_file_hash(path, &file_hash) && hash == file_hash);
    CHECK(back != NULL);
    if (back != NULL) {
        CHECK(games == 1234);
        CHECK(back->rules == JACOBY);
        CHECK(net_equal(back, n));
        net_free(back);
    }

    /* A version 3 file has a sixth cube input, which no state used, after
     * the five: it loads as the same net with that row dropped, its hash
     * still that of its bytes, and saves as version 4. */
    {
        FILE *in = fopen(path, "rb");
        char *v4 = malloc(1 << 20);
        size_t len = fread(v4, 1, 1 << 20, in);
        fclose(in);
        size_t header = len - n->nfloats * sizeof(float);
        size_t row = (size_t)shape.width[0] * sizeof(float);
        size_t table = (size_t)net_input_rows(&shape) * row;
        CHECK(memcmp(v4, "fernnet4", 8) == 0);
        CHECK(net_input_rows(&shape) == TESAURO_FEATURES + 5);
        FILE *out = fopen(path, "wb");
        fwrite("fernnet3", 1, 8, out);
        fwrite(v4 + 8, 1, header - 8 + table, out);
        for (size_t i = 0; i < row / sizeof(float); i++) {
            float unused = 0.5f + (float)i;
            fwrite(&unused, sizeof unused, 1, out);
        }
        fwrite(v4 + header + table, 1, len - header - table, out);
        fclose(out);
        back = net_load_hashed(path, &games, &hash);
        CHECK(bench_file_hash(path, &file_hash) && hash == file_hash);
        CHECK(back != NULL && games == 1234 && net_equal(back, n));
        CHECK(back != NULL && net_save(back, path, 1234));
        in = fopen(path, "rb");
        char *again = malloc(1 << 20);
        CHECK(fread(again, 1, 1 << 20, in) == len && memcmp(again, v4, len) == 0);
        fclose(in);
        net_free(back);
        free(again);
        free(v4);
    }

    /* Broken dimensions must be rejected before adding or allocating. */
    NetShape bad = shape;
    bad.width[0] = INT_MAX - 15;
    CHECK(shape_check(&bad) != NULL);
    FILE *broken = fopen(path, "r+b");
    int32_t widths[2] = {INT32_MAX - 15, 32};
    CHECK(fseek(broken, 16, SEEK_SET) == 0);
    CHECK(fwrite(widths, sizeof widths, 1, broken) == 1);
    fclose(broken);
    CHECK(net_load(path, &games) == NULL && errno == EINVAL);
    CHECK(net_save(n, path, 1234));

    /* Non-finite weights cannot enter or replace a checkpoint. */
    for (int i = 0; i < 2; i++) {
        float invalid = i ? INFINITY : NAN;
        broken = fopen(path, "r+b");
        CHECK(fseek(broken, 96, SEEK_SET) == 0);
        CHECK(fwrite(&invalid, sizeof invalid, 1, broken) == 1);
        fclose(broken);
        CHECK(net_load(path, &games) == NULL && errno == EINVAL);
        CHECK(net_save(n, path, 1234));
        float old = n->blob[0];
        n->blob[0] = invalid;
        CHECK(!net_save(n, path, 1234) && errno == EINVAL);
        n->blob[0] = old;
        back = net_load(path, &games);
        CHECK(back != NULL && net_equal(n, back));
        net_free(back);
    }

    /* A net of the retired table encoding is refused: a version 2 file,
     * which is the same header without its last 8 bytes, is not a
     * checkpoint, and a version 4 one with encoding 0 is a retired one. */
    {
        FILE *in = fopen(path, "rb");
        char *bytes = malloc(1 << 20);
        size_t len = fread(bytes, 1, 1 << 20, in);
        fclose(in);
        size_t v2 = 8 + 4 + 4 + 4 * NET_MAX_LAYERS * 2 + 8; /* up to games */
        char *v4 = malloc(len);
        memcpy(v4, bytes, len);
        memcpy(bytes, "fernnet2", 8);
        FILE *out = fopen(path, "wb");
        fwrite(bytes, 1, v2, out);
        fwrite(bytes + v2 + 8, 1, len - v2 - 8, out);
        fclose(out);
        CHECK(net_load(path, &games) == NULL && errno == EINVAL);
        memset(v4 + v2, 0, 4);
        out = fopen(path, "wb");
        fwrite(v4, 1, len, out);
        fclose(out);
        CHECK(net_load(path, &games) == NULL && errno == ENOTSUP);
        free(bytes);
        free(v4);
    }

    /* A file of the wrong shape or with trailing bytes is refused. */
    CHECK(net_save(n, path, 1234));
    FILE *f = fopen(path, "ab");
    fputc(0, f);
    fclose(f);
    CHECK(net_load(path, &games) == NULL && errno == EINVAL);
    f = fopen(path, "wb");
    fputs("not a net", f);
    fclose(f);
    CHECK(net_load(path, &games) == NULL && errno == EINVAL);
    CHECK(net_load("/nonexistent/x.net", &games) == NULL && errno != EINVAL);
    remove(path);
    net_free(n);
}

/* The tesauro encoding: the points and bars by hand, the borne-off counts,
 * and the sparse form is the dense one, ascending, with no zeros. */
static void test_encode(void) {
    float f[TESAURO_FEATURES];

    GameState s = state_start(P1);
    tesauro_encode_dense(&s, f);
    CHECK(f[(24 - 1) * 8 + 1] == 1); /* two of ours on 24 */
    CHECK(f[(13 - 1) * 8 + 3] == 2); /* five on 13: 5 - 3 */
    CHECK(f[(1 - 1) * 8 + 5] == -1); /* two of theirs on 1 */
    CHECK(f[(12 - 1) * 8 + 7] == -2); /* five of theirs on 12 */
    CHECK(f[TESAURO_BAR] == 0 && f[TESAURO_BAR + 1] == 0);
    CHECK(f[TESAURO_OFF] == 0 && f[TESAURO_OFF + 1] == 0);
    GameState b = STATE([25] = 2, [0] = -3, [6] = 7, [19] = -1, [3] = -4);
    tesauro_encode_dense(&b, f);
    CHECK(f[TESAURO_BAR] == 1.0f && f[TESAURO_BAR + 1] == -1.5f);
    CHECK(f[(6 - 1) * 8 + 3] == 4);
    CHECK(f[(19 - 1) * 8 + 4] == -1);
    CHECK(f[(3 - 1) * 8 + 7] == -1);
    GameState race = STATE([6] = 4, [3] = 2, [20] = -3, [24] = -1, [0] = -1);
    tesauro_encode_dense(&race, f);
    CHECK(f[TESAURO_OFF] == 9.0f / 15 && f[TESAURO_OFF + 1] == -10.0f / 15);

    Rng r = rng_seed(21);
    for (int i = 0; i < 300; i++) {
        GameState o = odd_board(&r);
        uint16_t idx[TESAURO_ACTIVE_MAX];
        float val[TESAURO_ACTIVE_MAX];
        int n = tesauro_encode(&o, idx, val);
        tesauro_encode_dense(&o, f);
        CHECK(n <= TESAURO_ACTIVE_MAX);
        int nonzero = 0;
        for (int k = 0; k < TESAURO_FEATURES; k++) {
            nonzero += f[k] != 0;
            CHECK(isfinite(f[k]));
        }
        CHECK(n == nonzero);
        for (int k = 0; k < n; k++)
            CHECK(val[k] != 0 && f[idx[k]] == val[k] &&
                  (k == 0 || idx[k] > idx[k - 1]));
    }
}

/* A net learns by backpropagation: each weight's slope matches a finite
 * difference, on positions that light up the bars and borne-off counts. It
 * saves and loads with its encoding, and plays; retired encodings are
 * refused, both by name and in a checkpoint. */
static void test_net_encode(void) {
    NetShape one = {1, {32}, {ACT_TANH}, ENC_TESAURO};
    NetShape two = {2, {32, 16}, {ACT_SIGMOID, ACT_RELU}, ENC_TESAURO};
    const NetShape *shapes[] = {&one, &two};
    Rng r = rng_seed(31);

    for (int k = 0; k < 2; k++) {
        const NetShape *sh = shapes[k];
        Net *n = net_new(9 + (uint64_t)k, CUBELESS, sh);
        CHECK(net_input_rows(sh) == TESAURO_FEATURES + NET_CUBE_INPUTS);
        GameState positions[3] = {
            state_start(P1),
            STATE([25] = 1, [0] = -2, [6] = 4, [13] = 3, [20] = -1, [8] = 2),
            STATE([6] = 3, [5] = 2, [2] = 1, [24] = -1, [1] = -4),
        };
        for (int p = 0; p < 3; p++) {
            GameState *s = &positions[p];
            uint16_t idx[TESAURO_ACTIVE_MAX];
            float val[TESAURO_ACTIVE_MAX];
            int m = tesauro_encode(s, idx, val);
            for (int trial = 0; trial < 10; trial++) {
                int f = idx[rng_below(&r, (uint32_t)m)];
                int h = (int)rng_below(&r, (uint32_t)sh->width[0]);
                check_slope(n, s, n->table + (size_t)f * (size_t)sh->width[0] + h);
                check_slope(n, s, &n->bias[0][h]);
                int last = sh->layers - 1;
                check_slope(n, s, &n->output[rng_below(&r, (uint32_t)sh->width[last])]);
            }
            /* The cube's row is used too. */
            check_slope(n, s, n->table + (size_t)TESAURO_FEATURES * (size_t)sh->width[0]);
        }
        net_free(n);
    }

    char path[] = "/tmp/fern-test-XXXXXX";
    int fd = mkstemp(path);
    CHECK(fd >= 0);
    close(fd);
    Net *n = net_new(5, DMP, &one);
    uint64_t games = 0;
    CHECK(net_save(n, path, 77));
    Net *back = net_load(path, &games);
    CHECK(back != NULL && games == 77);
    if (back != NULL) {
        CHECK(back->shape.encoding == ENC_TESAURO && net_equal(back, n));
        net_free(back);
    }
    /* The same file with a retired encoding, 0 or 1, is refused as such. */
    for (uint32_t retired = 0; retired <= 1; retired++) {
        FILE *f = fopen(path, "r+b");
        CHECK(fseek(f, 8 + 4 + 4 + 4 * NET_MAX_LAYERS * 2 + 8, SEEK_SET) == 0);
        CHECK(fwrite(&retired, sizeof retired, 1, f) == 1);
        fclose(f);
        CHECK(net_load(path, &games) == NULL && errno == ENOTSUP);
    }
    remove(path);
    char text[64];
    shape_format(&one, text, sizeof text);
    CHECK(strcmp(text, "32 tanh tesauro") == 0);
    Encoding enc;
    CHECK(encoding_parse("tesauro", &enc) && enc == ENC_TESAURO);
    CHECK(!encoding_parse("tesauro+derived", &enc));
    CHECK(!encoding_parse("tpd", &enc));
    CHECK(!encoding_parse("table", &enc));
    CHECK(strcmp(encoding_name(ENC_TESAURO), "tesauro") == 0);

    NetPlayer *np = net_player_new(n);
    Player players[2] = {net_player(np), net_player(np)};
    Expansion *scratch = expansion_new();
    for (int i = 0; i < 5; i++) {
        Game g;
        game_new(&g, &r, DMP);
        CHECK(game_run(&g, &r, players, scratch) == 1);
    }
    expansion_free(scratch);
    net_player_free(np);
    net_free(n);
}

/* The net as a side plays whole games under every rules, and its cube actions
 * agree with cube_action on the equities it computes. */
/* A match does not depend on the thread count; a net against itself on
 * paired dice comes out exactly even, since each pair's two games are the
 * same game with the sides swapped; and the result is a's view of b's. */
static void test_match(void) {
    for (Rules rules = CUBELESS; rules <= CUBEFUL; rules++) {
        Net *a = net_new(8, rules, &NET_DEFAULT_SHAPE);
        Net *b = net_new(9, rules, &NET_DEFAULT_SHAPE);
        MatchResult one = match_play(a, b, rules, 15, 3, 1);
        MatchResult four = match_play(a, b, rules, 15, 3, 4);
        CHECK(one.games == 30 && four.games == 30);
        CHECK(one.wins == four.wins && one.points == four.points);
        CHECK(one.se == four.se);
        MatchResult back = match_play(b, a, rules, 15, 3, 2);
        CHECK(back.wins == 30 - one.wins && back.points == -one.points);
        MatchResult self = match_play(a, a, rules, 15, 3, 3);
        CHECK(self.wins == 15 && self.points == 0 && self.se == 0);
        /* How the games ended accounts for every game and point, the same
         * at any thread count, and seen from b it is the same, swapped. */
        CHECK(memcmp(one.ends, four.ends, sizeof one.ends) == 0 &&
              memcmp(one.end_points, four.end_points,
                     sizeof one.end_points) == 0 &&
              one.cubed_points == four.cubed_points);
        long games = 0, points = 0, by_a = 0;
        for (int e = 0; e < MATCH_ENDS; e++) {
            games += one.ends[0][e] + one.ends[1][e];
            points += one.end_points[0][e] - one.end_points[1][e];
            by_a += one.ends[0][e];
            CHECK(one.ends[0][e] == back.ends[1][e] &&
                  one.end_points[0][e] == back.end_points[1][e]);
        }
        CHECK(games == 30 && points == one.points && by_a == one.wins);
        CHECK(back.cubed_points == -one.cubed_points);
        if (!rules_has_cube(rules))
            CHECK(one.ends[0][MATCH_DROP] + one.ends[1][MATCH_DROP] == 0 &&
                  one.cubed_points == 0);
        CHECK(!one.adjusted);

        /* With a reference, the luck of the dice by it: the same games,
         * and the same figures at any thread count. A pair's games are
         * one game with the seats swapped, so a net against itself has
         * no luck, and its adjusted score is 0 too. The adjusted ppg is
         * the raw one less the luck, and seen from b both change sign.
         * The reference values every roll of every turn, so these games
         * cost many times the plain ones: 4 pairs, split unevenly over 3
         * threads, check as much as 15. */
        Net *ref = net_new(10, rules, &NET_DEFAULT_SHAPE);
        Engine ea = {.kind = ENGINE_NET, .net = a};
        Engine eb = {.kind = ENGINE_NET, .net = b};
        MatchResult plain = match_play(a, b, rules, 4, 3, 1);
        MatchResult l1 = match_engines(&ea, &eb, rules, 4, 3, 1, NULL, ref,
                                       NULL, 0, NULL, NULL, NULL, 0);
        MatchResult l3 = match_engines(&ea, &eb, rules, 4, 3, 3, NULL, ref,
                                       NULL, 0, NULL, NULL, NULL, 0);
        MatchResult lb = match_engines(&eb, &ea, rules, 4, 3, 2, NULL, ref,
                                       NULL, 0, NULL, NULL, NULL, 0);
        MatchResult ls = match_engines(&ea, &ea, rules, 4, 3, 2, NULL, ref,
                                       NULL, 0, NULL, NULL, NULL, 0);
        CHECK(l1.games == 8 && l1.adjusted && l1.points == plain.points &&
              l1.se == plain.se);
        CHECK(l1.adjusted_ppg == l3.adjusted_ppg &&
              l1.adjusted_se == l3.adjusted_se && l1.luck == l3.luck &&
              l1.luck_se == l3.luck_se);
        CHECK(fabs(l1.adjusted_ppg -
                   ((double)l1.points / (double)l1.games - l1.luck)) < 1e-9);
        CHECK(fabs(lb.luck + l1.luck) < 1e-9 &&
              fabs(lb.adjusted_ppg + l1.adjusted_ppg) < 1e-9);
        CHECK(l1.luck != 0 && l1.luck_se > 0 && l1.adjusted_se > 0);
        CHECK(ls.luck == 0 && ls.adjusted_ppg == 0 && ls.adjusted_se == 0);
        net_free(ref);
        net_free(a);
        net_free(b);
    }
}

/* Writes a PureTD export (BGNV format 2) of one relu hidden layer as wide
 * as the input, with identity weights, and an output that reads hidden
 * unit 0. Every input is at least 0, so tests can read any input by
 * pointing the output at its unit. */
static void write_puretd(const char *path, const char *encoder, int inputs,
                         int mode) {
    FILE *f = fopen(path, "wb");
    char name[64] = {0};
    snprintf(name, sizeof name, "%s", encoder);
    int32_t head[6] = {2, 0, 0, 0, 0, 0};
    fwrite("BGNV", 1, 4, f);
    fwrite(head, 4, 1, f);
    fwrite(name, 1, 64, f);
    head[0] = 1, head[1] = inputs, head[2] = 0, head[3] = mode;
    head[4] = inputs;
    fwrite(head, 4, 5, f);
    for (int o = 0; o < inputs; o++)
        for (int i = 0; i < inputs; i++) {
            float w = o == i ? 1.0f : 0.0f;
            fwrite(&w, 4, 1, f);
        }
    float zero = 0, one = 1;
    for (int o = 0; o < inputs; o++)
        fwrite(&zero, 4, 1, f);
    int outs = mode == 2 ? 5 : 1;
    for (int k = 0; k < outs; k++)
        for (int i = 0; i < inputs; i++)
            fwrite(i == 0 ? &one : &zero, 4, 1, f);
    for (int k = 0; k < outs; k++)
        fwrite(&zero, 4, 1, f);
    fclose(f);
}

/* The output reads input i. */
static float puretd_input(PuretdNet *n, const GameState *s, bool ica, int i) {
    float *w = n->weight[1];
    for (int k = 0; k < n->inputs; k++)
        w[k] = k == i ? 1.0f : 0.0f;
    return puretd_value(n, s, ica);
}

/* PureTD's encoding by hand: perspective196's thermometers, bars and
 * borne-off counts from the side of the player on turn, and the cubeful
 * encoder's cube columns. Its exports are refused when they do not fit,
 * and its nets as sides play whole games of their rules. */
static void test_puretd(void) {
    char path[] = "/tmp/fern-test-puretd.XXXXXX";
    int fd = mkstemp(path);
    CHECK(fd >= 0);
    close(fd);
    char err[512];
    write_puretd(path, "cubeful_perspective196", 200, 1);
    PuretdNet *n = puretd_load(path, err, sizeof err);
    CHECK(n != NULL && n->kind == PURETD_CUBEFUL && n->inputs == 200);
    CHECK(puretd_rules_check(n, JACOBY) == NULL);
    CHECK(puretd_rules_check(n, CUBELESS) != NULL);

    /* The start, P2 on turn: 5 on their 6 point, (5 - 3) / 2 in the
     * fourth slot; 2 of the opponent's on the mover's 24 point. */
    GameState s = state_start(P2);
    CHECK(puretd_input(n, &s, false, 4 * 5) == 1.0f);
    CHECK(puretd_input(n, &s, false, 4 * 5 + 3) == 1.0f);
    CHECK(puretd_input(n, &s, false, 4 * 23 + 1) == 1.0f);
    CHECK(puretd_input(n, &s, false, 4 * 23 + 2) == 0.0f);
    CHECK(puretd_input(n, &s, false, 98 + 4 * 23 + 1) == 0.0f);
    CHECK(puretd_input(n, &s, false, 98 + 4 * 0 + 1) == 1.0f);
    CHECK(puretd_input(n, &s, false, 98 + 4 * 18 + 3) == 1.0f);
    /* Bars and borne-off counts: three of the mover's off and one on the
     * bar, two of the opponent's on theirs. */
    s.checkers[6] = 1;
    s.checkers[BAR] = 1;
    s.checkers[OPP_BAR] = -2;
    s.checkers[19] = -3;
    CHECK(puretd_input(n, &s, false, 96) == 0.5f);
    CHECK(puretd_input(n, &s, false, 97) == 3.0f / 15.0f);
    CHECK(puretd_input(n, &s, false, 194) == 1.0f);
    CHECK(puretd_input(n, &s, false, 195) == 0.0f);
    /* The cube's place from the side of the player on turn. */
    s = state_start(P2);
    CHECK(puretd_input(n, &s, false, 196) == 1.0f);
    CHECK(puretd_input(n, &s, true, 199) == 1.0f);
    CHECK(puretd_input(n, &s, false, 199) == 0.0f);
    s.cube = P2;
    CHECK(puretd_input(n, &s, false, 197) == 1.0f);
    s.cube = P1;
    CHECK(puretd_input(n, &s, false, 198) == 1.0f);
    puretd_free(n);

    write_puretd(path, "perspective196", 196, 2);
    n = puretd_load(path, err, sizeof err);
    CHECK(n != NULL && n->kind == PURETD_PROB5);
    CHECK(puretd_rules_check(n, CUBELESS) == NULL);
    CHECK(puretd_rules_check(n, DMP) != NULL);
    puretd_free(n);
    write_puretd(path, "perspective196", 200, 1);
    CHECK(puretd_load(path, err, sizeof err) == NULL);
    CHECK(strstr(err, "encoder") != NULL);
    write_puretd(path, "cubeful_perspective196", 200, 0);
    CHECK(puretd_load(path, err, sizeof err) == NULL);
    FILE *f = fopen(path, "ab");
    fputc(0, f);
    fclose(f);
    CHECK(puretd_load(path, err, sizeof err) == NULL);

    /* Games of its rules, with a random net: a dmp net against itself on
     * paired dice breaks even, and the result does not depend on the
     * thread count. */
    write_puretd(path, "perspective196", 196, 0);
    n = puretd_load(path, err, sizeof err);
    CHECK(n != NULL && n->kind == PURETD_DMP);
    Rng r = rng_seed(4);
    for (int k = 0; k <= n->layers; k++) {
        int in = k == 0 ? n->inputs : n->width[k - 1];
        for (int i = 0; i < in * n->width[k]; i++)
            n->weight[k][i] = (float)rng_below(&r, 2001) / 1000.0f - 1.0f;
    }
    Engine a = {.kind = ENGINE_PURETD, .puretd = n};
    Engine b = {.kind = ENGINE_PUBEVAL};
    MatchResult self = match_engines(&a, &a, DMP, 6, 3, 2, NULL, NULL, NULL, 0,
                                     NULL, NULL, err, sizeof err);
    CHECK(self.games == 12 && self.points == 0 && self.wins == 6);
    MatchResult one = match_engines(&a, &b, DMP, 9, 3, 1, NULL, NULL, NULL, 0,
                                    NULL, NULL, err, sizeof err);
    MatchResult three = match_engines(&a, &b, DMP, 9, 3, 3, NULL, NULL, NULL, 0,
                                      NULL, NULL, err, sizeof err);
    CHECK(one.games == 18 && one.points == three.points &&
          one.wins == three.wins && one.se == three.se);

    /* As fern's net (net_puretd): its values are PureTD's, a dmp net's
     * as 2 P(win) - 1, and it plays as PureTD picks; a finished game is
     * worth its result. Widths need not be multiples of 16. */
    char why[256];
    CHECK(net_puretd(n, CUBELESS, why, sizeof why) == NULL);
    Net *pn = net_puretd(n, DMP, why, sizeof why);
    CHECK(pn != NULL && pn->shape.encoding == ENC_PURETD &&
          pn->shape.layers == 1 && pn->shape.width[0] == 196);
    Expansion *e = expansion_new();
    s = state_start(P1);
    Rng dice = rng_seed(11);
    for (int ply = 0; ply < 40; ply++) {
        int roll = roll_index(rng_die(&dice), rng_die(&dice));
        expand_roll(&s, roll, e);
        int count = roll_plays(e, roll);
        float v[ROLL_PLAYS_MAX];
        GameState plays[ROLL_PLAYS_MAX];
        for (int i = 0; i < count; i++)
            plays[i] = *roll_state(e, roll, i);
        net_values(pn, plays, count, v);
        int best = 0;
        for (int i = 0; i < count; i++) {
            float want = rules_points(DMP, &plays[i]) > 0
                             ? -1.0f
                             : 2.0f * puretd_value(n, &plays[i], false) - 1;
            /* fern's kernels sum as PureTD's pass does, but a build may
             * fuse their multiply-adds otherwise. */
            CHECK(fabsf(v[i] - want) < 1e-5f &&
                  fabsf(net_value(pn, &plays[i]) - want) < 1e-5f);
            if (v[i] < v[best])
                best = i;
        }
        /* The same play, or one fern values the same: 2 p - 1 rounds
         * probabilities below about 1e-7 together, which a random net
         * makes often. */
        CHECK(fabsf(v[puretd_pick(n, DMP, e, roll)] - v[best]) < 1e-5f);
        if (rules_points(DMP, &plays[best]) > 0)
            s = state_start(P1);
        else
            s = plays[best];
    }
    expansion_free(e);
    pn->puretd = NULL; /* n is freed below */
    net_free(pn);
    puretd_free(n);

    /* A cubeful one: the cube decision input is set where the player on
     * turn may double, as PureTD sets it, so the cube at 0-ply is decided
     * on PureTD's own values. */
    write_puretd(path, "cubeful_perspective196", 200, 1);
    n = puretd_load(path, err, sizeof err);
    for (int k = 0; k <= n->layers; k++) {
        int in = k == 0 ? n->inputs : n->width[k - 1];
        for (int i = 0; i < in * n->width[k]; i++)
            n->weight[k][i] = (float)rng_below(&r, 2001) / 1000.0f - 1.0f;
    }
    pn = net_puretd(n, JACOBY, why, sizeof why);
    CHECK(pn != NULL);
    s = state_start(P1);
    s.can_double = true;
    float hold, owned;
    net_cube_0ply(pn, NULL, &s, &hold, &owned);
    GameState held = s, turned = state_double(&s);
    held.can_double = false;
    CHECK(fabsf(hold - puretd_value(n, &held, false)) < 1e-5f);
    CHECK(fabsf(owned - puretd_value(n, &turned, false)) < 1e-5f);
    CHECK(fabsf(net_value(pn, &s) - puretd_value(n, &s, true)) < 1e-5f);
    net_free(pn); /* and n with it */
    unlink(path);
}

/* The games of each report, for test_pubeval. */
typedef struct {
    long seen[8];
    int reports;
} Reports;

static void test_match_report(const MatchResult *r, void *ctx) {
    Reports *c = ctx;
    CHECK(r->points == 0 && r->wins * 2 == r->games);
    if (c->reports < 8)
        c->seen[c->reports] = r->games;
    c->reports++;
}

/* pubeval as Tesauro posted it: races are told from contact, a play that
 * bears off the last checker scores best, and it beats a random mover. */
static void test_pubeval(void) {
    GameState s = state_start(P1);
    CHECK(!pubeval_race(&s));
    GameState race = {.turn = P1, .cube = CUBE_CENTERED};
    race.checkers[6] = 2;
    race.checkers[7] = -2;
    CHECK(pubeval_race(&race));
    race.checkers[8] = 1;
    CHECK(!pubeval_race(&race));

    /* The opening plays as pubeval is known to make them: 6-5 runs a back
     * checker, 3-1 makes the 5 point. */
    Player p = pubeval_player();
    const char *const book[][2] = {{"65", "24/13"}, {"31", "8/5 6/5"}};
    for (int k = 0; k < 2; k++) {
        int d1 = book[k][0][0] - '0', d2 = book[k][0][1] - '0';
        int roll = roll_index(d1, d2);
        expand_roll(&s, roll, e);
        Game g = {.rules = CUBELESS, .state = s, .dice = {d1, d2},
                  .winner = -1};
        char why[128];
        CHECK(p.move(&g, e, roll, p.ctx) ==
              play_parse(e, &s, roll, book[k][1], why, sizeof why));
    }

    GameState last = {.turn = P1, .cube = CUBE_CENTERED};
    last.checkers[2] = 1;
    last.checkers[20] = -15;
    GameState off = state_next(&last);
    off.checkers[BAR - 2] = 0;
    CHECK(pubeval_score(&last, &off) > 1e6f);

    Engine a = {.kind = ENGINE_PUBEVAL};
    char err[256];
    MatchResult self = match_engines(&a, &a, CUBEFUL, 5, 1, 2, NULL, NULL,
                                     NULL, 0, NULL, NULL, err, sizeof err);
    CHECK(self.games == 10 && self.points == 0);

    /* Reports at every 2 pairs of 7, in order, the last pairs not reported:
     * games 4, 8 and 12 of 14, each tallied, a side against itself even. */
    Engine n = {.kind = ENGINE_PUBEVAL};
    for (int threads = 1; threads <= 3; threads += 2) {
        Reports ctx = {{0}, 0};
        MatchResult r = match_engines(&a, &n, CUBEFUL, 7, 1, threads, NULL,
                                      NULL, NULL, 2, test_match_report, &ctx, err,
                                      sizeof err);
        CHECK(r.games == 14 && r.points == 0);
        CHECK(ctx.reports == 3 && ctx.seen[0] == 4 && ctx.seen[1] == 8 &&
              ctx.seen[2] == 12);
    }
}

static void test_net_player(void) {
    Rng r = rng_seed(13);
    Expansion *scratch = expansion_new();

    for (Rules rules = CUBELESS; rules <= CUBEFUL; rules++) {
        Net *n = net_new(8, rules, &NET_DEFAULT_SHAPE);
        NetPlayer *np = net_player_new(n);
        Player players[2] = {net_player(np), net_player(np)};
        int cubes = 0;
        for (int i = 0; i < 20; i++) {
            Game g;
            game_new(&g, &r, rules);
            int points = game_run(&g, &r, players, scratch);
            CHECK(points >= 1);
            CHECK(g.winner == P1 || g.winner == P2);
            cubes += g.state.cube_turns > 0;
        }
        CHECK(rules_has_cube(rules) ? cubes > 0 : cubes == 0);
        net_player_free(np);
        net_free(n);
    }

    /* The offer and the take are two views of one comparison at 0-ply: the
     * doubler doubles when the taker's best answer is worth more than
     * holding, and the taker takes when 2 * owned < 1, with hold and owned
     * the net's values of the double declined and of the cube turned. */
    Net *n = net_new(8, CUBEFUL, &NET_DEFAULT_SHAPE);
    NetPlayer *np = net_player_new(n);
    Player p = net_player(np);
    Game g;
    game_new(&g, &r, CUBEFUL);
    pass(&g);
    for (int i = 0; i < 30; i++) {
        GameState held = g.state, doubled = state_double(&g.state);
        held.can_double = false;
        float hold = net_value(n, &held), owned = net_value(n, &doubled);
        float value;
        float h, o;
        net_cube_equities(np, &g.state, &h, &o);
        CHECK(h == hold && o == owned);

        CHECK(p.offer(&g, p.ctx) == (cube_action(hold, 2 * owned, &value) != CUBE_HOLD));
        CHECK(p.take(&g, p.ctx) == (2 * owned < 1));

        int roll = roll_index(rng_die(&r), rng_die(&r));
        expand_roll(&g.state, roll, scratch);
        g.state = *roll_state(scratch, roll, (int)rng_below(&r, (uint32_t)roll_plays(scratch, roll)));
        if (state_win_value(&g.state) > 0)
            break;
    }
    net_player_free(np);
    net_free(n);
    expansion_free(scratch);
}

/* ---- rollout benchmark files ---- */

/* A sample header, as a sampler would fill it in. */
static BenchHeader bench_header(Rules rules) {
    BenchHeader h = {0};
    strcpy(h.net_file, "../runs/x/1000.net");
    h.net_hash = 0x9f3c0a1be4d27755ULL;
    h.net_games = 1000;
    h.rules = rules;
    h.shape = (NetShape){2, {128, 64}, {ACT_RELU, ACT_TANH}, ENC_TESAURO};
    h.ply = 2;
    h.play_candidates = 8;
    h.play_delta = 0.16;
    h.candidates = 8;
    h.delta = 0.16;
    h.cube_delta = 0.16;
    h.sample_seed = 7;
    h.games = 3;
    h.plies = 150;
    return h;
}

/* Adds the rollout part. */
static void bench_roll(BenchHeader *h) {
    h->rolled = true;
    h->sample_hash = 0x51c2e07d9a83f610ULL;
    h->rollout_games = 2 * BENCH_BLOCK;
    h->vr = true;
    h->truncate = 11;
    h->rollout_seed = 8;
    h->build_lanes = 16;
    strcpy(h->build_cc, "gcc 13.2.0");
    strcpy(h->build_cpu, "Intel(R) Xeon(R) Platinum 8488C");
    h->build = bench_build_hash(16, h->build_cc, h->build_cpu);
}

/* Writes a file to a string: the header, then n records. */
static char *bench_text(const BenchHeader *h, BenchRecord *const *recs,
                        int n) {
    char *buf = NULL;
    size_t len = 0;
    FILE *f = open_memstream(&buf, &len);
    bench_write_header(f, h);
    for (int i = 0; i < n; i++)
        bench_write_record(f, recs[i]);
    fclose(f);
    return buf;
}

/* Reads a whole file from a string. Returns true if it is good, else puts
 * the error in err. Each record is checked against want, when given. */
static bool bench_parse(const char *text, BenchHeader *h, char *err,
                        BenchRecord *const *want, int nwant) {
    /* fmemopen refuses an empty buffer on some systems. */
    FILE *f = tmpfile();
    fputs(text, f);
    rewind(f);
    BenchReader r;
    bench_reader_init(&r, f);
    BenchRecord *rec = bench_record_new();
    bool ok = bench_read_header(&r, h, err, 256);
    int got = 0;
    while (ok) {
        int k = bench_read_record(&r, h, rec, err, 256);
        if (k < 0)
            ok = false;
        if (k <= 0)
            break;
        if (want != NULL && got < nwant) {
            const BenchRecord *w = want[got];
            CHECK(rec->type == w->type && state_equal(&rec->state, &w->state));
            CHECK(rec->weight == w->weight && rec->ncand == w->ncand);
            for (int i = 0; i < rec->ncand && i < w->ncand; i++) {
                CHECK(state_equal(&rec->cand[i], &w->cand[i]));
                if (w->rolled)
                    CHECK(fabs(rec->value[i] - w->value[i]) < 5e-7 &&
                          fabs(rec->se[i] - w->se[i]) < 5e-7);
            }
            if (w->type == BENCH_CUBE && w->rolled)
                CHECK(fabs(rec->nd - w->nd) < 5e-7 &&
                      fabs(rec->dt - w->dt) < 5e-7 &&
                      fabs(rec->diff_se - w->diff_se) < 5e-7);
        }
        got++;
    }
    if (ok)
        ok = bench_reader_finish(&r, h, err, 256);
    bench_record_free(rec);
    bench_reader_free(&r);
    fclose(f);
    return ok;
}

/* text with the first occurrence of from replaced by to. */
static char *bench_edit(const char *text, const char *from, const char *to) {
    const char *at = strstr(text, from);
    if (at == NULL) {
        printf("bench_edit: no \"%s\"\n", from);
        failures++;
        return strdup(text);
    }
    size_t n = strlen(text) - strlen(from) + strlen(to) + 1;
    char *out = malloc(n);
    size_t pre = (size_t)(at - text);
    memcpy(out, text, pre);
    strcpy(out + pre, to);
    strcat(out, at + strlen(from));
    return out;
}

/* The edited text must be refused with an error containing want. */
static void bench_refuses(int line, const char *text, const char *from,
                          const char *to, const char *want) {
    char *bad = bench_edit(text, from, to);
    BenchHeader h;
    char err[256] = "";
    bool ok = bench_parse(bad, &h, err, NULL, 0);
    bench_header_free(&h);
    checks++;
    if (ok || strstr(err, want) == NULL) {
        failures++;
        printf("%s:%d: replacing \"%s\" with \"%s\": want an error with "
               "\"%s\", got %s\"%s\"\n", __FILE__, line, from, to, want,
               ok ? "success " : "", err);
    }
    free(bad);
}
#define REFUSES(text, from, to, want) bench_refuses(__LINE__, text, from, to, want)

static void test_bench_hashes(void) {
    /* FNV-1a 64's published test vectors. */
    CHECK(bench_fnv1a(BENCH_FNV_OFFSET, "", 0) == 0xcbf29ce484222325ULL);
    CHECK(bench_fnv1a(BENCH_FNV_OFFSET, "a", 1) == 0xaf63dc4c8601ec8cULL);
    CHECK(bench_fnv1a(BENCH_FNV_OFFSET, "foobar", 6) == 0x85944171f73967e8ULL);
    CHECK(bench_build_hash(16, "gcc 13.2.0", "Intel(R) Xeon(R) Platinum 8488C")
          == 0x8ae7d61b1b5d2746ULL);

    char path[] = "/tmp/fern-test-XXXXXX";
    int fd = mkstemp(path);
    CHECK(fd >= 0 && write(fd, "foobar", 6) == 6);
    close(fd);
    uint64_t hash = 0;
    CHECK(bench_file_hash(path, &hash) && hash == 0x85944171f73967e8ULL);
    unlink(path);
    CHECK(!bench_file_hash(path, &hash));

    /* A decision's key is the hash of its leading fields as written. */
    BenchRecord *r = bench_record_new();
    r->type = BENCH_MOVE;
    r->state = state_start(P1);
    r->dice[0] = 3;
    r->dice[1] = 1;
    const char *text = "m 4HPwATDgc/ABMA c 31";
    CHECK(bench_decision_key(r) ==
          bench_fnv1a(BENCH_FNV_OFFSET, text, strlen(text)));
    uint64_t move = bench_decision_key(r);
    r->type = BENCH_CUBE;
    CHECK(bench_decision_key(r) != move);
    bench_record_free(r);
}

/* A move decision of the opening 31 with candidates i of plays, and a cube
 * decision of a position after it. */
static void bench_records(BenchRecord *move, BenchRecord *cube, bool rolled,
                          Rules rules) {
    GameState s = state_start(P1);
    s.can_double = false;
    int roll = roll_index(3, 1);
    expand_roll(&s, roll, single);
    move->type = BENCH_MOVE;
    move->state = s;
    move->dice[0] = 3;
    move->dice[1] = 1;
    move->weight = 2;
    move->legal = roll_plays(single, roll);
    move->ncand = 3;
    for (int i = 0; i < 3; i++) {
        move->cand[i] = *roll_state(single, roll, 10 - 4 * i);
        move->value[i] = i == 0 ? 0.1523 : 0.03 * i;
        move->se[i] = 0.001 * (i + 1);
    }
    move->rolled = rolled;

    /* Rebuilt as a reader rebuilds it: the mover is P1. */
    char id[STATE_ID_LEN + 1];
    GameState after;
    state_to_id(roll_state(single, roll, 10), id);
    CHECK(state_from_id(id, &after));
    if (rules_has_cube(rules))
        after.cube = after.turn; /* the mover's */
    cube->type = BENCH_CUBE;
    cube->state = after;
    cube->weight = 1;
    cube->action = BENCH_DT;
    cube->rolled = rolled;
    cube->nd = 0.4123;
    cube->nd_se = 0.0021;
    cube->dt = 0.3815;
    cube->dt_se = 0.0037;
    cube->diff_se = 0.0019;
}

static void test_bench_round_trip(void) {
    BenchRecord *move = bench_record_new(), *cube = bench_record_new();
    char err[256] = "";

    /* A dmp sample file: move decisions only. */
    BenchHeader h = bench_header(DMP), back;
    bench_records(move, cube, false, DMP);
    h.move_met = 40;
    h.move_kept = 2;
    h.records = 1;
    BenchRecord *recs[] = {move, cube};
    char *text = bench_text(&h, recs, 1);
    CHECK(strncmp(text, "fernbm 2\n#", 10) == 0);
    CHECK(strstr(text, "\nsample.cube-delta        0.160000\n") != NULL);
    CHECK(strstr(text, "rollout.") == NULL);
    CHECK(strstr(text, "action is what the sampler did") != NULL);
    CHECK(bench_parse(text, &back, err, recs, 1));
    CHECK(!back.rolled && back.rules == DMP && back.net_hash == h.net_hash);
    CHECK(back.shape.layers == 2 && back.shape.width[1] == 64 &&
          back.shape.act[1] == ACT_TANH && back.shape.encoding == ENC_TESAURO);
    CHECK(strcmp(back.net_file, h.net_file) == 0 && back.games == 3);
    /* Written again from what was read, the file is the same. */
    char *again = bench_text(&back, recs, 1);
    CHECK(strcmp(again, text) == 0);
    bench_header_free(&back);
    free(again);
    free(text);

    /* A jacoby benchmark with both kinds, as a shard. */
    h = bench_header(JACOBY);
    bench_records(move, cube, true, JACOBY);
    h.cube_met = 30;
    h.cube_kept = 1;
    h.move_met = 40;
    h.move_kept = 2;
    h.records = 3; /* shard 1/2 holds record 1 only */
    bench_roll(&h);
    h.shard = 1;
    h.shards = 2;
    text = bench_text(&h, recs, 1);
    CHECK(strstr(text, "\nrollout.truncate         11\n") != NULL);
    CHECK(strstr(text, "\nrollout.shard            1/2\n") != NULL);
    CHECK(strstr(text, "double when min(dt, 1) > nd") != NULL);
    CHECK(strstr(text, "action is what the sampler did") == NULL);
    CHECK(bench_parse(text, &back, err, recs, 1));
    CHECK(back.rolled && back.truncate == 11 && back.vr &&
          back.rollout_games == 2592 && back.shard == 1 && back.shards == 2);
    CHECK(strcmp(back.build_cpu, h.build_cpu) == 0);
    bench_header_free(&back);
    free(text);

    /* The whole file, both records, unsharded and not truncated. */
    h.shards = 0;
    h.records = 2;
    h.cube_kept = 1;
    h.truncate = 0;
    text = bench_text(&h, recs, 2);
    CHECK(strstr(text, "\nrollout.truncate         off\n") != NULL);
    CHECK(strstr(text, "rollout.shard") == NULL);
    CHECK(bench_parse(text, &back, err, recs, 2));
    if (err[0] != '\0')
        printf("  %s\n", err);
    CHECK(back.truncate == 0 && back.shards == 0);
    CHECK(back.bearoff_checkers == 0 && strstr(text, "rollout.bearoff") == NULL);

    /* The benchmark copies its sample's part byte for byte, comments and
     * padding included, and its own records' comment follows. */
    char *extra = bench_edit(text, "fernbm 2\n#", "fernbm 2\n# extra\n#");
    char *sample = bench_edit(extra, "sample.seed              7",
                              "sample.seed     7");
    free(extra);
    BenchHeader s;
    CHECK(bench_parse(sample, &s, err, NULL, 0));
    CHECK(strstr(s.sample_part, "# extra\n") != NULL &&
          strstr(s.sample_part, "sample.seed     7\n") != NULL &&
          strstr(s.sample_part, "rollout.") == NULL);
    s.rolled = true;
    char *copy = bench_text(&s, recs, 0);
    CHECK(strstr(copy, "# extra\n") != NULL);
    CHECK(strstr(copy, "sample.seed     7\nsample.games") != NULL);
    CHECK(strstr(copy, "\nrollout.vr               on\n") != NULL);
    bench_header_free(&s);
    free(copy);
    free(sample);
    bench_header_free(&back);
    free(text);

    /* With a bearoff database, rollout.bearoff names it, after the seed. */
    h.bearoff_checkers = 6;
    h.bearoff_points = 7;
    h.bearoff_hash = 0x0123456789abcdefULL;
    text = bench_text(&h, recs, 2);
    CHECK(strstr(text, "\nrollout.bearoff          6 7 0123456789abcdef\n"
                       "rollout.build ") != NULL);
    CHECK(bench_parse(text, &back, err, recs, 2));
    CHECK(back.bearoff_checkers == 6 && back.bearoff_points == 7 &&
          back.bearoff_hash == h.bearoff_hash);
    bench_header_free(&back);
    char *bad = bench_edit(text, "6 7 0123456789abcdef",
                           "6 13 0123456789abcdef");
    CHECK(!bench_parse(bad, &back, err, recs, 2) &&
          strstr(err, "rollout.bearoff is <checkers> <points> <hash>") != NULL);
    free(bad);
    free(text);

    bench_record_free(move);
    bench_record_free(cube);
}

static void test_bench_refusals(void) {
    BenchRecord *move = bench_record_new(), *cube = bench_record_new();
    BenchHeader h = bench_header(JACOBY);
    bench_records(move, cube, true, JACOBY);
    h.cube_met = 30;
    h.cube_kept = 1;
    h.move_met = 40;
    h.move_kept = 2;
    h.records = 2;
    bench_roll(&h);
    BenchRecord *recs[] = {move, cube};
    char *t = bench_text(&h, recs, 2);
    char err[256] = "";
    BenchHeader back;
    CHECK(bench_parse(t, &back, err, recs, 2));
    bench_header_free(&back);

    char id[STATE_ID_LEN + 1], c0[STATE_ID_LEN + 1], c1[STATE_ID_LEN + 1];
    state_to_id(&move->state, id);
    state_to_id(&move->cand[0], c0);
    state_to_id(&move->cand[1], c1);
    char line[256], to[256];

    /* The header. */
    REFUSES(t, "fernbm 2", "fernbm 3", "line 1: not a fernbm 2 file");
    REFUSES(t, "fernbm 2", "fernbm 1",
            "line 1: a fernbm 1 file, whose cube was decided at 1-ply");
    REFUSES(t, "net.games ", "net.gamez ", "unknown key net.gamez");
    REFUSES(t, "net.hash", "#net.hash", "missing key net.hash");
    REFUSES(t, "sample.seed              7\n",
            "sample.seed              7\nsample.seed              7\n",
            "sample.seed is repeated or out of order");
    {
        char *cut = strdup(t);
        strstr(cut, "\nend\n")[1] = '\0';
        char err2[256] = "";
        CHECK(!bench_parse(cut, &back, err2, NULL, 0));
        CHECK(strstr(err2, "the header has no end") != NULL);
        free(cut);
    }
    REFUSES(t, "rollout.seed             8\n", "", "missing key rollout.seed");
    REFUSES(t, "net.hash                 9f3c0a1be4d27755",
            "net.hash                 9F3C0A1BE4D27755", "16 lowercase hex");
    REFUSES(t, "net.rules                jacoby", "net.rules                money",
            "dmp, cubeless, cubeful or jacoby");
    REFUSES(t, "net.hidden               128,64", "net.hidden               100",
            "multiple of 16");
    REFUSES(t, "net.activation           relu,tanh",
            "net.activation           relu", "one for each hidden layer");
    REFUSES(t, "sample.candidates        8", "sample.candidates        1",
            "at least 2");
    REFUSES(t, "sample.delta             0.160000",
            "sample.delta             -0.1", "a number of at least 0");
    REFUSES(t, "sample.candidate-ply     0", "sample.candidate-ply     1",
            "0 in version 2");
    REFUSES(t, "rollout.cube-ply         0", "rollout.cube-ply         1",
            "0 in version 2");
    REFUSES(t, "sample.cube-screen-ply   0", "sample.cube-screen-ply   1",
            "0 in version 2");
    REFUSES(t, "rollout.games            2592",
            "rollout.games            2000", "a multiple of 1296");
    REFUSES(t, "rollout.truncate         11", "rollout.truncate         1",
            "off, or a number of plies of at least 2");
    REFUSES(t, "rollout.truncate         11", "rollout.truncate         0",
            "off, or a number of plies of at least 2");
    REFUSES(t, "rollout.build-lanes      16", "rollout.build-lanes      8",
            "rollout.build is not the hash");
    REFUSES(t, "rollout.vr               on", "rollout.vr               yes",
            "on or off");
    REFUSES(t, "sample.cube-kept         1", "sample.cube-kept         31",
            "more than sample.cube-met");
    REFUSES(t, "\nend\n", "\nrollout.shard            2/2\nend\n",
            "0 <= i < k");

    /* The counts against the records. */
    REFUSES(t, "sample.records           2", "sample.records           3",
            "2 records, not the 3");
    REFUSES(t, "sample.move-kept         2", "sample.move-kept         3",
            "weights sum to");

    /* Records. */
    snprintf(line, sizeof line, "m %s c 31 2 16 %s", id, c0);
    snprintf(to, sizeof to, "m %s c 13 2 16 %s", id, c0);
    REFUSES(t, line, to, "high die first");
    snprintf(to, sizeof to, "m %s c 31 2 15 %s", id, c0);
    REFUSES(t, line, to, "the roll has 16 legal plays");
    snprintf(to, sizeof to, "m %s x 31 2 16 %s", id, c0);
    REFUSES(t, line, to, "the cube is c, m or o");
    snprintf(to, sizeof to, "m %s c 31 0 16 %s", id, c0);
    REFUSES(t, line, to, "at least 1");
    snprintf(to, sizeof to, "m %s c 31 2 16 4HPwATDgc/ABMA", id);
    REFUSES(t, line, to, "is not a legal play");
    snprintf(to, sizeof to, "m %s c 31 2 16 %s", id, c1);
    REFUSES(t, line, to, "is repeated");
    snprintf(to, sizeof to, "m  %s c 31 2 16 %s", id, c0);
    REFUSES(t, line, to, "single spaces");
    REFUSES(t, "m 4HPwATDgc/ABMA", "m AAAAfj8BAAAAAA", "not a position of a "
            "game in play");
    REFUSES(t, " 0.060000 0.003000\n", " 0.020000 0.003000\n",
            "less than the one before");
    REFUSES(t, " 0.030000 0.002000", " -0.030000 0.002000", "is negative");
    REFUSES(t, " 0.030000 0.002000", " 0.030000 -0.002000",
            "standard error of at least 0");
    REFUSES(t, " 0.030000 0.002000", " 0.030000", "then 3 for each");
    REFUSES(t, "\nc ", "\nx ", "a record starts c or m");
    REFUSES(t, " m 1 dt ", " o 1 dt ", "the mover may double");
    REFUSES(t, " m 1 dt ", " m 1 dd ", "nd, dt or dp");
    REFUSES(t, " 0.001900\n", "\n", "10 fields, not 9");
    REFUSES(t, " 0.001900\n", " -0.001900\n", "a standard error");
    REFUSES(t, " 0.001900\n", " 0.001900", "the line is incomplete");
    free(t);

    /* Under rules without a cube: no cube decisions, and the cube is c. */
    h = bench_header(CUBELESS);
    bench_records(move, cube, false, CUBELESS);
    h.move_met = 40;
    h.move_kept = 2;
    h.records = 1;
    t = bench_text(&h, recs, 1);
    CHECK(bench_parse(t, &back, err, recs, 1));
    bench_header_free(&back);
    snprintf(line, sizeof line, "m %s c 31", id);
    snprintf(to, sizeof to, "m %s o 31", id);
    REFUSES(t, line, to, "the cube is c under cubeless");
    REFUSES(t, "sample.cube-met          0", "sample.cube-met          5",
            "sample.cube-met is 0 under cubeless");
    REFUSES(t, "\nend\n", "\n#\nend\nc 4HPwATDgc/ABMA c 1 nd\n",
            "under cubeless, which has no cube");
    /* More candidates than the header allows. */
    REFUSES(t, "sample.candidates        8", "sample.candidates        2",
            "more than sample.candidates (2)");
    free(t);

    /* An empty file, and a sample file's records in a benchmark's place. */
    REFUSES("", "", "", "line 1: the file is empty");
    bench_record_free(move);
    bench_record_free(cube);
}

/* ---- the n-ply search ---- */

/* The search written plainly, with nothing shared but expand and the net:
 * a fresh expansion at every node and no memory of earlier nodes. */
static float plain_value(const Net *n, const GameState *t, int ply);

static float plain_hold(const Net *n, const GameState *t, int ply) {
    Expansion *x = expansion_new();
    expand(t, x);
    float top[ROLLS];
    for (int roll = 0; roll < ROLLS; roll++) {
        const GameState *best = roll_state(x, roll, 0);
        float best0 = -net_value(n, best);
        for (int i = 1; i < roll_plays(x, roll); i++) {
            float v = -net_value(n, roll_state(x, roll, i));
            if (v > best0) {
                best0 = v;
                best = roll_state(x, roll, i);
            }
        }
        top[roll] = ply == 1 ? best0 : -plain_value(n, best, ply - 1);
    }
    expansion_free(x);
    float sum = 0;
    for (int hi = 1; hi <= 6; hi++)
        for (int lo = 1; lo <= hi; lo++)
            sum += hi == lo ? top[roll_index(hi, lo)]
                            : 2 * top[roll_index(hi, lo)];
    return sum / 36;
}

static float plain_value(const Net *n, const GameState *t, int ply) {
    int points = rules_points(n->rules, t);
    if (points > 0)
        return (float)-points;
    if (ply == 0)
        return net_value(n, t);
    float nd = plain_hold(n, t, ply);
    if (!rules_has_cube(n->rules) || !t->can_double)
        return nd;
    GameState doubled = state_double(t);
    float dt = 2 * plain_hold(n, &doubled, ply), value;
    cube_action(nd, dt, &value);
    return value;
}

static void test_search_exact(void) {
    /* The mover has one checker on their 6 point and the opponent one on
     * their ace. The mover bears off with any roll but 11, 21, 31, 41 and
     * 32, 9 chances in 36; if they miss, the opponent bears off. So from
     * 2-ply on every value is exact, whatever the net. */
    NetShape shape = {1, {32}, {ACT_RELU}, ENC_TESAURO};
    for (int r = 0; r < 4; r++) {
        Rules rules = (Rules[]){DMP, CUBELESS, CUBEFUL, JACOBY}[r];
        Net *n = net_new(11, rules, &shape);
        Search *s = search_new(n);
        GameState t = STATE([6] = 1, [24] = -1);
        t.can_double = rules_has_cube(rules);
        for (int ply = 2; ply <= 3; ply++) {
            float hold = search_hold(s, &t, ply);
            CHECK(fabsf(hold - 0.5f) < 1e-6f);
            if (!rules_has_cube(rules)) {
                CHECK(search_value(s, &t, ply) == hold);
                continue;
            }
            /* Doubled, the same: the opponent's redouble when they are sure
             * to win changes nothing. So DT is 1, a drop, which beats ND. */
            float nd, dt;
            search_cube(s, &t, ply, &nd, &dt);
            CHECK(nd == hold && fabsf(dt - 1) < 2e-6f);
            CHECK(fabsf(search_value(s, &t, ply) - 1) < 2e-6f);
        }
        /* A finished game is worth what the rules score it at every depth:
         * the opponent is off, and the player on turn, with 14 off, has lost
         * a single game. */
        GameState over = STATE([1] = 1);
        for (int ply = 0; ply <= 2; ply++)
            CHECK(search_value(s, &over, ply) == -1);
        search_free(s);
        net_free(n);
    }
}

static void test_search_plain(void) {
    /* The search agrees with the plain one to the bit, in contact under
     * every rules, with the cube in each of its places. */
    NetShape shape = {2, {32, 16}, {ACT_RELU, ACT_TANH}, ENC_TESAURO};
    Rng r = rng_seed(5);
    GameState t = state_start(P1);
    for (int i = 0; i < 6; i++) {
        expand(&t, e);
        int roll = (int)rng_below(&r, ROLLS);
        t = *roll_state(e, roll, (int)rng_below(&r, (uint32_t)roll_plays(e, roll)));
    }
    for (int k = 0; k < 4; k++) {
        Rules rules = (Rules[]){DMP, CUBELESS, CUBEFUL, JACOBY}[k];
        Net *n = net_new(13 + (uint64_t)k, rules, &shape);
        Search *s = search_new(n);
        for (int cube = 0; cube < 3; cube++) {
            GameState u = t;
            if (rules_has_cube(rules)) {
                u.cube = cube == 0 ? CUBE_CENTERED : cube == 1 ? u.turn : !u.turn;
                u.can_double = cube != 2;
            } else if (cube > 0) {
                continue;
            }
            for (int ply = 0; ply <= 2; ply++)
                CHECK(search_value(s, &u, ply) == plain_value(n, &u, ply));
        }
        search_free(s);
        net_free(n);
    }
}

/* The pool as a LookaheadEval. */
static void eval_pool(void *ctx, const GameState *states, int n,
                      float *values) {
    net_pool_eval(ctx, states, n, values);
}

/* Positions along random games of random plays, and races that a small
 * database covers or nearly covers, with the cube in each place. */
static int lookahead_roots(Rules rules, Rng *r, GameState *out) {
    int count = 0;
    for (int g = 0; g < 3; g++) {
        Game game;
        game_new(&game, r, rules);
        for (int ply = 0; ply < 60 && count < 40; ply++) {
            int roll = roll_index(game.dice[0], game.dice[1]);
            expand_roll(&game.state, roll, single);
            int n = roll_plays(single, roll);
            GameState next = *roll_state(single, roll,
                                         (int)rng_below(r, (uint32_t)n));
            if (ply % 5 == 1)
                out[count++] = next; /* the opening's successors too */
            if (game_play(&game, &next) > 0) {
                out[count++] = game.state; /* a finished game */
                break;
            }
            game.dice[0] = rng_die(r);
            game.dice[1] = rng_die(r);
        }
    }
    /* Races: each side's last few checkers on its first points. */
    for (int k = 0; k < 8; k++) {
        GameState t = {.turn = P1, .cube = CUBE_CENTERED};
        for (int c = 0; c < 1 + k % 4; c++) {
            t.checkers[1 + rng_below(r, 4 + (uint32_t)(k / 4))]++;
            t.checkers[24 - rng_below(r, 4)]--;
        }
        out[count++] = t;
    }
    for (int i = 0; i < count; i++) {
        out[i].cube_turns = 0;
        out[i].cube = CUBE_CENTERED;
        out[i].can_double = false;
        if (!rules_has_cube(rules))
            continue;
        int place = (int)rng_below(r, 3);
        out[i].cube = place == 0   ? CUBE_CENTERED
                      : place == 1 ? out[i].turn
                                   : !out[i].turn;
        out[i].cube_turns = place != 0;
        out[i].can_double = place != 2;
    }
    return count;
}

/* Lookahead gives search.c's values to the bit, many roots at once, at any
 * thread count, with and without a database. */
static void test_lookahead(void) {
    NetShape shape = {2, {32, 16}, {ACT_RELU, ACT_TANH}, ENC_TESAURO};
    GameState roots[64];
    LookaheadResult got[64], again[64];
    char err[256];
    Rng r = rng_seed(31);
    for (int k = 0; k < 4; k++) {
        Rules rules = (Rules[]){DMP, CUBELESS, CUBEFUL, JACOBY}[k];
        Bearoff *db = bearoff_build(rules, 3, 4, 2, err, sizeof err);
        CHECK(db != NULL);
        Net *n = net_new(40 + (uint64_t)k, rules, &shape);
        NetPool *pool1 = net_pool_new(n, 1), *pool3 = net_pool_new(n, 3);
        Lookahead *la = lookahead_new(rules, 3);
        Search *s = search_new(n);
        int count = lookahead_roots(rules, &r, roots);
        for (int with = 0; with < 2; with++) {
            const Bearoff *b = with ? db : NULL;
            search_use_bearoff(s, b);
            for (int ply = 1; ply <= 2; ply++) {
                lookahead_run(la, ply, b, pool3, eval_pool, pool3, roots,
                              count, got);
                lookahead_run(la, ply, b, pool1, eval_pool, pool1, roots,
                              count, again);
                CHECK(memcmp(got, again, (size_t)count * sizeof *got) == 0);
                for (int i = 0; i < count; i++) {
                    const GameState *t = &roots[i];
                    CHECK(got[i].value == search_value(s, t, ply));
                    if (rules_points(rules, t) > 0)
                        continue;
                    CHECK(got[i].hold == search_hold(s, t, ply));
                    CHECK(got[i].hold1 == search_hold(s, t, 1));
                    if (rules_has_cube(rules) && t->can_double) {
                        float nd, dt, nd1, dt1;
                        search_cube(s, t, ply, &nd, &dt);
                        search_cube(s, t, 1, &nd1, &dt1);
                        CHECK(got[i].hold == nd &&
                              2 * got[i].owned == dt);
                        CHECK(got[i].hold1 == nd1 &&
                              2 * got[i].owned1 == dt1);
                    } else {
                        CHECK(got[i].owned == 0 && got[i].owned1 == 0);
                    }
                }
            }
        }
        search_free(s);
        lookahead_free(la);
        net_pool_free(pool1);
        net_pool_free(pool3);
        net_free(n);
        bearoff_free(db);
    }
}

static void test_search_one_ply(void) {
    /* At 0-ply the cube decision is net_cube_equities's, the player's. */
    NetShape shape = {2, {32, 16}, {ACT_RELU, ACT_RELU}, ENC_TESAURO};
    Net *n = net_new(17, JACOBY, &shape);
    Search *s = search_new(n);
    NetPlayer *p = net_player_new(n);
    GameState t = state_start(P1);
    expand(&t, e);
    t = *roll_state(e, roll_index(5, 2), 3);
    CHECK(t.can_double && t.cube == CUBE_CENTERED);
    float hold, owned, nd, dt, value;
    net_cube_equities(p, &t, &hold, &owned);
    search_cube(s, &t, 0, &nd, &dt);
    CHECK(nd == hold && dt == 2 * owned);
    CubeAction action = cube_action(hold, 2 * owned, &value);
    /* As trainer_ply computes its targets: the cube toward the value of
     * the 0-ply action, then the position it left, where no double is
     * available, toward E1, to the bit. With no rate the net stays put. */
    NetTraining still = net_training(0.01f);
    still.alpha = (NetRates){{0}};
    Trainer *tr = trainer_new(n, 1, &still);
    Game g = {.rules = JACOBY, .state = t, .dice = {6, 6}, .winner = -1};
    Rng r = rng_seed(1);
    trainer_stats_reset(tr);
    int points = trainer_ply(tr, &g, &r);
    CHECK(tr->recent_td[0] == value - net_value(n, &t));
    if (action == CUBE_DROPPED) {
        CHECK(points == 1 && tr->updates == 1);
    } else {
        GameState left = action == CUBE_TAKEN ? state_double(&t) : t;
        left.can_double = false;
        CHECK(tr->updates == 2);
        CHECK(tr->recent_td[1] ==
              search_value(s, &left, 1) - net_value(n, &left));
    }
    trainer_free(tr);
    net_player_free(p);
    search_free(s);
    net_free(n);
}

static void test_search_rank(void) {
    NetShape shape = {1, {32}, {ACT_RELU}, ENC_TESAURO};
    Net *n = net_new(19, CUBELESS, &shape);
    Search *s = search_new(n);
    GameState t = state_start(P1), plays[ROLL_PLAYS_MAX];
    float values[ROLL_PLAYS_MAX];
    int roll = roll_index(3, 1);
    int count = search_rank(s, &t, roll, plays, values);
    CHECK(count == 16);
    expand_roll(&t, roll, e);
    for (int i = 0; i < count; i++) {
        CHECK(i == 0 || values[i] <= values[i - 1]);
        CHECK(values[i] == -net_value(n, &plays[i]));
        int found = 0;
        for (int j = 0; j < count; j++)
            found += state_equal(&plays[i], roll_state(e, roll, j));
        CHECK(found == 1);
    }
    /* A roll with no legal play has one play, the pass. */
    GameState stuck = STATE([25] = 1, [24] = -2, [23] = -2, [22] = -2,
                            [21] = -2, [20] = -2, [19] = -2);
    CHECK(search_rank(s, &stuck, roll_index(6, 6), plays, values) == 1);

    /* The filter keeps a prefix that only grows with max and delta. */
    float v[] = {0.5f, 0.45f, 0.40f, 0.30f, 0.10f};
    CHECK(search_filter(v, 5, 8, 0.0) == 1);
    CHECK(search_filter(v, 5, 8, 0.1) == 3);
    CHECK(search_filter(v, 5, 2, 0.1) == 2);
    CHECK(search_filter(v, 5, 8, 0.2) == 4);
    CHECK(search_filter(v, 5, 8, 1.0) == 5);
    CHECK(search_filter(v, 1, 8, 1.0) == 1);
    for (int max = 1; max < 7; max++)
        for (double d = 0; d < 0.5; d += 0.05)
            CHECK(search_filter(v, 5, max, d) <= search_filter(v, 5, max + 1, d) &&
                  search_filter(v, 5, max, d) <= search_filter(v, 5, max, d + 0.05));

    /* The best at n-ply is the play whose n-ply value is highest. */
    for (int ply = 0; ply <= 1; ply++) {
        float best;
        int k = search_best(s, plays, search_rank(s, &t, roll, plays, values),
                            ply, &best);
        for (int i = 0; i < count; i++)
            CHECK(-search_value(s, &plays[i], ply) <= best);
        CHECK(best == -search_value(s, &plays[k], ply));
        if (ply == 0)
            CHECK(k == 0 && best == values[0]);
    }
    search_free(s);
    net_free(n);
}

/* The judge finds what its sums say of each choice, at 0-ply as hint and
 * the tutor do, with choices added while it works, and again when what it
 * judges by changes. */
static void test_judge(void) {
    enum { CHOICES = 24 };
    NetShape shape = {1, {32}, {ACT_RELU}, ENC_TESAURO};
    Net *n[2] = {net_new(23, JACOBY, &shape), net_new(24, JACOBY, &shape)};
    Choice made[CHOICES];
    Game g;
    Rng r = rng_seed(5);
    game_new(&g, &r, JACOBY);
    memset(made, 0, sizeof made);
    for (int i = 0; i < CHOICES; i++) {
        Choice *c = &made[i];
        int roll = roll_index(g.dice[0], g.dice[1]);
        expand_roll(&g.state, roll, single);
        c->kind = i % 3 == 0 || !g.state.can_double ? CHOICE_PLAY
                  : i % 3 == 1                      ? CHOICE_DOUBLE
                                                    : CHOICE_TAKE;
        c->yes = i % 2;
        c->g = g;
        c->play = *roll_state(single, roll,
                              (int)rng_below(&r, (uint32_t)roll_plays(
                                                     single, roll)));
        if (game_play(&g, &c->play) > 0)
            game_new(&g, &r, JACOBY);
        g.dice[0] = rng_die(&r);
        g.dice[1] = rng_die(&r);
    }

    Judge *j = judge_new();
    GameState plays[ROLL_PLAYS_MAX];
    float values[ROLL_PLAYS_MAX];
    for (int pass = 0; pass < 3; pass++) {
        const Net *net = n[pass > 0];
        int ply = pass == 2 ? 0 : 1;
        Search *s = search_new(net);
        judge_use(j, net, NULL, ply);
        if (pass == 0)
            for (int i = 0; i < CHOICES; i++)
                judge_add(j, &made[i]);
        CHECK(judge_count(j) == CHOICES);
        CHECK(judge_wait(j, -1, NULL) == JUDGE_DONE);
        for (int i = 0; i < CHOICES; i++) {
            const Choice *c = judge_choice(j, i);
            float nd, dt;
            CHECK(c->loss >= 0);
            if (c->kind != CHOICE_PLAY) {
                search_cube(s, &c->g.state, ply, &nd, &dt);
                double loss = c->kind == CHOICE_DOUBLE
                                  ? double_loss(nd, dt, c->yes)
                                  : take_loss(dt, c->yes);
                CHECK(c->nd == nd && c->dt == dt);
                CHECK(c->loss == (loss > 0 ? loss : 0));
                continue;
            }
            int count = search_rank(s, &c->g.state,
                                    roll_index(c->g.dice[0], c->g.dice[1]),
                                    plays, values);
            CHECK(c->count == count);
            int kept = ply > 0 ? search_filter(values, count, 8, 0.16) : count;
            float top;
            int best = search_best(s, plays, kept, ply, &top);
            float mine = -search_value(s, &c->play, ply);
            CHECK(c->loss == (top > mine ? (double)top - mine : 0));
            CHECK(mine > top || c->best == best);
            /* A play that was not searched is, once asked for. */
            judge_ask(j, i, count - 1);
            CHECK(judge_wait(j, -1, NULL) == JUDGE_DONE);
            CHECK(c->values[count - 1] ==
                  -search_value(s, &plays[count - 1], ply));
        }
        search_free(s);
    }
    CHECK(double_loss(0.5f, 1.4f, true) == -0.5);
    CHECK(double_loss(0.5f, 0.75f, false) == 0.25);
    CHECK(take_loss(1.5f, true) == 0.5 && take_loss(0.5f, false) == 0.5);

    /* A wait ends at a stop or its time, and a deep search is dropped. */
    StopFlag halt = 1;
    judge_use(j, n[0], NULL, SEARCH_MAX_PLY);
    CHECK(judge_wait(j, -1, &halt) == JUDGE_STOPPED);
    CHECK(judge_wait(j, 0, NULL) == JUDGE_LATE);
    time_t before = time(NULL);
    judge_clear(j);
    CHECK(time(NULL) - before < 10);
    CHECK(judge_count(j) == 0 && judge_wait(j, -1, NULL) == JUDGE_DONE);
    judge_free(j);
    net_free(n[0]);
    net_free(n[1]);
}

/* Runs a command of the table's, which must not be refused. */
static void tell(Table *t, const char *line) {
    char copy[128], *words[8], *save = NULL;
    int n = 0;
    snprintf(copy, sizeof copy, "%s", line);
    for (char *w = strtok_r(copy, " ", &save); w != NULL;
         w = strtok_r(NULL, " ", &save))
        words[n++] = w;
    CHECK(table_command(t, words, n) == NULL);
}

/* A question of the quiz is the table's board, marked as one for the
 * browser, and is gone when the net it was judged by goes. */
static void test_quiz_board(void) {
    NetShape shape = {1, {32}, {ACT_RELU}, ENC_TESAURO};
    Net *n = net_new(25, CUBELESS, &shape);
    FILE *f = tmpfile();
    Table *t = table_new(f, false, NULL, "you");
    Rules rules;
    char json[2048], prompt[64];
    tell(t, "set player both human");
    tell(t, "set quiz 0.001");
    table_use_net(t, n);
    table_new_game(t, CUBELESS, true);
    /* Two plays of one roll: at most one is the best. */
    static const char *const PLAYS[] = {"6/5 6/2", "24/20 6/5"};
    for (int i = 0; i < 2; i++) {
        tell(t, "set turn 1");
        tell(t, "set board 4HPwATDgc/ABMA");
        tell(t, "set dice 4 1");
        tell(t, PLAYS[i]);
    }
    tell(t, "resign");
    tell(t, "accept");
    /* The next game waits. */
    CHECK(!table_game_rules(t, &rules));
    table_json(t, NULL, false, json, sizeof json);
    CHECK(strstr(json, "\"game\":false") != NULL);
    CHECK(strstr(json, "\"quiz\"") == NULL);
    /* The list is offered before it is asked, without the best. */
    char list[4096];
    CHECK(table_quiz_json(t, list, sizeof list) < (int)sizeof list);
    static const char HEAD[] =
        "{\"asking\":0,\"threshold\":0.001,\"questions\":[{\"kind\":"
        "\"play\",\"turn\":1,\"phase\":\"rolled\",\"acting\":1,"
        "\"checkers\":[0,-2,0,0,0,0,5,";
    CHECK(strncmp(list, HEAD, strlen(HEAD)) == 0);
    CHECK(strstr(list, "\"dice\":[4,1]") != NULL);
    CHECK(strstr(list, "\"answer\":\"open\",\"misses\":0}") != NULL);
    CHECK(strstr(list, "\"best\"") == NULL);
    /* A size too small is told the length it needs, as snprintf. */
    char tiny[8];
    CHECK(table_quiz_json(t, tiny, sizeof tiny) == (int)strlen(list));
    tell(t, "quiz");
    CHECK(table_quiz_json(t, list, sizeof list) < (int)sizeof list);
    CHECK(strncmp(list, "{\"asking\":1,", 12) == 0);
    /* A give up shows the best, and the list stays after the quiz. */
    tell(t, "give up");
    CHECK(table_quiz_json(t, list, sizeof list) < (int)sizeof list);
    CHECK(strstr(list, "\"answer\":\"given up\",\"misses\":0,"
                       "\"best\":\"") != NULL);
    table_prompt(t, prompt, sizeof prompt);
    if (strncmp(prompt, "(quiz ", 6) == 0)
        tell(t, "end quiz");
    table_quiz_json(t, list, sizeof list);
    CHECK(strncmp(list, "{\"asking\":0,", 12) == 0);
    CHECK(strstr(list, "\"given up\"") != NULL);
    tell(t, "quiz");
    CHECK(!table_game_rules(t, &rules));
    table_prompt(t, prompt, sizeof prompt);
    CHECK(strncmp(prompt, "(quiz 1/", 8) == 0);
    table_json(t, NULL, false, json, sizeof json);
    CHECK(strstr(json, "\"id\":\"4HPwATDgc/ABMA\"") != NULL);
    CHECK(strstr(json, "\"dice\":[4,1]") != NULL);
    CHECK(strstr(json, "\"quiz\":{\"question\":\"Error 1 of ") != NULL);
    table_use_net(t, NULL);
    table_prompt(t, prompt, sizeof prompt);
    CHECK(strcmp(prompt, "(No game) ") == 0);
    table_json(t, NULL, false, json, sizeof json);
    CHECK(strstr(json, "\"quiz\"") == NULL);
    table_quiz_json(t, list, sizeof list);
    CHECK(strcmp(list, "null") == 0);
    table_free(t);
    net_free(n);
    fclose(f);
}

/* ---- the sampler ---- */

typedef struct {
    char *file, *games;
    size_t file_len, games_len;
    BenchHeader h;
} SampleOut;

static bool sample_to(const SampleSettings *set, const Net *n, SampleOut *o) {
    memset(o, 0, sizeof *o);
    strcpy(o->h.net_file, "test.net");
    o->h.net_hash = 1;
    o->h.rules = n->rules;
    o->h.shape = n->shape;
    FILE *f = open_memstream(&o->file, &o->file_len);
    FILE *g = open_memstream(&o->games, &o->games_len);
    char err[256];
    bool ok = sample_run(set, &o->h, f, g, err, sizeof err);
    fclose(f);
    fclose(g);
    return ok;
}

static void sample_out_free(SampleOut *o) {
    free(o->file);
    free(o->games);
}

/* The records: the lines after "end". */
static const char *sample_records(const char *file) {
    const char *at = strstr(file, "\nend\n");
    return at ? at + 5 : "";
}

/* A record's line split into its key ("m <id> <cube> <dice>" or
 * "c <id> <cube>"), its weight and the rest. */
static void sample_split(const char *line, char *key, long *weight,
                         const char **rest) {
    int fields = line[0] == 'm' ? 4 : 3;
    const char *p = line;
    for (int i = 0; i < fields; i++)
        p = strchr(p, ' ') + 1;
    size_t len = (size_t)(p - line - 1);
    memcpy(key, line, len);
    key[len] = '\0';
    *weight = strtol(p, (char **)&p, 10);
    *rest = p;
}

/* Every record of small is in big, with its candidates a prefix of big's
 * and, when same_games, the same weight; when ordered, small's records are
 * also the first of big's, in order. */
static void sample_subset(const char *small, const char *big, bool same_games,
                          bool ordered) {
    char *bigs = strdup(sample_records(big));
    int nbig = 0;
    char *lines[20000];
    for (char *l = strtok(bigs, "\n"); l != NULL && nbig < 20000;
         l = strtok(NULL, "\n"))
        lines[nbig++] = l;
    char *smalls = strdup(sample_records(small));
    int i = 0, missing = 0, bad = 0;
    for (char *l = strtok(smalls, "\n"); l != NULL; l = strtok(NULL, "\n")) {
        char key[64], bkey[64];
        long w, bw;
        const char *rest, *brest;
        sample_split(l, key, &w, &rest);
        int j = ordered ? i : 0;
        for (; j < nbig; j++) {
            sample_split(lines[j], bkey, &bw, &brest);
            if (strcmp(key, bkey) == 0)
                break;
            if (ordered)
                j = nbig;
        }
        if (j >= nbig) {
            missing++;
        } else {
            /* rest is " <legal> <cand>..." or " <action>". */
            if (strncmp(rest, brest, strlen(rest)) != 0 ||
                (brest[strlen(rest)] != '\0' && brest[strlen(rest)] != ' '))
                bad++;
            if (same_games ? bw != w : bw < w)
                bad++;
        }
        i++;
    }
    CHECK(missing == 0 && bad == 0);
    free(bigs);
    free(smalls);
}

static void test_sample(void) {
    NetShape shape = {1, {32}, {ACT_RELU}, ENC_TESAURO};
    for (int k = 0; k < 2; k++) {
        Rules rules = k == 0 ? CUBELESS : JACOBY;
        Net *n = net_new(23 + (uint64_t)k, rules, &shape);
        SampleSettings set = {.net = n, .ply = 0, .play_candidates = 8,
                              .play_delta = 0.16, .candidates = 3,
                              .delta = 0.05, .cube_delta = 0.1, .seed = 3,
                              .games = 6, .threads = 1};
        SampleOut a, b, c, d;
        CHECK(sample_to(&set, n, &a));

        /* The file reads back, and its provenance agrees with it. */
        char err[256] = "";
        BenchHeader back;
        CHECK(bench_parse(a.file, &back, err, NULL, 0));
        if (err[0])
            printf("  %s\n", err);
        CHECK(back.games == 6 && back.records > 0 && back.ply == 0);
        CHECK(rules == JACOBY ? back.cube_met > 0 : back.cube_met == 0);
        long lines = 0, last_game = 0, top = -1;
        bool in_order = true;
        for (const char *p = a.games; *p; p = strchr(p, '\n') + 1) {
            long rec = strtol(p, (char **)&p, 10), game = strtol(p, NULL, 10);
            in_order = in_order && game >= last_game && rec <= top + 1;
            if (rec > top)
                top = rec;
            last_game = game;
            lines++;
        }
        CHECK(in_order && top + 1 == back.records &&
              lines == back.cube_kept + back.move_kept);
        bench_header_free(&back);

        /* The thread count changes nothing. */
        set.threads = 3;
        CHECK(sample_to(&set, n, &b));
        CHECK(strcmp(a.file, b.file) == 0 && strcmp(a.games, b.games) == 0);

        /* More games: the same games and more, so a superset, in order. */
        set.games = 9;
        CHECK(sample_to(&set, n, &c));
        sample_subset(a.file, c.file, false, true);
        CHECK(strncmp(a.games, c.games, a.games_len) == 0);

        /* Wider recording filters: the same games, so the same plies, and a
         * superset with the same weights. */
        set.games = 6;
        set.candidates = 6;
        set.delta = 0.2;
        set.cube_delta = 0.3;
        CHECK(sample_to(&set, n, &d));
        sample_subset(a.file, d.file, true, false);
        CHECK(d.h.plies == a.h.plies && d.h.move_met == a.h.move_met &&
              d.h.cube_met == a.h.cube_met);
        CHECK(d.h.move_kept >= a.h.move_kept && d.h.records > a.h.records);
        if (rules == JACOBY)
            CHECK(d.h.cube_kept >= a.h.cube_kept);

        sample_out_free(&a);
        sample_out_free(&b);
        sample_out_free(&c);
        sample_out_free(&d);

        /* At 1-ply too, the thread count changes nothing. */
        set.ply = 1;
        set.games = 2;
        set.threads = 1;
        CHECK(sample_to(&set, n, &a));
        set.threads = 2;
        CHECK(sample_to(&set, n, &b));
        CHECK(strcmp(a.file, b.file) == 0);
        sample_out_free(&a);
        sample_out_free(&b);

        /* Until D records: the file a run of the games it took writes,
         * however many threads, and at least D records; asked for more
         * than the games give, refused. */
        set.ply = 0;
        set.games = 2;
        set.threads = 1;
        CHECK(sample_to(&set, n, &a));
        long want = a.h.records + 1; /* so it takes at least 3 games */
        sample_out_free(&a);
        set.games = 40;
        set.decisions = want;
        set.threads = 3;
        CHECK(sample_to(&set, n, &a));
        CHECK(a.h.records >= want && a.h.games >= 3 && a.h.games < 40);
        long took = a.h.games;
        set.threads = 1;
        CHECK(sample_to(&set, n, &b));
        CHECK(strcmp(a.file, b.file) == 0 && strcmp(a.games, b.games) == 0);
        sample_out_free(&b);
        set.decisions = 0;
        set.games = took;
        CHECK(sample_to(&set, n, &b));
        CHECK(strcmp(a.file, b.file) == 0 && strcmp(a.games, b.games) == 0);
        /* One game fewer has fewer than D. */
        sample_out_free(&b);
        set.games = took - 1;
        CHECK(sample_to(&set, n, &b));
        CHECK(b.h.records < want);
        sample_out_free(&a);
        sample_out_free(&b);
        set.games = 2;
        set.decisions = 100000;
        char e2[256];
        BenchHeader hh = {0};
        hh.rules = n->rules;
        hh.shape = n->shape;
        FILE *f1 = fopen("/dev/null", "w"), *f2 = fopen("/dev/null", "w");
        CHECK(!sample_run(&set, &hh, f1, f2, e2, sizeof e2));
        CHECK(strstr(e2, "2 games kept only") != NULL);
        fclose(f1);
        fclose(f2);
        set.decisions = 0;
        set.ply = 1;

        /* Nothing kept is refused, not written as an empty file. */
        set.delta = 0;
        set.cube_delta = 0;
        CHECK(!sample_to(&set, n, &a) && a.file_len == 0);
        sample_out_free(&a);
        net_free(n);
    }
}

/* ---- rollouts ---- */

static Net *rollout_net(Rules rules, uint64_t seed) {
    NetShape shape = {1, {16}, {ACT_RELU}, ENC_TESAURO};
    return net_new(seed, rules, &shape);
}

static double sum_of(const double *x, long n) {
    double s = 0;
    for (long i = 0; i < n; i++)
        s += x[i];
    return s;
}

static void test_rollout_exact(void) {
    /* The two-checker race of test_search_exact: the mover bears off with
     * 27 rolls in 36, and if they miss the opponent does. The stratified
     * first roll decides every game, so the means are exact: ND 0.5, and
     * DT 1, since a miss after the double meets a redouble and a drop. */
    double *res = malloc(2 * BENCH_BLOCK * sizeof *res);
    for (int k = 0; k < 4; k++) {
        Rules rules = (Rules[]){DMP, CUBELESS, CUBEFUL, JACOBY}[k];
        Net *n = rollout_net(rules, 31);
        for (int vr = 0; vr < 2; vr++) {
            RolloutSettings set = {.net = n, .games = BENCH_BLOCK, .vr = vr,
                                   .seed = 5, .threads = 2};
            Rollout *r = rollout_new(&set);
            GameState t = STATE([6] = 1, [24] = -1);
            t.can_double = false;
            /* Exact without variance reduction; with it, the luck terms
             * cancel up to the net's float rounding. */
            double tol = vr ? 1e-6 : 1e-12;
            rollout_alternative(r, &t, true, 7, res);
            CHECK(fabs(sum_of(res, BENCH_BLOCK) / BENCH_BLOCK - 0.5) < tol);
            if (!vr)
                for (long g = 0; g < BENCH_BLOCK; g++)
                    CHECK(res[g] == 1 || res[g] == -1);
            if (rules_has_cube(rules)) {
                t.can_double = true;
                GameState dt = state_double(&t);
                rollout_alternative(r, &dt, true, 7, res);
                CHECK(fabs(sum_of(res, BENCH_BLOCK) / BENCH_BLOCK - 1) < tol);
            }
            /* A game already over is worth its points, every time. */
            GameState over = STATE([1] = 1);
            rollout_alternative(r, &over, false, 7, res);
            for (long g = 0; g < BENCH_BLOCK; g++)
                CHECK(res[g] == 1);
            rollout_free(r);
        }
        net_free(n);
    }
    free(res);
}

/* A contact position some plies into a game. */
static GameState rollout_position(uint64_t seed) {
    Rng r = rng_seed(seed);
    GameState t = state_start(P1);
    for (int i = 0; i < 4; i++) {
        expand(&t, e);
        int roll = (int)rng_below(&r, ROLLS);
        t = *roll_state(e, roll, (int)rng_below(&r, (uint32_t)roll_plays(e, roll)));
    }
    return t;
}

static void test_rollout_truncated_search(void) {
    /* Under rules without a cube, a rollout truncated at 2 plies throws
     * every two-roll sequence once a block, so its mean is the 2-ply
     * search's value, up to rounding, with variance reduction or without. */
    double *res = malloc(BENCH_BLOCK * sizeof *res);
    for (int k = 0; k < 2; k++) {
        Rules rules = k == 0 ? DMP : CUBELESS;
        Net *n = rollout_net(rules, 37);
        Search *s = search_new(n);
        GameState x = rollout_position(41);
        float want = -search_value(s, &x, 2);
        for (int vr = 0; vr < 2; vr++) {
            RolloutSettings set = {.net = n, .games = BENCH_BLOCK,
                                   .truncate = 2, .vr = vr, .seed = 9,
                                   .threads = 3};
            Rollout *r = rollout_new(&set);
            rollout_alternative(r, &x, false, 11, res);
            CHECK(fabs(sum_of(res, BENCH_BLOCK) / BENCH_BLOCK - want) < 1e-5);
            rollout_free(r);
        }
        search_free(s);
        net_free(n);
    }
    free(res);
}

static void test_rollout_invariants(void) {
    Net *n = rollout_net(JACOBY, 43);
    GameState x = rollout_position(47);
    x.can_double = false;
    double *a = malloc(2 * BENCH_BLOCK * sizeof *a);
    double *b = malloc(2 * BENCH_BLOCK * sizeof *b);

    /* The thread count changes nothing, and a longer rollout's first games
     * are the shorter one's. */
    RolloutSettings set = {.net = n, .games = BENCH_BLOCK, .truncate = 6,
                           .vr = true, .seed = 3, .threads = 1};
    Rollout *r1 = rollout_new(&set);
    rollout_alternative(r1, &x, false, 99, a);
    set.threads = 4;
    set.games = 2 * BENCH_BLOCK;
    Rollout *r4 = rollout_new(&set);
    rollout_alternative(r4, &x, false, 99, b);
    CHECK(memcmp(a, b, BENCH_BLOCK * sizeof *a) == 0);
    /* The seed and the key change the dice past the stratified rolls. */
    rollout_alternative(r4, &x, false, 98, b);
    CHECK(memcmp(a, b, BENCH_BLOCK * sizeof *a) != 0);
    rollout_free(r1);
    rollout_free(r4);

    /* With variance reduction and without, the same value within the
     * errors; and less noise with it, for this net at least. */
    double mean[2], se[2];
    for (int vr = 0; vr < 2; vr++) {
        set = (RolloutSettings){.net = n, .games = BENCH_BLOCK, .truncate = 6,
                                .vr = vr, .seed = 3, .threads = 4};
        Rollout *r = rollout_new(&set);
        rollout_alternative(r, &x, false, 99, a);
        double m = sum_of(a, BENCH_BLOCK) / BENCH_BLOCK, sq = 0;
        for (long g = 0; g < BENCH_BLOCK; g++)
            sq += (a[g] - m) * (a[g] - m);
        mean[vr] = m;
        se[vr] = sqrt(sq / (BENCH_BLOCK - 1) / BENCH_BLOCK);
        rollout_free(r);
    }
    CHECK(fabs(mean[0] - mean[1]) < 4 * sqrt(se[0] * se[0] + se[1] * se[1]));
    CHECK(se[1] < se[0]);

    /* A record: the candidates reordered best first, then by loss; each
     * candidate's equity does not depend on the others. */
    BenchRecord *rec = bench_record_new(), *two = bench_record_new();
    GameState s = rollout_position(53);
    s.cube_turns = 0;
    s.can_double = false;
    int roll = roll_index(5, 3);
    GameState plays[ROLL_PLAYS_MAX];
    float values[ROLL_PLAYS_MAX];
    Search *search = search_new(n);
    int count = search_rank(search, &s, roll, plays, values);
    CHECK(count >= 3);
    rec->type = two->type = BENCH_MOVE;
    rec->state = two->state = s;
    rec->dice[0] = two->dice[0] = 5;
    rec->dice[1] = two->dice[1] = 3;
    rec->weight = two->weight = 1;
    rec->legal = two->legal = count;
    rec->ncand = 3;
    two->ncand = 2;
    for (int i = 0; i < 3; i++)
        rec->cand[i] = plays[i];
    two->cand[0] = plays[2];
    two->cand[1] = plays[0];
    set = (RolloutSettings){.net = n, .games = BENCH_BLOCK, .truncate = 4,
                            .vr = true, .seed = 3, .threads = 3};
    Rollout *r = rollout_new(&set);
    rollout_record(r, rec);
    rollout_record(r, two);
    CHECK(rec->rolled && rec->ncand == 3);
    CHECK(rec->value[1] >= 0 && rec->value[2] >= rec->value[1]);
    double eq[3];
    for (int i = 0; i < 3; i++)
        eq[i] = i == 0 ? rec->value[0] : rec->value[0] - rec->value[i];
    for (int i = 0; i < 2; i++) {
        double e2 = i == 0 ? two->value[0] : two->value[0] - two->value[i];
        int j = 0;
        while (j < 3 && !state_equal(&rec->cand[j], &two->cand[i]))
            j++;
        CHECK(j < 3 && fabs(eq[j] - e2) < 1e-12);
    }
    /* A cube decision: ND and DT, and the paired error of DT - ND. */
    BenchRecord *cube = bench_record_new();
    cube->type = BENCH_CUBE;
    cube->state = s;
    cube->state.cube = CUBE_CENTERED;
    cube->state.can_double = true;
    cube->weight = 1;
    rollout_record(r, cube);
    CHECK(cube->rolled && cube->nd_se > 0 && cube->dt_se > 0 &&
          cube->diff_se > 0);
    rollout_free(r);
    search_free(search);
    bench_record_free(rec);
    bench_record_free(two);
    bench_record_free(cube);
    free(a);
    free(b);
    net_free(n);
}

/* A whole file: rollout_file of a sample written by sample_run, sharded,
 * resumed and refused. */
static char *slurp(const char *path) {
    FILE *f = fopen(path, "r");
    if (f == NULL)
        return strdup("");
    char *buf = NULL;
    size_t cap = 0, len = 0;
    int c;
    while ((c = fgetc(f)) != EOF) {
        if (len + 2 > cap) {
            cap = cap ? 2 * cap : 4096;
            buf = realloc(buf, cap);
        }
        buf[len++] = (char)c;
    }
    fclose(f);
    if (buf == NULL)
        return strdup("");
    buf[len] = '\0';
    return buf;
}

static void spit(const char *path, const char *text) {
    FILE *f = fopen(path, "w");
    fputs(text, f);
    fclose(f);
}

static void test_rollout_file(void) {
    /* A unique name from mkstemp, made a directory: mkdtemp is not POSIX
     * 2008 everywhere. */
    char dir[] = "/tmp/fern-rollout-XXXXXX";
    int fd = mkstemp(dir);
    CHECK(fd >= 0);
    close(fd);
    remove(dir);
    CHECK(mkdir(dir, 0700) == 0);
    char net_path[256], sample[256], out[256], s0[256], s1[256];
    snprintf(net_path, sizeof net_path, "%s/n.net", dir);
    snprintf(sample, sizeof sample, "%s/s.bm", dir);
    snprintf(out, sizeof out, "%s/b.bm", dir);
    snprintf(s0, sizeof s0, "%s/b0.bm", dir);
    snprintf(s1, sizeof s1, "%s/b1.bm", dir);

    /* Cubeless, for speed: the cube's records are tested above. Every
     * record is rolled out about three times below, so the filter is
     * tight: a game's 112 decisions within 0.08 of the best come down to
     * 9 within 0.001, of two candidates each. */
    Net *n = rollout_net(CUBELESS, 59);
    CHECK(net_save(n, net_path, 7));
    uint64_t hash;
    CHECK(bench_file_hash(net_path, &hash));
    SampleSettings ss = {.net = n, .ply = 0, .play_candidates = 8,
                         .play_delta = 0.16, .candidates = 2, .delta = 0.001,
                         .cube_delta = 0.1, .seed = 2, .games = 1,
                         .threads = 1};
    BenchHeader h = {0};
    snprintf(h.net_file, sizeof h.net_file, "%s", net_path);
    h.net_hash = hash;
    h.net_games = 7;
    h.rules = n->rules;
    h.shape = n->shape;
    FILE *f = fopen(sample, "w"), *g = fopen("/dev/null", "w");
    char err[1400] = "";
    CHECK(sample_run(&ss, &h, f, g, err, sizeof err));
    fclose(f);
    fclose(g);
    /* Enough records to shard unevenly and to cut one off part way. */
    CHECK(h.records >= 5);

    RolloutSettings set = {.net = n, .games = BENCH_BLOCK, .truncate = 3,
                           .vr = true, .seed = 4, .threads = 4,
                           .quiet = true};
    CHECK(rollout_file(&set, hash, sample, out, 0, 0, err, sizeof err));
    if (err[0])
        printf("  %s\n", err);
    char *whole = slurp(out);
    BenchHeader back;
    CHECK(bench_parse(whole, &back, err, NULL, 0));
    CHECK(back.rolled && back.records == h.records && back.truncate == 3 &&
          back.shards == 0);
    bench_header_free(&back);

    /* Shards: each holds every other record, the same lines. */
    CHECK(rollout_file(&set, hash, sample, s0, 0, 2, err, sizeof err));
    CHECK(rollout_file(&set, hash, sample, s1, 1, 2, err, sizeof err));
    char *a = slurp(s0), *b = slurp(s1);
    CHECK(bench_parse(a, &back, err, NULL, 0));
    bench_header_free(&back);
    const char *rw = strstr(whole, "\nend\n") + 5;
    const char *ra = strstr(a, "\nend\n") + 5, *rb = strstr(b, "\nend\n") + 5;
    for (long i = 0; *rw; i++) {
        const char **from = i % 2 == 0 ? &ra : &rb;
        size_t len = strcspn(rw, "\n") + 1;
        CHECK(strncmp(rw, *from, len) == 0);
        rw += len;
        *from += strcspn(*from, "\n") + 1;
    }
    CHECK(*ra == '\0' && *rb == '\0');
    free(a);
    free(b);

    /* Merged, in either order, the shards are the whole file. */
    char merged[256];
    snprintf(merged, sizeof merged, "%s/m.bm", dir);
    char *pair[] = {s1, s0};
    CHECK(rollout_merge(merged, sample, pair, 2, err, sizeof err));
    char *m = slurp(merged);
    CHECK(strcmp(m, whole) == 0);
    free(m);
    /* A shard missing, repeated or of another sample is refused. */
    char *one[] = {s0}, *twice[] = {s0, s0}, *wrong[] = {s0, out};
    CHECK(!rollout_merge(merged, sample, one, 1, err, sizeof err) &&
          strstr(err, "is a shard of 2, but 1 were given") != NULL);
    CHECK(!rollout_merge(merged, sample, twice, 2, err, sizeof err) &&
          strstr(err, "are both shard 0/2") != NULL);
    CHECK(!rollout_merge(merged, sample, wrong, 2, err, sizeof err) &&
          strstr(err, "is not a shard of a benchmark") != NULL);
    /* An unfinished shard is refused, and nothing is written. */
    char *half = slurp(s1);
    *strchr(strstr(half, "\nend\n") + 5, '\n') = '\0';
    char cut1[256];
    snprintf(cut1, sizeof cut1, "%s/cut1.bm", dir);
    spit(cut1, strcat(half, "\n"));
    free(half);
    remove(merged);
    char *unfinished[] = {s0, cut1};
    CHECK(!rollout_merge(merged, sample, unfinished, 2, err, sizeof err) &&
          strstr(err, "is unfinished") != NULL);
    struct stat st;
    CHECK(stat(merged, &st) != 0);
    remove(cut1);

    /* Resuming: a file cut off after its first record and part of the
     * second is completed into the whole file. */
    char *cut = strdup(whole);
    char *rec2 = strchr(strstr(cut, "\nend\n") + 5, '\n') + 1;
    rec2[10] = '\0';
    spit(out, cut);
    free(cut);
    CHECK(rollout_file(&set, hash, sample, out, 0, 0, err, sizeof err));
    char *again = slurp(out);
    CHECK(strcmp(again, whole) == 0);
    free(again);
    /* Run again on a finished file, it changes nothing. */
    CHECK(rollout_file(&set, hash, sample, out, 0, 0, err, sizeof err));
    again = slurp(out);
    CHECK(strcmp(again, whole) == 0);
    free(again);

    /* A complete corrupt record is not a completed rollout, even when its
     * identifying prefix is untouched. Failed resume leaves it untouched. */
    char *bad = strdup(whole);
    char *payload = strstr(bad, "\nend\n") + 5;
    for (int i = 0; i < 5; i++)
        payload = strchr(payload, ' ') + 1;
    *payload = 'B';
    spit(out, bad);
    CHECK(!rollout_file(&set, hash, sample, out, 0, 0, err, sizeof err));
    again = slurp(out);
    CHECK(strcmp(again, bad) == 0);
    free(again);
    free(bad);
    spit(out, whole);

    /* A different but legal alternative is also corruption: parsing the
     * completed record is not enough without comparing its candidate set. */
    f = fopen(out, "r");
    BenchReader rd;
    bench_reader_init(&rd, f);
    CHECK(bench_read_header(&rd, &back, err, sizeof err));
    BenchRecord *record = bench_record_new();
    bad = strdup(whole);
    char *line = strstr(bad, "\nend\n") + 5;
    bool changed = false;
    while (!changed && bench_read_record(&rd, &back, record,
                                         err, sizeof err) > 0) {
        int roll = roll_index(record->dice[0], record->dice[1]);
        expand_roll(&record->state, roll, e);
        for (int i = 0; i < roll_plays(e, roll) && !changed; i++) {
            const GameState *alternative = roll_state(e, roll, i);
            int j = 0;
            while (j < record->ncand &&
                   !state_equal(alternative, &record->cand[j]))
                j++;
            if (j < record->ncand)
                continue;
            char id[STATE_ID_LEN + 1];
            state_to_id(alternative, id);
            payload = line;
            for (int k = 0; k < 6; k++)
                payload = strchr(payload, ' ') + 1;
            memcpy(payload, id, STATE_ID_LEN);
            changed = true;
        }
        line = strchr(line, '\n') + 1;
    }
    CHECK(changed);
    bench_record_free(record);
    bench_reader_free(&rd);
    bench_header_free(&back);
    fclose(f);
    CHECK(bench_parse(bad, &back, err, NULL, 0));
    bench_header_free(&back);
    spit(out, bad);
    CHECK(!rollout_file(&set, hash, sample, out, 0, 0, err, sizeof err));
    CHECK(strstr(err, "not the sample's") != NULL);
    free(bad);
    spit(out, whole);

    /* Another setting, net or file is refused, and leaves the file. */
    set.truncate = 4;
    CHECK(!rollout_file(&set, hash, sample, out, 0, 0, err, sizeof err));
    CHECK(strstr(err, "exists with another header") != NULL);
    set.truncate = 3;
    /* Stopped before a record, it says so and leaves what it had. */
    remove(s0);
    StopFlag stop = 1;
    set.stop = &stop;
    CHECK(!rollout_file(&set, hash, sample, s0, 0, 0, err, sizeof err));
    CHECK(strstr(err, "stopped after 0 of") != NULL);
    set.stop = NULL;
    CHECK(!rollout_file(&set, hash + 1, sample, out, 0, 0, err, sizeof err));
    CHECK(strstr(err, "the loaded net is not the sample's") != NULL);
    CHECK(!rollout_file(&set, hash, out, s0, 0, 0, err, sizeof err));
    CHECK(strstr(err, "is a benchmark, not a sample file") != NULL);
    again = slurp(out);
    CHECK(strcmp(again, whole) == 0);
    free(again);

    free(whole);
    remove(net_path);
    remove(sample);
    remove(out);
    remove(s0);
    remove(s1);
    rmdir(dir);
    net_free(n);
}

/* ---- the scorer ---- */

static void test_score(void) {
    char dir[] = "/tmp/fern-score-XXXXXX";
    int fd = mkstemp(dir);
    CHECK(fd >= 0);
    close(fd);
    remove(dir);
    CHECK(mkdir(dir, 0700) == 0);
    char path[256], games[256], details[256];
    snprintf(path, sizeof path, "%s/b.bm", dir);
    snprintf(games, sizeof games, "%s/b.bm.games", dir);
    snprintf(details, sizeof details, "%s/d.txt", dir);

    NetShape shape = {1, {16}, {ACT_RELU}, ENC_TESAURO};
    Net *n = net_new(61, CUBEFUL, &shape);
    Search *s = search_new(n);

    /* Three move decisions from the opening, the engine's 0-ply pick known:
     * picked as the record's best (loss 0), as its third candidate (loss
     * 0.05), and not among them (charged the worst, 0.08, and a miss). */
    BenchRecord *m[3], *c[2];
    GameState plays[ROLL_PLAYS_MAX];
    float values[ROLL_PLAYS_MAX];
    int rolls[3][2] = {{3, 1}, {4, 2}, {6, 5}};
    for (int k = 0; k < 3; k++) {
        m[k] = bench_record_new();
        BenchRecord *r = m[k];
        r->type = BENCH_MOVE;
        r->state = state_start(P1);
        r->dice[0] = rolls[k][0];
        r->dice[1] = rolls[k][1];
        r->weight = k + 1;
        r->rolled = true;
        int roll = roll_index(rolls[k][0], rolls[k][1]);
        r->legal = search_rank(s, &r->state, roll, plays, values);
        CHECK(r->legal >= 4);
        r->ncand = 3;
        int order[3][3] = {{0, 1, 2}, {1, 2, 0}, {1, 2, 3}};
        for (int i = 0; i < 3; i++) {
            r->cand[i] = plays[order[k][i]];
            r->value[i] = i == 0 ? 0.1 : (i == 1 ? 0.02 : 0.05);
            r->se[i] = 0.001;
        }
        if (k == 2)
            r->value[2] = 0.08;
    }
    /* Two cube decisions, after 31 and 42, with rolled-out equities that
     * put the right action against the engine's own 0-ply choice. */
    for (int k = 0; k < 2; k++) {
        c[k] = bench_record_new();
        BenchRecord *r = c[k];
        r->type = BENCH_CUBE;
        GameState t = m[k]->cand[0];
        char id[STATE_ID_LEN + 1];
        state_to_id(&t, id);
        CHECK(state_from_id(id, &r->state));
        r->weight = 2;
        r->rolled = true;
        r->action = k == 0 ? BENCH_DT : BENCH_ND;
    }
    float nd0, dt0, nd1, dt1, v;
    search_cube(s, &c[0]->state, 0, &nd0, &dt0);
    search_cube(s, &c[1]->state, 0, &nd1, &dt1);
    bool doubles0 = cube_action(nd0, dt0, &v) != CUBE_HOLD;
    bool takes0 = dt0 < 1;
    bool doubles1 = cube_action(nd1, dt1, &v) != CUBE_HOLD;
    /* Record 0: the right action is double and drop (dt 1.2 > 1 > nd 0.6):
     * double loss 0.4 if the engine holds, else 0; take loss 0.2 if it
     * takes. Record 1: no double (nd 0.5, dt 0.4). */
    c[0]->nd = 0.6;
    c[0]->dt = 1.2;
    c[1]->nd = 0.5;
    c[1]->dt = 0.4;
    for (int k = 0; k < 2; k++)
        c[k]->nd_se = c[k]->dt_se = c[k]->diff_se = 0.01;
    double want_double0 = doubles0 ? 0 : 0.4;
    double want_take0 = takes0 ? 0.2 : 0;
    double want_double1 = doubles1 ? 0.5 - 0.4 : 0;

    BenchHeader h = bench_header(CUBEFUL);
    h.records = 5;
    h.move_met = 20;
    h.move_kept = 1 + 2 + 3;
    h.cube_met = 20;
    h.cube_kept = 4;
    h.games = 3;
    bench_roll(&h);
    BenchRecord *recs[] = {m[0], c[0], m[1], c[1], m[2]};
    char *text = bench_text(&h, recs, 5);
    spit(path, text);
    free(text);

    ScoreSettings set = {.net = n, .ply = 0,
                         .play_candidates = 8, .play_delta = 0.16,
                         .threads = 3};
    ScoreResult r;
    char err[1400] = "";
    FILE *d = fopen(details, "w");
    CHECK(score_file(&set, path, NULL, d, &r, err, sizeof err));
    fclose(d);
    if (err[0])
        printf("  %s\n", err);
    const ScoreKind *mv = &r.kind[SCORE_MOVE];
    CHECK(mv->decisions == 6 && mv->best == 1 && mv->misses == 3);
    CHECK(fabs(mv->loss - (2 * 0.05 + 3 * 0.08) / 6) < 1e-9);
    CHECK(!r.by_games && mv->units == 5);
    const ScoreKind *db = &r.kind[SCORE_DOUBLE], *tk = &r.kind[SCORE_TAKE];
    CHECK(db->decisions == 4 && tk->decisions == 2);
    CHECK(fabs(db->loss - (2 * want_double0 + 2 * want_double1) / 4) < 1e-6);
    CHECK(fabs(tk->loss - want_take0) < 1e-6);
    CHECK(tk->best == (takes0 ? 0 : 2));
    CHECK(r.kind[SCORE_ALL].decisions == 12);
    char *lines = slurp(details);
    CHECK(strstr(lines, "4 move ") != NULL && strstr(lines, "1 take ") != NULL);
    CHECK(strstr(lines, "3 take ") == NULL);
    free(lines);

    /* The thread count changes nothing. */
    ScoreResult r1;
    set.threads = 1;
    CHECK(score_file(&set, path, NULL, NULL, &r1, err, sizeof err));
    CHECK(memcmp(&r, &r1, sizeof r) == 0);

    /* With provenance, the errors resample games: records 0 and 1 met in
     * game 0, the rest in games 1 and 2. The means stay the same. */
    spit(games, "0 0\n1 0\n1 0\n2 1\n2 1\n3 1\n3 2\n4 1\n4 2\n4 2\n");
    CHECK(score_file(&set, path, games, NULL, &r1, err, sizeof err));
    if (err[0])
        printf("  %s\n", err);
    CHECK(r1.by_games && r1.kind[SCORE_MOVE].units == 3);
    CHECK(fabs(r1.kind[SCORE_MOVE].loss - mv->loss) < 1e-12);
    CHECK(r1.kind[SCORE_MOVE].se != mv->se);
    /* Provenance of another benchmark is refused. */
    spit(games, "0 0\n1 0\n");
    CHECK(!score_file(&set, path, games, NULL, &r1, err, sizeof err) &&
          strstr(err, "is not this benchmark's provenance") != NULL);
    spit(games, "0 9\n");
    CHECK(!score_file(&set, path, games, NULL, &r1, err, sizeof err) &&
          strstr(err, "is not of this benchmark") != NULL);

    /* Two engines decision by decision: the same net differs from itself
     * by exactly nothing; and against another net, a's mean less b's is
     * the difference of their means, with an error of its own. */
    {
        ScoreBench *bb = score_bench_load(path, NULL, err, sizeof err);
        CHECK(bb != NULL && score_bench_records(bb) == 5 &&
              score_bench_rules(bb) == CUBEFUL);
        set.net = n;
        set.threads = 2;
        ScoreRun *ra = score_bench_run(bb, &set, err, sizeof err);
        ScoreRun *ra2 = score_bench_run(bb, &set, err, sizeof err);
        Net *other = net_new(67, CUBEFUL, &shape);
        set.net = other;
        ScoreRun *rb = score_bench_run(bb, &set, err, sizeof err);
        set.net = n;
        CHECK(ra != NULL && ra2 != NULL && rb != NULL);
        ScoreResult sa, sb;
        score_run_result(bb, ra, &sa);
        score_run_result(bb, rb, &sb);
        CHECK(memcmp(&sa, &r, sizeof sa) == 0); /* as score_file */
        ScorePair same, pair;
        score_run_pair(bb, ra, ra2, 0, &same);
        CHECK(same.kind[SCORE_ALL].loss == 0 && same.kind[SCORE_ALL].se == 0 &&
              same.differ[SCORE_ALL] == 0);
        /* Where neither missed: records 0 and 2, weights 1 and 2, not
         * record 4's miss; and the miss's charge, 0.08 on 3 of 6. */
        CHECK(same.hits.decisions == 3 && same.hits.loss == 0);
        CHECK(fabs(same.hits_a - 2 * 0.05 / 3) < 1e-9 &&
              same.hits_a == same.hits_b);
        CHECK(fabs(same.charge_a - 3 * 0.08 / 6) < 1e-9 &&
              same.charge_a == same.charge_b);
        /* A cap below each hit's loss of 0.05 makes each count as the cap,
         * and leaves the misses' charge and the kinds alone. */
        ScorePair capped;
        score_run_pair(bb, ra, ra2, 0.01, &capped);
        CHECK(capped.cap == 0.01 && capped.hits.decisions == 3 &&
              capped.hits.loss == 0);
        CHECK(fabs(capped.hits_a - 2 * 0.01 / 3) < 1e-9 &&
              capped.hits_a == capped.hits_b);
        CHECK(capped.charge_a == same.charge_a &&
              memcmp(capped.kind, same.kind, sizeof same.kind) == 0);
        score_run_pair(bb, ra, rb, 0, &pair);
        for (int k = 0; k < SCORE_KINDS; k++)
            CHECK(fabs(pair.kind[k].loss -
                       (sa.kind[k].loss - sb.kind[k].loss)) < 1e-12);
        CHECK(pair.kind[SCORE_ALL].decisions == 12);
        score_run_free(ra);
        score_run_free(ra2);
        score_run_free(rb);
        net_free(other);
        /* Another rules' net is refused. */
        Net *wrong = net_new(61, DMP, &shape);
        set.net = wrong;
        CHECK(score_bench_run(bb, &set, err, sizeof err) == NULL);
        set.net = n;
        net_free(wrong);
        score_bench_free(bb);
    }

    /* A net of other rules is refused, and so is a sample file. */
    Net *dmp = net_new(61, DMP, &shape);
    set.net = dmp;
    CHECK(!score_file(&set, path, NULL, NULL, &r1, err, sizeof err) &&
          strstr(err, "trained under dmp, the benchmark is of cubeful") != NULL);
    net_free(dmp);

    for (int k = 0; k < 3; k++)
        bench_record_free(m[k]);
    for (int k = 0; k < 2; k++)
        bench_record_free(c[k]);
    search_free(s);
    net_free(n);
    remove(path);
    remove(games);
    remove(details);
    rmdir(dir);
}

/* ---- bearoff databases ---- */

static void test_bearoff_rank(void) {
    /* Ranks are a bijection onto 0..N-1, and the empty side is 0. */
    char err[256];
    Bearoff *b = bearoff_build(DMP, 4, 5, 1, err, sizeof err);
    CHECK(b != NULL && b->positions == 126); /* C(9, 5) */
    uint8_t *seen = calloc(126, 1);
    int8_t c[5];
    long n = 0;
    for (c[0] = 0; c[0] <= 4; c[0]++)
        for (c[1] = 0; c[0] + c[1] <= 4; c[1]++)
            for (c[2] = 0; c[0] + c[1] + c[2] <= 4; c[2]++)
                for (c[3] = 0; c[0] + c[1] + c[2] + c[3] <= 4; c[3]++)
                    for (c[4] = 0; c[0] + c[1] + c[2] + c[3] + c[4] <= 4;
                         c[4]++) {
                        uint64_t r = bearoff_rank(b, c);
                        CHECK(r < 126 && !seen[r]);
                        if (r < 126)
                            seen[r] = 1;
                        n++;
                    }
    CHECK(n == 126);
    int8_t zero[5] = {0};
    CHECK(bearoff_rank(b, zero) == 0);
    free(seen);
    /* Sides of fewer checkers come first: those of at most k checkers
     * are the ranks below C(k + P, P), for every k. */
    for (c[0] = 0; c[0] <= 4; c[0]++)
        for (c[1] = 0; c[0] + c[1] <= 4; c[1]++)
            for (c[2] = 0; c[0] + c[1] + c[2] <= 4; c[2]++) {
                int8_t d[5] = {c[0], c[1], c[2], 0, 0};
                int k = c[0] + c[1] + c[2];
                CHECK(bearoff_rank(b, d) < bearoff_positions(k, 5) &&
                      (k == 0 || bearoff_rank(b, d) >=
                                     bearoff_positions(k - 1, 5)));
            }
    bearoff_free(b);
    CHECK(bearoff_positions(15, 6) == 54264); /* gnubg's one-sided count */
    CHECK(bearoff_check(0, 6) != NULL && bearoff_check(16, 6) != NULL);
    CHECK(bearoff_check(3, 0) != NULL && bearoff_check(3, 13) != NULL);
    CHECK(bearoff_build(DMP, 3, 13, 1, err, sizeof err) == NULL &&
          strstr(err, "points") != NULL);
}

static void test_bearoff_cover(void) {
    /* The invariant: nothing on a bar or above P, at most C a side, and
     * the game not over. */
    char err[256];
    Bearoff *b = bearoff_build(CUBELESS, 3, 4, 2, err, sizeof err);
    float v;
    GameState s = STATE([1] = 2, [4] = 1, [24] = -3);
    CHECK(bearoff_index(b, &s) >= 0);
    s = STATE([1] = 2, [5] = 1, [24] = -3); /* above P */
    CHECK(!bearoff_value(b, &s, &v));
    s = STATE([1] = 2, [25] = 1, [24] = -3); /* on the bar */
    CHECK(!bearoff_value(b, &s, &v));
    s = STATE([1] = 2, [4] = 1, [20] = -3); /* the opponent above P */
    CHECK(!bearoff_value(b, &s, &v));
    s = STATE([1] = 2, [4] = 1, [24] = -2, [0] = -1); /* theirs on the bar */
    CHECK(!bearoff_value(b, &s, &v));
    s = STATE([1] = 3, [4] = 1, [24] = -3); /* more than C */
    CHECK(!bearoff_value(b, &s, &v));
    s = STATE([1] = 2, [4] = 1, [24] = -4);
    CHECK(!bearoff_value(b, &s, &v));
    s = STATE([1] = 2); /* over: the opponent is off */
    CHECK(!bearoff_value(b, &s, &v));
    CHECK(!bearoff_value(NULL, &s, &v));
    /* The start of the game, and a contact position, are not races. */
    s = state_start(P1);
    CHECK(!bearoff_value(b, &s, &v));
    /* The cube's place does not matter without the cube. */
    s = STATE([1] = 2, [4] = 1, [24] = -3);
    GameState o = s;
    o.cube = P2;
    o.turn = P1;
    CHECK(bearoff_index(b, &s) == bearoff_index(b, &o));
    bearoff_free(b);
}

/* The 1-ply backup of s from the database's own values and the rules'
 * scoring, through expand: what the solver should have stored. hold is
 * the player's equity if they do not double, as rules_points and
 * state_next see the successors. */
static double bearoff_backup(const Bearoff *b, const GameState *s,
                             Expansion *x) {
    expand(s, x);
    double sum = 0;
    for (int hi = 1; hi <= 6; hi++)
        for (int lo = 1; lo <= hi; lo++) {
            int roll = roll_index(hi, lo);
            double best = -1e9;
            for (int i = 0; i < roll_plays(x, roll); i++) {
                const GameState *t = roll_state(x, roll, i);
                int points = rules_points(b->rules, t);
                float v = 0;
                double value = points > 0 ? points
                               : bearoff_value(b, t, &v) ? -(double)v
                                                         : 1e9;
                if (value > best)
                    best = value;
            }
            sum += (hi == lo ? 1 : 2) * best;
        }
    return sum / 36;
}

/* A side's every position of at most c checkers on points 1..p, as counts,
 * into out; returns how many. */
static int bearoff_sides(int c, int p, int8_t (*out)[BEAROFF_POINTS_MAX]) {
    int n = 0;
    int8_t counts[BEAROFF_POINTS_MAX] = {0};
    for (;;) {
        memcpy(out[n++], counts, sizeof counts);
        /* The next composition, as an odometer with a running total. */
        int i = 0, total = 0;
        for (int j = 0; j < p; j++)
            total += counts[j];
        while (i < p && total == c) {
            total -= counts[i];
            counts[i++] = 0;
        }
        if (i == p)
            return n;
        counts[i]++;
    }
}

/* Checks every covered pair of a database against the 1-ply backup of its
 * own values through expand and rules_points, the generator's moves and
 * the game's scoring, which the solver uses neither of directly. A
 * position is covered with the turn either side's and the cube in each of
 * its places, before the roll and after. The positions form an acyclic
 * game, so a table that satisfies every backup is the one solution. Also
 * checks the invariant's edge: a checker one point past P, where P < 12,
 * or on the bar, is not covered. Returns the worst error. */
static double bearoff_verify(Rules rules, int c, int p, int threads,
                             long *pairs, bool *gammon_seen) {
    char err[256];
    Bearoff *b = bearoff_build(rules, c, p, threads, err, sizeof err);
    CHECK(b != NULL);
    if (b == NULL)
        return 1e9;
    int8_t (*side)[BEAROFF_POINTS_MAX] =
        malloc(b->positions * sizeof *side);
    int n = bearoff_sides(c, p, side);
    CHECK((uint64_t)n == b->positions);
    Expansion *x = expansion_new();
    double worst = 0;
    bool covered = true, edge = true, exact = true;
    *gammon_seen = false;
    *pairs = 0;
    int places = rules_has_cube(rules) ? 3 : 1;
    for (int i = 1; i < n; i++)
        for (int j = 1; j < n; j++) {
            GameState s = {.turn = (int8_t)((i + j) & 1)};
            for (int k = 0; k < p; k++) {
                s.checkers[k + 1] = side[i][k];
                s.checkers[BAR - 1 - k] = (int8_t)-side[j][k];
            }
            (*pairs)++;
            for (int place = 0; place < places; place++) {
                s.cube = (int8_t)(place == 0   ? CUBE_CENTERED
                                  : place == 1 ? s.turn
                                               : !s.turn);
                s.can_double = false;
                float v = 0;
                covered &= bearoff_value(b, &s, &v);
                double hold = bearoff_backup(b, &s, x);
                if (fabs(hold - v) > worst)
                    worst = fabs(hold - v);
                if (fabs(v) > 1.0001)
                    *gammon_seen = true;
                if (place == 2 || !rules_has_cube(rules))
                    continue;
                s.can_double = true;
                GameState dbl = state_double(&s);
                double owned = bearoff_backup(b, &dbl, x);
                float value, h = 0, o = 0;
                cube_action((float)hold, (float)(2 * owned), &value);
                covered &= bearoff_value(b, &s, &v);
                covered &= bearoff_cube_equities(b, &s, &h, &o);
                /* Lookup decides the cube from the stored values exactly
                 * as cube_action does, to the bit. */
                float decided;
                cube_action(h, 2 * o, &decided);
                exact &= decided == v;
                double d = fabs(value - v);
                d = fabs(h - hold) > d ? fabs(h - hold) : d;
                d = fabs(o - owned) > d ? fabs(o - owned) : d;
                if (d > worst)
                    worst = d;
            }
            /* One step past the invariant, for either side. */
            if (i == n - 1 || j == n - 1) {
                GameState t = s;
                t.checkers[BAR] = 1;
                edge &= bearoff_index(b, &t) < 0;
                t = s;
                t.checkers[OPP_BAR] = -1;
                edge &= bearoff_index(b, &t) < 0;
                if (p < BEAROFF_POINTS_MAX) {
                    t = s;
                    t.checkers[p + 1] = 1;
                    edge &= bearoff_index(b, &t) < 0;
                    t = s;
                    t.checkers[BAR - 1 - p] = -1;
                    edge &= bearoff_index(b, &t) < 0;
                }
            }
        }
    CHECK(covered && edge && exact);
    expansion_free(x);
    free(side);
    bearoff_free(b);
    return worst;
}

static void test_bearoff_bellman(void) {
    /* Each rules on databases that between them have gammons (15 checkers),
     * bear-offs over gaps (P of 6 or more), and P = 12, the most there may
     * be. FERN_BEAROFF_FULL=1 checks bigger ones too, which takes minutes. */
    static const int small[][2] = {{15, 2}, {4, 6}, {3, 8}, {2, 12},
                                   {1, 12}};
    static const int full[][2] = {{15, 3}, {15, 4}, {6, 6}, {5, 7}, {4, 9},
                                  {3, 12}, {8, 5}};
    const char *env = getenv("FERN_BEAROFF_FULL");
    bool all = env != NULL && strcmp(env, "1") == 0;
    int count = (int)(sizeof small / sizeof small[0]);
    for (int pass = 0; pass < (all ? 2 : 1); pass++) {
        const int (*sizes)[2] = pass == 0 ? small : full;
        if (pass == 1)
            count = (int)(sizeof full / sizeof full[0]);
        for (int z = 0; z < count; z++)
            for (int k = 0; k < 4; k++) {
                Rules rules = (Rules[]){DMP, CUBELESS, CUBEFUL, JACOBY}[k];
                int c = sizes[z][0], p = sizes[z][1];
                long pairs;
                bool gammon;
                double worst = bearoff_verify(rules, c, p, 4, &pairs,
                                              &gammon);
                CHECK(worst < 1e-5);
                /* Gammons are possible only with all 15 checkers, and
                 * count under every rules but dmp. */
                CHECK(gammon == (c == CHECKERS && rules != DMP));
                if (worst >= 1e-5 || all)
                    printf("  bearoff %s C=%d P=%d: %ld pairs, worst %g\n",
                           rules_name(rules), c, p, pairs, worst);
            }
    }
}

static void test_bearoff_known(void) {
    /* Values checked against gnubg 1.07's two-sided database by eval:
     * cubeless equity, then no double and double, take. Under dmp and
     * jacoby, gammons are impossible with 6 checkers, so they equal
     * cubeless and cubeful. */
    static const struct {
        const char *id;
        double cubeless, nd, dt;
    } known[] = {
        {"EAAAgAAAAAAAAA", +0.569, +0.500, +1.000},
        {"EAAAOBUAAAAAAA", -0.987, -1.000, -2.000},
        {"CgAAoDkAAAAAAA", -0.988, -1.000, -2.000},
        {"aQAAwAAAAAAAAA", +0.954, +0.954, +1.907},
        {"SAAAkAAAAAAAAA", +0.839, +0.839, +1.679},
        {"KgEAQNkAAAAAAA", -0.688, -0.905, -1.831},
        {"wwIAQCMAAAAAAA", +0.931, +0.970, +1.863},
        {"QgAAEAMAAAAAAA", -0.075, -0.081, -0.325},
    };
    char err[256];
    Bearoff *db[4];
    for (int k = 0; k < 4; k++)
        db[k] = bearoff_build((Rules)k, 6, 6, 4, err, sizeof err);
    for (size_t i = 0; i < sizeof known / sizeof known[0]; i++) {
        GameState s;
        CHECK(state_from_id(known[i].id, &s));
        float v, h, o;
        CHECK(bearoff_value(db[CUBELESS], &s, &v) &&
              fabs(v - known[i].cubeless) < 6e-4);
        CHECK(bearoff_value(db[DMP], &s, &v) &&
              fabs(v - known[i].cubeless) < 6e-4);
        for (int k = 0; k < 2; k++) {
            Bearoff *b = db[k == 0 ? CUBEFUL : JACOBY];
            CHECK(bearoff_cube_equities(b, &s, &h, &o));
            CHECK(fabs(h - known[i].nd) < 6e-4 &&
                  fabs(2 * o - known[i].dt) < 1.1e-3);
            float want = 2 * o < 1 ? 2 * o : 1;
            if (want < h)
                want = h;
            CHECK(bearoff_value(b, &s, &v) && v == want);
        }
    }
    for (int k = 0; k < 4; k++)
        bearoff_free(db[k]);
}

static void test_bearoff_prefix(void) {
    /* The database of k checkers is the start of the file of C, to the
     * bit, for every k, under each rules: a smaller database, built on
     * its own, is that start. */
    char err[256];
    for (int r = 0; r < 4; r++) {
        Bearoff *big = bearoff_build((Rules)r, 7, 5, 4, err, sizeof err);
        for (int k = 1; k <= 7; k++) {
            Bearoff *small = bearoff_build((Rules)r, k, 5, 2, err, sizeof err);
            CHECK(small != NULL &&
                  memcmp(small->values, big->values,
                         bearoff_floats(small) * sizeof(float)) == 0);
            /* So a position of k checkers a side has one index in both. */
            GameState s = {.cube = CUBE_CENTERED, .can_double = true};
            s.checkers[5] = (int8_t)k;
            s.checkers[BAR - 1] = (int8_t)-k;
            CHECK(bearoff_index(small, &s) == bearoff_index(big, &s) &&
                  bearoff_index(big, &s) >= 0);
            bearoff_free(small);
        }
        bearoff_free(big);
    }
}

static void test_bearoff_file(void) {
    /* Any thread count builds the same database, and a file maps back to
     * the same values and hash. A damaged file is refused. */
    char err[256], path[] = "/tmp/fern-bearoff-XXXXXX";
    int fd = mkstemp(path);
    CHECK(fd >= 0);
    close(fd);
    Bearoff *one = bearoff_build(JACOBY, 5, 5, 1, err, sizeof err);
    Bearoff *four = bearoff_build(JACOBY, 5, 5, 4, err, sizeof err);
    size_t bytes = bearoff_floats(one) * sizeof(float);
    CHECK(bearoff_floats(one) ==
          (size_t)(one->positions - 1) * (one->positions - 1) *
              BEAROFF_CUBE_VALUES);
    CHECK(one->hash == four->hash &&
          memcmp(one->values, four->values, bytes) == 0);
    CHECK(bearoff_save(one, path));
    Bearoff *back = bearoff_load(path, err, sizeof err);
    CHECK(back != NULL && back->rules == JACOBY && back->checkers == 5 &&
          back->points == 5 && back->hash == one->hash &&
          memcmp(back->values, one->values, bytes) == 0);
    GameState s = STATE([2] = 2, [5] = 1, [23] = -3, [20] = -1);
    CHECK(bearoff_index(back, &s) == bearoff_index(one, &s));
    bearoff_free(back);

    /* A header that claims P = 13 is refused before its size is looked
     * at: the file's own word is not enough to break the invariant. */
    FILE *f = fopen(path, "r+b");
    uint32_t thirteen = 13;
    CHECK(f != NULL && fseek(f, 16, SEEK_SET) == 0 &&
          fwrite(&thirteen, sizeof thirteen, 1, f) == 1);
    fclose(f);
    CHECK(bearoff_load(path, err, sizeof err) == NULL &&
          strstr(err, "header is damaged") != NULL);

    CHECK(bearoff_save(one, path));
    f = fopen(path, "r+b");
    CHECK(f != NULL && ftruncate(fileno(f), 100) == 0);
    fclose(f);
    CHECK(bearoff_load(path, err, sizeof err) == NULL &&
          strstr(err, "truncated") != NULL);
    f = fopen(path, "wb");
    fputs("not a database at all, not at all, nothing like one at all..."
          "........", f);
    fclose(f);
    CHECK(bearoff_load(path, err, sizeof err) == NULL &&
          strstr(err, "not a bearoff database") != NULL);
    remove(path);
    CHECK(bearoff_load(path, err, sizeof err) == NULL &&
          strstr(err, "cannot load") != NULL);
    bearoff_free(one);
    bearoff_free(four);
}

static void test_bearoff_play(void) {
    /* A net player with a database decides covered races by the database:
     * its cube equities are the database's, and its play is the one the
     * database prefers. One of other rules is ignored. */
    char err[256];
    for (int k = 0; k < 4; k++) {
        Rules rules = (Rules[]){DMP, CUBELESS, CUBEFUL, JACOBY}[k];
        Net *n = rollout_net(rules, 13);
        Bearoff *b = bearoff_build(rules, 4, 6, 2, err, sizeof err);
        Bearoff *other = bearoff_build(rules == DMP ? CUBELESS : DMP, 2, 2,
                                       1, err, sizeof err);
        NetPlayer *np = net_player_new(n);
        net_player_use_bearoff(np, other);
        CHECK(np->bearoff == NULL);
        net_player_use_bearoff(np, b);
        CHECK(np->bearoff == b);
        GameState s = STATE([6] = 2, [5] = 1, [2] = 1, [19] = -2, [23] = -1);
        s.can_double = true;
        if (rules_has_cube(rules)) {
            float h, o, bh, bo;
            net_cube_equities(np, &s, &h, &o);
            CHECK(bearoff_cube_equities(b, &s, &bh, &bo) && h == bh &&
                  o == bo);
        }
        /* Each roll's play is one of those the database values best. */
        Game g = {.rules = rules, .state = s, .winner = -1};
        Player p = net_player(np);
        for (int roll = 0; roll < ROLLS; roll++) {
            expand_roll(&s, roll, e);
            int i = p.move(&g, e, roll, p.ctx);
            float best = -1e9, got = 0;
            for (int j = 0; j < roll_plays(e, roll); j++) {
                const GameState *t = roll_state(e, roll, j);
                float v = 0;
                int points = rules_points(rules, t);
                if (points == 0)
                    CHECK(bearoff_value(b, t, &v));
                float value = points > 0 ? (float)points : -v;
                if (value > best)
                    best = value;
                if (j == i)
                    got = value;
            }
            CHECK(got == best);
        }
        net_player_free(np);
        bearoff_free(b);
        bearoff_free(other);
        net_free(n);
    }
}

static void test_bearoff_rollout(void) {
    /* A rollout from a covered race stops at once with the exact value,
     * every game, so its mean is the database's and its error 0. */
    char err[256];
    double *res = malloc(BENCH_BLOCK * sizeof *res);
    for (int k = 0; k < 4; k++) {
        Rules rules = (Rules[]){DMP, CUBELESS, CUBEFUL, JACOBY}[k];
        Net *n = rollout_net(rules, 17);
        Bearoff *b = bearoff_build(rules, 5, 6, 4, err, sizeof err);
        Bearoff *big = bearoff_build(rules, 5, 7, 4, err, sizeof err);
        for (int vr = 0; vr < 2; vr++) {
            RolloutSettings set = {.net = n, .games = BENCH_BLOCK, .vr = vr,
                                   .seed = 3, .threads = 3, .bearoff = b};
            Rollout *r = rollout_new(&set);
            GameState s = STATE([6] = 2, [3] = 2, [1] = 1, [19] = -3,
                                [22] = -2);
            s.can_double = rules_has_cube(rules);
            float v = NAN;
            CHECK(bearoff_value(b, &s, &v));
            rollout_alternative(r, &s, true, 1, res);
            for (long g = 0; g < BENCH_BLOCK; g++)
                CHECK(res[g] == v);
            /* The opponent on roll: the mover's result is minus theirs. */
            rollout_alternative(r, &s, false, 1, res);
            CHECK(res[0] == -v);

            /* A checker on 7 is outside P = 6, but every play of every
             * roll moves it inside, since the checker on the ace takes at
             * most one die. The stratified first roll throws each roll
             * its share of a block, and the player then chooses by the
             * database alone, so the mean is the exact value from the
             * database of P = 7, with variance reduction or without. */
            GameState w = STATE([7] = 1, [1] = 1, [19] = -2, [22] = -1);
            w.can_double = false;
            CHECK(!bearoff_value(b, &w, &v) && bearoff_value(big, &w, &v));
            rollout_alternative(r, &w, true, 1, res);
            double mean = sum_of(res, BENCH_BLOCK) / BENCH_BLOCK;
            CHECK(fabs(mean - v) < 1e-5);
            rollout_free(r);
        }
        bearoff_free(b);
        bearoff_free(big);
        net_free(n);
    }
    free(res);
}

static void test_bearoff_requirement(void) {
    /* A net's requirement goes through its checkpoint, through widen and
     * deepen, and is cleared by other rules. A checkpoint from before it
     * reads as none, and a damaged one is refused. */
    char path[] = "/tmp/fern-req-XXXXXX";
    int fd = mkstemp(path);
    CHECK(fd >= 0);
    close(fd);
    NetShape shape = {2, {16, 16}, {ACT_RELU, ACT_RELU}, ENC_TESAURO};
    Net *n = net_new(3, CUBEFUL, &shape);
    CHECK(n->requires.checkers == 0 && n->requires.points == 0);
    CHECK(net_save(n, path, 5));
    Net *back = net_load(path, NULL);
    CHECK(back != NULL && back->requires.checkers == 0 && net_equal(n, back));
    net_free(back);

    n->requires = (NetRequirement){15, 6};
    CHECK(net_save(n, path, 5));
    back = net_load(path, NULL);
    CHECK(back != NULL && back->requires.checkers == 15 &&
          back->requires.points == 6 && net_equal(n, back));
    net_free(back);

    Net *wide, *deep;
    CHECK(net_widen(n, (int[]){32, 16}, 1, &wide) == NULL &&
          wide->requires.checkers == 15 && wide->requires.points == 6);
    CHECK(net_deepen(n, 1, &deep) == NULL && deep->requires.checkers == 15 &&
          deep->requires.points == 6);
    net_free(wide);
    net_free(deep);

    /* What meets it: a database at least as big in both. */
    CHECK(net_requirement_met(n->requires, 15, 6));
    CHECK(net_requirement_met(n->requires, 15, 9));
    CHECK(!net_requirement_met(n->requires, 14, 6));
    CHECK(!net_requirement_met(n->requires, 15, 5));
    CHECK(net_requirement_met((NetRequirement){0, 0}, 1, 1));
    CHECK(net_requirement_valid((NetRequirement){0, 0}) &&
          net_requirement_valid((NetRequirement){1, 12}) &&
          !net_requirement_valid((NetRequirement){16, 6}) &&
          !net_requirement_valid((NetRequirement){3, 13}) &&
          !net_requirement_valid((NetRequirement){0, 6}));

    /* A file whose requirement is out of range is not a checkpoint. */
    FILE *f = fopen(path, "r+b");
    uint32_t bad = 16 | 6 << 8;
    /* requires is the header's last word, before the weights. */
    long at = 8 + 4 + 4 + 4 * NET_MAX_LAYERS * 2 + 8 + 4;
    CHECK(f != NULL && fseek(f, at, SEEK_SET) == 0 &&
          fwrite(&bad, sizeof bad, 1, f) == 1);
    fclose(f);
    errno = 0;
    CHECK(net_load(path, NULL) == NULL && errno == EINVAL);

    /* Other rules clear it; the same rules keep it. */
    net_set_rules(n, CUBEFUL);
    CHECK(n->requires.checkers == 15);
    net_set_rules(n, JACOBY);
    CHECK(n->requires.checkers == 0 && n->requires.points == 0);
    net_free(n);
    remove(path);
}

static void test_bearoff_search(void) {
    /* With a database, a covered position is worth its exact value at
     * every depth, its cube decision is the database's, and plays are
     * ranked by exact values: a search is perfect inside the database. */
    char err[256];
    for (int k = 0; k < 4; k++) {
        Rules rules = (Rules[]){DMP, CUBELESS, CUBEFUL, JACOBY}[k];
        Net *n = rollout_net(rules, 19);
        Bearoff *b = bearoff_build(rules, 4, 6, 2, err, sizeof err);
        Search *s = search_new(n);
        search_use_bearoff(s, b);
        GameState t = STATE([6] = 2, [3] = 1, [1] = 1, [19] = -2, [23] = -2);
        t.can_double = rules_has_cube(rules);
        float exact = NAN;
        CHECK(bearoff_value(b, &t, &exact));
        for (int ply = 0; ply <= 2; ply++)
            CHECK(search_value(s, &t, ply) == exact);
        if (rules_has_cube(rules)) {
            float nd, dt, h, o;
            search_cube(s, &t, 2, &nd, &dt);
            CHECK(bearoff_cube_equities(b, &t, &h, &o) && nd == h &&
                  dt == 2 * o);
            CHECK(search_hold(s, &t, 1) == h);
        }
        /* The best play by the ranking is one the database values best. */
        GameState plays[ROLL_PLAYS_MAX];
        float values[ROLL_PLAYS_MAX];
        for (int roll = 0; roll < ROLLS; roll++) {
            int count = search_rank(s, &t, roll, plays, values);
            float best = -1e9;
            for (int i = 0; i < count; i++) {
                int points = rules_points(rules, &plays[i]);
                float v = 0;
                if (points == 0)
                    CHECK(bearoff_value(b, &plays[i], &v));
                float value = points > 0 ? (float)points : -v;
                CHECK(values[i] == value);
                if (value > best)
                    best = value;
            }
            CHECK(values[0] == best);
        }
        /* Another rules' database is ignored. */
        Bearoff *other = bearoff_build(rules == DMP ? CUBELESS : DMP, 4, 6,
                                       1, err, sizeof err);
        search_use_bearoff(s, other);
        CHECK(search_value(s, &t, 0) == net_value(n, &t));
        search_free(s);
        bearoff_free(b);
        bearoff_free(other);
        net_free(n);
    }
}

static void test_bearoff_match(void) {
    /* With a database, a net against itself still scores exactly 0, and
     * the thread count still changes nothing. */
    char err[256];
    Net *a = rollout_net(CUBEFUL, 23), *c = rollout_net(CUBEFUL, 29);
    Bearoff *b = bearoff_build(CUBEFUL, 5, 6, 2, err, sizeof err);
    MatchResult self = match_play_stop(a, a, CUBEFUL, 20, 3, 2, b, NULL);
    CHECK(self.games == 40 && self.points == 0);
    MatchResult one = match_play_stop(a, c, CUBEFUL, 20, 3, 1, b, NULL);
    MatchResult four = match_play_stop(a, c, CUBEFUL, 20, 3, 4, b, NULL);
    CHECK(one.games == 40 && one.points == four.points &&
          one.wins == four.wins && one.se == four.se);
    bearoff_free(b);
    net_free(a);
    net_free(c);
}

/* Self-play by a trainer from start, as train_run plays it: under stop a
 * game ends at its first covered position. Returns the plies played; ended
 * and won count the games that ended at the database and by a win. */
static long bearoff_train_games(Trainer *t, Rules rules, const GameState *start,
                                Rng *r, int games, long *ended, long *won) {
    long plies = 0;
    *ended = *won = 0;
    for (int k = 0; k < games; k++) {
        Game g;
        game_new(&g, r, rules);
        g.state = *start;
        for (;;) {
            if (trainer_stops_at(t, &g.state)) {
                (*ended)++;
                break;
            }
            plies++;
            if (trainer_ply(t, &g, r) > 0) {
                (*won)++;
                break;
            }
        }
    }
    return plies;
}

/* A race of 7 checkers a side, outside a database of 6 until a checker
 * comes off each side; and one of 6 a side, inside it. */
static GameState bearoff_race(Rules rules, bool covered) {
    GameState s = covered ? STATE([6] = 1, [5] = 1, [4] = 2, [2] = 2,
                                  [19] = -2, [21] = -2, [23] = -2)
                          : STATE([7] = 1, [6] = 2, [4] = 2, [2] = 2,
                                  [18] = -1, [19] = -2, [21] = -2, [23] = -2);
    s.turn = P1;
    s.can_double = rules_has_cube(rules);
    return s;
}

static void test_bearoff_training(void) {
    /* Training with a database, under each rules. */
    char err[256];
    NetTraining cfg = net_training(0.01f);
    NetShape shape = {1, {16}, {ACT_RELU}, ENC_TESAURO};
    for (int k = 0; k < 4; k++) {
        Rules rules = (Rules[]){DMP, CUBELESS, CUBEFUL, JACOBY}[k];
        Bearoff *b = bearoff_build(rules, 6, 6, 2, err, sizeof err);

        /* Under backup, a covered position's target is its exact value,
         * since every successor is covered or ends the game: one update
         * moves the net toward the database's value, and only that. */
        Net *n = net_new(5, rules, &shape);
        Trainer *t = trainer_new(n, 1, &cfg);
        trainer_use_bearoff(t, b, BEAROFF_TRAINING_BACKUP);
        Rng r = rng_seed(3);
        Game g;
        game_new(&g, &r, rules);
        g.state = STATE([6] = 2, [4] = 1, [1] = 1, [19] = -3, [24] = -1);
        g.state.turn = P1;
        g.state.can_double = false;
        GameState before = g.state;
        float exact = NAN, v0 = net_value(n, &before);
        CHECK(bearoff_value(b, &before, &exact));
        trainer_ply(t, &g, &r);
        CHECK(t->updates == 1 && fabs(t->td_sq - (exact - v0) * (exact - v0))
                                     < 1e-6 * (1 + t->td_sq));
        trainer_free(t);
        net_free(n);

        /* Under stop, a game that starts covered ends at once, untrained,
         * and one that starts outside ends at the database or in a win:
         * bearing off is never forced, so an untrained side may win
         * before the other has a checker off. off and NULL change
         * nothing. */
        GameState inside = bearoff_race(rules, true);
        GameState outside = bearoff_race(rules, false);
        n = net_new(5, rules, &shape);
        t = trainer_new(n, 1, &cfg);
        trainer_use_bearoff(t, b, BEAROFF_TRAINING_STOP);
        r = rng_seed(4);
        long ended, won;
        long plies = bearoff_train_games(t, rules, &inside, &r, 20, &ended,
                                         &won);
        CHECK(plies == 0 && ended == 20 && t->updates == 0);
        plies = bearoff_train_games(t, rules, &outside, &r, 20, &ended, &won);
        CHECK(ended + won == 20 && ended > 0 && plies >= 20);
        trainer_free(t);
        net_free(n);

        Net *plain = net_new(5, rules, &shape), *off = net_new(5, rules, &shape);
        Trainer *tp = trainer_new(plain, 1, &cfg), *to = trainer_new(off, 1, &cfg);
        trainer_use_bearoff(to, b, BEAROFF_TRAINING_OFF);
        CHECK(!trainer_stops_at(to, &before));
        Rng r1 = rng_seed(6), r2 = rng_seed(6);
        bearoff_train_games(tp, rules, &outside, &r1, 5, &ended, &won);
        bearoff_train_games(to, rules, &outside, &r2, 5, &ended, &won);
        CHECK(net_equal(plain, off));
        trainer_free(tp);
        trainer_free(to);
        net_free(plain);
        net_free(off);

        /* The same weights at any thread count, under backup and stop. */
        for (int how = BEAROFF_TRAINING_BACKUP; how <= BEAROFF_TRAINING_STOP;
             how++) {
            Net *nets[2];
            int threads[2] = {1, 4};
            for (int i = 0; i < 2; i++) {
                nets[i] = net_new(7, rules, &NET_DEFAULT_SHAPE);
                Trainer *tt = trainer_new(nets[i], threads[i], &cfg);
                trainer_use_bearoff(tt, b, (BearoffTraining)how);
                Rng rr = rng_seed(8);
                bearoff_train_games(tt, rules, &outside, &rr, 6, &ended, &won);
                trainer_free(tt);
            }
            CHECK(net_equal(nets[0], nets[1]));
            net_free(nets[0]);
            net_free(nets[1]);
        }

        /* A database of other rules is ignored. */
        Bearoff *other = bearoff_build(rules == DMP ? CUBELESS : DMP, 2, 2, 1,
                                       err, sizeof err);
        n = net_new(5, rules, &shape);
        t = trainer_new(n, 1, &cfg);
        trainer_use_bearoff(t, other, BEAROFF_TRAINING_STOP);
        CHECK(t->bearoff == NULL && !trainer_stops_at(t, &before));
        trainer_free(t);
        net_free(n);
        bearoff_free(other);
        bearoff_free(b);
    }
    BearoffTraining how;
    CHECK(bearoff_training_parse("stop", &how) && how == BEAROFF_TRAINING_STOP &&
          !bearoff_training_parse("on", &how) &&
          strcmp(bearoff_training_name(BEAROFF_TRAINING_BACKUP), "backup") == 0);
}

static void test_bearoff_sample(void) {
    /* With a database, the sampler records no decision of a covered
     * position, names the database in its header, and the header reads
     * back. A database that covers nothing the games reach changes no
     * record, only the header. */
    char err[256];
    NetShape shape = {1, {32}, {ACT_RELU}, ENC_TESAURO};
    for (int k = 0; k < 2; k++) {
        Rules rules = k == 0 ? CUBELESS : JACOBY;
        Net *n = net_new(31 + (uint64_t)k, rules, &shape);
        Bearoff *b = bearoff_build(rules, 6, 6, 2, err, sizeof err);
        SampleSettings set = {.net = n, .ply = 0, .play_candidates = 8,
                              .play_delta = 0.16, .candidates = 3,
                              .delta = 0.2, .cube_delta = 0.3, .seed = 5,
                              .games = 20, .threads = 2, .bearoff = b};
        SampleOut a;
        CHECK(sample_to(&set, n, &a));
        BenchHeader back;
        CHECK(bench_parse(a.file, &back, err, NULL, 0));
        CHECK(back.sample_bearoff_checkers == 6 &&
              back.sample_bearoff_points == 6 &&
              back.sample_bearoff_hash == b->hash);
        char line[64];
        snprintf(line, sizeof line, "\nsample.bearoff           6 6 %016llx\n",
                 (unsigned long long)b->hash);
        CHECK(strstr(a.file, line) != NULL);
        bench_header_free(&back);
        /* No record is of a covered position. */
        long covered = 0, records = 0;
        for (const char *p = sample_records(a.file); *p;
             p = strchr(p, '\n') + 1) {
            char id[STATE_ID_LEN + 1];
            memcpy(id, p + 2, STATE_ID_LEN);
            id[STATE_ID_LEN] = '\0';
            GameState t;
            CHECK(state_from_id(id, &t));
            covered += bearoff_index(b, &t) >= 0;
            records++;
        }
        CHECK(records > 0 && covered == 0);
        sample_out_free(&a);

        /* Without one, no sample.bearoff. */
        set.bearoff = NULL;
        CHECK(sample_to(&set, n, &a));
        CHECK(strstr(a.file, "sample.bearoff") == NULL);
        CHECK(bench_parse(a.file, &back, err, NULL, 0) &&
              back.sample_bearoff_checkers == 0);
        bench_header_free(&back);
        sample_out_free(&a);
        bearoff_free(b);
        net_free(n);
    }
}

/* Every test, in the order a run of them all takes. Each stands alone, so
 * that make -j can run them as processes of their own (test/units.sh). */
static const struct {
    const char *name;
    void (*run)(void);
} tests[] = {
    {"state", test_state},
    {"position_id", test_position_id},
    {"table_alignment", test_table_alignment},
    {"config", test_config},
    {"count_limits", test_count_limits},
    {"basic_plays", test_basic_plays},
    {"must_use_dice", test_must_use_dice},
    {"bar", test_bar},
    {"bearing_off", test_bearing_off},
    {"win_value", test_win_value},
    {"game_rules", test_game_rules},
    {"game_state", test_game_state},
    {"opening_counts", test_opening_counts},
    {"random_games", test_random_games},
    {"odd_boards", test_odd_boards},
    {"play_parse", test_play_parse},
    {"golden", test_golden},
    {"net_gradient", test_net_gradient},
    {"net_update", test_net_update},
    {"net_rates", test_net_rates},
    {"net_optimizers", test_net_optimizers},
    {"net_values", test_net_values},
    {"net_grow", test_net_grow},
    {"sextet", test_sextet},
    {"noise", test_noise},
    {"backups", test_backups},
    {"trainer_opening", test_trainer_opening},
    {"backup_cube_0ply", test_backup_cube_0ply},
    {"clamp_target", test_clamp_target},
    {"net_backup", test_net_backup},
    {"net_pool", test_net_pool},
    {"net_threads", test_net_threads},
    {"schedule", test_schedule},
    {"lockstep", test_lockstep},
    {"lockstep_ply", test_lockstep_ply},
    {"lockstep_ply_resume", test_lockstep_ply_resume},
    {"lockstep_resume", test_lockstep_resume},
    {"lockstep_interval", test_lockstep_interval},
    {"gpu", test_gpu},
    {"cube", test_cube},
    {"trainer_cube", test_trainer_cube},
    {"trainer_cube_0ply", test_trainer_cube_0ply},
    {"net_file", test_net_file},
    {"net_player", test_net_player},
    {"match", test_match},
    {"puretd", test_puretd},
    {"pubeval", test_pubeval},
    {"net_set_rules", test_net_set_rules},
    {"encode", test_encode},
    {"net_encode", test_net_encode},
    {"bench_hashes", test_bench_hashes},
    {"bench_round_trip", test_bench_round_trip},
    {"bench_refusals", test_bench_refusals},
    {"search_exact", test_search_exact},
    {"lookahead", test_lookahead},
    {"search_plain", test_search_plain},
    {"search_one_ply", test_search_one_ply},
    {"search_rank", test_search_rank},
    {"judge", test_judge},
    {"quiz_board", test_quiz_board},
    {"sample", test_sample},
    {"rollout_exact", test_rollout_exact},
    {"rollout_truncated_search", test_rollout_truncated_search},
    {"rollout_invariants", test_rollout_invariants},
    {"rollout_file", test_rollout_file},
    {"score", test_score},
    {"bearoff_rank", test_bearoff_rank},
    {"bearoff_cover", test_bearoff_cover},
    {"bearoff_bellman", test_bearoff_bellman},
    {"bearoff_known", test_bearoff_known},
    {"bearoff_prefix", test_bearoff_prefix},
    {"bearoff_file", test_bearoff_file},
    {"bearoff_play", test_bearoff_play},
    {"bearoff_rollout", test_bearoff_rollout},
    {"bearoff_requirement", test_bearoff_requirement},
    {"bearoff_search", test_bearoff_search},
    {"bearoff_match", test_bearoff_match},
    {"bearoff_training", test_bearoff_training},
    {"bearoff_sample", test_bearoff_sample},
};
enum { TEST_COUNT = sizeof tests / sizeof tests[0] };

/* With no arguments runs every test; with names, only those, in the order
 * given; with --list, prints the names and runs none. */
int main(int argc, char **argv) {
    if (argc == 2 && strcmp(argv[1], "--list") == 0) {
        for (int i = 0; i < TEST_COUNT; i++)
            printf("%s\n", tests[i].name);
        return 0;
    }
    for (int a = 1; a < argc; a++) {
        int found = 0;
        for (int i = 0; i < TEST_COUNT; i++)
            found |= strcmp(argv[a], tests[i].name) == 0;
        if (!found) {
            fprintf(stderr, "test: no test named %s\n", argv[a]);
            return 2;
        }
    }
    e = expansion_new();
    single = expansion_new();

    if (argc == 1) {
        for (int i = 0; i < TEST_COUNT; i++)
            tests[i].run();
    }
    for (int a = 1; a < argc; a++) {
        for (int i = 0; i < TEST_COUNT; i++) {
            if (strcmp(argv[a], tests[i].name) == 0)
                tests[i].run();
        }
    }

    expansion_free(e);
    expansion_free(single);
    printf("%d checks, %d failures\n", checks, failures);
    return failures > 0;
}
