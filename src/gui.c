/* The server answers four requests:
 *
 *   GET /         the page
 *   GET /state    {"server": ..., "prompt": ..., "board": ...}, for a page
 *                 that has just loaded, and polled after, so that the page
 *                 can tell from "server" that fern has restarted. While a
 *                 command waits for the quiz's judging, "judging" says so,
 *                 "command" is the command's number, and "frames" and
 *                 "text" are what it has drawn and printed so far, as in
 *                 its answer to come. GET /state?command=N has the whole
 *                 of them, and "command", for command N once its wait is
 *                 over, if no command has waited since
 *   POST /command the body is one line; the answer is
 *                 {"frames": [{"text": ..., "board": ...}, ...],
 *                  "text": ..., "board": ..., "prompt": ..., "quit": ...,
 *                  "quiz": ...}, the quiz's list as table_quiz_json has
 *                 it, which /state has too
 *   POST /stop    ends the wait for the judging, if there is one; the
 *                 answer is {"stopped": true} or {"stopped": false}
 *
 * A frame is one board the game drew, with the text printed before it and
 * after the frame before; the text after the last frame comes last. The
 * boards are table_json's. The command's output is caught by pointing
 * stdout and stderr at a temporary file while it runs, so that everything
 * it prints arrives, whichever module printed it. A board's place in the
 * text is the file's offset when the table hands the board over.
 *
 * A request must name 127.0.0.1 or localhost at fern's port as its Host,
 * and any Origin it has must be the same; others get a 403 (see serve).
 *
 * Connections are served one at a time and closed after each response. A
 * command that waits for the judging serves others from inside the wait
 * (on_wait), all but a second command, which gets a 503. Its answer goes
 * to the page that sent it, which a reload may have ended, so the last such
 * answer is kept for a page that loaded during the wait to ask for. The
 * listening socket is polled with a timeout, so that a stop is noticed even
 * with no requests coming in. */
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
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>

#include "log.h"
#include "gui-html.h"

enum {
    POLL_MS = 200,
    HEAD_MAX = 8192,
    COMMAND_MAX = 4096,      /* the longest command, as at the terminal */
    OUTPUT_MAX = 1 << 20,  /* output beyond this is cut */
    BOARD_MAX = 2048,
    TIMEOUT_S = 2
};

/* A browser that closes early must not raise SIGPIPE, which would end fern:
 * Linux asks per send, macOS per socket (in gui_serve). */
#ifdef MSG_NOSIGNAL
#define SEND_FLAGS MSG_NOSIGNAL
#else
#define SEND_FLAGS 0
#endif

/* A growing string. Allocation failure aborts, as elsewhere in fern. */
typedef struct {
    char *p;
    size_t n, cap;
} Buf;

static void buf_add(Buf *b, const char *s, size_t n) {
    if (b->n + n + 1 > b->cap) {
        size_t cap = b->cap ? b->cap : 4096;
        while (cap < b->n + n + 1)
            cap *= 2;
        char *p = realloc(b->p, cap);
        if (p == NULL)
            abort();
        b->p = p;
        b->cap = cap;
    }
    memcpy(b->p + b->n, s, n);
    b->n += n;
    b->p[b->n] = '\0';
}

static void buf_str(Buf *b, const char *s) {
    buf_add(b, s, strlen(s));
}

/* s, n bytes, as a JSON string. Bytes from 0x80 up pass through, so UTF-8
 * stays UTF-8; the terminal's colour escapes become \u001b. */
static void buf_json(Buf *b, const char *s, size_t n) {
    buf_str(b, "\"");
    for (size_t i = 0; i < n; i++) {
        unsigned char c = (unsigned char)s[i];
        char esc[8];
        if (c == '"' || c == '\\') {
            esc[0] = '\\';
            esc[1] = (char)c;
            buf_add(b, esc, 2);
        } else if (c == '\n') {
            buf_str(b, "\\n");
        } else if (c < 0x20 || c == 0x7f) {
            snprintf(esc, sizeof esc, "\\u%04x", c);
            buf_str(b, esc);
        } else {
            buf_add(b, (const char *)&c, 1);
        }
    }
    buf_str(b, "\"");
}

static void buf_board(Buf *b, const Table *t, const GameState *s, bool game) {
    char json[BOARD_MAX];
    int n = table_json(t, s, game, json, sizeof json);
    buf_add(b, json, (size_t)n < sizeof json ? (size_t)n : sizeof json - 1);
}

