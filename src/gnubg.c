#define _POSIX_C_SOURCE 200809L
#ifdef __APPLE__
#define _DARWIN_C_SOURCE /* SO_NOSIGPIPE */
#endif
#include "gnubg.h"

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <pthread.h>
#include <signal.h>
#include <spawn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include "log.h"

extern char **environ;

enum {
    LINE_MAX_ = 512,
    TRIES = 5,          /* ports to try, should another process take one */
    PROBES = 100,       /* ports to look at for a free one */
    START_S = 60,       /* for gnubg to load its nets and listen */
    REPLY_S = 600       /* for one answer; deep plies are slow */
};

/* A gnubg that dies must not end fern by SIGPIPE: Linux asks per send,
 * macOS per socket. */
#ifdef MSG_NOSIGNAL
#define SEND_FLAGS MSG_NOSIGNAL
#else
#define SEND_FLAGS 0
#endif

struct GnubgPlayer {
    pid_t pid;
    int fd;
    int hold; /* the socket that holds its port, until the process has ended */
    Rules rules;
    char error[256];
    char buf[LINE_MAX_]; /* bytes received past the last answer */
    size_t have;
};

/* Records the first error only. Formats quoting a reply bound it with
   %.160s: a reply can be a whole line, longer than error, and the start
   of it says enough. */
static void set_error(GnubgPlayer *p, const char *fmt, const char *what) {
    if (p->error[0] == '\0')
        snprintf(p->error, sizeof p->error, fmt, what);
}

const char *gnubg_player_error(const GnubgPlayer *p) {
    return p->error[0] != '\0' ? p->error : NULL;
}

/* A port is free again from the moment its probe closes until gnubg binds
 * it, and gnubg stops listening once fern has connected, so the system may
 * offer one port to two players, of this process or of two. Both gnubgs
 * then want it, and one player talks to the other's. So each player holds
 * the UDP port of the same number for as long as it lives. gnubg listens on
 * TCP, whose ports are apart, so it is not in gnubg's way, but no other
 * player can bind it, and the system lets it go however fern ends.
 *
 * start_lock is kept from the probe to the spawn: a process spawned while
 * another thread's probe is open would inherit it, and keep that port from
 * the gnubg it was meant for. */
static pthread_mutex_t start_lock = PTHREAD_MUTEX_INITIALIZER;

/* Binds a socket of type to port on the loopback, or to any free port for
 * 0, and says which in port. -1 if it cannot. */
static int bind_port(int type, int *port) {
    int s = socket(AF_INET, type, 0);
    if (s < 0)
        return -1;
    struct sockaddr_in a = {.sin_family = AF_INET,
                            .sin_port = htons((uint16_t)*port),
                            .sin_addr.s_addr = htonl(INADDR_LOOPBACK)};
    socklen_t n = sizeof a;
    if (fcntl(s, F_SETFD, FD_CLOEXEC) != 0 ||
        bind(s, (struct sockaddr *)&a, sizeof a) != 0 ||
        getsockname(s, (struct sockaddr *)&a, &n) != 0) {
        close(s);
        return -1;
    }
    *port = ntohs(a.sin_port);
    return s;
}

/* Finds a port that nothing is using, for gnubg to listen on. Returns the
 * socket that holds it, to be closed once that gnubg has ended, or -1 if
 * there is none. Call with start_lock. */
static int hold_port(int *port) {
    for (int i = 0; i < PROBES; i++) {
        *port = 0;
        int hold = bind_port(SOCK_DGRAM, port);
        if (hold < 0)
            return -1;
        int probe = bind_port(SOCK_STREAM, port);
        if (probe >= 0) {
            close(probe);
            return hold;
        }
        close(hold);
    }
    return -1;
}

/* gnubg has nothing to save, and a SIGTERM may only interrupt what it is
 * doing. */
static void stop_process(pid_t pid) {
    if (pid <= 0)
        return;
    kill(pid, SIGKILL);
    waitpid(pid, NULL, 0);
}

/* Starts gnubg with script on its stdin and its output discarded. The
 * script goes in a file rather than a pipe, so that a gnubg that fails to
 * start cannot raise SIGPIPE, and by posix_spawnp, since other threads
 * may be running. */
