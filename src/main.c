/* The command reader. fern reads one command per line from stdin, with a
 * prompt when that is a terminal; fern <file> reads them from a file; fern
 * --exec <command> runs one. A script stops at its first error, since a
 * training job has nobody to ask. */
#include <errno.h>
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

#include "expand.h"
#include "game.h"
#include "net.h"
#include "rng.h"
#include "state.h"

static const char HELP[] =
    "fern                           commands from stdin, one per line\n"
    "fern <file>                    commands from a file\n"
    "fern --exec <command>          one command\n"
    "set doubling on|off            cube in play (default off)\n"
    "set gammons on|off|jacoby      gammons count (default on)\n"
    "set hidden <w1,w2,...>         hidden widths, multiples of 16 (default 128,64)\n"
    "set activation <a1,a2,...>     relu|sigmoid|tanh per layer, or one for all\n"
    "set episodes <games>           games to train to (default 100000)\n"
    "set alpha <rate>               learning rate (default 0.003)\n"
    "set threads <n>                threads for training (default: physical\n"
    "                               cores on macOS, else online processors)\n"
    "set seed <n>                   dice and initial weights (default: time)\n"
    "set checkpoints <dir>          a new directory for the run\n"
    "set checkpoint-every <games>   (default 10000)\n"
    "load <file>                    weights to start from, or to play\n"
    "save <file>                    write the weights\n"
    "train                          TD self-play to episodes; writes config.json,\n"
    "                               latest.net and <games>.net to checkpoints\n"
    "resume <dir>                   continue a run from its directory\n"
    "play                           a game against the net, or a random mover\n"
    "selfplay <games>               random vs random, with statistics\n"
    "bench <threads> [plies]        time training from random weights\n"
    "show <id>                      draw a position (gnubg position ID)\n"
    "moves <id> <d1> <d2>           the legal plays of a roll\n"
    "quit\n";

typedef struct {
    bool doubling;
    int gammons; /* 0 off, 1 on, 2 jacoby */
    int layers;
    int width[NET_MAX_LAYERS];
    int nact; /* activations given: one for all layers, or one each */
    Activation act[NET_MAX_LAYERS];
    long episodes;
    float alpha;
    int threads;
    uint64_t seed;
    char checkpoints[1024];
    long checkpoint_every;
    Net *net;
    uint64_t games; /* that trained net */
} Session;

enum { GAMMONS_OFF, GAMMONS_ON, GAMMONS_JACOBY };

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
    if (!s->doubling && s->gammons == GAMMONS_ON)
        *rules = CUBELESS;
    else if (!s->doubling && s->gammons == GAMMONS_OFF)
        *rules = DMP;
    else if (s->doubling && s->gammons == GAMMONS_ON)
        *rules = CUBEFUL;
    else if (s->doubling && s->gammons == GAMMONS_JACOBY)
        *rules = JACOBY;
    else if (s->doubling)
        return "doubling on with gammons off is not a game; try jacoby";
    else
        return "jacoby needs doubling on; without a cube, gammons are off";
    return NULL;
}

