/* Preloaded into fern and the gnubgs it starts by test/gnubg-ports.sh, to
 * make certain two faults that chance alone brings on too rarely to test:
 * two ferns offered one port, and a connection joined to itself. Linux
 * only. What happens goes in the file $PORTS_LOG, a line at a time:
 *
 *   pick <pid> <port>     fern asked for any free port and was given this
 *   self <pid> <port>     fern's connection to port was joined to itself
 *   listen <pid> <port>   gnubg asked for port, to listen on */
#define _GNU_SOURCE /* RTLD_NEXT, program_invocation_short_name */
#include <arpa/inet.h>
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

enum {
    PORTS = 64,       /* to look through from $PORTS_BASE */
    WAIT_MS = 60000   /* for the script to let gnubg go on */
};

static void note(const char *what, int port) {
    char line[64];
    int n = snprintf(line, sizeof line, "%s %ld %d\n", what, (long)getpid(),
                     port);
    int fd = open(getenv("PORTS_LOG"), O_WRONLY | O_APPEND | O_CREAT, 0644);
    if (fd < 0 || write(fd, line, (size_t)n) != n) {
        perror("PORTS_LOG");
        _exit(99);
    }
    close(fd);
}

/* Everything that is not fern is gnubg. */
static int is_fern(void) {
    return strncmp(program_invocation_short_name, "fern", 4) == 0;
}

/* The port of an IPv4 or IPv6 address, which have it in the same place.
 * -1 for any other. */
static int port_of(const struct sockaddr *a) {
    if (a->sa_family != AF_INET && a->sa_family != AF_INET6)
        return -1;
    return ntohs(((const struct sockaddr_in *)(const void *)a)->sin_port);
}

/* Waits for the script to make the file $PORTS_GO. Gives up by ending
 * gnubg, so that none is left behind by a test that failed. */
static void wait_for_go(void) {
    for (int ms = 0; access(getenv("PORTS_GO"), F_OK) != 0; ms += 10) {
        if (ms >= WAIT_MS)
            _exit(99);
        nanosleep(&(struct timespec){0, 10000000}, NULL);
    }
}

/* For any free port, each fern gets the next that is free from $PORTS_BASE
 * up, so a second fern is offered the first one's if it can be had. A fern
 * goes on from its last, since a port that was joined to itself cannot be
 * listened on for a minute after. gnubg binds its port only when the script
 * says. */
int bind(int s, const struct sockaddr *a, socklen_t n) {
    static atomic_int next;
    int (*real)(int, const struct sockaddr *, socklen_t);
    *(void **)&real = dlsym(RTLD_NEXT, "bind");
    int port = port_of(a);
    if (port > 0 && !is_fern()) {
        note("listen", port);
        wait_for_go();
    }
    if (port != 0 || !is_fern() || a->sa_family != AF_INET)
        return real(s, a, n);
    struct sockaddr_in in;
    memcpy(&in, a, sizeof in);
    for (int i; (i = atomic_fetch_add(&next, 1)) < PORTS;) {
        port = atoi(getenv("PORTS_BASE")) + i;
        in.sin_port = htons((uint16_t)port);
        if (real(s, (struct sockaddr *)&in, sizeof in) == 0) {
            note("pick", port);
            return 0;
        }
        if (errno != EADDRINUSE)
            return -1;
    }
    errno = EADDRINUSE;
    return -1;
}

/* With $PORTS_SELF set, fern's first connection is made from the very port
 * it asks for, as the system may choose to. Nothing listens there yet, as
 * gnubg is waiting, so TCP joins the socket to itself. */
int connect(int s, const struct sockaddr *a, socklen_t n) {
    static atomic_flag done = ATOMIC_FLAG_INIT;
    int (*real_bind)(int, const struct sockaddr *, socklen_t);
    int (*real)(int, const struct sockaddr *, socklen_t);
    *(void **)&real_bind = dlsym(RTLD_NEXT, "bind");
    *(void **)&real = dlsym(RTLD_NEXT, "connect");
    if (getenv("PORTS_SELF") == NULL || !is_fern() ||
        a->sa_family != AF_INET || atomic_flag_test_and_set(&done))
        return real(s, a, n);
    if (real_bind(s, a, n) != 0 || real(s, a, n) != 0)
        return -1;
    note("self", port_of(a));
    return 0;
}
