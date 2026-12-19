/* The command reader. fern reads one command per line from stdin, with a
 * prompt when that is a terminal; fern <file> reads them from a file; fern
 * --exec <command> runs one. A script stops at its first error, since a
 * training job has nobody to ask. */
#define _POSIX_C_SOURCE 200809L
#ifdef __APPLE__
#define _DARWIN_C_SOURCE
#endif
#include <dirent.h>
#include <errno.h>
#include <limits.h>
#include <math.h>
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

#include "bearoff.h"
#include "config.h"
#include "expand.h"
#include "game.h"
#include "gnubg.h"
#include "gui.h"
#include "match.h"
#include "net.h"
#include "puretd.h"
#include "rng.h"
#include "state.h"
#include "table.h"
#include "log.h"
#include "rollout.h"
#include "sample.h"
#include "gpu.h"
#include "lockstep.h"
#include "lookahead.h"
#include "noise.h"
#include "score.h"
#include "search.h"

static const char HELP[] =
    "fern                           commands from stdin, one per line\n"
    "fern <file>                    commands from a file\n"
    "fern --exec <command>          one command\n"
    "Scripts stop on errors or signals; signal exit status is 128 + signal.\n"
    "Ctrl-C returns to an interactive prompt; SIGTERM exits.\n"
    "help [<prefix>]                this, or the commands that start with it\n"
    "\n"
    "The game, as in gnubg. You are X, player 1; fern is O, player 0, playing\n"
    "the loaded net, or without one a random mover.\n"
    "new game | new session         start a game; a session clears the score\n"
    "roll | r                       roll the dice\n"
    "move <play> | <play>           make a play, as in 13/8 6/5 or bar/20*;\n"
    "                               a source alone plays one die: 13(2) 6(2)\n"
    "                               with 3-3, 24/18 13 with 6-5, 3 2 to bear off\n"
    "double | take | drop           the cube (pass also drops)\n"
    "d | t | d                      double on roll, take, drop when doubled\n"
    "resign [gammon|backgammon]     offer to end the game for that much\n"
    "accept | reject                answer a resignation, or else the cube\n"
    "agree | decline                answer a resignation\n"
    "play                           make the computer move now\n"
    "end game                       the computer plays out the game\n"
    "hint [count]                   the net's best plays, or its cube action\n"
    "show board [<position ID>]     draw the game, or a position\n"
    "show pipcount|cube|dice|turn|score|player|tutor|quiz\n"
    "set board <position ID>        the checkers, from the side on roll\n"
    "set turn <player>              who is on roll: 0, 1 or a name\n"
    "set matchid <match ID>         gnubg's: cube, roller, dice, score\n"
    "set dice <d1> <d2>             the roll of the side on roll\n"
    "set cube value <n>             a power of 2\n"
    "set cube owner <player>|centre\n"
    "set player <player> human|fern|name <name>\n"
    "set tutor off|blunder|bad|doubtful|<loss>\n"
    "                               tell of your choices that lose this much\n"
    "                               or more: 0.08, 0.04, 0.02, or a loss\n"
    "quiz                           after a game, your errors asked again: play,\n"
    "                               double, roll, take or drop to answer\n"
    "give up | end quiz             see the answer; leave the quiz\n"
    "set quiz off|blunder|bad|doubtful|<loss>\n"
    "                               what is an error, as set tutor (default\n"
    "                               doubtful, or off in a script)\n"
    "set quiz ply <n>               the depth errors are judged at, 0..4\n"
    "                               (default 0)\n"
    "gui [port]                     the prompt and board in a browser, at\n"
    "                               http://127.0.0.1:<port>/ (default 8086;\n"
    "                               0 picks a free port), until Ctrl-C\n"
    "                               the page keeps the game in its URL\n"
    "                               FERN_GUI_HTML: read this file on refresh\n"
    "                               instead of serving the embedded page\n"
    "\n";

/* The second half, as one literal would pass the length C requires
 * compilers to take. */
static const char HELP_NET[] =
    "The rules and the net.\n"
    "show <setting>                 the value of a setting below: jacoby,\n"
    "                               seed and threads in gnubg's words, the\n"
    "                               rest as config.json holds them; hidden,\n"
    "                               activation and encoding the loaded net's\n"
    "                               if there is one\n"
    "show settings                  all of them as a JSON object, those of\n"
    "                               config.json first and in its order\n"
    "set cube use on|off            cube in play (default off)\n"
    "set gammons on|off             gammons count (default on)\n"
    "set jacoby on|off              gammons count only once the cube is turned\n"
    "                               (default off; needs the cube and gammons)\n"
    "set beavers 0                  no beavers: fern allows none\n"
    "set hidden <w1,w2,...>         hidden widths, multiples of 16 (default 128,64)\n"
    "set activation <a1,a2,...>     relu|sigmoid|tanh per layer, or one for all\n"
    "set encoding <name>            the net's input: tesauro, from speedy\n"
    "                               (the only one; the default)\n"
    "set episodes <games>           games to train to (default 100000)\n"
    "set alpha <rate>[,<rate>...]   learning rate (default 0.003): one for\n"
    "                               all layers, or one per hidden layer then\n"
    "                               the output, input layer first\n"
    "set backup <how>               the target's rolls: bellman, all 21\n"
    "                               (default); sextet, a balanced six; or\n"
    "                               sampled, the one thrown\n"
    "set clamp on|off               clamp each TD target to what the rules\n"
    "                               can be worth, 3 or 1 under dmp (default\n"
    "                               off)\n"
    "set schedule <how>             the rates over the run's games: constant\n"
    "                               (default), or linear or cosine down to\n"
    "                               schedule end times alpha at episodes\n"
    "set schedule end <f>           that factor, in [0, 1] (default 0.1)\n"
    "set warmup <games>             the rates ramp from 0.1 times up over a\n"
    "                               run's first games (default 0)\n"
    ;

/* The training settings, its own literal for the same reason. */
static const char HELP_TRAIN[] =
    "set optimizer <name>           sgd (default), momentum or adam\n"
    "set batch <n>                  updates averaged into each step (default 1)\n"
    "set momentum <m>               the momentum optimizer's (default 0.9)\n"
    "set adam beta1 <b>             adam's first moment decay (default 0.9)\n"
    "set adam beta2 <b>             adam's second moment decay (default 0.999)\n"
    "set adam epsilon <e>           adam's denominator floor (default 1e-8)\n"
    "set weight-decay <d>           shrinks weights by rate * d a step\n"
    "                               (default 0)\n"
    "set init <scale>|he|xavier     a new net's weights: uniform on\n"
    "                               -scale..scale (default 0.1), or He's or\n"
    "                               Glorot's scale per layer\n"
    "set threads <n>                threads for training (default: physical\n"
    "                               cores on macOS, else online processors)\n"
    "set seed <n>                   dice and initial weights (default: time)\n"
    "set checkpoints <dir>          a new directory for the run\n"
    "set checkpoint-every <games>   (default 10000)\n"
    "set train ply <n>              each turn's depth, cube and play, 0..2\n"
    "                               (default 0); above 0 the target is the\n"
    "                               search's backup, at 2 as train target\n"
    "                               says, and backup is bellman\n"
    "set train play-candidates <n>  plays its search considers (default 8)\n"
    "set train play-delta <eq>      ... within this of the best (default 0.16)\n"
    "set train target mean|h1|h2    at train ply 2, what both updates train\n"
    "                               toward: the mean of the 2-ply and 1-ply\n"
    "                               backups, the 1-ply one alone (0-ply's\n"
    "                               Bellman backup) or the 2-ply one alone\n"
    "                               (default mean)\n"
    "set slots <S>                  games trained in lockstep, each a ply\n"
    "                               a step, every evaluation of a step in one\n"
    "                               batch (default 1)\n"
    "set gpu off|on|learn           evaluate those batches on a GPU, and with\n"
    "                               learn take the optimizer's steps there\n"
    "                               too, a batch's mean gradient a step; in a\n"
    "                               fern built with make CUDA=1 (default off)\n"
    "load weights <file>            weights to start from, or to play; a run\n"
    "                               may start from a net of simpler rules, in\n"
    "                               the order dmp, cubeless, cubeful, jacoby\n"
    "save weights <file>            write the weights\n"
    "widen <w1,w2,...>              the loaded net with wider hidden layers,\n"
    "                               computing what it did (Net2Net); seed\n"
    "                               picks the units that new ones copy\n"
    "deepen <after> [<width>]       the loaded net with a relu layer added\n"
    "                               after hidden layer <after>, as wide or\n"
    "                               <width> wide, computing what it did;\n"
    "                               after relu only, narrower only last\n"
    "train                          TD self-play to episodes; writes config.json,\n"
    "                               latest.net and <games>.net to checkpoints\n"
    "resume <dir>                   continue a run from its directory\n"
    "compare <file|dir> <n> [games] a checkpoint, or a run's newest, against\n"
    "                               the n before it in its directory (default\n"
    "                              10000 games each, on the dice of the seed)\n"
    "selfplay <games>               random vs random, with statistics\n"
    "bench <threads> [plies]        time training from random weights\n";

/* The third part's matches, kept apart for C's limit on a string's length. */
static const char HELP_MATCH[] =
    "match <a> <b> <games> [<every>]\n"
    "                               a against b, an even number of games in\n"
    "                               pairs with the same dice and the sides\n"
    "                               swapped; uses seed and threads. A side\n"
    "                               is a checkpoint, gnubg or gnubg:<plies>,\n"
    "                               puretd:<export>, or pubeval; with no\n"
    "                               checkpoint, under the session's rules.\n"
    "                               With <every>, a line on the games so\n"
    "                               far after each <every> of them. Lines\n"
    "                               follow on how each side's wins ended\n"
    "set gnubg <path>               the gnubg program (default gnubg)\n"
    "set match reference <net>|off  a checkpoint or puretd:<export> of the\n"
    "                               match's rules whose luck of each roll\n"
    "                               match takes out, for a luck-adjusted\n"
    "                               ppg with a smaller se (default off)\n"
    "moves <id> <d1> <d2>           the legal plays of a roll\n"
    "quit | exit\n"
    "\n";

/* The fourth part, the bearoff databases. */
static const char HELP_BEAROFF[] =
    "\n"
    "Bearoff databases: exact values of races, under one of the rules.\n"
    "bearoff build <C> <P> <file>   solve the races of up to C checkers a\n"
    "                               side, all on points 1 to P (P <= 12),\n"
    "                               under the session's rules; uses threads\n"
    "load bearoff <file>            exact values for the races it covers, in\n"
    "                               the game, hint, match, compare, sample,\n"
    "                               score and rollout; it must be of their\n"
    "                               rules\n"
    "unload bearoff                 back to the net alone\n"
    "set bearoff training <how>     off (default); backup, exact targets\n"
    "                               where a successor is covered; or stop,\n"
    "                               which also ends each game at the\n"
    "                               database, so the net comes to need it\n"
    "set bearoff requirement on|off a net trained by stop refuses to play\n"
    "                               without its database (default on); off\n"
    "                               lets it, with a warning\n"
    ;

/* The third part, the rollout benchmarks. */
static const char HELP_BENCH[] =
    "Rollout benchmarks (docs/rollouts.md), of the loaded net.\n"
    "sample <games> <out>           self-play that writes the hard decisions\n"
    "                               it meets to out, and the games that met\n"
    "                               them to out.games; uses seed and threads\n"
    "                               both output paths must be new\n"
    "set sample decisions <n>|off   play games until n records are kept,\n"
    "                               games then the most (default off)\n"
    "set sample ply <n>             the sampler's search depth, 0..4 (default 2)\n"
    "set sample play-candidates <n> plays its search considers (default 8)\n"
    "set sample play-delta <eq>     ... within this of the best (default 0.16)\n"
    "set sample candidates <n>      most candidates recorded, 2 or more\n"
    "                               (default 8)\n"
    "set sample delta <eq>          ... within this of the best (default 0.16)\n"
    "set sample cube-delta <eq>     how close a cube decision is kept\n"
    "                               (default 0.16)\n"
    "rollout <sample> <out> [<i>/<k>]  rolls out a sample's decisions, or\n"
    "                               shard i of k of them, appending each to\n"
    "                               out when done; run again to continue\n"
    "set rollout games <n>          games per alternative, a multiple of 1296\n"
    "                               (default 1296)\n"
    "set rollout truncate <T>|off   stop each game after T plies, 2 or more,\n"
    "                               and score it by the net (default off)\n"
    "set rollout vr on|off          variance reduction (default on)\n"
    "score-run <bench> <dir> [<every>]  each numbered checkpoint of a run, or\n"
    "                               every <every> games of them, on a\n"
    "                               benchmark, oldest first, each against the\n"
    "                               one before by the paired difference\n"
    "score <bench> <a.net> <b.net>  two nets on the same decisions: a's loss\n"
    "                               less b's, with the error of the paired\n"
    "                               difference; the session's net is left be.\n"
    "                               Either may be puretd:<export>, at 0-ply.\n"
    "                               The moves where neither missed are split\n"
    "                               by class: contact, pips behind, checkers\n"
    "                               back, and where the cube lies; with set\n"
    "                               score cap, each loss in those lines\n"
    "                               counts as at most the cap\n"
    "score <bench> [<details>]      the equity the loaded net gives up on a\n"
    "                               benchmark, at set score ply, by kind of\n"
    "                               decision; with <bench>.games, which\n"
    "                               rollout and merge copy from the sample,\n"
    "                               the errors resample whole games\n"
    "noise <positions>              how noisy the loaded net's TD gradient is\n"
    "                               under each backup, from self-play, and\n"
    "                               the batch it wants: the noise scale\n"
    "                               tr(Sigma) / |G|^2, per layer and in all\n"
    "set score ply <n>              the engine's depth, 0..4 (default 0)\n"
    "set score play-candidates <n>  plays its search considers (default 8)\n"
    "set score play-delta <eq>      ... within this of the best (default 0.16)\n"
    "set score cap <eq>|off         the cap on a loss where neither missed in\n"
    "                               score <bench> <a> <b> (default off)\n"
    "merge <out> <sample> <shard>...  the shards of a rollout as one\n"
    "                               benchmark, in the sample's order; or\n"
    "                               merge <out> <sample> <pattern> <k>, the\n"
    "                               pattern's %d each shard's number\n";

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
    Backup backup;
    bool clamp; /* the TD targets, to net_target_bound */
    NetSchedule schedule; /* the rates' factor over the run's games */
    uint64_t start; /* the games the run started from, where it begins */
    float alpha[NET_MAX_LAYERS + 1];
    NetTraining training; /* all but the rates, which are alpha */
    NetInit init;
    int threads;
    uint64_t seed;
    char checkpoints[1024];
    long checkpoint_every;
    int slots; /* games trained in lockstep */
    int train_ply, train_play_candidates; /* each turn's depth, and filter */
    double train_play_delta;
    LockstepTarget train_target; /* at train ply 2 */
    int gpu;   /* a GpuUse: their batches on a GPU, and learning there */
    Net *net;
    uint64_t games; /* that trained net */
    char from[1024];    /* the checkpoint a new run started from, if any */
    uint64_t from_games; /* that trained it */
    uint64_t net_hash;  /* of the loaded checkpoint's bytes */
    bool net_hashed;    /* the loaded net is a checkpoint, not trained here */
    Table *table;       /* the game at the prompt */
    int sample_ply, sample_play_candidates, sample_candidates;
    long sample_decisions; /* 0 for off */
    double sample_play_delta, sample_delta, sample_cube_delta;
    int score_ply, score_play_candidates;
    double score_play_delta;
    double score_cap; /* score <bench> <a> <b>'s cap on a loss, 0 for none */
    long rollout_games;
    int rollout_truncate; /* 0 for off */
    bool rollout_vr;
    Bearoff *bearoff;   /* load bearoff's, or NULL */
    char bearoff_path[1024];
    bool bearoff_requirement; /* a dependent net needs its database */
    BearoffTraining bearoff_training;
    char gnubg[1024];   /* the program match runs as gnubg */
    char match_reference[1024]; /* its luck adjusts match, or "" */
} Session;

/* set gpu: off, the batches evaluated on it, or that and the learner. */
enum GpuUse { GPU_OFF, GPU_ON, GPU_LEARN };
static const char *const GPU_USES[] = {"off", "on", "learn"};

static StopFlag stopping;

static const char *requirement_met(const Session *s, const Net *n,
                                   const char *what);
static const char *bearoff_agrees(const Bearoff *b, Rules rules,
                                  const char *what);