/* The boards a command draws, each with where it fell in the output. */
typedef struct {
    Buf boards; /* one JSON object per board, each ending in a newline */
    long *at;
    int n, cap;
} Frames;

/* A server while it runs. */
typedef struct {
    const GuiHost *host;
    const StopFlag *stop;
    const char *page_file; /* read on each GET /, if not NULL or empty */
    int sock, port;
    const char *judging; /* what a command waits for, or NULL */
    bool end_wait;       /* POST /stop has come during it */
    const Frames *frames; /* the running command's boards, */
    int out_fd;           /* and the file its output goes to */
    long command;         /* the number of the last command run */
    bool waited;          /* whether it has waited for the judging */
    long kept_command;    /* the last command that waited, or 0, */
    Buf kept;             /* and its answer's frames and text */
} Server;

/* This server's start id: another value means another fern, or another
 * gui in this one, and the page reloads itself to show it. */
static char server_id[48];

/* ---- running a command ---- */

static void on_board(void *ctx, const Table *t, const GameState *s,
                     bool game) {
    Frames *f = ctx;
    fflush(stdout);
    fflush(stderr);
    if (f->n == f->cap) {
        f->cap = f->cap ? 2 * f->cap : 16;
        long *at = realloc(f->at, (size_t)f->cap * sizeof *at);
        if (at == NULL)
            abort();
        f->at = at;
    }
    f->at[f->n++] = (long)lseek(STDOUT_FILENO, 0, SEEK_CUR);
    buf_board(&f->boards, t, s, game);
    buf_str(&f->boards, "\n");
}

/* Adds "frames":[...],"text":... to out: the boards of f, each with the
 * output before it, and the output after the last, read from fd, or from
 * only if fd is negative. The file is read in place, since a command still
 * running writes at the offset it shares. Returns whether the output was
 * cut. */
static bool add_output(Buf *out, const Frames *f, int fd, const char *only) {
    Buf text = {0};
    bool cut = false;
    buf_str(&text, ""); /* so that text.p is a string even with no output */
    if (fd >= 0) {
        char chunk[8192];
        off_t off = 0;
        ssize_t r;
        while ((r = pread(fd, chunk, sizeof chunk, off)) != 0) {
            if (r < 0 && errno == EINTR)
                continue;
            if (r < 0)
                break;
            size_t room = text.n < OUTPUT_MAX ? OUTPUT_MAX - text.n : 0;
            cut |= (size_t)r > room;
            buf_add(&text, chunk, (size_t)r < room ? (size_t)r : room);
            off += r;
        }
    } else {
        buf_str(&text, only);
    }

    buf_str(out, "\"frames\":[");
    size_t from = 0;
    const char *board = f->boards.p;
    for (int i = 0; i < f->n; i++) {
        size_t at = f->at[i] < 0 ? from : (size_t)f->at[i];
        at = at > text.n ? text.n : at < from ? from : at;
        const char *end = strchr(board, '\n');
        buf_str(out, i ? ",{\"text\":" : "{\"text\":");
        buf_json(out, text.p + from, at - from);
        buf_str(out, ",\"board\":");
        buf_add(out, board, (size_t)(end - board));
        buf_str(out, "}");
        board = end + 1;
        from = at;
    }
    buf_str(out, "],\"text\":");
    buf_json(out, text.p + from, text.n - from);
    free(text.p);
    return cut;
}

static bool on_wait(void *ctx, const char *what);

/* Runs line with stdout and stderr in a temporary file and the table's
 * boards and waits caught, and writes the answer to out. Returns the command's
 * result. */
