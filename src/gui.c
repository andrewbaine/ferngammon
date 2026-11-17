/* The server answers GET / with the page and GET /position with the
 * position as JSON, and anything else with 404. Connections are served one
 * at a time and closed after each response, so there is no state to keep
 * between them. The listening socket is polled with a timeout, so that a
 * stop is noticed even with no requests coming in. */
#define _POSIX_C_SOURCE 200809L
#ifdef __APPLE__
#define _DARWIN_C_SOURCE /* SO_NOSIGPIPE */
#endif
#include "gui.h"

#include <arpa/inet.h>
#include <errno.h>
#include <netinet/in.h>
#include <poll.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

#include "log.h"
#include "state.h"
#include "gui-html.h"

enum { POLL_MS = 200, REQUEST_MAX = 4096, TIMEOUT_S = 2 };

/* A browser that closes early must not raise SIGPIPE, which would end fern:
 * Linux asks per send, macOS per socket (in gui_serve). */
#ifdef MSG_NOSIGNAL
#define SEND_FLAGS MSG_NOSIGNAL
#else
#define SEND_FLAGS 0
#endif

/* Writes all of n bytes, or gives up on the first error: the browser has
 * gone, and the next request starts afresh. */
static void send_all(int fd, const char *p, size_t n) {
    while (n > 0) {
        ssize_t w = send(fd, p, n, SEND_FLAGS);
        if (w < 0 && errno == EINTR)
            continue;
        if (w <= 0)
            return;
        p += w;
        n -= (size_t)w;
    }
}

static void respond(int fd, const char *status, const char *type,
                    const char *body, size_t n) {
    char head[256];
    int h = snprintf(head, sizeof head,
                     "HTTP/1.1 %s\r\nContent-Type: %s\r\n"
                     "Content-Length: %zu\r\nCache-Control: no-store\r\n"
                     "Connection: close\r\n\r\n",
                     status, type, n);
    send_all(fd, head, (size_t)h);
    send_all(fd, body, n);
}

/* The position as JSON, with the checkers from X's side, as the page draws
 * them: X, gnubg's player 1, is P1. */
static int position_json(const GameState *s, char *out, size_t size) {
    GameState x = s->turn == P1 ? *s : state_next(s);
    char id[STATE_ID_LEN + 1];
    state_to_id(s, id);
    int n = snprintf(out, size, "{\"id\":\"%s\",\"turn\":%d,\"checkers\":[",
                     id, s->turn == P1 ? 1 : 0);
    for (int i = 0; i <= BAR; i++)
        n += snprintf(out + n, size - (size_t)n, "%s%d", i ? "," : "",
                      x.checkers[i]);
    n += snprintf(out + n, size - (size_t)n, "]}");
    return n;
}

/* Reads the request line and answers it. The headers are read only as far
 * as the first line; the rest is ignored, since nothing here needs them. */
static void serve(int fd, const GameState *s) {
    char req[REQUEST_MAX];
    size_t n = 0;
    while (n < sizeof req - 1 && memchr(req, '\n', n) == NULL) {
        ssize_t r = read(fd, req + n, sizeof req - 1 - n);
        if (r < 0 && errno == EINTR)
            continue;
        if (r <= 0)
            return;
        n += (size_t)r;
    }
    req[n] = '\0';
    char method[8], path[256];
    if (sscanf(req, "%7s %255s", method, path) != 2)
        return;
    if (strcmp(method, "GET") != 0) {
        respond(fd, "405 Method Not Allowed", "text/plain", "", 0);
    } else if (strcmp(path, "/") == 0) {
        respond(fd, "200 OK", "text/html; charset=utf-8", GUI_HTML,
                GUI_HTML_LEN);
    } else if (strcmp(path, "/position") == 0) {
        char json[512];
        int len = position_json(s, json, sizeof json);
        respond(fd, "200 OK", "application/json", json, (size_t)len);
    } else {
        respond(fd, "404 Not Found", "text/plain", "not found\n", 10);
    }
}

const char *gui_serve(int port, const StopFlag *stop) {
    static char msg[128];
    int sock = socket(AF_INET, SOCK_STREAM, 0);
    if (sock < 0) {
        snprintf(msg, sizeof msg, "gui: socket: %s", strerror(errno));
        return msg;
    }
    int on = 1;
    setsockopt(sock, SOL_SOCKET, SO_REUSEADDR, &on, sizeof on);
    struct sockaddr_in addr = {.sin_family = AF_INET,
                               .sin_port = htons((uint16_t)port),
                               .sin_addr.s_addr = htonl(INADDR_LOOPBACK)};
    socklen_t len = sizeof addr;
    if (bind(sock, (struct sockaddr *)&addr, sizeof addr) != 0 ||
        listen(sock, 8) != 0 ||
        getsockname(sock, (struct sockaddr *)&addr, &len) != 0) {
        snprintf(msg, sizeof msg, "gui: port %d: %s", port, strerror(errno));
        close(sock);
        return msg;
    }
    log_line(stdout, "gui at http://127.0.0.1:%d/", ntohs(addr.sin_port));

    GameState s = state_start(P1);
    while (!stop_requested(stop)) {
        struct pollfd p = {.fd = sock, .events = POLLIN};
        int ready = poll(&p, 1, POLL_MS);
        if (ready <= 0)
            continue; /* a timeout, or a signal that may have set *stop */
        int fd = accept(sock, NULL, NULL);
        if (fd < 0)
            continue;
        /* A client that stalls is dropped, so that one cannot hold up the
         * rest or a stop. */
        struct timeval tv = {.tv_sec = TIMEOUT_S};
        setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
        setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
#ifdef SO_NOSIGPIPE
        setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &on, sizeof on);
#endif
        serve(fd, &s);
        close(fd);
    }
    close(sock);
    return NULL;
}
