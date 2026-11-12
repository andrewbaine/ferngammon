/* The command reader. fern reads one command per line from stdin, with a
 * prompt when that is a terminal; fern <file> reads them from a file; fern
 * --exec <command> runs one. A script stops at its first error, since a
 * training job has nobody to ask. */
#include <dirent.h>
#include <errno.h>
#include <math.h>
#include <pthread.h>
#include <stdatomic.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#ifdef __APPLE__
#include <sys/sysctl.h>
#endif
#ifdef FERN_LIBEDIT
#include <histedit.h>
#endif

#include "expand.h"
#include "game.h"
#include "match.h"
#include "net.h"
#include "rng.h"
#include "state.h"
#include "tui.h"
#include "log.h"

static const char HELP[] =
    "fern                           commands from stdin, one per line\n"
    "fern <file>                    commands from a file\n"
    "fern --exec <command>          one command\n"
    "set cube use on|off            cube in play (default off)\n"
    "set gammons on|off             gammons count (default on)\n"
    "set jacoby on|off              gammons count only once the cube is turned\n"
    "                               (default off; needs the cube and gammons)\n"
    "set hidden <w1,w2,...>         hidden widths, multiples of 16 (default 128,64)\n"
    "set activation <a1,a2,...>     relu|sigmoid|tanh per layer, or one for all\n"
    "set encoding <name>            the net's input, from speedy:\n"
    "                               tesauro+derived or tpd for short (default;\n"
    "                               with gnubg's hand-crafted contact\n"
    "                               features), or tesauro\n"
    "set episodes <games>           games to train to (default 100000)\n"
    "set alpha <rate>[,<rate>...]   learning rate (default 0.003): one for\n"
    "                               all layers, or one per hidden layer then\n"
    "                               the output, input layer first\n"
    "set threads <n>                threads for training (default: physical\n"
    "                               cores on macOS, else online processors)\n"
    "set seed <n>                   dice and initial weights (default: time)\n"
    "set checkpoints <dir>          a new directory for the run\n"
    "set checkpoint-every <games>   (default 10000)\n"
    "load <file>                    weights to start from, or to play; a run\n"
    "                               may start from a net of simpler rules, in\n"
    "                               the order dmp, cubeless, cubeful, jacoby\n"
    "save <file>                    write the weights\n"
    "train                          TD self-play to episodes; writes config.json,\n"
    "                               latest.net and <games>.net to checkpoints\n"
    "resume <dir>                   continue a run from its directory\n"
    "play                           a game against the net, or a random mover\n"
    "tui                            a game at the keyboard against the loaded\n"
    "                               net, or a random mover\n"
    "compare <file|dir> <n> [games] a checkpoint, or a run's newest, against\n"
    "                               the n before it in its directory (default\n"
    "                              10000 games each, on the dice of the seed)\n"
    "selfplay <games>               random vs random, with statistics\n"
    "bench <threads> [plies]        time training from random weights\n"
    "match <a.net> <b.net> <games>  a against b, an even number of games in\n"
    "                               pairs with the same dice and the sides\n"
    "                               swapped; uses seed and threads\n"
    "show <id>                      draw a position (gnubg position ID)\n"
    "moves <id> <d1> <d2>           the legal plays of a roll\n"
    "quit\n";

typedef struct {
    bool cube;
    bool gammons;
    bool jacoby;
    int layers;
    int width[NET_MAX_LAYERS];
    int nact; /* activations given: one for all layers, or one each */
    Activation act[NET_MAX_LAYERS];
    Encoding encoding;
    long episodes;
    int nalpha; /* rates given: one for all layers, or one per weight layer */
    float alpha[NET_MAX_LAYERS + 1];
    int threads;
    uint64_t seed;
    char checkpoints[1024];
    long checkpoint_every;
    Net *net;
    uint64_t games; /* that trained net */
    uint64_t tui_games; /* played this session */
    char from[1024];    /* the checkpoint a new run started from, if any */
    uint64_t from_games; /* that trained it */
} Session;

static volatile sig_atomic_t stopping;

static void on_signal(int sig) {
    (void)sig;
    stopping = 1;
}

static double now(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)t.tv_sec + (double)t.tv_nsec * 1e-9;
}

/* Errors are returned as messages; the caller adds the line number. */
static const char *rules_of(const Session *s, Rules *rules) {
    if (s->jacoby && !s->cube)
        return "jacoby needs the cube in use";
    if (s->jacoby && !s->gammons)
        return "jacoby needs gammons on";
    if (s->cube && !s->gammons)
        return "the cube with gammons off is not a game; try jacoby on";
    *rules = !s->cube    ? (s->gammons ? CUBELESS : DMP)
             : s->jacoby ? JACOBY
                         : CUBEFUL;
    return NULL;
}

/* The shape a new net gets from the session. */
static const char *shape_of(const Session *s, NetShape *shape) {
    shape->layers = s->layers;
    for (int k = 0; k < s->layers; k++) {
        shape->width[k] = s->width[k];
        shape->act[k] = s->nact == 1 ? s->act[0] : s->act[k];
    }
    shape->encoding = s->encoding;
    if (s->nact != 1 && s->nact != s->layers)
        return "activation needs one entry, or one per hidden layer";
    return shape_check(shape);
}

/* The learning rates for a net of the given shape. */
static const char *rates_of(const Session *s, const NetShape *shape,
                            NetRates *rates) {
    if (s->nalpha != 1 && s->nalpha != shape->layers + 1)
        return "alpha needs one rate, or one per hidden layer and the output";
    *rates = net_rates(s->alpha[0]);
    for (int k = 0; k < s->nalpha; k++)
        rates->rate[k] = s->alpha[k];
    return NULL;
}

/* The rates as "0.003" or "0.004,0.002,0.001", each with enough digits to
 * read back as the same float. */
static void format_alpha(const Session *s, const char *sep, char *out,
                         size_t size) {
    out[0] = '\0';
    for (int k = 0; k < s->nalpha; k++) {
        char one[32];
        snprintf(one, sizeof one, "%g", (double)s->alpha[k]);
        if ((float)strtod(one, NULL) != s->alpha[k])
            snprintf(one, sizeof one, "%.9g", (double)s->alpha[k]);
        snprintf(out + strlen(out), size - strlen(out), "%s%s", k ? sep : "",
                 one);
    }
}

static int random_move(const Game *g, const Expansion *e, int roll,
                       void *ctx) {
    (void)g;
    return (int)rng_below(ctx, (uint32_t)roll_plays(e, roll));
}

