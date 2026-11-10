/* Self-contained tests. The golden constants below were captured from a build
 * whose move generator had just been checked against gnubg's GenerateMoves. */
#include <stddef.h>
#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "expand.h"
#include "net.h"
#include "game.h"
#include "reference.h"
#include "rng.h"
#include "state.h"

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
static void check_slope(Net *n, const GameState *s, float *weight) {
    float saved = *weight, eps = 1e-3f; /* small, to not cross a ReLU kink */

    *weight = saved + eps;
    float up = net_value(n, s);
    *weight = saved - eps;
    float down = net_value(n, s);
    *weight = saved;

    float numeric = (up - down) / (2 * eps);
    Net *copy = net_new(0, CUBELESS, &n->shape);
    memcpy(copy->blob, n->blob, n->nfloats * sizeof(float));

    float alpha = 1e-4f;
    float delta = net_update(copy, s, net_value(n, s) + 1, alpha);
    float *moved = copy->blob + (weight - n->blob);
    float slope = (*moved - saved) / (alpha * delta);
    net_free(copy);

    /* Deep in the net the slopes are small, so the tolerance is relative,
     * with an allowance for the rounding in the finite difference. */
    float error = fabsf(slope - numeric);
    CHECK(error < 1e-4f + 0.02f * fabsf(numeric));
}