static pid_t spawn(const char *path, const char *script) {
    char name[] = "/tmp/fern-gnubg.XXXXXX";
    int fd = mkstemp(name);
    if (fd < 0)
        return -1;
    unlink(name);
    size_t n = strlen(script);
    bool ok = write(fd, script, n) == (ssize_t)n &&
              lseek(fd, 0, SEEK_SET) == 0;
    posix_spawn_file_actions_t fa;
    pid_t pid = -1;
    if (ok && posix_spawn_file_actions_init(&fa) == 0) {
        posix_spawn_file_actions_adddup2(&fa, fd, STDIN_FILENO);
        posix_spawn_file_actions_addopen(&fa, STDOUT_FILENO, "/dev/null",
                                         O_WRONLY, 0);
        posix_spawn_file_actions_addopen(&fa, STDERR_FILENO, "/dev/null",
                                         O_WRONLY, 0);
        /* A group of its own, so that Ctrl-C at the terminal reaches fern
         * alone, which stops it in its own time. */
        posix_spawnattr_t at;
        posix_spawnattr_init(&at);
        posix_spawnattr_setflags(&at, POSIX_SPAWN_SETPGROUP);
        posix_spawnattr_setpgroup(&at, 0);
        /* -r: none of the user's settings, which would change its play. */
        char *argv[] = {(char *)path, "-t", "-q", "-r", NULL};
        if (posix_spawnp(&pid, path, &fa, &at, argv, environ) != 0)
            pid = -1;
        posix_spawnattr_destroy(&at);
        posix_spawn_file_actions_destroy(&fa);
    }
    close(fd);
    return pid;
}

/* Whether a connection to port on the loopback is to itself. The system
 * picks the near end's port, and may pick the very one asked for while
 * gnubg is not listening there yet: TCP then joins the socket to itself,
 * and every question would come back as its own answer. */
static bool self_connected(int s, int port) {
    struct sockaddr_in a;
    socklen_t n = sizeof a;
    return getsockname(s, (struct sockaddr *)&a, &n) != 0 ||
           ntohs(a.sin_port) == port;
}

/* Connects to gnubg's port, waiting for it to start. -1 if it exits first
 * or never listens. */
static int connect_to(pid_t pid, int port) {
    struct sockaddr_in a = {.sin_family = AF_INET,
                            .sin_port = htons((uint16_t)port),
                            .sin_addr.s_addr = htonl(INADDR_LOOPBACK)};
    for (int i = 0; i < START_S * 20; i++) {
        if (waitpid(pid, NULL, WNOHANG) == pid)
            return -2;
        int s = socket(AF_INET, SOCK_STREAM, 0);
        if (s < 0)
            return -1;
        if (connect(s, (struct sockaddr *)&a, sizeof a) == 0 &&
            !self_connected(s, port))
            return s;
        close(s);
        nanosleep(&(struct timespec){0, 50000000}, NULL);
    }
    return -1;
}