static Player random_player(Rng *r) {
    return (Player){.move = random_move, .ctx = r};
}

static bool ask(const char *question) {
    char line[64];
    for (;;) {
        printf("%s (y/n, q to quit): ", question);
        fflush(stdout);
        if (fgets(line, sizeof line, stdin) == NULL || line[0] == 'q')
            exit(0);
        if (line[0] == 'y' || line[0] == 'n')
            return line[0] == 'y';
    }
}

static bool human_offer(const Game *g, void *ctx) {
    (void)ctx;
    char question[64];
    state_print(&g->state, stdout);
    snprintf(question, sizeof question, "Double to %d?",
             2 << g->state.cube_turns);
    return ask(question);
}

static bool human_take(const Game *g, void *ctx) {
    (void)ctx;
    char question[64];
    state_print(&g->state, stdout);
    snprintf(question, sizeof question, "Computer doubles to %d. Take?",
             2 << g->state.cube_turns);
    return ask(question);
}

static int human_move(const Game *g, const Expansion *e, int roll, void *ctx) {
    (void)ctx;
    char line[64], text[64];
    int n = roll_plays(e, roll);

    state_print(&g->state, stdout);
    printf("You roll %d-%d\n", g->dice[0], g->dice[1]);
    if (roll_passes(e, roll)) {
        printf("No legal move.\n\n");
        return 0;
    }
    if (n == 1) {
        play_format(e, &g->state, roll, 0, text, sizeof text);
        printf("Forced: %s\n\n", text);
        return 0;
    }

    for (int i = 0; i < n; i++) {
        play_format(e, &g->state, roll, i, text, sizeof text);
        printf("%4d: %s\n", i + 1, text);
    }
    for (;;) {
        printf("Your play (number, q to quit): ");
        fflush(stdout);
        if (fgets(line, sizeof line, stdin) == NULL || line[0] == 'q')
            exit(0);
        int choice = atoi(line);
        if (choice >= 1 && choice <= n) {
            printf("\n");
            return choice - 1;
        }
    }
}

/* Wraps a computer side so its moves and cube actions are announced. */
typedef struct {
    Player inner;
    bool quiet;
} Announced;

static int announced_move(const Game *g, const Expansion *e, int roll,
                          void *ctx) {
    Announced *a = ctx;
    int i = a->inner.move(g, e, roll, a->inner.ctx);
    char text[64];
    play_format(e, &g->state, roll, i, text, sizeof text);
    printf("Computer rolls %d-%d: %s\n\n", g->dice[0], g->dice[1],
           roll_passes(e, roll) ? "no legal move" : text);
    return i;
}

static bool announced_offer(const Game *g, void *ctx) {
    Announced *a = ctx;
    if (a->inner.offer == NULL)
        return false;
    bool offer = a->inner.offer(g, a->inner.ctx);
    if (offer)
        printf("Computer doubles to %d.\n", 2 << g->state.cube_turns);
    return offer;
}

static bool announced_take(const Game *g, void *ctx) {
    Announced *a = ctx;
    bool take = a->inner.take == NULL || a->inner.take(g, a->inner.ctx);
    printf("Computer %s.\n\n", take ? "takes" : "drops");
    return take;
}

static const char *cmd_play(Session *s) {
    Rules rules;
    const char *err = rules_of(s, &rules);
    if (err != NULL)
        return err;

    Rng rng = rng_seed(s->seed);
    NetPlayer *np = s->net != NULL ? net_player_new(s->net) : NULL;
    Announced computer = {.inner = np != NULL ? net_player(np)
                                              : random_player(&rng)};
    const Player players[2] = {
        [P1] = {.move = human_move, .offer = human_offer, .take = human_take},
        [P2] = {.move = announced_move,
                .offer = announced_offer,
                .take = announced_take,
                .ctx = &computer},
    };
    Expansion *e = expansion_new();
    Game g;

    printf("%s, you are X. The computer plays %s.\n\n", rules_name(rules),
           np != NULL ? "the loaded net" : "at random");
    game_new(&g, &rng, rules);
    int points = game_run(&g, &rng, players, e);
    printf("%s %d point%s.\n", g.winner == P1 ? "You win" : "Computer wins",
           points, points > 1 ? "s" : "");

    expansion_free(e);
    if (np != NULL)
        net_player_free(np);
    return NULL;
}

static const char *cmd_tui(Session *s) {
    Rules rules;
    const char *err = rules_of(s, &rules);
    if (err != NULL)
        return err;
    /* Each game of a session gets its own dice, without disturbing the seed
     * that a later train would use. */
    if (s->net != NULL && s->net->rules != rules)
        return "the loaded net was trained under other rules";
    Rng rng = rng_seed(s->seed + 0x9e3779b97f4a7c15ULL * s->tui_games++);
    NetPlayer *np = s->net != NULL ? net_player_new(s->net) : NULL;
    Player o = np != NULL ? net_player(np) : (Player){0};
    tui_play(rules, &rng, &o, stdin, stdout);
    if (np != NULL)
        net_player_free(np);
    return NULL;
}

static const char *cmd_selfplay(Session *s, long games) {
    Rules rules;
    const char *err = rules_of(s, &rules);
    if (err != NULL)
        return err;
    if (games < 1)
        return "selfplay needs a number of games";

    Rng rng = rng_seed(s->seed);
    const Player players[2] = {random_player(&rng), random_player(&rng)};
    long wins[2] = {0}, by_kind[4] = {0}, plies = 0, points = 0;
    Expansion *e = expansion_new();

    double start = now();
    for (long i = 0; i < games; i++) {
        Game g;
        game_new(&g, &rng, rules);
        points += game_run(&g, &rng, players, e);
        by_kind[state_win_value(&g.state)]++; /* 0 means a dropped cube */
        wins[g.winner]++;
        plies += g.plies;
    }
    double secs = now() - start;
    expansion_free(e);
    double n = (double)games;

    log_line(stdout, "%s, seed %llu, %ld games in %.2fs (%.0f games/s, %.0f plies/s)",
           rules_name(rules), (unsigned long long)s->seed, games, secs,
           n / secs, (double)plies / secs);
    printf("side 0 wins  %6.2f%%\n", 100.0 * (double)wins[0] / n);
    printf("single       %6.2f%%\n", 100.0 * (double)by_kind[1] / n);
    printf("gammon       %6.2f%%\n", 100.0 * (double)by_kind[2] / n);
    printf("backgammon   %6.2f%%\n", 100.0 * (double)by_kind[3] / n);
    if (rules_has_cube(rules))
        printf("dropped      %6.2f%%\n", 100.0 * (double)by_kind[0] / n);
    printf("points/game  %6.2f\n", (double)points / n);
    printf("plies/game   %6.1f\n", (double)plies / n);
    return NULL;
}