static const char *run_command(Server *sv, char *line, Buf *out) {
    const GuiHost *h = sv->host;
    Frames f = {0};
    FILE *tmp = tmpfile();
    int saved_out = dup(STDOUT_FILENO), saved_err = dup(STDERR_FILENO);
    const char *err;
    if (tmp == NULL || saved_out < 0 || saved_err < 0) {
        err = "gui: cannot catch the command's output";
    } else {
        fflush(stdout);
        fflush(stderr);
        dup2(fileno(tmp), STDOUT_FILENO);
        dup2(fileno(tmp), STDERR_FILENO);
        sv->frames = &f;
        sv->out_fd = fileno(tmp);
        sv->command++;
        sv->waited = false;
        table_on_board(h->table, on_board, &f);
        table_on_wait(h->table, on_wait, sv);
        err = h->run(h->ctx, line);
        bool quit = err != NULL && strcmp(err, "quit") == 0;
        if (err != NULL && !quit)
            printf("%s\n", err);
        fflush(stdout);
        fflush(stderr);
        table_on_board(h->table, NULL, NULL);
        table_on_wait(h->table, NULL, NULL);
        sv->frames = NULL;
        dup2(saved_out, STDOUT_FILENO);
        dup2(saved_err, STDERR_FILENO);
    }
    if (saved_out >= 0)
        close(saved_out);
    if (saved_err >= 0)
        close(saved_err);

    bool caught = tmp != NULL && saved_out >= 0 && saved_err >= 0;
    char only[128];
    snprintf(only, sizeof only, "%s\n", caught ? "" : err);
    buf_str(out, "{");
    bool cut = add_output(out, &f, caught ? fileno(tmp) : -1, only);
    if (tmp != NULL)
        fclose(tmp);
    if (cut)
        buf_str(out, ",\"cut\":true");
    if (caught && sv->waited) {
        sv->kept_command = sv->command;
        sv->kept.n = 0;
        buf_add(&sv->kept, out->p + 1, out->n - 1); /* past the brace */
    }
    buf_str(out, ",\"quit\":");
    buf_str(out, err != NULL && strcmp(err, "quit") == 0 ? "true" : "false");
    free(f.boards.p);
    free(f.at);
    return err;
}

/* The quiz's list, of any length. */
static void buf_quiz(Buf *b, const Table *t) {
    char small[BOARD_MAX];
    int n = table_quiz_json(t, small, sizeof small);
    if ((size_t)n < sizeof small) {
        buf_add(b, small, (size_t)n);
        return;
    }
    char *big = malloc((size_t)n + 1);
    if (big == NULL)
        abort();
    table_quiz_json(t, big, (size_t)n + 1);
    buf_add(b, big, (size_t)n);
    free(big);
}

/* The prompt, the board and the quiz's list, the end of every answer about
 * the game. */
static void add_state(const GuiHost *h, Buf *out) {
    char prompt[64];
    h->prompt(h->ctx, prompt, sizeof prompt);
    buf_str(out, ",\"prompt\":");
    buf_json(out, prompt, strlen(prompt));
    buf_str(out, ",\"board\":");
    buf_board(out, h->table, NULL, false);
    buf_str(out, ",\"quiz\":");
    buf_quiz(out, h->table);
    buf_str(out, "}");
}

/* ---- HTTP ---- */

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

static void refuse(int fd, const char *status, const char *why) {
    respond(fd, status, "text/plain", why, strlen(why));
}

/* A request's Host and Origin headers, empty if absent. */
typedef struct {
    char host[256], origin[256];
    bool has_origin;
} Headers;

/* Copies the value of the header at h, after its name's n bytes, into out
 * without the spaces around it, cut to fit. */
static void header_value(const char *h, size_t n, const char *end,
                         char *out, size_t size) {
    const char *v = h + n, *e = strstr(v, "\r\n");
    if (e == NULL || e > end)
        e = end;
    while (v < e && (*v == ' ' || *v == '\t'))
        v++;
    while (e > v && (e[-1] == ' ' || e[-1] == '\t'))
        e--;
    size_t len = (size_t)(e - v) < size - 1 ? (size_t)(e - v) : size - 1;
    memcpy(out, v, len);
    out[len] = '\0';
}

/* Reads a request: the head, and for a POST its body, into body. Returns
 * false if the client went away or sent something unreadable, after
 * answering it if there is any point. */
static bool read_request(int fd, char *method, char *path, Headers *hd,
                         char *body, size_t body_size, size_t *body_len) {
    char head[HEAD_MAX + COMMAND_MAX];
    size_t n = 0;
    head[0] = '\0';
    char *end = NULL;
    while ((end = strstr(head, "\r\n\r\n")) == NULL) {
        if (n == sizeof head - 1) {
            refuse(fd, "431 Request Header Fields Too Large", "too large\n");
            return false;
        }
        ssize_t r = read(fd, head + n, sizeof head - 1 - n);
        if (r < 0 && errno == EINTR)
            continue;
        if (r <= 0)
            return false;
        n += (size_t)r;
        head[n] = '\0';
    }
    if (sscanf(head, "%7s %255s", method, path) != 2)
        return false;

    size_t length = 0;
    for (char *h = strstr(head, "\r\n"); h != NULL && h < end;
         h = strstr(h + 2, "\r\n")) {
        static const char CL[] = "\r\ncontent-length:",
                          HOST[] = "\r\nhost:", ORIGIN[] = "\r\norigin:";
        if (strncasecmp(h, CL, sizeof CL - 1) == 0)
            length = strtoul(h + sizeof CL - 1, NULL, 10);
        else if (strncasecmp(h, HOST, sizeof HOST - 1) == 0)
            header_value(h, sizeof HOST - 1, end, hd->host, sizeof hd->host);
        else if (strncasecmp(h, ORIGIN, sizeof ORIGIN - 1) == 0) {
            header_value(h, sizeof ORIGIN - 1, end, hd->origin,
                         sizeof hd->origin);
            hd->has_origin = true;
        }
    }
    if (length >= body_size) {
        refuse(fd, "413 Content Too Large", "the line is too long\n");
        return false;
    }
    size_t have = n - (size_t)(end + 4 - head);
    if (have > length)
        have = length;
    memcpy(body, end + 4, have);
    while (have < length) {
        ssize_t r = read(fd, body + have, length - have);
        if (r < 0 && errno == EINTR)
            continue;
        if (r <= 0)
            return false;
        have += (size_t)r;
    }
    body[length] = '\0';
    *body_len = length;
    return true;
}