static void test_net_gradient_for(const NetShape *shape, uint64_t seed) {
    GameState s = state_start(P1);
    Rng r = rng_seed(seed);
    Net *n = net_new(seed, CUBELESS, shape);
    int last = shape->layers - 1;

    for (int trial = 0; trial < 30; trial++) {
        int point = (int)rng_below(&r, NET_POINTS);
        int h0 = (int)rng_below(&r, (uint32_t)shape->width[0]);
        int count = s.checkers[point] + CHECKERS;
        check_slope(n, &s, n->table + ((size_t)point * NET_COUNTS + (size_t)count) * (size_t)shape->width[0] + h0);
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
    NetShape sigmoid = {2, {64, 32}, {ACT_SIGMOID, ACT_SIGMOID}};
    NetShape mixed = {3, {32, 48, 16}, {ACT_TANH, ACT_RELU, ACT_SIGMOID}};
    NetShape one = {1, {16}, {ACT_TANH}};
    test_net_gradient_for(&NET_DEFAULT_SHAPE, 3);
    test_net_gradient_for(&sigmoid, 4);
    test_net_gradient_for(&mixed, 5);
    test_net_gradient_for(&one, 6);

    /* The shape is checked. */
    NetShape bad = {2, {128, 24}, {ACT_RELU, ACT_RELU}};
    CHECK(shape_check(&bad) != NULL);
    bad = (NetShape){0};
    CHECK(shape_check(&bad) != NULL);
    bad = (NetShape){1, {4096 + 16}, {ACT_RELU}};
    CHECK(shape_check(&bad) != NULL);
    CHECK(shape_check(&NET_DEFAULT_SHAPE) == NULL);
    char text[64];
    shape_format(&mixed, text, sizeof text);
    CHECK(strcmp(text, "32,48,16 tanh,relu,sigmoid") == 0);

    /* The vector sigmoid and tanh agree with the C library. */
    NetShape s1 = {1, {16}, {ACT_SIGMOID}}, t1 = {1, {16}, {ACT_TANH}};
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

    for (int i = 0; i < 200; i++)
        net_update(n, &s, 1.5f, 0.01f);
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
static void test_net_threads_under(Rules r0) {
    Net *nets[3];
    int threads[3] = {1, 2, 5};
    Rules rules[3] = {r0, r0, r0};

    for (int i = 0; i < 3; i++) {
        Rng r = rng_seed(9);
        Game g;

        nets[i] = net_new(4, rules[i], &NET_DEFAULT_SHAPE);
        Trainer *t = trainer_new(nets[i], threads[i], 0.01f);
        game_new(&g, &r, CUBELESS);
        for (int ply = 0; ply < 1000; ply++)
            if (trainer_ply(t, &g, &r) > 0)
                game_new(&g, &r, CUBELESS);
        trainer_free(t);
    }
    CHECK(net_equal(nets[0], nets[1]));
    CHECK(net_equal(nets[0], nets[2]));
    for (int i = 0; i < 3; i++)
        net_free(nets[i]);
}

static void test_net_threads(void) {
    test_net_threads_under(CUBELESS);
    test_net_threads_under(JACOBY);
    test_net_threads_under(CUBEFUL);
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
    Trainer *t = trainer_new(n, 2, 0.003f);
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
    Game g;
    for (Rules rules = CUBELESS; rules <= DMP; rules++) {
        Net *n = net_new(5, rules, &NET_DEFAULT_SHAPE);
        Trainer *t = trainer_new(n, 2, 0.003f);
        n = net_new(5, rules, &NET_DEFAULT_SHAPE);
        t = trainer_new(n, 2, 0.003f);
        game_new(&g, &r, rules);
        for (int ply = 0; ply < 500; ply++) {
            if (trainer_ply(t, &g, &r) > 0)
                game_new(&g, &r, rules);
            CHECK(g.state.cube_turns == 0 && g.state.cube == CUBE_CENTERED);
        }
        trainer_free(t);
        net_free(n);
    }
}

static void test_net_file(void) {
    char path[] = "/tmp/fern-test-XXXXXX";
    int fd = mkstemp(path);
    CHECK(fd >= 0);
    close(fd);

    NetShape shape = {3, {32, 64, 16}, {ACT_SIGMOID, ACT_RELU, ACT_TANH}};
    Net *n = net_new(7, JACOBY, &shape);
    uint64_t games = 0;
    CHECK(net_save(n, path, 1234));
    Net *back = net_load(path, &games);
    CHECK(back != NULL);
    if (back != NULL) {
        CHECK(games == 1234);
        CHECK(back->rules == JACOBY);
        CHECK(net_equal(back, n));
        net_free(back);
    }

    /* A file of the wrong shape or with trailing bytes is refused. */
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

/* The net as a side plays whole games under every rules, and its cube actions
 * agree with cube_action on the equities it computes. */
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

    /* The offer and the take are two views of one comparison: the doubler
     * doubles when the taker's best answer is worth more than holding, and the
     * taker takes when 2 * owned < 1. Check against a direct computation. */
    Net *n = net_new(8, CUBEFUL, &NET_DEFAULT_SHAPE);
    NetPlayer *np = net_player_new(n);
    Player p = net_player(np);
    Game g;
    game_new(&g, &r, CUBEFUL);
    pass(&g);
    for (int i = 0; i < 30; i++) {
        float *v = malloc(PLAYS_MAX * sizeof *v);
        expand(&g.state, scratch);
        for (int k = 0; k < scratch->nstates; k++)
            v[k] = net_value(n, &scratch->states[k]);
        float hold = net_backup(scratch, v);
        GameState doubled = state_double(&g.state), after = state_next(&doubled);
        for (int k = 0; k < scratch->nstates; k++) {
            GameState s = scratch->states[k];
            s.cube = after.cube;
            s.can_double = after.can_double;
            s.cube_turns = after.cube_turns;
            v[k] = net_value(n, &s);
        }
        float owned = net_backup(scratch, v), value;
        free(v);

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

int main(void) {
    e = expansion_new();
    single = expansion_new();

    test_state();
    test_position_id();
    test_basic_plays();
    test_must_use_dice();
    test_bar();
    test_bearing_off();
    test_win_value();
    test_game_rules();
    test_game_state();
    test_opening_counts();
    test_random_games();
    test_odd_boards();
    test_golden();
    test_net_gradient();
    test_net_update();
    test_net_backup();
    test_net_threads();
    test_cube();
    test_trainer_cube();
    test_net_file();
    test_net_player();

    expansion_free(e);
    expansion_free(single);
    printf("%d checks, %d failures\n", checks, failures);
    return failures > 0;
}