static const char *cmd_show(const char *id) {
    GameState s;
    if (!state_from_id(id, &s))
        return "bad position ID";
    state_print(&s, stdout);
    return NULL;
}

static const char *cmd_moves(const char *id, int d1, int d2) {
    char text[64];
    GameState s;

    if (!state_from_id(id, &s))
        return "bad position ID";
    if (d1 < 1 || d1 > 6 || d2 < 1 || d2 > 6)
        return "dice must be 1..6";

    Expansion *e = expansion_new();
    int roll = roll_index(d1, d2);

    expand_roll(&s, roll, e);
    if (roll_passes(e, roll))
        puts("no legal move");
    else
        for (int i = 0; i < roll_plays(e, roll); i++) {
            play_format(e, &s, roll, i, text, sizeof text);
            puts(text);
        }
    expansion_free(e);
    return NULL;
}

static const char *cmd_bench(Session *s, int threads, long plies) {
    Rules rules;
    const char *err = rules_of(s, &rules);
    if (err != NULL)
        return err;
    if (threads < 1)
        return "bench needs a number of threads";

    NetShape shape;
    err = shape_of(s, &shape);
    if (err != NULL)
        return err;
    NetRates rates;
    err = rates_of(s, &shape, &rates);
    if (err != NULL)
        return err;
    Rng rng = rng_seed(1);
    Net *net = net_new(1, rules, &shape);
    Trainer *t = trainer_new(net, threads, &rates);
    Game g;
    long games = 0;

    game_new(&g, &rng, rules);
    double start = now();
    for (long i = 0; i < plies; i++) {
        if (trainer_ply(t, &g, &rng) > 0) {
            game_new(&g, &rng, rules);
            games++;
        }
    }
    double secs = now() - start;

    log_line(stdout, "%s, %d threads: %.1f us/ply, %.0f plies/s, %ld games",
           rules_name(rules), threads, secs * 1e6 / (double)plies,
           (double)plies / secs, games);
    trainer_free(t);
    net_free(net);
    return NULL;
}

/* A match: pairs of games, each pair on one dice sequence with the nets'
 * sides swapped, so the luck of the dice largely cancels within a pair.
 * Pairs go to threads by an atomic counter and each pair's result is kept in
 * its own slot, so the totals do not depend on the thread count. */
typedef struct {
    const Net *net[2]; /* a, b */
    uint64_t seed;
    long pairs;
    atomic_long next;
    int *points; /* a's net points per pair */
    int *wins;   /* a's wins per pair, 0..2 */
} Match;

static void *match_worker(void *arg) {
    Match *m = arg;
    NetPlayer *np[2] = {net_player_new(m->net[0]), net_player_new(m->net[1])};
    Expansion *e = expansion_new();

    for (;;) {
        long i = atomic_fetch_add(&m->next, 1);
        if (i >= m->pairs)
            break;
        int points = 0, wins = 0;
        for (int a = 0; a < 2; a++) { /* a's side in this game */
            Rng rng = rng_seed(m->seed + 0x9e3779b97f4a7c15ULL * (uint64_t)i);
            Player players[2];
            players[a] = net_player(np[0]);
            players[!a] = net_player(np[1]);
            Game g;
            game_new(&g, &rng, m->net[0]->rules);
            int p = game_run(&g, &rng, players, e);
            points += g.winner == a ? p : -p;
            wins += g.winner == a;
        }
        m->points[i] = points;
        m->wins[i] = wins;
    }
    expansion_free(e);
    net_player_free(np[0]);
    net_player_free(np[1]);
    return NULL;
}

static const char *cmd_match(Session *s, const char *path_a,
                             const char *path_b, long games) {
    static char msg[1200];
    if (games % 2 != 0)
        return "match needs an even number of games";

    const char *paths[2] = {path_a, path_b};
    Match m = {.seed = s->seed, .pairs = games / 2};
    for (int k = 0; k < 2; k++) {
        uint64_t trained;
        Net *n = net_load(paths[k], &trained);
        if (n == NULL) {
            snprintf(msg, sizeof msg, "cannot load %s: %s", paths[k],
                     errno == EINVAL ? "not a checkpoint of this net"
                                     : strerror(errno));
            if (k == 1)
                net_free((Net *)m.net[0]);
            return msg;
        }
        m.net[k] = n;
    }
    const char *err = NULL;
    if (m.net[0]->rules != m.net[1]->rules) {
        err = "the nets were trained under different rules";
        goto done;
    }
    atomic_init(&m.next, 0);
    m.points = malloc((size_t)m.pairs * sizeof *m.points);
    m.wins = malloc((size_t)m.pairs * sizeof *m.wins);
    if (m.points == NULL || m.wins == NULL) {
        err = "out of memory";
        goto done;
    }

    double start = now();
    int threads = s->threads < m.pairs ? s->threads : (int)m.pairs;
    pthread_t *tid = malloc((size_t)threads * sizeof *tid);
    int started = 0;
    if (tid != NULL)
        for (; started < threads - 1; started++)
            if (pthread_create(&tid[started], NULL, match_worker, &m) != 0)
                break;
    match_worker(&m); /* the caller is one of the threads */
    for (int i = 0; i < started; i++)
        pthread_join(tid[i], NULL);
    free(tid);

    /* The standard error comes from the spread of the pairs, which is what
     * the duplicate dice narrow. */
    double sum = 0, sumsq = 0;
    long wins = 0;
    for (long i = 0; i < m.pairs; i++) {
        double x = m.points[i] / 2.0;
        sum += x;
        sumsq += x * x;
        wins += m.wins[i];
    }
    double n = (double)m.pairs, mean = sum / n;
    double var = n > 1 ? (sumsq - n * mean * mean) / (n - 1) : 0;
    double se = sqrt(var > 0 ? var : 0) / sqrt(n);
    log_line(stdout, "match %s vs %s: %s, seed %llu, games %ld  ppg %+.4f  "
             "se %.4f  wins %.2f%%  %.1fs",
             path_a, path_b, rules_name(m.net[0]->rules),
             (unsigned long long)s->seed, games, mean, se,
             100.0 * (double)wins / (double)games, now() - start);
done:
    free(m.points);
    free(m.wins);
    net_free((Net *)m.net[0]);
    net_free((Net *)m.net[1]);
    return err;
}