static void on_signal(int sig) {
    atomic_store_explicit(&stopping, sig, memory_order_relaxed);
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

/* The learning rates and optimizer for a net of the given shape. */
static const char *training_of(const Session *s, const NetShape *shape,
                               NetTraining *training) {
    if (s->nalpha != 1 && s->nalpha != shape->layers + 1)
        return "alpha needs one rate, or one per hidden layer and the output";
    *training = s->training;
    training->alpha = net_rates(s->alpha[0]);
    for (int k = 0; k < s->nalpha; k++)
        training->alpha.rate[k] = s->alpha[k];
    return training_check(training);
}

/* A float with enough digits to read back as the same float. */
static void format_float(float v, char *out, size_t size) {
    snprintf(out, size, "%g", (double)v);
    if ((float)strtod(out, NULL) != v)
        snprintf(out, size, "%.9g", (double)v);
}

/* The optimizer and its settings, for the log: "sgd", "momentum 0.9 batch
 * 16", "adam 0.9,0.999,1e-08 decay 0.0001", adam's being beta1, beta2 and
 * epsilon. */
static void format_optimizer(const NetTraining *t, char *out, size_t size) {
    char m[32], b1[32], b2[32], eps[32], wd[32];
    format_float(t->momentum, m, sizeof m);
    format_float(t->beta1, b1, sizeof b1);
    format_float(t->beta2, b2, sizeof b2);
    format_float(t->epsilon, eps, sizeof eps);
    format_float(t->weight_decay, wd, sizeof wd);
    int used = t->optimizer == OPT_SGD ? snprintf(out, size, "sgd")
               : t->optimizer == OPT_MOMENTUM
                   ? snprintf(out, size, "momentum %s", m)
                   : snprintf(out, size, "adam %s,%s,%s", b1, b2, eps);
    if (used >= 0 && (size_t)used < size && t->batch > 1)
        used += snprintf(out + used, size - (size_t)used, " batch %d",
                         t->batch);
    if (used >= 0 && (size_t)used < size && t->weight_decay > 0)
        snprintf(out + used, size - (size_t)used, " decay %s", wd);
}

/* The rates as "0.003" or "0.004,0.002,0.001", each with enough digits to
 * read back as the same float. */
static void format_alpha(const Session *s, const char *sep, char *out,
                         size_t size) {
    out[0] = '\0';
    for (int k = 0; k < s->nalpha; k++) {
        char one[32];
        format_float(s->alpha[k], one, sizeof one);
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
        int won = game_run_stop(&g, &rng, players, e, &stopping);
        if (won == 0)
            break;
        points += won;
        by_kind[state_win_value(&g.state)]++; /* 0 means a dropped cube */
        wins[g.winner]++;
        plies += g.plies;
    }
    double secs = now() - start;
    expansion_free(e);
    if (stopping)
        return "selfplay stopped by signal";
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

/* The session's GPU for a lockstep of t's on net, or NULL with *err set:
 * nothing if set gpu is off. */
static Gpu *gpu_for(const Session *s, Lockstep *l, const Net *net,
                    const NetTraining *training, const char **err) {
    static char why[320];
    char e[256];
    *err = NULL;
    if (s->gpu == GPU_OFF)
        return NULL;
    Gpu *gpu = gpu_new(net, e, sizeof e);
    if (gpu != NULL && s->gpu == GPU_LEARN &&
        !gpu_learn(gpu, net, training, e, sizeof e)) {
        gpu_free(gpu);
        gpu = NULL;
    }
    if (gpu == NULL) {
        snprintf(why, sizeof why, "gpu: %s", e);
        *err = why;
        return NULL;
    }
    if (s->gpu == GPU_LEARN)
        lockstep_use_gpu_learner(l, gpu);
    else
        lockstep_use_gpu(l, gpu);
    return gpu;
}

static bool bench_game_ended(void *ctx, const Game *g, int points,
                             bool covered) {
    (void)g;
    (void)points;
    (void)covered;
    (*(long *)ctx)++;
    return true;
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
    NetTraining training;
    err = training_of(s, &shape, &training);
    if (err != NULL)
        return err;
    Net *net = net_new_init(1, rules, &shape, &s->init);
    Trainer *t = trainer_new(net, threads, &training);
    t->backup = s->backup;
    t->clamp = s->clamp;
    if (s->train_ply > 0 && s->backup != BACKUP_BELLMAN) {
        trainer_free(t);
        net_free(net);
        return "train ply above 0 needs backup bellman: its targets are "
               "the search's full backups";
    }
    Lockstep *l = lockstep_new(t, rules, s->slots, 1);
    lockstep_set_ply(l, s->train_ply, s->train_play_candidates,
                     s->train_play_delta);
    lockstep_set_target(l, s->train_target);
    Gpu *gpu = gpu_for(s, l, net, &training, &err);
    if (err != NULL) {
        lockstep_free(l);
        trainer_free(t);
        net_free(net);
        return err;
    }
    long done = 0, games = 0;

    double start = now();
    while (done < plies && !stopping)
        lockstep_step(l, bench_game_ended, &games, &done);
    double secs = now() - start;
    LockstepTimes tm = lockstep_times(l);
    GpuTimes gt = gpu != NULL ? gpu_times(gpu) : (GpuTimes){0};
    lockstep_free(l);
    gpu_free(gpu);

    if (stopping) {
        trainer_free(t);
        net_free(net);
        return "bench stopped by signal";
    }
    char ply[32] = "";
    if (s->train_ply > 0)
        snprintf(ply, sizeof ply, ", train ply %d", s->train_ply);
    log_line(stdout, "%s, %s backup%s, %d slots%s, %d threads: "
             "%.1f us/ply, %.0f plies/s, %ld games",
             rules_name(rules), backup_name(s->backup), ply, s->slots,
             s->gpu == GPU_LEARN ? " learning on the gpu"
             : s->gpu == GPU_ON  ? " on the gpu"
                                 : "", threads,
             secs * 1e6 / (double)done, (double)done / secs, games);
    /* Where the time went, in microseconds a ply. */
    double per = 1e6 / (double)(done > 0 ? done : 1);
    log_line(stdout, "bench: us/ply cube eval %.1f update %.1f, expand %.1f, "
             "gather %.1f, eval %.1f, update %.1f; %.0f states/step",
             tm.cube_eval * per, tm.cube_update * per, tm.expand * per,
             tm.gather * per, tm.eval * per, tm.update * per,
             (double)tm.states / (double)(tm.steps > 0 ? tm.steps : 1));
    if (s->gpu != GPU_OFF)
        log_line(stdout, "bench: gpu us/ply weights %.1f, states %.1f, "
                 "kernels %.1f, values %.1f, learn %.1f; %ld batches, "
                 "%ld steps, %.0f ns/position in kernels",
                 gt.upload * per, gt.to_device * per, gt.kernels * per,
                 gt.to_host * per, gt.learn * per, gt.batches, gt.steps,
                 gt.kernels * 1e9 / (double)(gt.positions ? gt.positions : 1));
    trainer_free(t);
    net_free(net);
    return NULL;
}

/* Why net_load refused a file, from its errno. */
static const char *load_error(int err) {
    return err == ENOTSUP  ? "a net of a retired encoding (the table or "
                             "tesauro+derived); train a tesauro net"
           : err == EINVAL ? "not a checkpoint of this net"
                           : strerror(err);
}

static bool parse_long(const char *text, long min, long *out);

/* A side of a match as the command names it: gnubg, gnubg:<plies>,
 * puretd:<file>, pubeval, or else a fern checkpoint. *puretd and *net get
 * what was loaded, for the caller to free. */
static const char *engine_parse(const Session *s, const char *spec,
                                Engine *en, Net **net, PuretdNet **puretd) {
    static char msg[1400];
    *en = (Engine){.kind = ENGINE_NET};
    if (strcmp(spec, "pubeval") == 0) {
        en->kind = ENGINE_PUBEVAL;
        return NULL;
    }
    if (strcmp(spec, "gnubg") == 0 || strncmp(spec, "gnubg:", 6) == 0) {
        long plies = 0;
        if (spec[5] == ':' &&
            (!parse_long(spec + 6, 0, &plies) || plies > GNUBG_PLIES_MAX))
            return "gnubg plies are 0..7, as in gnubg:2";
        *en = (Engine){.kind = ENGINE_GNUBG, .path = s->gnubg,
                       .plies = (int)plies};
        return NULL;
    }
    if (strncmp(spec, "puretd:", 7) == 0) {
        *puretd = puretd_load(spec + 7, msg, sizeof msg);
        if (*puretd == NULL)
            return msg;
        *en = (Engine){.kind = ENGINE_PURETD, .puretd = *puretd};
        return NULL;
    }
    uint64_t trained;
    *net = net_load(spec, &trained);
    if (*net == NULL) {
        snprintf(msg, sizeof msg, "cannot load %s: %s", spec,
                 load_error(errno));
        return msg;
    }
    en->net = *net;
    return NULL;
}

/* Two engines head to head (match.h), in one log line that tools/pbt.sh
 * reads: a's points per game and their standard error, and a's share of
 * wins. The rules are the nets', or the session's if neither side is a fern
 * net. */
/* What a match's progress line names. */
typedef struct {
    const char *a, *b;
    long games;
    double start;
} MatchProgress;

static void match_progress(const MatchResult *r, void *ctx) {
    const MatchProgress *p = ctx;
    double secs = now() - p->start;
    char adjusted[64] = "";
    if (r->adjusted)
        snprintf(adjusted, sizeof adjusted, "  adjusted %+.4f  se %.4f",
                 r->adjusted_ppg, r->adjusted_se);
    log_line(stdout, "match %s vs %s: %ld/%ld games  ppg %+.4f  se %.4f  "
             "wins %.2f%%  %.1fs, %.0fs left%s",
             p->a, p->b, r->games, p->games,
             (double)r->points / (double)r->games, r->se,
             100.0 * (double)r->wins / (double)r->games, secs,
             secs * (double)(p->games - r->games) / (double)r->games,
             adjusted);
}

/* How a match's games ended, a line a side: games won by drops, singles,
 * gammons and backgammons, each with its points a game (over all the
 * match's games), so that where one side's points come from shows; and a's
 * net points a game from games where the cube was turned. */
static void match_ends(const char *path_a, const char *path_b,
                       const MatchResult *r) {
    static const char *const END[] = {"drops", "singles", "gammons",
                                      "backgammons"};
    double n = (double)r->games;
    for (int by = 0; by < 2; by++) {
        char text[256];
        int len = 0;
        for (int e = 0; e < MATCH_ENDS; e++)
            len += snprintf(text + len, sizeof text - (size_t)len,
                            "  %s %ld (%.4f)", END[e], r->ends[by][e],
                            (double)r->end_points[by][e] / n);
        log_line(stdout, "match %s vs %s: won by %s:%s", path_a, path_b,
                 by == 0 ? "a" : "b", text);
    }
    log_line(stdout, "match %s vs %s: a's ppg from games with the cube "
             "turned %+.4f", path_a, path_b, (double)r->cubed_points / n);
}

/* The net of set match reference, for a match under rules, into *out:
 * NULL there if it is off. A PureTD export stands in as net_puretd. */
static const char *reference_load(const Session *s, Rules rules, Net **out) {
    static char msg[1400];
    const char *spec = s->match_reference;
    *out = NULL;
    if (spec[0] == '\0')
        return NULL;
    if (strncmp(spec, "puretd:", 7) == 0) {
        PuretdNet *p = puretd_load(spec + 7, msg, sizeof msg);
        if (p == NULL)
            return msg;
        char why[256];
        *out = net_puretd(p, rules, why, sizeof why);
        if (*out == NULL) {
            puretd_free(p);
            snprintf(msg, sizeof msg, "match reference %s: %s, and the match "
                     "is %s", spec, why, rules_name(rules));
            return msg;
        }
        return NULL;
    }
    uint64_t trained;
    Net *n = net_load(spec, &trained);
    if (n == NULL) {
        snprintf(msg, sizeof msg, "cannot load %s: %s", spec,
                 load_error(errno));
        return msg;
    }
    if (n->rules != rules) {
        snprintf(msg, sizeof msg, "match reference %s is %s, and the match "
                 "is %s", spec, rules_name(n->rules), rules_name(rules));
        net_free(n);
        return msg;
    }
    const char *bad = requirement_met(s, n, spec);
    if (bad != NULL) {
        net_free(n);
        return bad;
    }
    *out = n;
    return NULL;
}

static const char *cmd_match(Session *s, const char *path_a,
                             const char *path_b, long games, long every) {
    static char msg[1400];
    if (games % 2 != 0)
        return "match needs an even number of games";
    if (every % 2 != 0)
        return "match reports every even number of games";
    const char *bad = match_check(games / 2, s->threads);
    if (bad != NULL)
        return bad;

    const char *paths[2] = {path_a, path_b};
    Net *net[2] = {NULL, NULL};
    PuretdNet *puretd[2] = {NULL, NULL};
    Engine en[2];
    const char *err = NULL;
    for (int k = 0; k < 2 && err == NULL; k++)
        err = engine_parse(s, paths[k], &en[k], &net[k], &puretd[k]);
    Rules rules = CUBELESS;
    if (err == NULL) {
        if (net[0] != NULL && net[1] != NULL &&
            net[0]->rules != net[1]->rules)
            err = "the nets were trained under different rules";
        else if (net[0] != NULL || net[1] != NULL)
            rules = (net[0] != NULL ? net[0] : net[1])->rules;
        else
            err = rules_of(s, &rules);
    }
    for (int k = 0; k < 2 && err == NULL; k++) {
        if (net[k] != NULL)
            err = requirement_met(s, net[k], paths[k]);
        if (puretd[k] != NULL &&
            (err = puretd_rules_check(puretd[k], rules)) != NULL) {
            snprintf(msg, sizeof msg, "%s: %s, and the match is %s", paths[k],
                     err, rules_name(rules));
            err = msg;
        }
    }
    if (err == NULL && s->bearoff != NULL)
        err = bearoff_agrees(s->bearoff, rules,
                             net[0] != NULL || net[1] != NULL
                                 ? "the nets' rules"
                                 : "the session's rules");
    Net *ref = NULL;
    if (err == NULL)
        err = reference_load(s, rules, &ref);
    if (err == NULL) {
        double start = now();
        char why[512] = "";
        MatchProgress progress = {path_a, path_b, games, start};
        MatchResult r = match_engines(&en[0], &en[1], rules, games / 2,
                                      s->seed, s->threads, s->bearoff, ref,
                                      &stopping, every / 2, match_progress,
                                      &progress, why, sizeof why);
        if (r.games == 0) {
            snprintf(msg, sizeof msg, "cannot run match: %s",
                     errno == EIO ? why : strerror(errno));
            err = msg;
        } else
            log_line(stdout, "match %s vs %s: %s, seed %llu, games %ld  ppg %+.4f  "
                 "se %.4f  wins %.2f%%  %.1fs",
                 path_a, path_b, rules_name(rules),
                 (unsigned long long)s->seed, games,
                 (double)r.points / (double)r.games, r.se,
                 100.0 * (double)r.wins / (double)r.games, now() - start);
        if (r.games > 0)
            match_ends(path_a, path_b, &r);
        if (r.games > 0 && r.adjusted)
            /* Not "ppg ... se", which tools read from the line above. */
            log_line(stdout, "match %s vs %s: luck by %s %+.4f  se %.4f, "
                     "adjusted %+.4f  se %.4f", path_a, path_b,
                     s->match_reference, r.luck, r.luck_se, r.adjusted_ppg,
                     r.adjusted_se);
    }
    net_free(ref);
    for (int k = 0; k < 2; k++) {
        net_free(net[k]);
        puretd_free(puretd[k]);
    }
    return err;
}

/* The net against a random mover, as both sides in turn. A weak yardstick,
 * but a cheap one that shows a run going wrong. Game i has its own dice,
 * from 99 and i, and the threads take every threads'th game and sum whole
 * numbers, so the result does not depend on how many threads play. */
enum { THREADS_MAX = 1024 }; /* set threads' bound */

typedef struct {
    const Net *net;
    const Bearoff *bearoff;
    Rules rules;
    int games;
    long wins[THREADS_MAX], points[THREADS_MAX];
} Probe;

static void probe_slice(void *ctx, int index, int threads) {
    Probe *pr = ctx;
    NetPlayer *np = net_player_new(pr->net);
    net_player_use_bearoff(np, pr->bearoff);
    Expansion *e = expansion_new();
    long wins = 0, points = 0;

    for (int i = index; i < pr->games; i += threads) {
        Rng rng = rng_seed(99 ^ ((uint64_t)i * 0x9E3779B97F4A7C15ULL));
        int side = i % 2;
        Player players[2];
        players[side] = net_player(np);
        players[!side] = random_player(&rng);

        Game g;
        game_new(&g, &rng, pr->rules);
        int p = game_run_stop(&g, &rng, players, e, &stopping);
        if (p == 0)
            break;
        if (g.winner == side) {
            wins++;
            points += p;
        } else {
            points -= p;
        }
    }
    expansion_free(e);
    net_player_free(np);
    pr->wins[index] = wins;
    pr->points[index] = points;
}

static void probe(NetPool *pool, const Net *net, const Bearoff *bearoff,
                  Rules rules, int games, double *win_rate,
                  double *points_per_game) {
    static Probe pr;
    pr = (Probe){.net = net, .bearoff = bearoff, .rules = rules,
                 .games = games};
    net_pool_run(pool, probe_slice, &pr);
    long wins = 0, points = 0;
    for (int i = 0; i < net_pool_threads(pool); i++) {
        wins += pr.wins[i];
        points += pr.points[i];
    }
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

/* What a PureTD net loaded as the net cannot do: it has no weights of
 * fern's. */
static const char PURETD_ONLY[] =
    "the loaded net is PureTD's: it plays, hints, samples, rolls out and "
    "scores, but cannot be trained, grown, saved or measured by noise";

static const char *cmd_set(Session *s, const char *key, const char *value);
static const char *cmd_load(Session *s, const char *path);
static void loaded(Session *s, Net *n, const char *path, uint64_t games,
                   uint64_t hash);


/* A net trained to depend on a bearoff database (net.h) cannot play,
 * search or roll out without one that covers what it never learned. NULL
 * if n may be used with the loaded database, else why not. With the
 * requirement off it may, with a warning each time, for measuring how a
 * dependent net does alone. what names the net in the message. */
static const char *requirement_met(const Session *s, const Net *n,
                                   const char *what) {
    static char msg[1400];
    NetRequirement r = n->requires;
    const Bearoff *b = s->bearoff;
    if (b != NULL && net_requirement_met(r, b->checkers, b->points))
        return NULL;
    if (r.checkers == 0)
        return NULL;
    char have[96] = "none is loaded";
    if (b != NULL)
        snprintf(have, sizeof have, "the one loaded has %d checkers on %d "
                 "points", b->checkers, b->points);
    if (!s->bearoff_requirement) {
        log_line(stderr, "warning: %s was trained to need a bearoff database "
                 "of %d checkers on %d points, and %s; playing without it, "
                 "as set bearoff requirement off asks", what, r.checkers,
                 r.points, have);
        return NULL;
    }
    snprintf(msg, sizeof msg, "%s was trained to need a %s bearoff database "
             "of at least %d checkers on %d points, and %s: load bearoff "
             "one, or set bearoff requirement off", what,
             rules_name(n->rules), r.checkers, r.points, have);
    return msg;
}

/* A loaded bearoff database must be of the net's rules. */
static const char *bearoff_mismatch(const Session *s, const Net *n,
                                    const char *path) {
    static char msg[1400];
    if (s->bearoff == NULL || s->bearoff->rules == n->rules)
        return NULL;
    snprintf(msg, sizeof msg, "the net %s is of %s, but the bearoff "
             "database is of %s: unload bearoff first", path,
             rules_name(n->rules), rules_name(s->bearoff->rules));
    return msg;
}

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
        snprintf(msg, size, "cannot load %s: %s", path, load_error(errno));
    return n;
}

/* A checkpoint against the last n before it, each in pairs of games on the
 * same dice. target is a checkpoint, or a run's directory for its newest
 * numbered one. Leaves the session's net alone. */
static const char *cmd_compare(Session *s, const char *target, long n,
                               long games) {
    static char msg[2304];
    char dir[1024], path[2048];
    long pairs = games / 2 + games % 2;
    const char *bad = match_check(pairs, s->threads);
    if (bad != NULL)
        return bad;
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
    const char *unmet = requirement_met(s, head, path);
    if (unmet == NULL && s->bearoff != NULL)
        unmet = bearoff_agrees(s->bearoff, head->rules, "the checkpoint");
    if (unmet != NULL) {
        snprintf(msg, sizeof msg, "%s", unmet);
        net_free(head);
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
        const char *opp_unmet = opp->rules != head->rules
                                    ? NULL
                                    : requirement_met(s, opp, opp_path);
        if (opp->rules != head->rules) {
            snprintf(msg, sizeof msg, "%s was trained under other rules",
                     opp_path);
            err = msg;
        } else if (opp_unmet != NULL) {
            snprintf(msg, sizeof msg, "%s", opp_unmet);
            err = msg;
        } else {
            double start = now();
            MatchResult r = match_play_stop(head, opp, head->rules, pairs,
                                            s->seed, s->threads, s->bearoff,
                                            &stopping);
            if (r.games == 0) {
                snprintf(msg, sizeof msg, "cannot run match: %s",
                         strerror(errno));
                err = msg;
            } else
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

/* A double with enough digits to read back as the same double. */
static void format_double(double v, char *out, size_t size) {
    for (int digits = 15; digits <= 17; digits++) {
        snprintf(out, size, "%.*g", digits, v);
        if (strtod(out, NULL) == v)
            return;
    }
}

/* Every setting of set that is the session's, by name: those config.json
 * holds first, in its order, then the rest in HELP's. */
static const char *const SETTINGS[] = {
    "cube use", "gammons", "jacoby", "hidden", "activation", "encoding",
    "episodes", "alpha", "optimizer", "batch", "momentum", "adam beta1",
    "adam beta2", "adam epsilon", "weight-decay", "init", "threads", "seed",
    "checkpoint-every", "backup", "clamp", "slots", "train ply",
    "train play-candidates", "train play-delta", "train target", "schedule",
    "schedule end",
    "warmup", "gpu", "bearoff training",
    /* Not in config.json. */
    "checkpoints", "gnubg", "match reference", "bearoff requirement",
    "sample decisions", "sample ply", "sample play-candidates",
    "sample play-delta", "sample candidates", "sample delta",
    "sample cube-delta", "rollout games", "rollout truncate", "rollout vr",
    "score ply", "score play-candidates", "score play-delta", "score cap",
};
enum { SETTINGS_COUNT = sizeof SETTINGS / sizeof SETTINGS[0] };

/* The setting's value to f as config.json holds it, a JSON value; the
 * net's shape is the loaded net's, as a run from it trains, else the one
 * set gives a new net. False if f fails or there is no such setting. */
static bool setting_write(const Session *s, const char *key, FILE *f) {
    char v[384];
    const char *str = NULL; /* a string value, else v is the JSON */
    const NetTraining *t = &s->training;
    v[0] = '\0';
    if (strcmp(key, "cube use") == 0 || strcmp(key, "gammons") == 0 ||
        strcmp(key, "jacoby") == 0 || strcmp(key, "clamp") == 0 ||
        strcmp(key, "rollout vr") == 0 ||
        strcmp(key, "bearoff requirement") == 0) {
        bool on = strcmp(key, "cube use") == 0  ? s->cube
                  : strcmp(key, "gammons") == 0 ? s->gammons
                  : strcmp(key, "jacoby") == 0  ? s->jacoby
                  : strcmp(key, "clamp") == 0   ? s->clamp
                  : strcmp(key, "rollout vr") == 0 ? s->rollout_vr
                                                   : s->bearoff_requirement;
        str = on ? "on" : "off";
    } else if (strcmp(key, "hidden") == 0 || strcmp(key, "activation") == 0) {
        bool act = strcmp(key, "activation") == 0;
        const NetShape *sh = s->net != NULL ? &s->net->shape : NULL;
        int count = sh != NULL ? sh->layers
                    : act && s->nact != 1 ? s->nact
                                          : s->layers;
        strcpy(v, "[");
        for (int k = 0; k < count; k++) {
            size_t at = strlen(v);
            if (act)
                snprintf(v + at, sizeof v - at, "%s\"%s\"", k ? ", " : "",
                         activation_name(sh != NULL ? sh->act[k]
                                         : s->nact == 1 ? s->act[0]
                                                        : s->act[k]));
            else
                snprintf(v + at, sizeof v - at, "%s%d", k ? ", " : "",
                         sh != NULL ? sh->width[k] : s->width[k]);
        }
        strcat(v, "]");
    } else if (strcmp(key, "encoding") == 0) {
        str = encoding_name(s->net != NULL ? s->net->shape.encoding
                                           : s->encoding);
    } else if (strcmp(key, "episodes") == 0) {
        snprintf(v, sizeof v, "%ld", s->episodes);
    } else if (strcmp(key, "alpha") == 0) {
        /* One rate is a number, as runs before per-layer rates wrote it. */
        char list[352];
        format_alpha(s, ", ", list, sizeof list);
        snprintf(v, sizeof v, s->nalpha == 1 ? "%s" : "[%s]", list);
    } else if (strcmp(key, "optimizer") == 0) {
        str = optimizer_name(t->optimizer);
    } else if (strcmp(key, "batch") == 0) {
        snprintf(v, sizeof v, "%d", t->batch);
    } else if (strcmp(key, "momentum") == 0) {
        format_float(t->momentum, v, sizeof v);
    } else if (strcmp(key, "adam beta1") == 0) {
        format_float(t->beta1, v, sizeof v);
    } else if (strcmp(key, "adam beta2") == 0) {
        format_float(t->beta2, v, sizeof v);
    } else if (strcmp(key, "adam epsilon") == 0) {
        format_float(t->epsilon, v, sizeof v);
    } else if (strcmp(key, "weight-decay") == 0) {
        format_float(t->weight_decay, v, sizeof v);
    } else if (strcmp(key, "init") == 0) {
        init_format(&s->init, v, sizeof v);
        str = v;
    } else if (strcmp(key, "threads") == 0) {
        snprintf(v, sizeof v, "%d", s->threads);
    } else if (strcmp(key, "seed") == 0) {
        snprintf(v, sizeof v, "%llu", (unsigned long long)s->seed);
    } else if (strcmp(key, "checkpoint-every") == 0) {
        snprintf(v, sizeof v, "%ld", s->checkpoint_every);
    } else if (strcmp(key, "backup") == 0) {
        str = backup_name(s->backup);
    } else if (strcmp(key, "slots") == 0) {
        snprintf(v, sizeof v, "%d", s->slots);
    } else if (strcmp(key, "train ply") == 0) {
        snprintf(v, sizeof v, "%d", s->train_ply);
    } else if (strcmp(key, "train play-candidates") == 0) {
        snprintf(v, sizeof v, "%d", s->train_play_candidates);
    } else if (strcmp(key, "train play-delta") == 0) {
        format_double(s->train_play_delta, v, sizeof v);
    } else if (strcmp(key, "train target") == 0) {
        str = lockstep_target_name(s->train_target);
    } else if (strcmp(key, "schedule") == 0) {
        str = schedule_name(s->schedule.kind);
    } else if (strcmp(key, "schedule end") == 0) {
        format_float(s->schedule.end, v, sizeof v);
    } else if (strcmp(key, "warmup") == 0) {
        snprintf(v, sizeof v, "%llu", (unsigned long long)s->schedule.warmup);
    } else if (strcmp(key, "gpu") == 0) {
        str = GPU_USES[s->gpu];
    } else if (strcmp(key, "bearoff training") == 0) {
        str = bearoff_training_name(s->bearoff_training);
    } else if (strcmp(key, "checkpoints") == 0) {
        str = s->checkpoints;
    } else if (strcmp(key, "gnubg") == 0) {
        str = s->gnubg;
    } else if (strcmp(key, "match reference") == 0) {
        str = s->match_reference[0] != '\0' ? s->match_reference : "off";
    } else if (strcmp(key, "sample decisions") == 0) {
        if (s->sample_decisions == 0)
            str = "off";
        else
            snprintf(v, sizeof v, "%ld", s->sample_decisions);
    } else if (strcmp(key, "sample ply") == 0) {
        snprintf(v, sizeof v, "%d", s->sample_ply);
    } else if (strcmp(key, "sample play-candidates") == 0) {
        snprintf(v, sizeof v, "%d", s->sample_play_candidates);
    } else if (strcmp(key, "sample candidates") == 0) {
        snprintf(v, sizeof v, "%d", s->sample_candidates);
    } else if (strcmp(key, "sample play-delta") == 0) {
        format_double(s->sample_play_delta, v, sizeof v);
    } else if (strcmp(key, "sample delta") == 0) {
        format_double(s->sample_delta, v, sizeof v);
    } else if (strcmp(key, "sample cube-delta") == 0) {
        format_double(s->sample_cube_delta, v, sizeof v);
    } else if (strcmp(key, "rollout games") == 0) {
        snprintf(v, sizeof v, "%ld", s->rollout_games);
    } else if (strcmp(key, "rollout truncate") == 0) {
        if (s->rollout_truncate == 0)
            str = "off";
        else
            snprintf(v, sizeof v, "%d", s->rollout_truncate);
    } else if (strcmp(key, "score ply") == 0) {
        snprintf(v, sizeof v, "%d", s->score_ply);
    } else if (strcmp(key, "score play-candidates") == 0) {
        snprintf(v, sizeof v, "%d", s->score_play_candidates);
    } else if (strcmp(key, "score play-delta") == 0) {
        format_double(s->score_play_delta, v, sizeof v);
    } else if (strcmp(key, "score cap") == 0) {
        if (s->score_cap == 0)
            str = "off";
        else
            format_double(s->score_cap, v, sizeof v);
    } else {
        return false;
    }
    return str != NULL ? config_string(f, str) : fputs(v, f) >= 0;
}

/* ,\n  "key": value, as config.json and show settings write each line. */
static bool setting_line(const Session *s, const char *key, FILE *f) {
    return fprintf(f, ",\n  \"%s\": ", key) >= 0 && setting_write(s, key, f);
}

/* The run's settings, so that resume needs nothing but the directory. */
static const char *write_config(const Session *s) {
    static char path[2048], msg[2304];
    snprintf(path, sizeof path, "%s/config.json", s->checkpoints);
    char tmp[2100];
    snprintf(tmp, sizeof tmp, "%s.tmp", path);
    FILE *f = fopen(tmp, "w");
    bool ok = f != NULL && fputs("{\n  \"version\": 3", f) >= 0;
    /* Those every run writes, up to checkpoint-every. */
    for (int i = 0; ok && strcmp(SETTINGS[i], "backup") != 0; i++)
        ok = setting_line(s, SETTINGS[i], f);
    if (ok && s->from[0] != '\0')
        ok = fputs(",\n  \"from\": ", f) >= 0 && config_string(f, s->from) &&
             fprintf(f, ",\n  \"from games\": %llu",
                     (unsigned long long)s->from_games) >= 0;
    if (ok && s->backup != BACKUP_BELLMAN)
        ok = setting_line(s, "backup", f);
    /* Written only when on, as runs from before it were off. */
    if (ok && s->clamp)
        ok = setting_line(s, "clamp", f);
    if (ok && s->slots != 1)
        ok = setting_line(s, "slots", f);
    /* Written only above 0, as runs from before it trained at 0-ply. */
    if (ok && s->train_ply > 0)
        ok = setting_line(s, "train ply", f) &&
             setting_line(s, "train play-candidates", f) &&
             setting_line(s, "train play-delta", f);
    /* Written only at 2, the one ply where it means anything; runs at 2
     * from before it trained toward the mean. */
    if (ok && s->train_ply >= 2)
        ok = setting_line(s, "train target", f);
    /* A schedule, and the games its run started from, which it is a
     * function of; written only when the rates move, as runs before it
     * kept them constant. */
    if (ok && (s->schedule.kind != SCHED_CONSTANT || s->schedule.warmup > 0))
        ok = setting_line(s, "schedule", f) &&
             setting_line(s, "schedule end", f) &&
             setting_line(s, "warmup", f) &&
             fprintf(f, ",\n  \"start\": %llu",
                     (unsigned long long)s->start) >= 0;
    /* The GPU rounds otherwise, so a run says if it trained on one. */
    if (ok && s->gpu != GPU_OFF)
        ok = setting_line(s, "gpu", f);
    /* Only a run that trains with a database names one: it must have the
     * same one to resume. */
    if (ok && s->bearoff_training != BEAROFF_TRAINING_OFF)
        ok = fputs(",\n  \"bearoff\": ", f) >= 0 &&
             config_string(f, s->bearoff_path) &&
             fprintf(f, ",\n  \"bearoff hash\": \"%016llx\"",
                     (unsigned long long)s->bearoff->hash) >= 0 &&
             setting_line(s, "bearoff training", f);
    if (ok)
        ok = fputs("\n}\n", f) >= 0;
    if (f != NULL && fclose(f) != 0)
        ok = false;
    if (ok)
        ok = rename(tmp, path) == 0;
    if (!ok) {
        int saved = errno;
        remove(tmp);
        snprintf(msg, sizeof msg, "cannot write %s: %s", path, strerror(saved));
        return msg;
    }
    return NULL;
}

/* show <setting>: its value, in gnubg's words where gnubg has the command,
 * else as config.json holds it; show settings, all of them as a JSON
 * object, in config.json's order. */
static const char *cmd_show(Session *s, const char *key) {
    static char msg[128];
    if (strcmp(key, "settings") == 0) {
        bool ok = true;
        for (int i = 0; ok && i < SETTINGS_COUNT; i++)
            ok = printf("%s  \"%s\": ", i ? ",\n" : "{\n", SETTINGS[i]) >= 0 &&
                 setting_write(s, SETTINGS[i], stdout);
        return ok && puts("\n}") >= 0 ? NULL : "show settings: cannot write";
    }
    if (strcmp(key, "jacoby") == 0) {
        /* gnubg's two lines: the rule of the game in progress, which keeps
         * the rules it started with, and the setting, for the next. */
        Rules game = CUBELESS;
        bool now = s->table != NULL && table_game_rules(s->table, &game)
                       ? game == JACOBY
                       : s->jacoby;
        printf("This money session is played with%s the Jacoby rule.\n"
               "New money sessions are played with%s the Jacoby rule.\n",
               now ? "" : "out", s->jacoby ? "" : "out");
    } else if (strcmp(key, "seed") == 0)
        printf("The current seed is %llu\n", (unsigned long long)s->seed);
    else if (strcmp(key, "threads") == 0)
        printf("%d calculation thread%s.\n", s->threads,
               s->threads == 1 ? "" : "s");
    else if (setting_write(s, key, stdout))
        putchar('\n');
    else {
        snprintf(msg, sizeof msg, "Unknown keyword `%.64s'.", key);
        return msg;
    }
    return NULL;
}

static bool json_field(const Config *c, const char *key, char *out,
                       size_t size) {
    const ConfigField *f = config_find(c, key);
    if (f == NULL || strlen(f->value) >= size)
        return false;
    strcpy(out, f->value);
    return true;
}

static const char *config_types(const Config *c) {
    static const struct { const char *key; int types; } fields[] = {
        {"version", CONFIG_NUMBER}, {"cube use", CONFIG_STRING},
        {"doubling", CONFIG_STRING}, {"gammons", CONFIG_STRING},
        {"jacoby", CONFIG_STRING}, {"hidden", CONFIG_NUMBERS},
        {"activation", CONFIG_STRINGS}, {"encoding", CONFIG_STRING},
        {"episodes", CONFIG_NUMBER},
        {"alpha", CONFIG_NUMBER | CONFIG_NUMBERS},
        {"optimizer", CONFIG_STRING}, {"batch", CONFIG_NUMBER},
        {"momentum", CONFIG_NUMBER}, {"adam beta1", CONFIG_NUMBER},
        {"adam beta2", CONFIG_NUMBER}, {"adam epsilon", CONFIG_NUMBER},
        {"weight-decay", CONFIG_NUMBER}, {"init", CONFIG_STRING},
        {"threads", CONFIG_NUMBER}, {"seed", CONFIG_NUMBER},
        {"checkpoint-every", CONFIG_NUMBER}, {"backup", CONFIG_STRING},
        {"clamp", CONFIG_STRING},
        /* Written by runs from when the cube could be decided at 1-ply,
         * which read_config refuses with its reason. */
        {"cube ply", CONFIG_NUMBER},
        {"from", CONFIG_STRING}, {"from games", CONFIG_NUMBER},
        {"bearoff", CONFIG_STRING}, {"bearoff hash", CONFIG_STRING},
        {"bearoff training", CONFIG_STRING}, {"slots", CONFIG_NUMBER},
        {"gpu", CONFIG_STRING}, {"schedule", CONFIG_STRING},
        {"schedule end", CONFIG_NUMBER}, {"warmup", CONFIG_NUMBER},
        {"start", CONFIG_NUMBER}, {"train ply", CONFIG_NUMBER},
        {"train play-candidates", CONFIG_NUMBER},
        {"train play-delta", CONFIG_NUMBER}, {"train target", CONFIG_STRING}
    };
    for (int i = 0; i < c->count; i++) {
        const ConfigField *f = &c->field[i];
        bool found = false;
        for (size_t j = 0; j < sizeof fields / sizeof fields[0]; j++)
            if (strcmp(f->key, fields[j].key) == 0) {
                if (!(fields[j].types & f->type))
                    return "a setting has the wrong JSON type";
                found = true;
                break;
            }
        if (!found)
            return "unknown setting";
    }
    const ConfigField *v = config_find(c, "version");
    if (v == NULL || (strcmp(v->value, "1") && strcmp(v->value, "2") &&
                      strcmp(v->value, "3")))
        return "version must be 1, 2 or 3";
    return NULL;
}

static bool parse_long(const char *text, long min, long *out);

static const char *read_config(Session *s, const char *dir) {
    /* msg holds the path and a bearoff database's error of up to 1200. */
    static char path[2048], msg[2048 + 1200 + 8];
    snprintf(path, sizeof path, "%s/config.json", dir);
    FILE *f = fopen(path, "r");
    if (f == NULL) {
        snprintf(msg, sizeof msg, "cannot read %s: %s", path, strerror(errno));
        return msg;
    }
    char text[8192];
    size_t n = fread(text, 1, sizeof text - 1, f);
    bool complete = fgetc(f) == EOF && !ferror(f);
    fclose(f);
    text[n] = '\0';
    Config config;
    const Config *c = &config;
    if (!complete || strlen(text) != n || !config_parse(&config, text)) {
        snprintf(msg, sizeof msg, "%s: invalid configuration JSON", path);
        return msg;
    }
    const char *type_error = config_types(c);
    if (type_error != NULL) {
        snprintf(msg, sizeof msg, "%s: %s", path, type_error);
        return msg;
    }

    /* Version 1 wrote the rules as doubling on|off and gammons on|off|jacoby. */
    char value[CONFIG_VALUE];
    bool v1 = json_field(c, "doubling", value, sizeof value);
    if (v1) {
        if (strcmp(value, "on") && strcmp(value, "off"))
            return "config.json: doubling is on or off";
        s->cube = strcmp(value, "on") == 0;
        if (!json_field(c, "gammons", value, sizeof value)) {
            snprintf(msg, sizeof msg, "%s: gammons: missing", path);
            return msg;
        }
        if (strcmp(value, "on") && strcmp(value, "off") &&
            strcmp(value, "jacoby"))
            return "config.json: gammons is on, off or jacoby";
        s->gammons = strcmp(value, "off") != 0;
        s->jacoby = strcmp(value, "jacoby") == 0;
    }

    /* Before version 3 the cube was decided at 1-ply, by default and
     * whatever "cube ply" said. Such a run's cube cannot carry on at 0-ply
     * as if nothing had changed, so it is refused; its checkpoints still
     * load, and a new run may start from one. Without the cube nothing
     * changed, so those runs resume. */
    bool cubeful = v1 ? s->cube
                      : json_field(c, "cube use", value, sizeof value) &&
                            strcmp(value, "on") == 0;
    if (cubeful && (strcmp(config_find(c, "version")->value, "3") != 0 ||
                    config_find(c, "cube ply") != NULL)) {
        snprintf(msg, sizeof msg, "%s: a cubeful run from when the cube was "
                 "decided at 1-ply; start a new run, from one of its "
                 "checkpoints if you like", path);
        return msg;
    }
    if (config_find(c, "cube ply") != NULL) {
        snprintf(msg, sizeof msg, "%s: cube ply: the cube is decided at "
                 "0-ply; remove the key", path);
        return msg;
    }

    /* Runs from before the encoding was a setting used the retired table. */
    if (!json_field(c, "encoding", value, sizeof value))
        strcpy(value, "table");
    const char *bad =
        strcmp(value, "table") == 0
            ? "the table encoding is retired; start a new run"
        : strcmp(value, "tesauro+derived") == 0
            ? "tesauro+derived is retired; start a new tesauro run"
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
        const char *err = json_field(c, keys[i], value, sizeof value)
                              ? cmd_set(s, keys[i], value)
                              : "missing";
        if (err != NULL) {
            snprintf(msg, sizeof msg, "%s: %s: %s", path, keys[i], err);
            return msg;
        }
    }
    /* Absent in runs from before it was a setting, which were Bellman. */
    if (!json_field(c, "backup", value, sizeof value))
        strcpy(value, "bellman");
    const char *err = cmd_set(s, "backup", value);
    if (err != NULL) {
        snprintf(msg, sizeof msg, "%s: backup: %s", path, err);
        return msg;
    }
    /* Runs from before the optimizer was a setting trained by plain sgd
     * from a uniform 0.1, and without clamped targets, which is what a
     * missing key means. */
    static const char *const optional[][2] = {
        {"optimizer", "sgd"},        {"batch", "1"},
        {"momentum", "0.9"},         {"adam beta1", "0.9"},
        {"adam beta2", "0.999"},     {"adam epsilon", "1e-8"},
        {"weight-decay", "0"},       {"init", "0.1"},
        {"clamp", "off"},            {"slots", "1"},
        {"gpu", "off"},              {"schedule", "constant"},
        {"schedule end", "0.1"},     {"warmup", "0"},
        {"train ply", "0"},          {"train play-candidates", "8"},
        {"train play-delta", "0.16"}, {"train target", "mean"}};
    for (size_t i = 0; i < sizeof optional / sizeof optional[0]; i++) {
        const char *key = optional[i][0];
        const char *err = cmd_set(s, key,
                                  json_field(c, key, value, sizeof value)
                                      ? value
                                      : optional[i][1]);
        if (err != NULL) {
            snprintf(msg, sizeof msg, "%s: %s: %s", path, key, err);
            return msg;
        }
    }
    /* A run trained with a database resumes with the same one, loaded from
     * where the run says; one trained without resumes without. */
    s->bearoff_training = BEAROFF_TRAINING_OFF;
    if (json_field(c, "bearoff training", value, sizeof value)) {
        /* The file as long as the session keeps it, the hash as long as
         * one is written: anything longer is not this run's. */
        char file[sizeof s->bearoff_path], hash[24];
        if (!bearoff_training_parse(value, &s->bearoff_training) ||
            s->bearoff_training == BEAROFF_TRAINING_OFF ||
            !json_field(c, "bearoff", file, sizeof file) ||
            !json_field(c, "bearoff hash", hash, sizeof hash)) {
            snprintf(msg, sizeof msg, "%s: bearoff training is backup or "
                     "stop, with bearoff and bearoff hash", path);
            return msg;
        }
        char why[1200];
        Bearoff *b = bearoff_load(file, why, sizeof why);
        if (b == NULL) {
            snprintf(msg, sizeof msg, "%s: %s", path, why);
            return msg;
        }
        char have[24];
        snprintf(have, sizeof have, "%016llx", (unsigned long long)b->hash);
        if (strcmp(have, hash) != 0) {
            snprintf(msg, sizeof msg, "%s: %s is not the run's bearoff "
                     "database: its hash is %s, the run's %s", path, file,
                     have, hash);
            bearoff_free(b);
            return msg;
        }
        s->bearoff = b; /* the caller takes it over */
        snprintf(s->bearoff_path, sizeof s->bearoff_path, "%s", file);
    } else if (config_find(c, "bearoff") != NULL ||
               config_find(c, "bearoff hash") != NULL) {
        snprintf(msg, sizeof msg, "%s: bearoff without bearoff training",
                 path);
        return msg;
    }
    /* Where the run's schedule begins: absent in runs without one, which
     * have no use for it. */
    s->start = 0;
    if (json_field(c, "start", value, sizeof value)) {
        long st;
        if (!parse_long(value, 0, &st)) {
            snprintf(msg, sizeof msg, "%s: start: a number of games", path);
            return msg;
        }
        s->start = (uint64_t)st;
    }
    if (strlen(dir) >= sizeof s->checkpoints)
        return "checkpoints path is too long";
    strcpy(s->checkpoints, dir);
    return NULL;
}

static const char *train_run(Session *s, Rules rules, bool resuming);

/* A new run: a directory that does not exist yet gets the configuration and
 * the starting weights, so the run can be resumed from its first moment. */
static const char *cmd_train(Session *s) {
    static char msg[2304];
    Rules rules;
    const char *err = rules_of(s, &rules);
    if (err != NULL)
        return err;
    if (s->net != NULL && s->net->puretd != NULL)
        return PURETD_ONLY;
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
    NetTraining training;
    if (s->net == NULL) {
        err = shape_of(s, &shape);
        if (err != NULL)
            return err;
    } else {
        shape = s->net->shape;
    }
    err = training_of(s, &shape, &training);
    if (err == NULL && s->bearoff_training != BEAROFF_TRAINING_OFF) {
        if (s->bearoff == NULL)
            err = "bearoff training needs a database: load bearoff <file>";
        else
            err = bearoff_agrees(s->bearoff, rules, "the run");
    }
    if (err != NULL)
        return err;
    if (mkdir(s->checkpoints, 0777) != 0) {
        snprintf(msg, sizeof msg, "%s: %s%s", s->checkpoints, strerror(errno),
                 errno == EEXIST ? "; use resume to continue a run" : "");
        return msg;
    }
    table_use_net(s->table, NULL); /* its quiz must not read a changing net */
    if (s->net == NULL) {
        s->net = net_new_init(s->seed, rules, &shape, &s->init);
        s->net_hashed = false;
        s->games = 0;
        s->from[0] = '\0';
    } else if (s->net->rules != rules) {
        /* The next stage of a curriculum is a new run, counted from 0. */
        log_line(stdout, "from %s, %s at %llu games, to %s", s->from,
                 rules_name(s->net->rules), (unsigned long long)s->games,
                 rules_name(rules));
        net_set_rules(s->net, rules);
        s->net_hashed = false;
        s->games = 0;
    }
    /* The schedule runs over the games this run trains, from where its net
     * starts to episodes. */
    s->start = s->games;
    err = write_config(s);
    if (err == NULL)
        err = save_checkpoint(s, "latest.net");
    if (err != NULL)
        return err;
    return train_run(s, rules, false);
}

static const char *cmd_resume(Session *s, const char *dir) {
    static char path[2048], msg[2304];
    /* A failed resume must not change the live settings, net or table. */
    Session next = *s;
    next.table = NULL;
    const char *err = read_config(&next, dir);
    Rules rules;
    NetShape shape;
    NetTraining training;
    if (err == NULL)
        err = rules_of(&next, &rules);
    if (err == NULL)
        err = shape_of(&next, &shape);
    if (err == NULL)
        err = training_of(&next, &shape, &training);
    if (err == NULL && next.bearoff != NULL && next.bearoff != s->bearoff)
        err = bearoff_agrees(next.bearoff, rules, "the run");
    if (err != NULL) {
        /* A database the run's configuration loaded goes with it. */
        if (next.bearoff != s->bearoff)
            bearoff_free(next.bearoff);
        return err;
    }

    snprintf(path, sizeof path, "%s/latest.net", dir);
    if (strlen(path) >= sizeof s->from)
        return "resume: checkpoint path is too long";
    uint64_t games, hash;
    Net *n = net_load_hashed(path, &games, &hash);
    if (n == NULL) {
        snprintf(msg, sizeof msg, "cannot load %s: %s", path,
                 load_error(errno));
        if (next.bearoff != s->bearoff)
            bearoff_free(next.bearoff);
        return msg;
    }
    bool same = n->rules == rules && n->shape.encoding == shape.encoding &&
                n->shape.layers == shape.layers;
    for (int k = 0; same && k < shape.layers; k++)
        same = n->shape.width[k] == shape.width[k] &&
               n->shape.act[k] == shape.act[k];
    const char *bad = same ? bearoff_mismatch(&next, n, path)
                           : "latest.net does not match config.json";
    if (bad != NULL) {
        net_free(n);
        if (next.bearoff != s->bearoff)
            bearoff_free(next.bearoff);
        return bad;
    }
    next.table = s->table;
    if (next.bearoff != s->bearoff) {
        table_use_bearoff(s->table, next.bearoff);
        bearoff_free(s->bearoff);
        log_line(stdout, "loaded bearoff %s: %s, %d checkers on %d points, "
                 "hash %016llx", next.bearoff_path,
                 rules_name(next.bearoff->rules), next.bearoff->checkers,
                 next.bearoff->points,
                 (unsigned long long)next.bearoff->hash);
    }
    loaded(&next, n, path, games, hash);
    *s = next;
    table_seed(s->table, s->seed);
    return train_run(s, rules, true);
}

/* A training run's games as they end (lockstep.h), and its checkpoints. */
typedef struct {
    Session *s;
    Trainer *t;
    Lockstep *l;
    Rules rules;
    NetRates base;  /* the rates at the schedule's factor 1 */
    double factor;  /* the schedule's factor now */
    long plies, drops, since, ended;
    double start;
    bool done;
    const char *err;
} TrainLoop;

/* <games>.state: the lockstep's state for the net at that many games
 * (lockstep.h). */
static const char *save_state(const Session *s, Lockstep *l) {
    static char path[2048], msg[2400];
    snprintf(path, sizeof path, "%s/%llu.state", s->checkpoints,
             (unsigned long long)s->games);
    uint64_t hash = net_file_hash(s->net, s->games);
    return lockstep_save(l, path, hash, msg, sizeof msg) ? NULL : msg;
}

/* Logs the interval's figures and saves <games>.net and latest.net, and
 * their states. The weights saved have learned from every full batch so
 * far; the state keeps the partial one, so that where a run checkpoints
 * does not change how it trains. */
static const char *train_checkpoint(TrainLoop *loop) {
    Session *s = loop->s;
    Trainer *t = loop->t;
    lockstep_sync(loop->l);
    double secs = now() - loop->start;
    double win_rate = 0, ppg = 0;
    if (!stopping)
        probe(t->pool, s->net, s->bearoff, loop->rules, 200, &win_rate,
              &ppg);
    /* td is the rms TD error and step how far each update moved V(s), as a
     * fraction of td (net_update): over 1 overshoots. */
    double n_up = t->updates > 0 ? (double)t->updates : 1;
    long since = loop->since ? loop->since : 1;
    char at_db[48] = "";
    if (s->bearoff_training == BEAROFF_TRAINING_STOP)
        snprintf(at_db, sizeof at_db, "  bearoff %5.1f%%",
                 100.0 * (double)loop->ended / (double)since);
    /* With clamp on, the share of targets the clamp moved. */
    char clamped[48] = "";
    if (s->clamp)
        snprintf(clamped, sizeof clamped, "  clamped %.4f%%",
                 100.0 * (double)t->clamped / n_up);
    /* With a schedule, the factor on alpha the next updates step at. */
    char factor[32] = "";
    if (s->schedule.kind != SCHED_CONSTANT || s->schedule.warmup > 0)
        snprintf(factor, sizeof factor, "  rate x%.4f",
                 net_schedule_factor(&s->schedule, s->start,
                                     (uint64_t)s->episodes, s->games));
    log_line(stdout, "games %8llu  plies/s %6.0f  drops %5.1f%%%s  vs "
             "random: win %5.1f%% pts %+.3f  td %.4f  step %.3f max %.3f%s%s",
             (unsigned long long)s->games, (double)loop->plies / secs,
             100.0 * (double)loop->drops / (double)since, at_db,
             100 * win_rate, ppg, sqrt(t->td_sq / n_up), t->step_sum / n_up,
             t->step_max, clamped, factor);
    trainer_stats_reset(t);

    /* The net, its training state (the slots' games and dice and the
     * optimizer's moments), then latest.net, which resume goes on from
     * with the state of its games: so whenever a run stops, latest.net
     * has its state beside it. */
    char name[64];
    snprintf(name, sizeof name, "%llu.net", (unsigned long long)s->games);
    const char *err = save_checkpoint(s, name);
    if (err == NULL)
        err = save_state(s, loop->l);
    if (err == NULL)
        err = save_checkpoint(s, "latest.net");
    loop->since = loop->drops = loop->ended = loop->plies = 0;
    loop->start = now();
    return err;
}

/* The rates at the run's games: alpha times the schedule's factor there,
 * set before the next update. Only a schedule moves them. */
static void schedule_rates(TrainLoop *loop) {
    Session *s = loop->s;
    if (s->schedule.kind == SCHED_CONSTANT && s->schedule.warmup == 0)
        return;
    double f = net_schedule_factor(&s->schedule, s->start,
                                   (uint64_t)s->episodes, s->games);
    if (f == loop->factor)
        return;
    loop->factor = f;
    NetRates r = loop->base;
    for (int k = 0; k <= NET_MAX_LAYERS; k++)
        r.rate[k] = (float)(r.rate[k] * f);
    lockstep_set_rates(loop->l, &r);
}

/* A game has ended. The run stops at once at its last game: no other
 * update is made, whatever the other slots were doing. */
static bool train_game_ended(void *ctx, const Game *g, int points,
                             bool covered) {
    TrainLoop *loop = ctx;
    Session *s = loop->s;
    (void)points;
    s->games++;
    loop->since++;
    loop->ended += covered;
    loop->drops += !covered && state_win_value(&g->state) == 0;
    bool last = s->games == (uint64_t)s->episodes;
    /* A signal is checkpointed once the loop has stopped. */
    if (stopping && !last)
        return false;
    if (loop->since < s->checkpoint_every && !last) {
        schedule_rates(loop);
        return true;
    }
    loop->err = train_checkpoint(loop);
    loop->done = last;
    schedule_rates(loop);
    return loop->err == NULL && !last;
}

/* A resumed run's state for latest.net, <games>.state, which must be of
 * that net. A run from before states were kept has none, and goes on as
 * every resume did then, its slots from the seed and the games and its
 * moments from zero, with a warning; one whose state is there but not its
 * own is refused. */
static const char *resume_state(Session *s, Lockstep *l) {
    static char path[2048], msg[2400];
    snprintf(path, sizeof path, "%s/%llu.state", s->checkpoints,
             (unsigned long long)s->games);
    if (access(path, F_OK) != 0) {
        log_line(stderr, "warning: %s has no %llu.state, from before "
                 "training states were kept: its slots start from the seed "
                 "and its optimizer's moments from zero", s->checkpoints,
                 (unsigned long long)s->games);
        return NULL;
    }
    if (!s->net_hashed)
        return "resume: the net has changed since it was loaded";
    if (!lockstep_load(l, path, s->net_hash, msg, sizeof msg))
        return msg;
    log_line(stdout, "resumed %s", path);
    return NULL;
}

static const char *train_run(Session *s, Rules rules, bool resuming) {
    const char *err = NULL;
    if (s->games >= (uint64_t)s->episodes) {
        log_line(stdout, "already trained to %llu games",
                 (unsigned long long)s->games);
        return NULL;
    }

    NetTraining training;
    err = training_of(s, &s->net->shape, &training);
    if (err != NULL)
        return err;
    if (s->train_ply > 0 && s->backup != BACKUP_BELLMAN)
        return "train ply above 0 needs backup bellman: its targets are "
               "the search's full backups";
    char alpha[352], optimizer[160];
    format_alpha(s, ",", alpha, sizeof alpha);
    format_optimizer(&training, optimizer, sizeof optimizer);
    table_use_net(s->table, NULL); /* its quiz must not read a changing net */
    Trainer *t = trainer_new(s->net, s->threads, &training);
    t->backup = s->backup;
    t->clamp = s->clamp;
    trainer_use_bearoff(t, s->bearoff, s->bearoff_training);
    /* A net whose games end at the database never learns the races it
     * covers, so it comes to need it: each checkpoint says so. */
    if (s->bearoff_training == BEAROFF_TRAINING_STOP)
        s->net->requires = (NetRequirement){(uint8_t)s->bearoff->checkers,
                                            (uint8_t)s->bearoff->points};
    /* The probe plays the net, which must have what it was trained on. */
    err = requirement_met(s, s->net, "the net being trained");
    if (err != NULL) {
        trainer_free(t);
        return err;
    }
    char shape[256];
    shape_format(&s->net->shape, shape, sizeof shape);
    char with[1200] = "";
    if (s->bearoff_training != BEAROFF_TRAINING_OFF)
        snprintf(with, sizeof with, ", bearoff %s %d %d by %s",
                 s->bearoff_path, s->bearoff->checkers, s->bearoff->points,
                 bearoff_training_name(s->bearoff_training));
    char sched[96] = "";
    if (s->schedule.kind != SCHED_CONSTANT || s->schedule.warmup > 0) {
        char end[32];
        format_float(s->schedule.end, end, sizeof end);
        snprintf(sched, sizeof sched, ", %s schedule to %s from %llu, "
                 "warmup %llu", schedule_name(s->schedule.kind), end,
                 (unsigned long long)s->start,
                 (unsigned long long)s->schedule.warmup);
    }
    char slots[48] = "";
    if (s->slots > 1 || s->gpu != GPU_OFF)
        snprintf(slots, sizeof slots, ", %d slots%s", s->slots,
                 s->gpu == GPU_LEARN ? " learning on the gpu"
                 : s->gpu == GPU_ON  ? " on the gpu"
                                     : "");
    char ply[128] = "";
    if (s->train_ply > 0)
        snprintf(ply, sizeof ply, ", train ply %d over %d within %g%s%s",
                 s->train_ply, s->train_play_candidates, s->train_play_delta,
                 s->train_ply >= 2 ? " toward " : "",
                 s->train_ply >= 2 ? lockstep_target_name(s->train_target)
                                   : "");
    log_line(stdout, "%s, net %s: training to %ld games from %llu, alpha %s, "
             "backup %s%s%s, %s%s%s, %d threads, seed %llu%s",
             rules_name(rules), shape, s->episodes, (unsigned long long)s->games,
             alpha, backup_name(s->backup), s->clamp ? " clamped" : "", ply,
             optimizer, sched, slots, s->threads, (unsigned long long)s->seed,
             with);

    /* A run's slots throw their dice from its seed and the games it starts
     * from. A resumed one then goes on from latest.state instead: its
     * slots' games and dice and its optimizer's moments as they were at
     * latest.net, so that it trains exactly as it would have without the
     * stop (resume_state). */
    Lockstep *l = lockstep_new(t, rules, s->slots, s->seed ^ s->games);
    lockstep_set_ply(l, s->train_ply, s->train_play_candidates,
                     s->train_play_delta);
    lockstep_set_target(l, s->train_target);
    Gpu *gpu = gpu_for(s, l, s->net, &training, &err);
    if (err != NULL) {
        lockstep_free(l);
        trainer_free(t);
        return err;
    }
    if (gpu != NULL)
        log_line(stdout, "gpu: %s", gpu_name(gpu));
    /* The rates first, for a resumed partial batch that a smaller batch
     * steps at once. A new run's state at its start, beside the latest.net
     * train wrote, so that one stopped before its first checkpoint resumes
     * exactly. */
    TrainLoop loop = {.s = s, .t = t, .l = l, .rules = rules,
                      .base = training.alpha, .factor = 1};
    schedule_rates(&loop);
    err = resuming ? resume_state(s, l) : save_state(s, l);
    if (err != NULL) {
        lockstep_free(l);
        gpu_free(gpu);
        trainer_free(t);
        return err;
    }
    loop.start = now();
    while (loop.err == NULL && !loop.done && !stopping) {
        s->net_hashed = false;
        if (!lockstep_step(l, train_game_ended, &loop, &loop.plies))
            break;
    }
    err = loop.err;
    /* Stopped by a signal: save what was learned, as far as it got, even
     * in a first game not yet finished. */
    if (err == NULL && stopping && !loop.done)
        err = train_checkpoint(&loop);
    lockstep_free(l);
    gpu_free(gpu);
    trainer_free(t);
    if (stopping && err == NULL)
        log_line(stdout, "stopped by signal at %llu games",
                 (unsigned long long)s->games);
    return err;
}

/* A PureTD export as the loaded net (net_puretd), under the session's
 * rules if it plays them, else the rules it was trained for: a cubeful
 * net jacoby, as PureTD's are. Its hash is of the export's bytes. */
static const char *load_puretd(Session *s, const char *spec) {
    static char msg[1400];
    const char *path = spec + 7;
    PuretdNet *p = puretd_load(path, msg, sizeof msg);
    if (p == NULL)
        return msg;
    Rules rules;
    if (rules_of(s, &rules) != NULL || puretd_rules_check(p, rules) != NULL)
        rules = p->kind == PURETD_DMP       ? DMP
                : p->kind == PURETD_CUBEFUL ? JACOBY
                                            : CUBELESS;
    char why[256];
    Net *n = net_puretd(p, rules, why, sizeof why);
    if (n == NULL) {
        puretd_free(p);
        snprintf(msg, sizeof msg, "cannot load %s: %s", path, why);
        return msg;
    }
    uint64_t hash;
    if (!bench_file_hash(path, &hash)) {
        net_free(n);
        snprintf(msg, sizeof msg, "cannot read %s: %s", path, strerror(errno));
        return msg;
    }
    const char *bad = bearoff_mismatch(s, n, path);
    if (bad != NULL) {
        net_free(n);
        return bad;
    }
    loaded(s, n, spec, 0, hash);
    return NULL;
}

static const char *cmd_load(Session *s, const char *path) {
    static char msg[1200];
    if (strncmp(path, "puretd:", 7) == 0)
        return load_puretd(s, path);
    uint64_t games, hash;
    Net *n = net_load_hashed(path, &games, &hash);
    if (n == NULL) {
        snprintf(msg, sizeof msg, "cannot load %s: %s", path,
                 load_error(errno));
        return msg;
    }
    const char *bad = bearoff_mismatch(s, n, path);
    if (bad != NULL) {
        net_free(n);
        return bad;
    }
    loaded(s, n, path, games, hash);
    return NULL;
}

static void loaded(Session *s, Net *n, const char *path, uint64_t games,
                   uint64_t hash) {
    table_use_net(s->table, NULL); /* it must not hold the old net */
    if (s->net != NULL)
        net_free(s->net);
    s->net = n;
    s->games = games;
    s->net_hash = hash;
    s->net_hashed = true;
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
}

/* The loaded net replaced by one grown from it, which a train that follows
 * starts from: the same rules and encoding, and the same game count, since
 * it has learned as much. */
static void grown(Session *s, Net *m, const char *how) {
    table_use_net(s->table, NULL);
    net_free(s->net);
    s->net = m;
    s->net_hashed = false;
    table_use_net(s->table, s->net);
    s->layers = m->shape.layers;
    s->nact = m->shape.layers;
    for (int k = 0; k < m->shape.layers; k++) {
        s->width[k] = m->shape.width[k];
        s->act[k] = m->shape.act[k];
    }
    char shape[256];
    shape_format(&m->shape, shape, sizeof shape);
    log_line(stdout, "%s: net %s, %llu games", how, shape,
             (unsigned long long)s->games);
}

static const char *cmd_widen(Session *s, const char *list) {
    if (s->net == NULL)
        return "nothing to widen: load weights first";
    if (s->net->puretd != NULL)
        return PURETD_ONLY;
    int width[NET_MAX_LAYERS], count = 0;
    char copy[256], *save = NULL;
    if (strlen(list) >= sizeof copy)
        return "widen list is too long";
    strcpy(copy, list);
    for (char *w = strtok_r(copy, ",", &save); w != NULL;
         w = strtok_r(NULL, ",", &save)) {
        long v;
        if (count == NET_MAX_LAYERS || !parse_long(w, 1, &v) ||
            v > NET_MAX_UNITS)
            return "widen takes a width per hidden layer";
        width[count++] = (int)v;
    }
    if (count != s->net->shape.layers)
        return "widen takes a width per hidden layer";
    Net *m;
    const char *err = net_widen(s->net, width, s->seed, &m);
    if (err != NULL)
        return err;
    grown(s, m, "widened");
    return NULL;
}

static const char *cmd_deepen(Session *s, long after, long width) {
    if (s->net == NULL)
        return "nothing to deepen: load weights first";
    if (s->net->puretd != NULL)
        return PURETD_ONLY;
    Net *m;
    const char *err = net_deepen_to(s->net, (int)after, (int)width, &m);
    if (err != NULL)
        return err;
    grown(s, m, "deepened");
    return NULL;
}

static const char *cmd_save(Session *s, const char *path) {
    static char msg[1200];
    if (s->net == NULL)
        return "nothing to save: load or train first";
    if (s->net->puretd != NULL)
        return PURETD_ONLY;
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

static bool parse_double(const char *text, double *out) {
    char *end;
    errno = 0;
    double v = strtod(text, &end);
    if (errno != 0 || end == text || *end != '\0' || !isfinite(v))
        return false;
    *out = v;
    return true;
}

static const char *cmd_set(Session *s, const char *key, const char *value) {
    long n;
    bool *flag = strcmp(key, "cube use") == 0  ? &s->cube
                 : strcmp(key, "gammons") == 0 ? &s->gammons
                 : strcmp(key, "jacoby") == 0  ? &s->jacoby
                 : strcmp(key, "clamp") == 0   ? &s->clamp
                                               : NULL;
    if (flag != NULL) {
        static char msg[64];
        if (strcmp(value, "on") != 0 && strcmp(value, "off") != 0) {
            snprintf(msg, sizeof msg, "%s is on or off", key);
            return msg;
        }
        bool was = *flag;
        *flag = strcmp(value, "on") == 0;
        /* A game's rules are fixed when it starts, to agree with the net
         * and the bearoff database, so say so: gnubg's would change now. */
        Rules game;
        if (flag != &s->clamp && *flag != was && s->table != NULL &&
            table_game_rules(s->table, &game))
            log_line(stdout, "set %s %s: the game in progress keeps its "
                     "rules (%s); this takes effect from the next game",
                     key, value, rules_name(game));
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
            return "encoding is tesauro; tesauro+derived is retired";
    } else if (strcmp(key, "episodes") == 0) {
        if (!parse_long(value, 1, &s->episodes))
            return "episodes is a positive number of games";
    } else if (strcmp(key, "alpha") == 0) {
        char list[384], *save = NULL;
        float rates[NET_MAX_LAYERS + 1] = {0};
        if (strlen(value) >= sizeof list)
            return "alpha list is too long";
        strcpy(list, value);
        int count = 0;
        for (char *w = strtok_r(list, ",", &save); w != NULL;
             w = strtok_r(NULL, ",", &save)) {
            double a;
            if (count == NET_MAX_LAYERS + 1 || !parse_double(w, &a) ||
                !((float)a > 0) || a > 1)
                return "alpha is up to 9 rates, each a number in (0, 1]";
            rates[count++] = (float)a;
        }
        if (count == 0)
            return "alpha needs at least one rate";
        memcpy(s->alpha, rates, sizeof rates);
        s->nalpha = count;
    } else if (strcmp(key, "schedule") == 0) {
        if (!schedule_parse(value, &s->schedule.kind))
            return "schedule is constant, linear or cosine";
    } else if (strcmp(key, "schedule end") == 0) {
        char *end;
        double v = strtod(value, &end);
        if (end == value || *end != '\0' || !(v >= 0 && v <= 1))
            return "schedule end is a factor in [0, 1]";
        s->schedule.end = (float)v;
    } else if (strcmp(key, "warmup") == 0) {
        if (!parse_long(value, 0, &n))
            return "warmup is a number of games, 0 or more";
        s->schedule.warmup = (uint64_t)n;
    } else if (strcmp(key, "backup") == 0) {
        if (!backup_parse(value, &s->backup))
            return "backup is bellman, sextet or sampled";
    } else if (strcmp(key, "optimizer") == 0) {
        if (!optimizer_parse(value, &s->training.optimizer))
            return "optimizer is sgd, momentum or adam";
    } else if (strcmp(key, "batch") == 0) {
        if (!parse_long(value, 1, &n) || n > 1 << 20)
            return "batch is 1..1048576 updates";
        s->training.batch = (int)n;
    } else if (strcmp(key, "momentum") == 0 ||
               strcmp(key, "adam beta1") == 0 ||
               strcmp(key, "adam beta2") == 0) {
        static char msg[64];
        double v;
        if (!parse_double(value, &v) || !(v >= 0 && (float)v < 1)) {
            snprintf(msg, sizeof msg, "%s is a number in [0, 1)", key);
            return msg;
        }
        *(strcmp(key, "momentum") == 0     ? &s->training.momentum
          : strcmp(key, "adam beta1") == 0 ? &s->training.beta1
                                           : &s->training.beta2) = (float)v;
    } else if (strcmp(key, "adam epsilon") == 0) {
        double v;
        if (!parse_double(value, &v) || !((float)v > 0) || v > 1)
            return "adam epsilon is a number in (0, 1]";
        s->training.epsilon = (float)v;
    } else if (strcmp(key, "weight-decay") == 0) {
        double v;
        if (!parse_double(value, &v) || !(v >= 0) || v > 1)
            return "weight-decay is a number in [0, 1]";
        s->training.weight_decay = (float)v;
    } else if (strcmp(key, "init") == 0) {
        if (!init_parse(value, &s->init))
            return "init is a scale in (0, 1], he or xavier";
    } else if (strcmp(key, "threads") == 0) {
        if (!parse_long(value, 1, &n) || n > THREADS_MAX)
            return "threads is 1..1024";
        s->threads = (int)n;
    } else if (strcmp(key, "seed") == 0) {
        char *end;
        errno = 0;
        unsigned long long v = strtoull(value, &end, 10);
        if (errno != 0 || value[0] < '0' || value[0] > '9' ||
            end == value || *end != '\0')
            return "seed is a non-negative number";
        s->seed = v;
        if (s->table != NULL)
            table_seed(s->table, v);
    } else if (strcmp(key, "checkpoints") == 0) {
        if (strlen(value) >= sizeof s->checkpoints)
            return "checkpoints path is too long";
        strcpy(s->checkpoints, value);
    } else if (strcmp(key, "gpu") == 0) {
        int use = -1;
        for (int i = GPU_OFF; i <= GPU_LEARN; i++)
            if (strcmp(value, GPU_USES[i]) == 0)
                use = i;
        if (use < 0)
            return "gpu is off, on or learn";
        if (use != GPU_OFF && !gpu_built())
            return "gpu: this fern was built without CUDA; make CUDA=1";
        s->gpu = use;
    } else if (strcmp(key, "train ply") == 0) {
        if (!parse_long(value, 0, &n) || n > LOOKAHEAD_MAX_PLY)
            return "train ply is 0..2";
        s->train_ply = (int)n;
    } else if (strcmp(key, "train play-candidates") == 0) {
        if (!parse_long(value, 1, &n) || n > ROLL_PLAYS_MAX)
            return "train play-candidates is a positive number";
        s->train_play_candidates = (int)n;
    } else if (strcmp(key, "train target") == 0) {
        int target = lockstep_target_parse(value);
        if (target < 0)
            return "train target is mean, h1 or h2";
        s->train_target = (LockstepTarget)target;
    } else if (strcmp(key, "slots") == 0) {
        if (!parse_long(value, 1, &n) || n > 1 << 16)
            return "slots is 1..65536 games";
        s->slots = (int)n;
    } else if (strcmp(key, "checkpoint-every") == 0) {
        if (!parse_long(value, 1, &s->checkpoint_every))
            return "checkpoint-every is a positive number of games";
    } else if (strcmp(key, "rollout games") == 0) {
        if (!parse_long(value, BENCH_BLOCK, &n) || n % BENCH_BLOCK != 0)
            return "rollout games is a positive multiple of 1296";
        RolloutSettings check = {.games = n, .threads = s->threads};
        const char *bad = rollout_check(&check);
        if (bad != NULL)
            return bad;
        s->rollout_games = n;
    } else if (strcmp(key, "rollout truncate") == 0) {
        if (strcmp(value, "off") == 0)
            s->rollout_truncate = 0;
        else if (parse_long(value, 2, &n) && n <= 100000)
            s->rollout_truncate = (int)n;
        else
            return "rollout truncate is off, or 2 or more plies";
    } else if (strcmp(key, "rollout vr") == 0) {
        if (strcmp(value, "on") != 0 && strcmp(value, "off") != 0)
            return "rollout vr is on or off";
        s->rollout_vr = strcmp(value, "on") == 0;
    } else if (strcmp(key, "bearoff training") == 0) {
        if (!bearoff_training_parse(value, &s->bearoff_training))
            return "bearoff training is off, backup or stop";
    } else if (strcmp(key, "gnubg") == 0) {
        if (value[0] == '\0' || strlen(value) >= sizeof s->gnubg)
            return "gnubg is the path of the gnubg program";
        snprintf(s->gnubg, sizeof s->gnubg, "%s", value);
    } else if (strcmp(key, "match reference") == 0) {
        if (value[0] == '\0' || strlen(value) >= sizeof s->match_reference)
            return "match reference is a checkpoint, puretd:<export> or off";
        snprintf(s->match_reference, sizeof s->match_reference, "%s",
                 strcmp(value, "off") == 0 ? "" : value);
    } else if (strcmp(key, "bearoff requirement") == 0) {
        if (strcmp(value, "on") != 0 && strcmp(value, "off") != 0)
            return "bearoff requirement is on or off";
        s->bearoff_requirement = strcmp(value, "on") == 0;
    } else if (strcmp(key, "score ply") == 0) {
        if (!parse_long(value, 0, &n) || n > SEARCH_MAX_PLY)
            return "score ply is 0..4";
        s->score_ply = (int)n;
    } else if (strcmp(key, "score play-candidates") == 0) {
        if (!parse_long(value, 1, &n) || n > ROLL_PLAYS_MAX)
            return "score play-candidates is a positive number";
        s->score_play_candidates = (int)n;
    } else if (strcmp(key, "score cap") == 0) {
        char *end;
        errno = 0;
        double d = strtod(value, &end);
        if (strcmp(value, "off") == 0)
            s->score_cap = 0;
        else if (errno != 0 || end == value || *end != '\0' || !(d > 0) ||
                 d > 1000)
            return "score cap is off or an equity above 0";
        else
            s->score_cap = d;
    } else if (strcmp(key, "sample decisions") == 0) {
        if (strcmp(value, "off") == 0)
            s->sample_decisions = 0;
        else if (!parse_long(value, 1, &n))
            return "sample decisions is off or a positive number";
        else
            s->sample_decisions = n;
    } else if (strcmp(key, "sample ply") == 0) {
        if (!parse_long(value, 0, &n) || n > SEARCH_MAX_PLY)
            return "sample ply is 0..4";
        s->sample_ply = (int)n;
    } else if (strcmp(key, "sample play-candidates") == 0) {
        if (!parse_long(value, 1, &n) || n > ROLL_PLAYS_MAX)
            return "sample play-candidates is a positive number";
        s->sample_play_candidates = (int)n;
    } else if (strcmp(key, "sample candidates") == 0) {
        if (!parse_long(value, 2, &n) || n > ROLL_PLAYS_MAX)
            return "sample candidates is 2 or more";
        s->sample_candidates = (int)n;
    } else if (strcmp(key, "sample play-delta") == 0 ||
               strcmp(key, "sample delta") == 0 ||
               strcmp(key, "sample cube-delta") == 0 ||
               strcmp(key, "score play-delta") == 0 ||
               strcmp(key, "train play-delta") == 0) {
        static char msg[64];
        char *end;
        errno = 0;
        double d = strtod(value, &end);
        if (errno != 0 || end == value || *end != '\0' || !(d >= 0) ||
            d > 1000) {
            snprintf(msg, sizeof msg, "%s is an equity of at least 0", key);
            return msg;
        }
        double *to = strcmp(key, "sample play-delta") == 0 ? &s->sample_play_delta
                     : strcmp(key, "sample delta") == 0    ? &s->sample_delta
                     : strcmp(key, "score play-delta") == 0 ? &s->score_play_delta
                     : strcmp(key, "train play-delta") == 0 ? &s->train_play_delta
                                                           : &s->sample_cube_delta;
        *to = d;
    } else {
        return "unknown setting";
    }
    return NULL;
}

/* A bearoff database serves one rules only, so a database and the rules
 * in play must agree wherever both are known: the loaded net's, the game's
 * and a new game's. Each is checked as it is set, so they never disagree.
 * NULL if b agrees with rules, else why not; what names the other side. */
static const char *bearoff_agrees(const Bearoff *b, Rules rules,
                                  const char *what) {
    static char msg[256];
    if (b == NULL || b->rules == rules)
        return NULL;
    snprintf(msg, sizeof msg, "the bearoff database is of %s, but %s is of "
             "%s: unload bearoff, or load a database of %s",
             rules_name(b->rules), what, rules_name(rules), rules_name(rules));
    return msg;
}

/* new game or new session, under the session's rules. */
static const char *cmd_new(Session *s, bool session) {
    Rules rules;
    const char *err = rules_of(s, &rules);
    if (err != NULL)
        return err;
    if (s->net != NULL && s->net->rules != rules) {
        /* Name both, so the fix is plain: the net's rules or another net. */
        static char msg[160];
        snprintf(msg, sizeof msg,
                 "the loaded net was trained under other rules (%s, not "
                 "%s): set the rules to match, or load a %s net",
                 rules_name(s->net->rules), rules_name(rules),
                 rules_name(rules));
        return msg;
    }
    err = bearoff_agrees(s->bearoff, rules, "the new game");
    if (err == NULL && s->net != NULL)
        err = requirement_met(s, s->net, "the loaded net");
    if (err != NULL)
        return err;
    table_use_net(s->table, s->net);
    table_new_game(s->table, rules, session);
    return NULL;
}

/* Self-play by the loaded net that writes the hard decisions it meets
 * (sample.h), to out and their provenance to out.games, each written to a
 * temporary file and linked into place without replacing either output.
 * The sample is published last, once its provenance exists. The net must be a
 * checkpoint as
 * loaded, since a benchmark names its net by the hash of the file. */
static const char *cmd_sample(Session *s, long games, const char *out) {
    static char msg[1200];
    if (s->net == NULL)
        return "sample needs a net: load weights <file>";
    if (!s->net_hashed)
        return "sample needs a net as loaded from a checkpoint, unchanged, "
               "since the file names it by its hash; save weights, then load "
               "them";
    const char *unmet = requirement_met(s, s->net, "the loaded net");
    if (unmet != NULL)
        return unmet;
    char games_path[1100], tmp[1100], games_tmp[1100];
    if (strlen(out) > 1000)
        return "sample: the output path is too long";
    snprintf(games_path, sizeof games_path, "%s.games", out);
    const char *targets[] = {out, games_path};
    for (int i = 0; i < 2; i++) {
        struct stat st;
        if (lstat(targets[i], &st) == 0) {
            snprintf(msg, sizeof msg, "sample output already exists: %s; "
                     "choose another name", targets[i]);
            return msg;
        }
        if (errno != ENOENT) {
            snprintf(msg, sizeof msg, "%s: %s", targets[i], strerror(errno));
            return msg;
        }
    }
    snprintf(tmp, sizeof tmp, "%s.tmp.XXXXXX", out);
    snprintf(games_tmp, sizeof games_tmp, "%s.games.tmp.XXXXXX", out);
    int fd = mkstemp(tmp), gd = -1;
    FILE *f = fd < 0 ? NULL : fdopen(fd, "w"), *g = NULL;
    if (f != NULL) {
        gd = mkstemp(games_tmp);
        g = gd < 0 ? NULL : fdopen(gd, "w");
    }
    if (f == NULL || g == NULL) {
        int saved = errno;
        if (f != NULL)
            fclose(f);
        else if (fd >= 0)
            close(fd);
        if (fd >= 0)
            remove(tmp);
        if (gd >= 0) {
            close(gd);
            remove(games_tmp);
        }
        snprintf(msg, sizeof msg, "cannot write sample %s: %s", out,
                 strerror(saved));
        return msg;
    }

    BenchHeader h = {0};
    snprintf(h.net_file, sizeof h.net_file, "%s", s->from);
    h.net_hash = s->net_hash;
    h.net_games = s->games;
    h.rules = s->net->rules;
    h.shape = s->net->shape;
    SampleSettings set = {
        .net = s->net,
        .ply = s->sample_ply,
        .play_candidates = s->sample_play_candidates,
        .play_delta = s->sample_play_delta,
        .candidates = s->sample_candidates,
        .delta = s->sample_delta,
        .cube_delta = s->sample_cube_delta,
        .seed = s->seed,
        .games = games,
        .decisions = s->sample_decisions,
        .threads = s->threads,
        .bearoff = s->bearoff,
        .progress = true,
        .stop = &stopping,
    };
    double start = now();
    char err[256];
    bool ok = sample_run(&set, &h, f, g, err, sizeof err);
    if (ok && stopping) {
        snprintf(err, sizeof err, "sample stopped by signal");
        ok = false;
    }
    bool written = fflush(f) == 0 && !ferror(f) && fflush(g) == 0 && !ferror(g);
    written = (fclose(f) == 0) & written;
    written = (fclose(g) == 0) & written;
    if (!ok || !written) {
        remove(tmp);
        remove(games_tmp);
        if (ok)
            snprintf(msg, sizeof msg, "cannot write %s: %s", out,
                     strerror(errno));
        else
            snprintf(msg, sizeof msg, "%s", err);
        return msg;
    }
    /* link is no-clobber even if another writer appeared after preflight.
     * On a failed second link, undo only the provenance we just published.
     * A crash between links can leave an orphan .games, but never a new
     * sample with missing provenance or a replaced old sample. */
    bool linked = link(games_tmp, games_path) == 0;
    if (!linked || link(tmp, out) != 0) {
        int saved = errno;
        if (linked)
            remove(games_path);
        remove(tmp);
        remove(games_tmp);
        snprintf(msg, sizeof msg, "cannot publish sample %s: %s", out,
                 strerror(saved));
        return msg;
    }
    remove(tmp);
    remove(games_tmp);
    log_line(stdout, "sample %s: %s, ply %d, seed %llu, %ld games, %ld plies; "
             "cube %ld of %ld kept, move %ld of %ld; %ld records  %.1fs",
             out, rules_name(h.rules), h.ply, (unsigned long long)h.sample_seed,
             h.games, h.plies, h.cube_kept, h.cube_met, h.move_kept,
             h.move_met, h.records, now() - start);
    return NULL;
}

/* The equity the loaded net gives up on a benchmark (score.h): a line for
 * each kind of decision. The provenance is <bench>.games, which rollout and
 * merge copy from the sample's, if it exists. */
static const char *cmd_score(Session *s, const char *bench,
                             const char *details) {
    static char msg[1400];
    if (s->net == NULL)
        return "score needs a net: load weights <file>";
    const char *unmet = requirement_met(s, s->net, "the loaded net");
    if (unmet != NULL)
        return unmet;
    char games[1100] = "";
    FILE *probe;
    if (strlen(bench) < 1000) {
        snprintf(games, sizeof games, "%s.games", bench);
        if ((probe = fopen(games, "r")) != NULL)
            fclose(probe);
        else
            games[0] = '\0';
    }
    FILE *d = NULL;
    if (details != NULL && (d = fopen(details, "w")) == NULL) {
        snprintf(msg, sizeof msg, "cannot write %s: %s", details,
                 strerror(errno));
        return msg;
    }
    ScoreSettings set = {.net = s->net,
                         .ply = s->score_ply,
                         .play_candidates = s->score_play_candidates,
                         .play_delta = s->score_play_delta,
                         .threads = s->threads,
                         .bearoff = s->bearoff};
    ScoreResult r;
    double start = now();
    bool ok = score_file(&set, bench, games[0] ? games : NULL, d, &r, msg,
                         sizeof msg);
    if (d != NULL && fclose(d) != 0 && ok) {
        snprintf(msg, sizeof msg, "cannot write %s: %s", details,
                 strerror(errno));
        ok = false;
    }
    if (!ok)
        return msg;
    static const char *const names[] = {"move", "double", "take", "all"};
    for (int k = 0; k < SCORE_KINDS; k++) {
        const ScoreKind *sk = &r.kind[k];
        if (sk->decisions == 0)
            continue;
        log_line(stdout, "score %s: %s, ply %d: %-6s %6ld decisions  loss "
                 "%.4f +/- %.4f  best %.1f%%  missed %ld  (%s%ld %s)", bench,
                 rules_name(s->net->rules), s->score_ply, names[k],
                 sk->decisions, sk->loss, sk->se,
                 100.0 * (double)sk->best / (double)sk->decisions, sk->misses,
                 "", sk->units, r.by_games ? "games" : "records");
    }
    if (s->bearoff != NULL)
        log_line(stdout, "score %s: with bearoff %s, %d checkers on %d points",
                 bench, s->bearoff_path, s->bearoff->checkers,
                 s->bearoff->points);
    log_line(stdout, "score %s: done  %.1fs", bench, now() - start);
    return NULL;
}

/* A noise scale, which is meaningless when the mean gradient is lost in
 * its own noise. */
static void format_scale(double trace, double mean_sq, char *out,
                         size_t size) {
    if (!(mean_sq > 0) || !isfinite(trace))
        snprintf(out, size, "%10s", "-");
    else
        snprintf(out, size, "%10.4g", trace / mean_sq);
}

/* The noise of the loaded net's gradient (noise.h): a line of totals, then
 * a line a weight layer and one for the whole net, each with |G|^2, what was
 * taken off it for the noise of its own estimate, and the noise scale of
 * each backup. A correction near |G|^2 means too few positions. */
static const char *cmd_noise(Session *s, long positions) {
    static char msg[256];
    if (s->net == NULL)
        return "noise needs a net: load weights <file>";
    if (s->net->puretd != NULL)
        return PURETD_ONLY;
    const char *bad = bearoff_agrees(s->bearoff, s->net->rules,
                                     "the loaded net");
    if (bad != NULL)
        return bad;
    NoiseSettings set = {.net = s->net,
                         .bearoff = s->bearoff,
                         .threads = s->threads,
                         .seed = s->seed,
                         .positions = positions,
                         .stop = &stopping};
    NoiseResult r;
    double start = now();
    if (!noise_measure(&set, &r, msg, sizeof msg))
        return msg;
    log_line(stdout, "noise: %s, seed %llu, %ld positions (%ld cube) in %ld "
             "games  td rms %.4f  dice rms sextet %.4f sampled %.4f  "
             "design effect %.2f",
             rules_name(s->net->rules), (unsigned long long)s->seed,
             r.positions, r.cube, r.games, sqrt(r.td_sq),
             sqrt(r.dice_sq[BACKUP_SEXTET]), sqrt(r.dice_sq[BACKUP_SAMPLED]),
             r.design);
    for (int k = 0; k <= r.layers; k++) {
        const NoiseLayer *l = k < r.layers ? &r.layer[k] : &r.all;
        char name[24], b[NOISE_BACKUPS][24];
        if (k == r.layers)
            snprintf(name, sizeof name, "all");
        else if (k == r.layers - 1)
            snprintf(name, sizeof name, "output");
        else
            snprintf(name, sizeof name, "layer %d", k + 1);
        for (int i = 0; i < NOISE_BACKUPS; i++)
            format_scale(l->trace[i], l->mean_sq, b[i], sizeof b[i]);
        log_line(stdout, "noise %-7s %8zu weights  |G|^2 %.4g (less %.2g of "
                 "noise)  scale bellman %s sextet %s sampled %s",
                 name, l->weights, l->mean_sq, l->mean_var, b[0], b[1], b[2]);
    }
    log_line(stdout, "noise: done  %.1fs", now() - start);
    return NULL;
}

/* <bench>.games if it exists, else "". */
static void provenance_of(const char *bench, char *games, size_t size) {
    games[0] = '\0';
    if (strlen(bench) + 7 > size)
        return;
    snprintf(games, size, "%s.games", bench);
    FILE *probe = fopen(games, "r");
    if (probe != NULL)
        fclose(probe);
    else
        games[0] = '\0';
}

/* Two nets on one benchmark, decision by decision (score.h): for each kind,
 * a's mean loss less b's and the error of that difference, and how often
 * they chose differently. Either may be puretd:<export>, a PureTD net,
 * which decides at 0-ply whatever set score ply says. The session's net is
 * left alone. */
static const char *cmd_score_pair(Session *s, const char *bench,
                                  const char *path_a, const char *path_b) {
    static char msg[2400];
    char games[1100];
    provenance_of(bench, games, sizeof games);
    const char *paths[2] = {path_a, path_b};
    Net *net[2] = {NULL, NULL};
    PuretdNet *puretd[2] = {NULL, NULL};
    ScoreBench *b = NULL;
    ScoreRun *run[2] = {NULL, NULL};
    ScoreResult res[2];
    const char *err = NULL;
    double start = now();

    for (int k = 0; k < 2 && err == NULL; k++) {
        uint64_t trained;
        if (strncmp(paths[k], "puretd:", 7) == 0) {
            puretd[k] = puretd_load(paths[k] + 7, msg, sizeof msg);
            if (puretd[k] == NULL)
                err = msg;
            continue;
        }
        net[k] = load_quiet(paths[k], &trained, msg, sizeof msg);
        if (net[k] == NULL)
            err = msg;
        else if ((err = requirement_met(s, net[k], paths[k])) == NULL)
            err = bearoff_mismatch(s, net[k], paths[k]);
    }
    if (err == NULL &&
        (b = score_bench_load(bench, games[0] ? games : NULL, msg,
                              sizeof msg)) == NULL)
        err = msg;
    for (int k = 0; k < 2 && err == NULL; k++) {
        ScoreSettings set = {.net = net[k],
                             .puretd = puretd[k],
                             .ply = s->score_ply,
                             .play_candidates = s->score_play_candidates,
                             .play_delta = s->score_play_delta,
                             .threads = s->threads,
                             .bearoff = s->bearoff};
        run[k] = score_bench_run(b, &set, msg, sizeof msg);
        if (run[k] == NULL)
            err = msg;
        else
            score_run_result(b, run[k], &res[k]);
    }
    if (err == NULL) {
        ScorePair pair;
        score_run_pair(b, run[0], run[1], s->score_cap, &pair);
        char capped[64] = "";
        if (pair.cap > 0)
            snprintf(capped, sizeof capped, ", each loss capped at %g",
                     pair.cap);
        static const char *const names[] = {"move", "double", "take", "all"};
        for (int k = 0; k < SCORE_KINDS; k++) {
            const ScoreKind *d = &pair.kind[k];
            if (d->decisions == 0)
                continue;
            log_line(stdout, "score %s: %s, ply %d: %-6s %6ld decisions  "
                     "a %.4f  b %.4f  a-b %+.4f +/- %.4f  differ %ld  "
                     "missed %ld %ld  (%ld %s)", bench,
                     rules_name(score_bench_rules(b)), s->score_ply, names[k],
                     d->decisions, res[0].kind[k].loss, res[1].kind[k].loss,
                     d->loss, d->se, pair.differ[k], res[0].kind[k].misses,
                     res[1].kind[k].misses, d->units,
                     pair.by_games ? "games" : "records");
        }
        if (pair.hits.decisions > 0)
            log_line(stdout, "score %s: %s, ply %d: %-6s %6ld decisions  "
                     "a %.4f  b %.4f  a-b %+.4f +/- %.4f  where neither "
                     "missed%s; misses charged a %.4f  b %.4f", bench,
                     rules_name(score_bench_rules(b)), s->score_ply, "move",
                     pair.hits.decisions, pair.hits_a, pair.hits_b,
                     pair.hits.loss, pair.hits.se, capped, pair.charge_a,
                     pair.charge_b);
        for (int c = 0; c < SCORE_CLASSES; c++) {
            const ScoreKind *d = &pair.cls[c];
            if (d->decisions == 0 ||
                (c >= SCORE_CUBE_CENTRED &&
                 !rules_has_cube(score_bench_rules(b))))
                continue;
            log_line(stdout, "score %s: %s, ply %d: %-6s %6ld decisions  "
                     "a %.4f  b %.4f  a-b %+.4f +/- %.4f  where neither "
                     "missed%s, %s", bench, rules_name(score_bench_rules(b)),
                     s->score_ply, "move", d->decisions, pair.cls_a[c],
                     pair.cls_b[c], d->loss, d->se, capped,
                     score_class_name(c));
        }
        log_line(stdout, "score %s: a %s, b %s  %.1fs", bench, path_a, path_b,
                 now() - start);
    }
    score_run_free(run[0]);
    score_run_free(run[1]);
    score_bench_free(b);
    net_free(net[0]);
    net_free(net[1]);
    puretd_free(puretd[0]);
    puretd_free(puretd[1]);
    return err;
}

/* A run's numbered checkpoints on a benchmark, read once, oldest first: a
 * line for each with its move loss, and its paired difference from the
 * checkpoint before, so that a run's progress and where it stopped are one
 * command. With every > 0, only the checkpoints at multiples of it, and the
 * newest. The session's net is left alone. */
static const char *cmd_score_run(Session *s, const char *bench,
                                 const char *dir, long every) {
    static char msg[2400];
    char games[1100], path[2048];
    provenance_of(bench, games, sizeof games);
    unsigned long long *list;
    int count = list_checkpoints(dir, &list);
    if (count < 0) {
        snprintf(msg, sizeof msg, "%s: %s", dir, strerror(errno));
        return msg;
    }
    if (count == 0) {
        free(list);
        snprintf(msg, sizeof msg, "%s: no numbered checkpoints", dir);
        return msg;
    }
    ScoreBench *b = score_bench_load(bench, games[0] ? games : NULL, msg,
                                     sizeof msg);
    if (b == NULL) {
        free(list);
        return msg;
    }
    const char *err = NULL;
    ScoreRun *prev = NULL;
    unsigned long long prev_games = 0;
    double start = now();
    int scored = 0;
    /* list is newest first. */
    for (int i = count - 1; i >= 0 && err == NULL; i--) {
        if (every > 0 && i > 0 && list[i] % (unsigned long long)every != 0)
            continue;
        snprintf(path, sizeof path, "%s/%llu.net", dir, list[i]);
        uint64_t trained;
        Net *net = load_quiet(path, &trained, msg, sizeof msg);
        if (net == NULL) {
            err = msg;
            break;
        }
        if ((err = requirement_met(s, net, path)) == NULL)
            err = bearoff_mismatch(s, net, path);
        ScoreRun *run = NULL;
        if (err == NULL) {
            ScoreSettings set = {.net = net,
                                 .ply = s->score_ply,
                                 .play_candidates = s->score_play_candidates,
                                 .play_delta = s->score_play_delta,
                                 .threads = s->threads,
                                 .bearoff = s->bearoff};
            run = score_bench_run(b, &set, msg, sizeof msg);
            if (run == NULL)
                err = msg;
        }
        if (err == NULL) {
            ScoreResult r;
            score_run_result(b, run, &r);
            const ScoreKind *all = &r.kind[SCORE_ALL];
            char step[96] = "";
            if (prev != NULL) {
                ScorePair pair;
                score_run_pair(b, run, prev, 0, &pair);
                snprintf(step, sizeof step, "  vs %llu %+.4f +/- %.4f",
                         prev_games, pair.kind[SCORE_ALL].loss,
                         pair.kind[SCORE_ALL].se);
            }
            log_line(stdout, "score %s: %s, ply %d: %10llu  loss %.4f +/- "
                     "%.4f  best %.1f%%  missed %ld%s", bench,
                     rules_name(net->rules), s->score_ply, list[i], all->loss,
                     all->se, 100.0 * (double)all->best /
                                  (double)(all->decisions ? all->decisions : 1),
                     r.kind[SCORE_MOVE].misses, step);
            score_run_free(prev);
            prev = run;
            prev_games = list[i];
            scored++;
        }
        net_free(net);
    }
    if (err == NULL)
        log_line(stdout, "score %s: %d checkpoints of %s  %.1fs", bench,
                 scored, dir, now() - start);
    score_run_free(prev);
    score_bench_free(b);
    free(list);
    return err;
}

/* Rolls out a sample's decisions with the loaded net (rollout.h). */
static const char *cmd_rollout(Session *s, const char *sample, const char *out,
                               int shard, int shards) {
    static char msg[1400];
    if (s->net == NULL)
        return "rollout needs the sample's net: load weights <file>";
    if (!s->net_hashed)
        return "rollout needs the sample's net as loaded from its checkpoint, "
               "unchanged";
    const char *unmet = requirement_met(s, s->net, "the loaded net");
    if (unmet != NULL)
        return unmet;
    RolloutSettings set = {.net = s->net,
                           .games = s->rollout_games,
                           .truncate = s->rollout_truncate,
                           .vr = s->rollout_vr,
                           .seed = s->seed,
                           .threads = s->threads,
                           .bearoff = s->bearoff,
                           .stop = &stopping};
    if (!rollout_file(&set, s->net_hash, sample, out, shard, shards, msg,
                      sizeof msg))
        return msg;
    return NULL;
}

/* Solves a bearoff database under the session's rules and writes it. */
static const char *cmd_bearoff_build(Session *s, long checkers, long points,
                                     const char *path) {
    static char msg[1200];
    Rules rules;
    const char *err = rules_of(s, &rules);
    if (err != NULL)
        return err;
    err = bearoff_check((int)checkers, (int)points);
    if (err != NULL)
        return err;
    double start = now();
    char why[256];
    Bearoff *b = bearoff_build(rules, (int)checkers, (int)points, s->threads,
                               why, sizeof why);
    if (b == NULL) {
        snprintf(msg, sizeof msg, "%s", why);
        return msg;
    }
    if (!bearoff_save(b, path)) {
        snprintf(msg, sizeof msg, "cannot write %s: %s", path,
                 strerror(errno));
        bearoff_free(b);
        return msg;
    }
    log_line(stdout, "bearoff %s: %s, %d checkers on %d points, %llu "
             "positions a side, hash %016llx  %.1fs", path, rules_name(rules),
             b->checkers, b->points, (unsigned long long)b->positions,
             (unsigned long long)b->hash, now() - start);
    bearoff_free(b);
    return NULL;
}

static const char *cmd_load_bearoff(Session *s, const char *path) {
    static char msg[1200];
    Bearoff *b = bearoff_load(path, msg, sizeof msg);
    if (b == NULL)
        return msg;
    Rules game;
    const char *err = s->net != NULL
                          ? bearoff_agrees(b, s->net->rules, "the loaded net")
                          : NULL;
    if (err == NULL && table_game_rules(s->table, &game))
        err = bearoff_agrees(b, game, "the game in progress");
    if (err != NULL) {
        bearoff_free(b);
        snprintf(msg, sizeof msg, "%s", err);
        return msg;
    }
    table_use_bearoff(s->table, b);
    bearoff_free(s->bearoff);
    s->bearoff = b;
    snprintf(s->bearoff_path, sizeof s->bearoff_path, "%s", path);
    log_line(stdout, "loaded bearoff %s: %s, %d checkers on %d points, hash "
             "%016llx", path, rules_name(b->rules), b->checkers, b->points,
             (unsigned long long)b->hash);
    return NULL;
}

static const char *run(Session *s, char *line);

static const char *gui_run(void *ctx, char *line) {
    return run(ctx, line);
}

static void gui_prompt(void *ctx, char *buf, size_t size) {
    table_prompt(((Session *)ctx)->table, buf, size);
}

/* The prompt moves to the browser (gui.h) until Ctrl-C, or quit there,
 * which quits fern too. */
static const char *cmd_gui(Session *s, int port) {
    GuiHost host = {.run = gui_run, .prompt = gui_prompt,
                    .table = s->table, .ctx = s};
    table_quiz_default(s->table);
    return gui_serve(port, &stopping, &host);
}

/* Runs one command. Returns NULL, an error message, or "quit". */
/* Whether a help line names a command that starts with prefix: at the
 * line's start, or after "| " as in "double | take | drop". */
static bool help_matches(const char *line, size_t len, const char *prefix) {
    size_t n = strlen(prefix);
    for (size_t i = 0; i + n <= len; i++)
        if ((i == 0 || (i >= 2 && line[i - 2] == '|' && line[i - 1] == ' ')) &&
            strncmp(line + i, prefix, n) == 0)
            return true;
    return false;
}

/* Prints the help, or with a prefix only its entries that start with it:
 * an entry is an unindented line and the indented lines below it. Returns
 * whether it printed anything. */
static bool help_show(const char *prefix) {
    const char *texts[] = {HELP, HELP_NET, HELP_TRAIN, HELP_MATCH,
                           HELP_BENCH, HELP_BEAROFF};
    bool any = false;
    for (size_t t = 0; t < sizeof texts / sizeof texts[0]; t++) {
        if (prefix[0] == '\0') {
            fputs(texts[t], stdout);
            any = true;
            continue;
        }
        bool in = false;
        for (const char *line = texts[t]; *line != '\0';) {
            const char *end = strchr(line, '\n');
            size_t len = end != NULL ? (size_t)(end - line) + 1
                                     : strlen(line);
            if (line[0] != ' ')
                in = help_matches(line, len, prefix);
            if (in) {
                fwrite(line, 1, len, stdout);
                any = true;
            }
            line += len;
        }
    }
    return any;
}

static const char *run(Session *s, char *line) {
    char *words[16];
    int n = 0;
    for (char *w = strtok(line, " \t\r\n"); w != NULL && n < 16;
         w = strtok(NULL, " \t\r\n"))
        words[n++] = w;
    if (n == 0 || words[0][0] == '#')
        return NULL;

    const char *cmd = words[0];
    long a = 0, b = 0;

    if (strcmp(cmd, "quit") == 0 || strcmp(cmd, "exit") == 0)
        return "quit";
    if (strcmp(cmd, "help") == 0) {
        char prefix[256] = "";
        size_t len = 0;
        for (int i = 1; i < n; i++) {
            int w = snprintf(prefix + len, sizeof prefix - len, "%s%s",
                             i > 1 ? " " : "", words[i]);
            if (w < 0 || (size_t)w >= sizeof prefix - len)
                return "help: too long";
            len += (size_t)w;
        }
        static char unknown[300];
        if (help_show(prefix))
            return NULL;
        snprintf(unknown, sizeof unknown, "no command starts with `%s'",
                 prefix);
        return unknown;
    }
    if (strcmp(cmd, "gui") == 0)
        return n <= 2 && (n == 1 || (parse_long(words[1], 0, &a) &&
                                     a <= 65535))
                   ? cmd_gui(s, n == 2 ? (int)a : 8086)
                   : "usage: gui [port], a port is 0..65535";
    if (strcmp(cmd, "new") == 0)
        return n == 2 && (strcmp(words[1], "game") == 0 ||
                          strcmp(words[1], "session") == 0)
                   ? cmd_new(s, strcmp(words[1], "session") == 0)
                   : "usage: new game|session";

    /* The game's commands, and its set and show, are the table's. A move
     * refused is part of the game, as in gnubg: it is told like the rest of
     * the game and does not stop a script. */
    table_use_net(s->table, s->net);
    const char *told = table_command(s->table, words, n);
    if (told != TABLE_UNKNOWN) {
        if (told != NULL)
            puts(told);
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
    if (strcmp(cmd, "show") == 0) {
        char key[64] = "";
        for (int i = 1; i < n; i++) {
            if (strlen(key) + strlen(words[i]) + 2 > sizeof key)
                return "show: too long";
            if (i > 1)
                strcat(key, " ");
            strcat(key, words[i]);
        }
        return n >= 2 ? cmd_show(s, key) : "usage: show <setting>|settings";
    }
    if (strcmp(cmd, "load") == 0) {
        if (n >= 2 && strcmp(words[1], "bearoff") == 0)
            return n == 3 ? cmd_load_bearoff(s, words[2])
                          : "usage: load bearoff <file>";
        return n == 3 && strcmp(words[1], "weights") == 0
                   ? cmd_load(s, words[2])
                   : "usage: load weights <file>";
    }
    if (strcmp(cmd, "unload") == 0) {
        if (n != 2 || strcmp(words[1], "bearoff") != 0)
            return "usage: unload bearoff";
        table_use_bearoff(s->table, NULL);
        bearoff_free(s->bearoff);
        s->bearoff = NULL;
        return NULL;
    }
    if (strcmp(cmd, "bearoff") == 0)
        return n == 5 && strcmp(words[1], "build") == 0 &&
                       parse_long(words[2], 0, &a) &&
                       parse_long(words[3], 0, &b)
                   ? cmd_bearoff_build(s, a, b, words[4])
                   : "usage: bearoff build <checkers> <points> <file>";
    if (strcmp(cmd, "save") == 0)
        return n == 3 && strcmp(words[1], "weights") == 0
                   ? cmd_save(s, words[2])
                   : "usage: save weights <file>";
    if (strcmp(cmd, "widen") == 0)
        return n == 2 ? cmd_widen(s, words[1]) : "usage: widen <w1,w2,...>";
    if (strcmp(cmd, "deepen") == 0)
        return (n == 2 || n == 3) && parse_long(words[1], 1, &a) &&
                       a <= INT_MAX &&
                       (n == 2 ? (b = 0, true)
                               : parse_long(words[2], 1, &b) && b <= INT_MAX)
                   ? cmd_deepen(s, a, b)
                   : "usage: deepen <after> [<width>]";
    if (strcmp(cmd, "train") == 0)
        return n == 1 ? cmd_train(s) : "usage: train";
    if (strcmp(cmd, "resume") == 0)
        return n == 2 ? cmd_resume(s, words[1]) : "usage: resume <dir>";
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
        if (a > 1024)
            return "bench threads is 1..1024";
        return cmd_bench(s, (int)a, n == 3 ? b : 100000);
    }
    if (strcmp(cmd, "match") == 0)
        return (n == 4 || n == 5) && parse_long(words[3], 1, &a) &&
                       (n == 4 || parse_long(words[4], 1, &b))
                   ? cmd_match(s, words[1], words[2], a, n == 5 ? b : 0)
                   : "usage: match <a> <b> <games> [<every>]";
    if (strcmp(cmd, "rollout") == 0) {
        int shard = 0, shards = 0;
        if (n == 4) {
            char *slash = strchr(words[3], '/');
            long i, k;
            if (slash == NULL)
                return "usage: rollout <sample> <out> [<i>/<k>]";
            *slash = '\0';
            if (!parse_long(words[3], 0, &i) || !parse_long(slash + 1, 1, &k) ||
                i >= k || k > 100000)
                return "rollout: a shard is <i>/<k> with 0 <= i < k";
            shard = (int)i;
            shards = (int)k;
        } else if (n != 3) {
            return "usage: rollout <sample> <out> [<i>/<k>]";
        }
        return cmd_rollout(s, words[1], words[2], shard, shards);
    }
    if (strcmp(cmd, "score") == 0)
        return n == 2 || n == 3 ? cmd_score(s, words[1], n == 3 ? words[2] : NULL)
               : n == 4         ? cmd_score_pair(s, words[1], words[2], words[3])
                                : "usage: score <bench> [<details>] | "
                                  "score <bench> <a.net> <b.net>";
    if (strcmp(cmd, "noise") == 0)
        return n == 2 && parse_long(words[1], 2, &a) ? cmd_noise(s, a)
                                                     : "usage: noise <positions>, "
                                                       "at least 2";
    if (strcmp(cmd, "score-run") == 0) {
        if ((n != 3 && n != 4) || (n == 4 && !parse_long(words[3], 1, &a)))
            return "usage: score-run <bench> <dir> [<every>]";
        return cmd_score_run(s, words[1], words[2], n == 4 ? a : 0);
    }
    if (strcmp(cmd, "merge") == 0) {
        static char msg[1400];
        if (n < 4)
            return "usage: merge <out> <sample> <shard>... | "
                   "<pattern with %d> <k>";
        /* A pattern names the k shards by their numbers, from 0, since a
         * line has room for only so many words. */
        char **paths = words + 3;
        int count = n - 3;
        char *made = NULL;
        const char *pct = strstr(words[3], "%d");
        if (n == 5 && pct != NULL && strchr(pct + 2, '%') == NULL &&
            strchr(words[3], '%') == pct && parse_long(words[4], 1, &a) &&
            a <= 100000) {
            count = (int)a;
            size_t len = strlen(words[3]) + 16;
            made = malloc((size_t)count * (len + sizeof(char *)));
            if (made == NULL)
                return "out of memory";
            paths = (char **)made;
            char *text = made + (size_t)count * sizeof(char *);
            int pre = (int)(pct - words[3]);
            for (int i = 0; i < count; i++) {
                paths[i] = text + (size_t)i * len;
                snprintf(paths[i], len, "%.*s%d%s", pre, words[3], i, pct + 2);
            }
        }
        bool ok = rollout_merge(words[1], words[2], paths, count, msg,
                                sizeof msg);
        free(made);
        if (!ok)
            return msg;
        log_line(stdout, "merged %d shards into %s", count, words[1]);
        return NULL;
    }
    if (strcmp(cmd, "sample") == 0)
        return n == 3 && parse_long(words[1], 1, &a)
                   ? cmd_sample(s, a, words[2])
                   : "usage: sample <games> <out>";
    if (strcmp(cmd, "moves") == 0) {
        if (n != 4)
            return "usage: moves <id> <d1> <d2>";
        if (!parse_long(words[2], 1, &a) || a > 6 ||
            !parse_long(words[3], 1, &b) || b > 6)
            return "dice must be 1..6";
        return cmd_moves(words[1], (int)a, (int)b);
    }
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
#endif

/* The prompt, gnubg's: who is to act, or "(No game)". */
static char prompt_text[64];

#ifdef FERN_LIBEDIT
static char *prompt(EditLine *el) {
    (void)el;
    return prompt_text;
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

/* Reads one line of in into line, as fgets does, but a line that does not
 * fit is not split: the rest of it is read and thrown away, and *too_long
 * is set, so that its tail is never run as a command of its own. False at
 * end of input. */
static bool read_line(FILE *in, char *line, size_t size, bool *too_long) {
    *too_long = false;
    if (fgets(line, (int)size, in) == NULL)
        return false;
    size_t n = strlen(line);
    if (n == 0 || line[n - 1] == '\n')
        return true;
    /* The buffer is full or the input ended: a line that fills it exactly
     * still fits if its newline or the end comes next. */
    int c = getc(in);
    if (c == '\n' || c == EOF)
        return true;
    *too_long = true;
    while (c != '\n' && c != EOF)
        c = getc(in);
    return true;
}

/* Reads one command at the prompt into line, as read_line does. False at
 * end of input. */
static bool prompt_line(char *line, size_t size, bool *too_long) {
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
        size_t len = strcspn(got, "\n");
        *too_long = len >= size;
        snprintf(line, size, "%.*s\n", *too_long ? 0 : (int)len, got);
        return true;
    }
#endif
    fputs(prompt_text, stdout);
    fflush(stdout);
    return read_line(stdin, line, size, too_long);
}

/* Hyperthreads add little to a ply: on a c7i.4xlarge 16 threads were within
 * 3% of 8 by Bellman and sextet and up to 11% behind by sampled. So where
 * the count of real cores is easy to get it is the default. */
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
                 .encoding = ENC_TESAURO,
                 .layers = 2,
                 .width = {128, 64},
                 .nact = 1,
                 .act = {ACT_RELU},
                 .episodes = 100000,
                 .nalpha = 1,
                 .alpha = {0.003f},
                 .training = net_training(0.003f),
                 .init = NET_DEFAULT_INIT,
                 .threads = default_threads(),
                 .seed = (uint64_t)time(NULL),
                 .checkpoint_every = 10000,
                 .slots = 1,
                 .train_play_candidates = 8,
                 .train_play_delta = 0.16,
                 .schedule = {SCHED_CONSTANT, 0.1f, 0},
                 .sample_ply = 2,
                 .sample_play_candidates = 8,
                 .sample_play_delta = 0.16,
                 .sample_candidates = 8,
                 .sample_delta = 0.16,
                 .sample_cube_delta = 0.16,
                 .score_play_candidates = 8,
                 .score_play_delta = 0.16,
                 .rollout_games = BENCH_BLOCK,
                 .rollout_vr = true,
                 .bearoff_requirement = true,
                 .gnubg = "gnubg"};
    struct sigaction action = {.sa_handler = on_signal};
    sigemptyset(&action.sa_mask);
    sigaction(SIGINT, &action, NULL);
    sigaction(SIGTERM, &action, NULL);
    const char *user = getenv("USER");
    s.table = table_new(stdout, isatty(STDOUT_FILENO), &stopping, user);
    table_seed(s.table, s.seed);

    char line[4096];
    FILE *in = stdin;
    const char *name = "line";
    int status = 0;
    if (argc > 1 && (strcmp(argv[1], "--help") == 0 || strcmp(argv[1], "-h") == 0)) {
        fputs(HELP, stdout);
        fputs(HELP_NET, stdout);
        fputs(HELP_TRAIN, stdout);
        fputs(HELP_MATCH, stdout);
        fputs(HELP_BENCH, stdout);
        fputs(HELP_BEAROFF, stdout);
        goto done;
    }
    if (argc > 2 && strcmp(argv[1], "--exec") == 0) {
        line[0] = '\0';
        for (int i = 2; i < argc; i++) {
            if (strlen(line) + strlen(argv[i]) + 2 > sizeof line) {
                log_line(stderr, "command too long");
                status = 2;
                goto done;
            }
            strcat(line, argv[i]);
            strcat(line, " ");
        }
        const char *err = run(&s, line);
        if (err != NULL && strcmp(err, "quit") != 0) {
            log_line(stderr, "%s", err);
            status = 2;
        }
        goto done;
    }
    if (argc > 2 || (argc == 2 && argv[1][0] == '-')) {
        log_line(stderr, "usage: fern [<file> | --exec <command> | --help]");
        status = 2;
        goto done;
    }
    if (argc == 2) {
        name = argv[1];
        if ((in = fopen(name, "r")) == NULL) {
            log_line(stderr, "%s: %s", name, strerror(errno));
            status = 2;
            goto done;
        }
    }

    bool interactive = in == stdin && isatty(STDIN_FILENO);
    if (interactive) {
        prompt_open(argv[0]);
        table_quiz_default(s.table);
    }
    for (int lineno = 1;; lineno++) {
        if (stopping) {
            if (!interactive || stopping != SIGINT)
                break;
            stopping = 0; /* Ctrl-C returns to the prompt; TERM exits. */
            clearerr(in);
        }
        table_prompt(s.table, prompt_text, sizeof prompt_text);
        bool too_long;
        bool got = interactive ? prompt_line(line, sizeof line, &too_long)
                               : read_line(in, line, sizeof line, &too_long);
        if (interactive && stopping == SIGINT)
            continue;
        if (!got || stopping)
            break;
        const char *err = too_long ? "the line is longer than 4095 characters"
                                   : run(&s, line);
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
    }

done:
    if (in != NULL && in != stdin)
        fclose(in);
    table_free(s.table);
    bearoff_free(s.bearoff);
    if (s.net != NULL)
        net_free(s.net);
    return stopping ? 128 + stopping : status;
}