GnubgPlayer *gnubg_player_new(const char *path, int plies, Rules rules,
                              char *err, size_t size) {
    if (plies < 0 || plies > GNUBG_PLIES_MAX) {
        snprintf(err, size, "gnubg plies are 0..%d", GNUBG_PLIES_MAX);
        return NULL;
    }
    GnubgPlayer *p = calloc(1, sizeof *p);
    if (p == NULL) {
        log_line(stderr, "out of memory");
        abort();
    }
    p->rules = rules;
    p->fd = -1;
    bool cubeless = !rules_has_cube(rules);
    for (int t = 0; t < TRIES && p->fd < 0; t++) {
        pthread_mutex_lock(&start_lock);
        int port;
        int hold = hold_port(&port);
        if (hold < 0) {
            pthread_mutex_unlock(&start_lock);
            break;
        }
        char script[1024];
        snprintf(script, sizeof script,
                 "set threads 1\n"
                 "set beavers 0\n"
                 "set evaluation chequer evaluation plies %d\n"
                 "set evaluation cubedecision evaluation plies %d\n"
                 "%s"
                 "external localhost:%d\n",
                 plies, plies,
                 cubeless ? "set cube use off\n"
                            "set evaluation chequer evaluation cubeful off\n"
                          : "",
                 port);
        p->pid = spawn(path, script);
        pthread_mutex_unlock(&start_lock);
        if (p->pid < 0) {
            close(hold);
            break;
        }
        p->hold = hold;
        p->fd = connect_to(p->pid, port);
        if (p->fd == -2) {
            /* It exited: the path is not gnubg, or the port was taken. */
            close(hold);
            p->pid = 0;
            p->fd = -1;
            continue;
        }
        if (p->fd < 0) {
            stop_process(p->pid);
            close(hold);
            p->pid = 0;
        }
    }
    if (p->fd < 0) {
        snprintf(err, size, "cannot start gnubg as %s: is it installed? "
                 "set gnubg <path> names it", path);
        free(p);
        return NULL;
    }
    struct timeval tv = {.tv_sec = REPLY_S};
    setsockopt(p->fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
#ifdef SO_NOSIGPIPE
    int on = 1;
    setsockopt(p->fd, SOL_SOCKET, SO_NOSIGPIPE, &on, sizeof on);
#endif
    return p;
}

void gnubg_player_free(GnubgPlayer *p) {
    if (p == NULL)
        return;
    if (p->fd >= 0) {
        send(p->fd, "exit\r\n", 6, SEND_FLAGS);
        close(p->fd);
    }
    /* gnubg goes back to listening once the connection closes, so it is
     * stopped rather than left to quit. */
    stop_process(p->pid);
    close(p->hold);
    free(p);
}

/* Sends one line and reads gnubg's one-line answer into reply, without its
 * line end. false, with the error set, if gnubg does not answer. */
static bool ask(GnubgPlayer *p, const char *line, char *reply, size_t size) {
    if (p->error[0] != '\0')
        return false;
    size_t n = strlen(line), sent = 0;
    while (sent < n) {
        ssize_t k = send(p->fd, line + sent, n - sent, SEND_FLAGS);
        if (k < 0 && errno == EINTR)
            continue;
        if (k <= 0) {
            set_error(p, "gnubg stopped answering: %s", strerror(errno));
            return false;
        }
        sent += (size_t)k;
    }
    for (;;) {
        char *end = memchr(p->buf, '\n', p->have);
        if (end != NULL) {
            size_t len = (size_t)(end - p->buf);
            size_t keep = len < size ? len : size - 1;
            memcpy(reply, p->buf, keep);
            reply[keep] = '\0';
            while (keep > 0 && (reply[keep - 1] == '\r' ||
                                reply[keep - 1] == ' '))
                reply[--keep] = '\0';
            p->have -= len + 1;
            memmove(p->buf, end + 1, p->have);
            return true;
        }
        if (p->have == sizeof p->buf) {
            set_error(p, "%s", "gnubg answered with too long a line");
            return false;
        }
        ssize_t k = recv(p->fd, p->buf + p->have, sizeof p->buf - p->have, 0);
        if (k < 0 && errno == EINTR)
            continue;
        if (k <= 0) {
            set_error(p, "gnubg stopped answering: %s",
                      k == 0 ? "it closed the connection" : strerror(errno));
            return false;
        }
        p->have += (size_t)k;
    }
}

/* The FIBS board line of the position s seen by the player on turn, who
 * is to move with the dice, or to decide on a double with no dice, or,
 * with doubled, the opponent of the player who has just doubled. */
static void board_line(const GnubgPlayer *p, const GameState *s, int d1,
                       int d2, bool doubled, char *out, size_t size) {
    GameState v = doubled ? state_next(s) : *s;
    int me = v.turn;
    bool may_me = v.cube == CUBE_CENTERED || v.cube == me;
    bool may_opp = v.cube == CUBE_CENTERED || v.cube == !me;
    int len = snprintf(out, size, "board:fern:opp:%d:0:0",
                       p->rules == DMP ? 1 : 9999);
    for (int i = 0; i <= BAR; i++)
        len += snprintf(out + len, size - (size_t)len, ":%d", v.checkers[i]);
    /* turn, dice, the opponent's dice, cube, who may double, doubled,
     * colour, direction, home, bar, on home, on bar, can move, forced
     * move, did crawford, redoubles. */
    snprintf(out + len, size - (size_t)len,
             ":%d:%d:%d:0:0:%d:%d:%d:%d:1:-1:0:25:0:0:0:0:2:0:0:0"
             " jacobyrule %s crawfordrule off beavers off\r\n",
             doubled ? -1 : 1, d1, d2, 1 << v.cube_turns, may_me, may_opp,
             doubled, p->rules == JACOBY ? "on" : "off");
}

/* Applies gnubg's play, such as "13/9 24/21" or "25/22* 6/0", to c, the
 * board of the player on turn. Points are numbered from their side, 25
 * the bar and 0 off. false if it is not a play. */
static bool apply_play(const char *play, int8_t c[BAR + 1]) {
    const char *q = play;
    for (;;) {
        while (*q == ' ')
            q++;
        if (*q == '\0')
            return true;
        char *end;
        long from = strtol(q, &end, 10);
        if (end == q || *end != '/')
            return false;
        q = end + 1;
        long to = strtol(q, &end, 10);
        if (end == q || from < 1 || from > BAR || to < 0 || to >= from)
            return false;
        q = end;
        if (*q == '*')
            q++;
        int times = 1;
        if (*q == '(' && q[1] >= '1' && q[1] <= '4' && q[2] == ')') {
            times = q[1] - '0';
            q += 3;
        }
        if (*q != ' ' && *q != '\0')
            return false;
        for (int t = 0; t < times; t++) {
            if (c[from] <= 0)
                return false;
            c[from]--;
            if (to == 0)
                continue;
            if (c[to] == -1) {
                c[to] = 0;
                c[OPP_BAR]--;
            }
            if (c[to] < 0)
                return false;
            c[to]++;
        }
    }
}

static int gnubg_move(const Game *g, const Expansion *e, int roll,
                      void *ctx) {
    GnubgPlayer *p = ctx;
    int n = roll_plays(e, roll);
    if (n == 1)
        return 0;
    char line[LINE_MAX_], reply[LINE_MAX_];
    board_line(p, &g->state, g->dice[0], g->dice[1], false, line,
               sizeof line);
    if (!ask(p, line, reply, sizeof reply))
        return 0;
    int8_t after[BAR + 1];
    memcpy(after, g->state.checkers, sizeof after);
    if (apply_play(reply, after))
        for (int i = 0; i < n; i++) {
            GameState back = state_next(roll_state(e, roll, i));
            if (memcmp(back.checkers, after, sizeof after) == 0)
                return i;
        }
    set_error(p, "gnubg answered a move with \"%.160s\", which is not a legal "
              "play", reply);
    return 0;
}

static bool gnubg_offer(const Game *g, void *ctx) {
    GnubgPlayer *p = ctx;
    char line[LINE_MAX_], reply[LINE_MAX_];
    board_line(p, &g->state, 0, 0, false, line, sizeof line);
    if (!ask(p, line, reply, sizeof reply))
        return false;
    if (strcmp(reply, "double") == 0)
        return true;
    if (strcmp(reply, "roll") != 0)
        set_error(p, "gnubg answered a cube decision with \"%.160s\"", reply);
    return false;
}

static bool gnubg_take(const Game *g, void *ctx) {
    GnubgPlayer *p = ctx;
    char line[LINE_MAX_], reply[LINE_MAX_];
    board_line(p, &g->state, 0, 0, true, line, sizeof line);
    if (!ask(p, line, reply, sizeof reply))
        return true;
    if (strcmp(reply, "drop") == 0)
        return false;
    if (strcmp(reply, "take") != 0)
        set_error(p, "gnubg answered a double with \"%.160s\"", reply);
    return true;
}

Player gnubg_player(GnubgPlayer *p) {
    return (Player){.move = gnubg_move, .offer = gnubg_offer,
                    .take = gnubg_take, .ctx = p};
}