/* The net against a random mover, as both sides in turn. A weak yardstick,
 * but a cheap one that shows a run going wrong. */
static void probe(const Net *net, Rules rules, int games, double *win_rate,
                  double *points_per_game) {
    Rng rng = rng_seed(99);
    NetPlayer *np = net_player_new(net);
    Expansion *e = expansion_new();
    long wins = 0, points = 0;

    for (int i = 0; i < games; i++) {
        int side = i % 2;
        Player players[2];
        players[side] = net_player(np);
        players[!side] = random_player(&rng);

        Game g;
        game_new(&g, &rng, rules);
        int p = game_run(&g, &rng, players, e);
        if (g.winner == side) {
            wins++;
            points += p;
        } else {
            points -= p;
        }
    }
    expansion_free(e);
    net_player_free(np);
    *win_rate = (double)wins / games;
    *points_per_game = (double)points / games;
}

static const char *save_checkpoint(const Session *s, const char *name) {
    static char path[2048], msg[2304];
    snprintf(path, sizeof path, "%s/%s", s->checkpoints, name);
    if (net_save(s->net, path, s->games))
        return NULL;
    snprintf(msg, sizeof msg, "cannot write %s: %s", path, strerror(errno));
    return msg;
}

static const char *cmd_set(Session *s, const char *key, const char *value);
static const char *cmd_load(Session *s, const char *path);

/* The game counts of a directory's numbered checkpoints, <games>.net, newest
 * first. Returns how many, or -1 if the directory cannot be read. */
static int list_checkpoints(const char *dir, unsigned long long **out) {
    DIR *d = opendir(dir);
    if (d == NULL)
        return -1;
    unsigned long long *games = NULL;
    int n = 0, cap = 0;
    struct dirent *ent;
    while ((ent = readdir(d)) != NULL) {
        const char *name = ent->d_name;
        char *end;
        if (name[0] < '0' || name[0] > '9')
            continue;
        errno = 0;
        unsigned long long g = strtoull(name, &end, 10);
        if (errno != 0 || strcmp(end, ".net") != 0)
            continue;
        if (n == cap) {
            cap = cap ? 2 * cap : 64;
            unsigned long long *grown = realloc(games, cap * sizeof *games);
            if (grown == NULL)
                abort();
            games = grown;
        }
        games[n++] = g;
    }
    closedir(d);
    /* Newest first, by insertion: runs have hundreds of checkpoints at most. */
    for (int i = 1; i < n; i++)
        for (int j = i; j > 0 && games[j - 1] < games[j]; j--) {
            unsigned long long t = games[j];
            games[j] = games[j - 1];
            games[j - 1] = t;
        }
    *out = games;
    return n;
}

static Net *load_quiet(const char *path, uint64_t *games, char *msg,
                       size_t size) {
    Net *n = net_load(path, games);
    if (n == NULL)
        snprintf(msg, size, "cannot load %s: %s", path,
                 errno == EINVAL ? "not a checkpoint of this net"
                                 : strerror(errno));
    return n;
}

/* A checkpoint against the last n before it, each in pairs of games on the
 * same dice. target is a checkpoint, or a run's directory for its newest
 * numbered one. Leaves the session's net alone. */
static const char *cmd_compare(Session *s, const char *target, long n,
                               long games) {
    static char msg[2304];
    char dir[1024], path[2048];
    struct stat st;
    if (strlen(target) >= sizeof dir)
        return "compare: path is too long";
    if (stat(target, &st) != 0) {
        snprintf(msg, sizeof msg, "%s: %s", target, strerror(errno));
        return msg;
    }
    bool is_dir = S_ISDIR(st.st_mode);
    strcpy(dir, target);
    if (!is_dir) {
        char *slash = strrchr(dir, '/');
        if (slash == NULL)
            strcpy(dir, ".");
        else if (slash == dir)
            dir[1] = '\0';
        else
            *slash = '\0';
    }

    unsigned long long *list;
    int count = list_checkpoints(dir, &list);
    if (count < 0) {
        snprintf(msg, sizeof msg, "%s: %s", dir, strerror(errno));
        return msg;
    }
    const char *err = NULL;
    Net *head = NULL;
    uint64_t head_games;
    if (is_dir) {
        if (count == 0) {
            snprintf(msg, sizeof msg, "%s: no numbered checkpoints", dir);
            free(list);
            return msg;
        }
        snprintf(path, sizeof path, "%s/%llu.net", dir, list[0]);
        head = load_quiet(path, &head_games, msg, sizeof msg);
    } else {
        snprintf(path, sizeof path, "%s", target);
        head = load_quiet(path, &head_games, msg, sizeof msg);
    }
    if (head == NULL) {
        free(list);
        return msg;
    }

    /* The opponents: the checkpoints of fewer games than the head's. */
    int first = 0;
    while (first < count && list[first] >= head_games)
        first++;
    int last = first + (int)(n < count - first ? n : count - first);
    if (first == last) {
        snprintf(msg, sizeof msg, "%s: no checkpoints before %llu games",
                 dir, (unsigned long long)head_games);
        net_free(head);
        free(list);
        return msg;
    }

    long pairs = (games + 1) / 2;
    log_line(stdout, "%s, %s at %llu games against the %d before it, "
             "%ld games each, seed %llu",
             rules_name(head->rules), path, (unsigned long long)head_games,
             last - first, 2 * pairs, (unsigned long long)s->seed);
    for (int i = first; i < last && err == NULL; i++) {
        char opp_path[2048];
        uint64_t opp_games;
        snprintf(opp_path, sizeof opp_path, "%s/%llu.net", dir, list[i]);
        Net *opp = load_quiet(opp_path, &opp_games, msg, sizeof msg);
        if (opp == NULL) {
            err = msg;
            break;
        }
        if (opp->rules != head->rules) {
            snprintf(msg, sizeof msg, "%s was trained under other rules",
                     opp_path);
            err = msg;
        } else {
            double start = now();
            MatchResult r = match_play(head, opp, head->rules, pairs,
                                       s->seed, s->threads);
            log_line(stdout, "vs %8llu  win %5.1f%%  pts %+.3f +/- %.3f  "
                     "(%ld games, %.1fs)",
                     (unsigned long long)opp_games,
                     100.0 * (double)r.wins / (double)r.games,
                     (double)r.points / (double)r.games, r.se, r.games,
                     now() - start);
        }
        net_free(opp);
    }
    net_free(head);
    free(list);
    return err;
}