/* The shape a new net gets from the session. */
static const char *shape_of(const Session *s, NetShape *shape) {
    shape->layers = s->layers;
    for (int k = 0; k < s->layers; k++) {
        shape->width[k] = s->width[k];
        shape->act[k] = s->nact == 1 ? s->act[0] : s->act[k];
    }
    if (s->nact != 1 && s->nact != s->layers)
        return "activation needs one entry, or one per hidden layer";
    return shape_check(shape);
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

    printf("%s, seed %llu, %ld games in %.2fs (%.0f games/s, %.0f plies/s)\n",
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
    Rng rng = rng_seed(1);
    Net *net = net_new(1, rules, &shape);
    Trainer *t = trainer_new(net, threads, s->alpha);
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

    printf("%s, %d threads: %.1f us/ply, %.0f plies/s, %ld games\n",
           rules_name(rules), threads, secs * 1e6 / (double)plies,
           (double)plies / secs, games);
    trainer_free(t);
    net_free(net);
    return NULL;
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

/* alpha as the user wrote it where that reads back to the same float, else
 * with enough digits that it does. */
static void format_alpha(float alpha, char *out, size_t size) {
    snprintf(out, size, "%g", (double)alpha);
    if ((float)strtod(out, NULL) != alpha)
        snprintf(out, size, "%.9g", (double)alpha);
}

/* The run's settings, so that resume needs nothing but the directory. */
static const char *write_config(const Session *s) {
    static char path[2048], msg[2304];
    char alpha[32], hidden[256] = "", activation[256] = "";
    const NetShape *sh = &s->net->shape;
    format_alpha(s->alpha, alpha, sizeof alpha);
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
                "  \"version\": 1,\n"
                "  \"doubling\": \"%s\",\n"
                "  \"gammons\": \"%s\",\n"
                "  \"hidden\": [%s],\n"
                "  \"activation\": [%s],\n"
                "  \"episodes\": %ld,\n"
                "  \"alpha\": %s,\n"
                "  \"threads\": %d,\n"
                "  \"seed\": %llu,\n"
                "  \"checkpoint-every\": %ld\n"
                "}\n",
                s->doubling ? "on" : "off",
                s->gammons == GAMMONS_ON    ? "on"
                : s->gammons == GAMMONS_OFF ? "off"
                                            : "jacoby",
                hidden, activation, s->episodes, alpha, s->threads,
                (unsigned long long)s->seed, s->checkpoint_every) < 0 ||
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

    /* threads is left to the session: it belongs to the machine, not the run. */
    static const char *const keys[] = {"doubling", "gammons", "hidden",
                                       "activation", "episodes", "alpha",
                                       "seed", "checkpoint-every"};
    for (size_t i = 0; i < sizeof keys / sizeof keys[0]; i++) {
        char value[256];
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
    if (s->net != NULL && s->net->rules != rules)
        return "the loaded net was trained under other rules";
    if (s->checkpoints[0] == '\0')
        return "set checkpoints <dir> first";
    if (mkdir(s->checkpoints, 0777) != 0) {
        snprintf(msg, sizeof msg, "%s: %s%s", s->checkpoints, strerror(errno),
                 errno == EEXIST ? "; use resume to continue a run" : "");
        return msg;
    }
    if (s->net == NULL) {
        NetShape shape;
        err = shape_of(s, &shape);
        if (err != NULL)
            return err;
        s->net = net_new(s->seed, rules, &shape);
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
    err = cmd_load(s, path);
    if (err != NULL)
        return err;
    if (s->net->rules != rules)
        return "latest.net does not match config.json";
    return train_run(s, rules);
}

static const char *train_run(Session *s, Rules rules) {
    const char *err = NULL;
    if ((long)s->games >= s->episodes) {
        printf("already trained to %llu games\n", (unsigned long long)s->games);
        return NULL;
    }

    /* A resumed run throws different dice from a fresh one of the same seed,
     * which is what is wanted: it is a continuation, not a replay. */
    Rng rng = rng_seed(s->seed ^ s->games);
    Trainer *t = trainer_new(s->net, s->threads, s->alpha);
    Game g;
    long plies = 0, drops = 0, since = 0;
    double start = now();

    char shape[256];
    shape_format(&s->net->shape, shape, sizeof shape);
    printf("%s, net %s: training to %ld games from %llu, alpha %g, %d "
           "threads, seed %llu\n",
           rules_name(rules), shape, s->episodes, (unsigned long long)s->games,
           (double)s->alpha, s->threads, (unsigned long long)s->seed);
    fflush(stdout);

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
        printf("games %8llu  plies/s %6.0f  drops %5.1f%%  vs random: win "
               "%5.1f%% pts %+.3f\n",
               (unsigned long long)s->games, (double)plies / secs,
               100.0 * (double)drops / (double)since, 100 * win_rate, ppg);
        fflush(stdout);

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
        printf("stopped by signal at %llu games\n",
               (unsigned long long)s->games);
    return err;
}

static const char *cmd_load(Session *s, const char *path) {
    static char msg[1200];
    uint64_t games;
    Net *n = net_load(path, &games);
    if (n == NULL) {
        snprintf(msg, sizeof msg, "cannot load %s: %s", path,
                 errno == EINVAL ? "not a checkpoint of this net" : strerror(errno));
        return msg;
    }
    if (s->net != NULL)
        net_free(s->net);
    s->net = n;
    s->games = games;
    s->doubling = rules_has_cube(n->rules);
    s->gammons = n->rules == DMP        ? GAMMONS_OFF
                 : n->rules == JACOBY ? GAMMONS_JACOBY
                                      : GAMMONS_ON;
    char shape[256];
    shape_format(&n->shape, shape, sizeof shape);
    printf("loaded %s: %s, net %s, %llu games\n", path, rules_name(n->rules),
           shape, (unsigned long long)games);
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
    if (strcmp(key, "doubling") == 0) {
        if (strcmp(value, "on") != 0 && strcmp(value, "off") != 0)
            return "doubling is on or off";
        s->doubling = value[1] == 'n';
    } else if (strcmp(key, "gammons") == 0) {
        if (strcmp(value, "on") == 0)
            s->gammons = GAMMONS_ON;
        else if (strcmp(value, "off") == 0)
            s->gammons = GAMMONS_OFF;
        else if (strcmp(value, "jacoby") == 0)
            s->gammons = GAMMONS_JACOBY;
        else
            return "gammons is on, off or jacoby";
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
    } else if (strcmp(key, "episodes") == 0) {
        if (!parse_long(value, 1, &s->episodes))
            return "episodes is a positive number of games";
    } else if (strcmp(key, "alpha") == 0) {
        char *end;
        double a = strtod(value, &end);
        if (end == value || *end != '\0' || !(a > 0) || a > 1)
            return "alpha is a number in (0, 1]";
        s->alpha = (float)a;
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
    if (strcmp(cmd, "set") == 0)
        return n == 3 ? cmd_set(s, words[1], words[2])
                      : "usage: set <setting> <value>";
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
    if (strcmp(cmd, "selfplay") == 0)
        return n == 2 && parse_long(words[1], 1, &a) ? cmd_selfplay(s, a)
                                                     : "usage: selfplay <games>";
    if (strcmp(cmd, "bench") == 0) {
        if (n < 2 || n > 3 || !parse_long(words[1], 1, &a) ||
            (n == 3 && !parse_long(words[2], 1, &b)))
            return "usage: bench <threads> [plies]";
        return cmd_bench(s, (int)a, n == 3 ? b : 100000);
    }
    if (strcmp(cmd, "show") == 0)
        return n == 2 ? cmd_show(words[1]) : "usage: show <id>";
    if (strcmp(cmd, "moves") == 0)
        return n == 4 ? cmd_moves(words[1], atoi(words[2]), atoi(words[3]))
                      : "usage: moves <id> <d1> <d2>";
    return "unknown command; try help";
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
    Session s = {.gammons = GAMMONS_ON,
                 .layers = 2,
                 .width = {128, 64},
                 .nact = 1,
                 .act = {ACT_RELU},
                 .episodes = 100000,
                 .alpha = 0.003f,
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
                fputs("command too long\n", stderr);
                return 2;
            }
            strcat(line, argv[i]);
            strcat(line, " ");
        }
        const char *err = run(&s, line);
        if (err != NULL && strcmp(err, "quit") != 0) {
            fprintf(stderr, "%s\n", err);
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
            fprintf(stderr, "%s: %s\n", name, strerror(errno));
            return 2;
        }
    }

    bool interactive = in == stdin && isatty(STDIN_FILENO);
    int status = 0;
    for (int lineno = 1;; lineno++) {
        if (interactive) {
            fputs("fern> ", stdout);
            fflush(stdout);
        }
        if (fgets(line, sizeof line, in) == NULL)
            break;
        const char *err = run(&s, line);
        if (err == NULL)
            continue;
        if (strcmp(err, "quit") == 0)
            break;
        if (interactive) {
            printf("%s\n", err);
        } else {
            fprintf(stderr, "%s %d: %s\n", name, lineno, err);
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