/* In development, open the page anew even if the last read failed. Read
 * it all before sending a 200 so a read error never serves half a page. */
static void serve_page(int fd, const char *file) {
    const char *type = "text/html; charset=utf-8";
    if (file == NULL || *file == '\0') {
        respond(fd, "200 OK", type, GUI_HTML, GUI_HTML_LEN);
        return;
    }

    FILE *f = fopen(file, "rb");
    Buf page = {0};
    bool ok = false;
    if (f != NULL) {
        char chunk[8192];
        size_t n;
        while ((n = fread(chunk, 1, sizeof chunk, f)) > 0)
            buf_add(&page, chunk, n);
        ok = !ferror(f);
        fclose(f);
    }
    if (ok)
        respond(fd, "200 OK", type, page.p, page.n);
    else
        refuse(fd, "500 Internal Server Error", "cannot read FERN_GUI_HTML\n");
    free(page.p);
}

/* Whether host, a Host header or an origin without its scheme, names this
 * server: 127.0.0.1 or localhost, at its port. A page on another site, or
 * a hostname rebound to 127.0.0.1, names something else. */
static bool own_host(const char *host, int port) {
    char want[32];
    static const char *const NAMES[] = {"127.0.0.1", "localhost"};
    for (size_t i = 0; i < sizeof NAMES / sizeof *NAMES; i++) {
        snprintf(want, sizeof want, "%s:%d", NAMES[i], port);
        if (strcasecmp(host, want) == 0)
            return true;
        if (port == 80 && strcasecmp(host, NAMES[i]) == 0)
            return true;
    }
    return false;
}

/* Answers one request. Returns the command's result for a POST /command,
 * and otherwise NULL. Any page in the user's browser can send a request
 * here, so a request must name this server as its Host, and come from
 * the page itself if it says where it comes from: otherwise another site
 * could drive fern, which reads and writes files. */