/* The run's settings, so that resume needs nothing but the directory. */
static const char *write_config(const Session *s) {
    static char path[2048], msg[2304];
    char alpha[384], list[352], hidden[256] = "", activation[256] = "";
    const NetShape *sh = &s->net->shape;
    /* One rate is a number, as runs before per-layer rates wrote it. */
    format_alpha(s, ", ", list, sizeof list);
    snprintf(alpha, sizeof alpha, s->nalpha == 1 ? "%s" : "[%s]", list);
    /* Where a run that went on from simpler rules started, for the record. */
    char from[1400] = "";
    if (s->from[0] != '\0')
        snprintf(from, sizeof from, ",\n  \"from\": \"%s\",\n"
                 "  \"from games\": %llu", s->from,
                 (unsigned long long)s->from_games);
    for (int k = 0; k < sh->layers; k++) {
        snprintf(hidden + strlen(hidden), sizeof hidden - strlen(hidden),
                 "%s%d", k ? ", " : "", sh->width[k]);
        snprintf(activation + strlen(activation),
                 sizeof activation - strlen(activation), "%s\"%s\"",
                 k ? ", " : "", activation_name(sh->act[k]));
    }
    snprintf(path, sizeof path, "%s/config.json", s->checkpoints);
    FILE *f = fopen(path, "w");
    if (f == NULL ||
        fprintf(f,
                "{\n"
                "  \"version\": 2,\n"
                "  \"cube use\": \"%s\",\n"
                "  \"gammons\": \"%s\",\n"
                "  \"jacoby\": \"%s\",\n"
                "  \"hidden\": [%s],\n"
                "  \"activation\": [%s],\n"
                "  \"encoding\": \"%s\",\n"
                "  \"episodes\": %ld,\n"
                "  \"alpha\": %s,\n"
                "  \"threads\": %d,\n"
                "  \"seed\": %llu,\n"
                "  \"checkpoint-every\": %ld%s\n"
                "}\n",
                s->cube ? "on" : "off", s->gammons ? "on" : "off",
                s->jacoby ? "on" : "off",
                hidden, activation, encoding_name(sh->encoding), s->episodes, alpha, s->threads,
                (unsigned long long)s->seed, s->checkpoint_every, from) < 0 ||
        fclose(f) != 0) {
        snprintf(msg, sizeof msg, "cannot write %s: %s", path, strerror(errno));
        return msg;
    }
    return NULL;
}

/* The value of a key in a flat JSON object: a string unquoted, a bare number,
 * or an array as a comma list. This reads only what write_config writes. */
static bool json_field(const char *text, const char *key, char *out,
                       size_t size) {
    char quoted[64];
    snprintf(quoted, sizeof quoted, "\"%s\"", key);
    const char *p = strstr(text, quoted);
    if (p == NULL)
        return false;
    p += strlen(quoted);
    while (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r')
        p++;
    if (*p++ != ':')
        return false;
    while (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r')
        p++;

    const char *end;
    if (*p == '"') {
        p++;
        end = strchr(p, '"');
    } else if (*p == '[') {
        p++;
        end = strchr(p, ']');
    } else {
        end = p + strcspn(p, ",} \t\n\r");
    }
    if (end == NULL || (size_t)(end - p) >= size)
        return false;

    size_t n = 0;
    for (; p < end; p++)
        if (*p != '"' && *p != ' ' && *p != '\t' && *p != '\n' && *p != '\r')
            out[n++] = *p;
    out[n] = '\0';
    return true;
}

static const char *read_config(Session *s, const char *dir) {
    static char path[2048], msg[2304];
    snprintf(path, sizeof path, "%s/config.json", dir);
    FILE *f = fopen(path, "r");
    if (f == NULL) {
        snprintf(msg, sizeof msg, "cannot read %s: %s", path, strerror(errno));
        return msg;
    }
    char text[4096];
    size_t n = fread(text, 1, sizeof text - 1, f);
    fclose(f);
    text[n] = '\0';

    /* Version 1 wrote the rules as doubling on|off and gammons on|off|jacoby. */
    char value[256];
    bool v1 = json_field(text, "doubling", value, sizeof value);
    if (v1) {
        s->cube = strcmp(value, "on") == 0;
        if (!json_field(text, "gammons", value, sizeof value)) {
            snprintf(msg, sizeof msg, "%s: gammons: missing", path);
            return msg;
        }
        s->gammons = strcmp(value, "off") != 0;
        s->jacoby = strcmp(value, "jacoby") == 0;
    }

    /* Runs from before the encoding was a setting used the retired table. */
    if (!json_field(text, "encoding", value, sizeof value))
        strcpy(value, "table");
    const char *bad = strcmp(value, "table") == 0
                          ? "the table encoding is retired; start a new run"
                          : cmd_set(s, "encoding", value);
    if (bad != NULL) {
        snprintf(msg, sizeof msg, "%s: encoding: %s", path, bad);
        return msg;
    }

    /* threads is left to the session: it belongs to the machine, not the run. */
    static const char *const keys[] = {"cube use", "gammons", "jacoby",
                                       "hidden", "activation", "episodes",
                                       "alpha", "seed", "checkpoint-every"};
    for (size_t i = v1 ? 3 : 0; i < sizeof keys / sizeof keys[0]; i++) {
        const char *err = json_field(text, keys[i], value, sizeof value)
                              ? cmd_set(s, keys[i], value)
                              : "missing";
        if (err != NULL) {
            snprintf(msg, sizeof msg, "%s: %s: %s", path, keys[i], err);
            return msg;
        }
    }
    if (strlen(dir) >= sizeof s->checkpoints)
        return "checkpoints path is too long";
    strcpy(s->checkpoints, dir);
    return NULL;
}

static const char *train_run(Session *s, Rules rules);

/* A new run: a directory that does not exist yet gets the configuration and
 * the starting weights, so the run can be resumed from its first moment. */
static const char *cmd_train(Session *s) {
    static char msg[2304];
    Rules rules;
    const char *err = rules_of(s, &rules);
    if (err != NULL)
        return err;
    if (s->net != NULL && s->net->rules != rules &&
        rules_stage(rules) <= rules_stage(s->net->rules)) {
        snprintf(msg, sizeof msg, "the loaded net was trained under %s; a run "
                 "may start from simpler rules only (dmp, cubeless, cubeful, "
                 "jacoby)", rules_name(s->net->rules));
        return msg;
    }
    if (s->net != NULL && s->net->shape.encoding != s->encoding)
        return "the loaded net has another encoding";
    if (s->checkpoints[0] == '\0')
        return "set checkpoints <dir> first";
    NetShape shape;
    NetRates rates;
    if (s->net == NULL) {
        err = shape_of(s, &shape);
        if (err != NULL)
            return err;
    } else {
        shape = s->net->shape;
    }
    err = rates_of(s, &shape, &rates);
    if (err != NULL)
        return err;
    if (mkdir(s->checkpoints, 0777) != 0) {
        snprintf(msg, sizeof msg, "%s: %s%s", s->checkpoints, strerror(errno),
                 errno == EEXIST ? "; use resume to continue a run" : "");
        return msg;
    }
    if (s->net == NULL) {
        s->net = net_new(s->seed, rules, &shape);
        s->games = 0;
        s->from[0] = '\0';
    } else if (s->net->rules != rules) {
        /* The next stage of a curriculum is a new run, counted from 0. */
        log_line(stdout, "from %s, %s at %llu games, to %s", s->from,
                 rules_name(s->net->rules), (unsigned long long)s->games,
                 rules_name(rules));
        net_set_rules(s->net, rules);
        s->games = 0;
    }
    err = write_config(s);
    if (err == NULL)
        err = save_checkpoint(s, "latest.net");
    if (err != NULL)
        return err;
    return train_run(s, rules);
}

static const char *cmd_resume(Session *s, const char *dir) {
    static char path[2048];
    const char *err = read_config(s, dir);
    if (err != NULL)
        return err;
    Rules rules;
    err = rules_of(s, &rules);
    if (err != NULL)
        return err;

    snprintf(path, sizeof path, "%s/latest.net", dir);
    Encoding encoding = s->encoding;
    err = cmd_load(s, path);
    if (err != NULL)
        return err;
    if (s->net->rules != rules || s->net->shape.encoding != encoding)
        return "latest.net does not match config.json";
    return train_run(s, rules);
}

static const char *train_run(Session *s, Rules rules) {
    const char *err = NULL;
    if ((long)s->games >= s->episodes) {
        log_line(stdout, "already trained to %llu games",
                 (unsigned long long)s->games);
        return NULL;
    }

    /* A resumed run throws different dice from a fresh one of the same seed,
     * which is what is wanted: it is a continuation, not a replay. */
    NetRates rates;
    err = rates_of(s, &s->net->shape, &rates);
    if (err != NULL)
        return err;
    char alpha[352];
    format_alpha(s, ",", alpha, sizeof alpha);
    Rng rng = rng_seed(s->seed ^ s->games);
    Trainer *t = trainer_new(s->net, s->threads, &rates);
    Game g;
    long plies = 0, drops = 0, since = 0;
    double start = now();

    char shape[256];
    shape_format(&s->net->shape, shape, sizeof shape);
    log_line(stdout, "%s, net %s: training to %ld games from %llu, alpha %s, %d "
             "threads, seed %llu",
             rules_name(rules), shape, s->episodes, (unsigned long long)s->games,
             alpha, s->threads, (unsigned long long)s->seed);

    game_new(&g, &rng, rules);
    while ((long)s->games < s->episodes && !stopping) {
        int points;
        do {
            points = trainer_ply(t, &g, &rng);
            plies++;
        } while (points == 0);
        s->games++;
        since++;
        drops += state_win_value(&g.state) == 0;
        game_new(&g, &rng, rules);

        bool last = (long)s->games == s->episodes || stopping;
        if (since < s->checkpoint_every && !last)
            continue;

        double secs = now() - start;
        double win_rate, ppg;
        probe(s->net, rules, 200, &win_rate, &ppg);
        log_line(stdout, "games %8llu  plies/s %6.0f  drops %5.1f%%  vs random: "
                 "win %5.1f%% pts %+.3f",
                 (unsigned long long)s->games, (double)plies / secs,
                 100.0 * (double)drops / (double)since, 100 * win_rate, ppg);

        char name[64];
        snprintf(name, sizeof name, "%llu.net", (unsigned long long)s->games);
        err = save_checkpoint(s, name);
        if (err == NULL)
            err = save_checkpoint(s, "latest.net");
        if (err != NULL)
            break;
        since = 0;
        drops = 0;
        plies = 0;
        start = now();
    }
    trainer_free(t);
    if (stopping && err == NULL)
        log_line(stdout, "stopped by signal at %llu games",
                 (unsigned long long)s->games);
    return err;
}

static const char *cmd_load(Session *s, const char *path) {
    static char msg[1200];
    uint64_t games;
    Net *n = net_load(path, &games);
    if (n == NULL) {
        snprintf(msg, sizeof msg, "cannot load %s: %s", path,
                 errno == EINVAL ? "not a checkpoint of this net, or of the "
                                   "retired table encoding"
                                 : strerror(errno));
        return msg;
    }
    if (s->net != NULL)
        net_free(s->net);
    s->net = n;
    s->games = games;
    snprintf(s->from, sizeof s->from, "%s", path);
    s->from_games = games;
    s->cube = rules_has_cube(n->rules);
    s->gammons = n->rules != DMP;
    s->jacoby = n->rules == JACOBY;
    s->encoding = n->shape.encoding;
    char shape[256];
    shape_format(&n->shape, shape, sizeof shape);
    log_line(stdout, "loaded %s: %s, net %s, %llu games", path,
             rules_name(n->rules), shape, (unsigned long long)games);
    return NULL;
}

static const char *cmd_save(Session *s, const char *path) {
    static char msg[1200];
    if (s->net == NULL)
        return "nothing to save: load or train first";
    if (!net_save(s->net, path, s->games)) {
        snprintf(msg, sizeof msg, "cannot write %s: %s", path, strerror(errno));
        return msg;
    }
    return NULL;
}

static bool parse_long(const char *text, long min, long *out) {
    char *end;
    errno = 0;
    long v = strtol(text, &end, 10);
    if (errno != 0 || end == text || *end != '\0' || v < min)
        return false;
    *out = v;
    return true;
}

static const char *cmd_set(Session *s, const char *key, const char *value) {
    long n;
    bool *flag = strcmp(key, "cube use") == 0  ? &s->cube
                 : strcmp(key, "gammons") == 0 ? &s->gammons
                 : strcmp(key, "jacoby") == 0  ? &s->jacoby
                                               : NULL;
    if (flag != NULL) {
        static char msg[64];
        if (strcmp(value, "on") != 0 && strcmp(value, "off") != 0) {
            snprintf(msg, sizeof msg, "%s is on or off", key);
            return msg;
        }
        *flag = strcmp(value, "on") == 0;
    } else if (strcmp(key, "hidden") == 0) {
        char list[256], *save = NULL;
        if (strlen(value) >= sizeof list)
            return "hidden list is too long";
        strcpy(list, value);
        int layers = 0;
        for (char *w = strtok_r(list, ",", &save); w != NULL;
             w = strtok_r(NULL, ",", &save)) {
            if (layers == NET_MAX_LAYERS || !parse_long(w, 1, &n) || n > NET_MAX_UNITS)
                return "hidden is up to 8 widths, each a multiple of 16";
            s->width[layers++] = (int)n;
        }
        if (layers == 0)
            return "hidden needs at least one width";
        s->layers = layers;
    } else if (strcmp(key, "activation") == 0) {
        char list[256], *save = NULL;
        if (strlen(value) >= sizeof list)
            return "activation list is too long";
        strcpy(list, value);
        int count = 0;
        for (char *w = strtok_r(list, ",", &save); w != NULL;
             w = strtok_r(NULL, ",", &save)) {
            if (count == NET_MAX_LAYERS || !activation_parse(w, &s->act[count]))
                return "activation is relu, sigmoid or tanh, up to 8 of them";
            count++;
        }
        if (count == 0)
            return "activation needs at least one entry";
        s->nact = count;
    } else if (strcmp(key, "encoding") == 0) {
        if (!encoding_parse(value, &s->encoding))
            return "encoding is tesauro+derived (or tpd) or tesauro";
    } else if (strcmp(key, "episodes") == 0) {
        if (!parse_long(value, 1, &s->episodes))
            return "episodes is a positive number of games";
    } else if (strcmp(key, "alpha") == 0) {
        char list[384], *save = NULL;
        float rates[NET_MAX_LAYERS + 1];
        if (strlen(value) >= sizeof list)
            return "alpha list is too long";
        strcpy(list, value);
        int count = 0;
        for (char *w = strtok_r(list, ",", &save); w != NULL;
             w = strtok_r(NULL, ",", &save)) {
            char *end;
            double a = strtod(w, &end);
            if (count == NET_MAX_LAYERS + 1 || end == w || *end != '\0' ||
                !(a > 0) || a > 1)
                return "alpha is up to 9 rates, each a number in (0, 1]";
            rates[count++] = (float)a;
        }
        if (count == 0)
            return "alpha needs at least one rate";
        memcpy(s->alpha, rates, sizeof rates);
        s->nalpha = count;
    } else if (strcmp(key, "threads") == 0) {
        if (!parse_long(value, 1, &n) || n > 1024)
            return "threads is 1..1024";
        s->threads = (int)n;
    } else if (strcmp(key, "seed") == 0) {
        char *end;
        errno = 0;
        unsigned long long v = strtoull(value, &end, 10);
        if (errno != 0 || end == value || *end != '\0')
            return "seed is a non-negative number";
        s->seed = v;
    } else if (strcmp(key, "checkpoints") == 0) {
        if (strlen(value) >= sizeof s->checkpoints)
            return "checkpoints path is too long";
        strcpy(s->checkpoints, value);
    } else if (strcmp(key, "checkpoint-every") == 0) {
        if (!parse_long(value, 1, &s->checkpoint_every))
            return "checkpoint-every is a positive number of games";
    } else {
        return "unknown setting";
    }
    return NULL;
}

/* Runs one command. Returns NULL, an error message, or "quit". */
static const char *run(Session *s, char *line) {
    char *words[8];
    int n = 0;
    for (char *w = strtok(line, " \t\r\n"); w != NULL && n < 8;
         w = strtok(NULL, " \t\r\n"))
        words[n++] = w;
    if (n == 0 || words[0][0] == '#')
        return NULL;

    const char *cmd = words[0];
    long a = 0, b = 0;

    if (strcmp(cmd, "quit") == 0 || strcmp(cmd, "exit") == 0)
        return "quit";
    if (strcmp(cmd, "help") == 0) {
        fputs(HELP, stdout);
        return NULL;
    }
    if (strcmp(cmd, "set") == 0) {
        /* A setting's name may be more than one word, as in "cube use". */
        char key[64] = "";
        for (int i = 1; i < n - 1; i++) {
            if (strlen(key) + strlen(words[i]) + 2 > sizeof key)
                return "unknown setting";
            if (i > 1)
                strcat(key, " ");
            strcat(key, words[i]);
        }
        return n >= 3 ? cmd_set(s, key, words[n - 1])
                      : "usage: set <setting> <value>";
    }
    if (strcmp(cmd, "load") == 0)
        return n == 2 ? cmd_load(s, words[1]) : "usage: load <file>";
    if (strcmp(cmd, "save") == 0)
        return n == 2 ? cmd_save(s, words[1]) : "usage: save <file>";
    if (strcmp(cmd, "train") == 0)
        return n == 1 ? cmd_train(s) : "usage: train";
    if (strcmp(cmd, "resume") == 0)
        return n == 2 ? cmd_resume(s, words[1]) : "usage: resume <dir>";
    if (strcmp(cmd, "play") == 0)
        return n == 1 ? cmd_play(s) : "usage: play";
    if (strcmp(cmd, "tui") == 0)
        return n == 1 ? cmd_tui(s) : "usage: tui";
    if (strcmp(cmd, "compare") == 0) {
        if (n < 3 || n > 4 || !parse_long(words[2], 1, &a) ||
            (n == 4 && !parse_long(words[3], 2, &b)))
            return "usage: compare <file|dir> <n> [games], games at least 2";
        return cmd_compare(s, words[1], a, n == 4 ? b : 10000);
    }
    if (strcmp(cmd, "selfplay") == 0)
        return n == 2 && parse_long(words[1], 1, &a) ? cmd_selfplay(s, a)
                                                     : "usage: selfplay <games>";
    if (strcmp(cmd, "bench") == 0) {
        if (n < 2 || n > 3 || !parse_long(words[1], 1, &a) ||
            (n == 3 && !parse_long(words[2], 1, &b)))
            return "usage: bench <threads> [plies]";
        return cmd_bench(s, (int)a, n == 3 ? b : 100000);
    }
    if (strcmp(cmd, "match") == 0)
        return n == 4 && parse_long(words[3], 1, &a)
                   ? cmd_match(s, words[1], words[2], a)
                   : "usage: match <a.net> <b.net> <games>";
    if (strcmp(cmd, "show") == 0)
        return n == 2 ? cmd_show(words[1]) : "usage: show <id>";
    if (strcmp(cmd, "moves") == 0)
        return n == 4 ? cmd_moves(words[1], atoi(words[2]), atoi(words[3]))
                      : "usage: moves <id> <d1> <d2>";
    return "unknown command; try help";
}

/* The prompt's line editing and history, by libedit. The commands typed at
 * the prompt are kept in a file, so the up arrow recalls them in the next
 * session too. Without libedit, the prompt is plain. */
#ifdef FERN_LIBEDIT
enum { HISTORY_MAX = 1000 };

static EditLine *editor;
static History *history_list;
static char history_path[1024];

static char *prompt(EditLine *el) {
    (void)el;
    return "fern> ";
}

/* Puts the terminal back as it was, however fern exits. */
static void prompt_close(void) {
    if (editor != NULL)
        el_end(editor);
    if (history_list != NULL)
        history_end(history_list);
    editor = NULL;
    history_list = NULL;
}
#endif

static void prompt_open(const char *argv0) {
#ifdef FERN_LIBEDIT
    HistEvent ev;
    const char *path = getenv("FERN_HISTORY"), *home = getenv("HOME");

    if (path != NULL)
        snprintf(history_path, sizeof history_path, "%s", path);
    else if (home != NULL)
        snprintf(history_path, sizeof history_path, "%s/.fern_history", home);

    history_list = history_init();
    editor = el_init(argv0, stdin, stdout, stderr);
    if (history_list == NULL || editor == NULL) {
        prompt_close(); /* fall back to the plain prompt */
        return;
    }
    history(history_list, &ev, H_SETSIZE, HISTORY_MAX);
    history(history_list, &ev, H_SETUNIQUE, 1); /* no line twice in a row */
    if (history_path[0] != '\0')
        history(history_list, &ev, H_LOAD, history_path); /* none yet is fine */

    el_set(editor, EL_PROMPT, prompt);
    el_set(editor, EL_EDITOR, "emacs");
    el_set(editor, EL_SIGNAL, 1); /* restore the terminal on a signal */
    el_set(editor, EL_HIST, history, history_list);
    /* Tab completes file names, for load, save, resume and the like:
     * libedit's own completer, which lists the choices on a second Tab. */
    el_set(editor, EL_ADDFN, "fern-complete", "complete a file name",
           _el_fn_complete);
    el_set(editor, EL_BIND, "^I", "fern-complete", NULL);
    el_source(editor, NULL); /* ~/.editrc, if there is one */
    atexit(prompt_close);
#else
    (void)argv0;
#endif
}

/* Reads one command at the prompt into line. False at end of input. */
static bool prompt_line(char *line, size_t size) {
#ifdef FERN_LIBEDIT
    if (editor != NULL) {
        int n;
        const char *got = el_gets(editor, &n);
        if (got == NULL || n <= 0) {
            fputs("\n", stdout);
            return false;
        }
        /* Blank lines are not worth recalling. */
        if (got[strspn(got, " \t\r\n")] != '\0') {
            HistEvent ev;
            history(history_list, &ev, H_ENTER, got);
            /* Written after every command, so a crash or a kill loses
             * nothing. */
            if (history_path[0] != '\0')
                history(history_list, &ev, H_SAVE, history_path);
        }
        snprintf(line, size, "%s", got);
        return true;
    }
#endif
    fputs("fern> ", stdout);
    fflush(stdout);
    return fgets(line, (int)size, stdin) != NULL;
}

/* Hyperthreads slow a ply down, so where the count of real cores is easy to
 * get it is the default. */
static int default_threads(void) {
    int n = (int)sysconf(_SC_NPROCESSORS_ONLN);
#ifdef __APPLE__
    int physical;
    size_t size = sizeof physical;
    if (sysctlbyname("hw.physicalcpu", &physical, &size, NULL, 0) == 0)
        n = physical;
#endif
    return n < 1 ? 1 : n;
}

int main(int argc, char **argv) {
    Session s = {.gammons = true,
                 .encoding = ENC_TPD,
                 .layers = 2,
                 .width = {128, 64},
                 .nact = 1,
                 .act = {ACT_RELU},
                 .episodes = 100000,
                 .nalpha = 1,
                 .alpha = {0.003f},
                 .threads = default_threads(),
                 .seed = (uint64_t)time(NULL),
                 .checkpoint_every = 10000};
    signal(SIGINT, on_signal);
    signal(SIGTERM, on_signal);

    char line[4096];
    FILE *in = stdin;
    const char *name = "line";
    if (argc > 1 && (strcmp(argv[1], "--help") == 0 || strcmp(argv[1], "-h") == 0)) {
        fputs(HELP, stdout);
        return 0;
    }
    if (argc > 2 && strcmp(argv[1], "--exec") == 0) {
        line[0] = '\0';
        for (int i = 2; i < argc; i++) {
            if (strlen(line) + strlen(argv[i]) + 2 > sizeof line) {
                log_line(stderr, "command too long");
                return 2;
            }
            strcat(line, argv[i]);
            strcat(line, " ");
        }
        const char *err = run(&s, line);
        if (err != NULL && strcmp(err, "quit") != 0) {
            log_line(stderr, "%s", err);
            return 2;
        }
        return 0;
    }
    if (argc > 2 || (argc == 2 && argv[1][0] == '-')) {
        fputs("usage: fern [<file> | --exec <command> | --help]\n", stderr);
        return 2;
    }
    if (argc == 2) {
        name = argv[1];
        if ((in = fopen(name, "r")) == NULL) {
            log_line(stderr, "%s: %s", name, strerror(errno));
            return 2;
        }
    }

    bool interactive = in == stdin && isatty(STDIN_FILENO);
    int status = 0;
    if (interactive)
        prompt_open(argv[0]);
    for (int lineno = 1;; lineno++) {
        if (interactive ? !prompt_line(line, sizeof line)
                        : fgets(line, sizeof line, in) == NULL)
            break;
        /* Ctrl-C at the prompt only clears the line; it must not stop the
         * next training run before it starts. */
        if (interactive)
            stopping = 0;
        const char *err = run(&s, line);
        if (err == NULL)
            continue;
        if (strcmp(err, "quit") == 0)
            break;
        if (interactive) {
            printf("%s\n", err);
        } else {
            log_line(stderr, "%s %d: %s", name, lineno, err);
            status = 1;
            break;
        }
        if (stopping)
            break;
    }
    if (in != stdin)
        fclose(in);
    if (s.net != NULL)
        net_free(s.net);
    return status;
}