static const char *serve(int fd, Server *sv) {
    const GuiHost *h = sv->host;
    int port = sv->port;
    char method[8], path[256], line[COMMAND_MAX];
    Headers hd = {0};
    size_t len;
    if (!read_request(fd, method, path, &hd, line, sizeof line, &len))
        return NULL;
    if (!own_host(hd.host, port)) {
        refuse(fd, "403 Forbidden",
               "forbidden: the Host must be 127.0.0.1 or localhost, "
               "at fern's port\n");
        return NULL;
    }
    static const char SCHEME[] = "http://";
    if (hd.has_origin &&
        (strncasecmp(hd.origin, SCHEME, sizeof SCHEME - 1) != 0 ||
         !own_host(hd.origin + sizeof SCHEME - 1, port))) {
        refuse(fd, "403 Forbidden",
               "forbidden: requests from other sites are refused\n");
        return NULL;
    }
    /* The page keeps its game in the query string, which is the page's;
     * /state's may ask for a command that waited. */
    char *query = path + strcspn(path, "?");
    long asked = 0;
    if (strncmp(query, "?command=", 9) == 0)
        asked = strtol(query + 9, NULL, 10);
    *query = '\0';
    bool get = strcmp(method, "GET") == 0, post = strcmp(method, "POST") == 0;
    const char *err = NULL;
    if (get && strcmp(path, "/") == 0) {
        serve_page(fd, sv->page_file);
    } else if (get && strcmp(path, "/state") == 0) {
        Buf out = {0};
        buf_str(&out, "{\"ok\":true,\"server\":");
        buf_json(&out, server_id, strlen(server_id));
        char number[48];
        if (sv->judging != NULL) {
            snprintf(number, sizeof number, ",\"command\":%ld", sv->command);
            buf_str(&out, number);
            buf_str(&out, ",\"judging\":");
            buf_json(&out, sv->judging, strlen(sv->judging));
            fflush(stdout);
            fflush(stderr);
            buf_str(&out, ",");
            add_output(&out, sv->frames, sv->out_fd, "");
        } else if (asked != 0 && asked == sv->kept_command) {
            snprintf(number, sizeof number, ",\"command\":%ld,", asked);
            buf_str(&out, number);
            buf_add(&out, sv->kept.p, sv->kept.n);
        }
        add_state(h, &out);
        respond(fd, "200 OK", "application/json", out.p, out.n);
        free(out.p);
    } else if (post && strcmp(path, "/stop") == 0) {
        sv->end_wait = sv->judging != NULL;
        const char *body = sv->end_wait ? "{\"stopped\":true}"
                                        : "{\"stopped\":false}";
        respond(fd, "200 OK", "application/json", body, strlen(body));
    } else if (post && strcmp(path, "/command") == 0 && sv->judging != NULL) {
        refuse(fd, "503 Service Unavailable",
               "another command is waiting for the quiz's judging\n");
    } else if (post && strcmp(path, "/command") == 0) {
        if (memchr(line, '\0', len) != NULL || strchr(line, '\n') != NULL) {
            refuse(fd, "400 Bad Request", "one line, without NUL\n");
            return NULL;
        }
        Buf out = {0};
        err = run_command(sv, line, &out);
        add_state(h, &out);
        respond(fd, "200 OK", "application/json", out.p, out.n);
        free(out.p);
    } else if (strcmp(path, "/") == 0 || strcmp(path, "/state") == 0 ||
               strcmp(path, "/command") == 0 || strcmp(path, "/stop") == 0) {
        refuse(fd, "405 Method Not Allowed", "method not allowed\n");
    } else {
        refuse(fd, "404 Not Found", "not found\n");
    }
    return err;
}

/* Serves one connection, if one comes within ms milliseconds, and puts the
 * command's result, or NULL, in *err. False if none came. */
static bool serve_next(Server *sv, int ms, const char **err) {
    struct pollfd p = {.fd = sv->sock, .events = POLLIN};
    *err = NULL;
    if (poll(&p, 1, ms) <= 0)
        return false; /* a timeout, or a signal that may have set *stop */
    int fd = accept(sv->sock, NULL, NULL);
    if (fd < 0)
        return false;
    /* A client that stalls is dropped, so that one cannot hold up the
     * rest or a stop. */
    struct timeval tv = {.tv_sec = TIMEOUT_S};
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
#ifdef SO_NOSIGPIPE
    int on = 1;
    setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &on, sizeof on);
#endif
    *err = serve(fd, sv);
    close(fd);
    return true;
}

/* Answers the requests that have come while a command waits, so that the
 * page can tell of the wait and end it. */
static bool on_wait(void *ctx, const char *what) {
    Server *sv = ctx;
    const char *err; /* always NULL: no command runs from here */
    sv->judging = what;
    sv->waited = true;
    sv->end_wait = false;
    while (!sv->end_wait && !stop_requested(sv->stop) &&
           serve_next(sv, 0, &err))
        ;
    sv->judging = NULL;
    return !sv->end_wait;
}

const char *gui_serve(int port, const StopFlag *stop, const GuiHost *host) {
    static char msg[128];
    static bool serving;
    if (serving)
        return "the gui is already running";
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
    const char *page_file = getenv("FERN_GUI_HTML");
    if (page_file != NULL && *page_file != '\0')
        log_line(stdout, "gui: reading %s on each GET /", page_file);
    log_line(stdout, "gui at http://127.0.0.1:%d/", ntohs(addr.sin_port));

    struct timespec now;
    clock_gettime(CLOCK_REALTIME, &now);
    snprintf(server_id, sizeof server_id, "%lx-%lx-%lx",
             (unsigned long)getpid(), (unsigned long)now.tv_sec,
             (unsigned long)now.tv_nsec);
    serving = true;
    const char *result = NULL;
    Server sv = {.host = host, .stop = stop, .page_file = page_file,
                 .sock = sock, .port = ntohs(addr.sin_port)};
    while (result == NULL && !stop_requested(stop)) {
        const char *err;
        if (serve_next(&sv, POLL_MS, &err) && err != NULL &&
            strcmp(err, "quit") == 0)
            result = "quit";
    }
    serving = false;
    free(sv.kept.p);
    close(sock);
    return result;
}
