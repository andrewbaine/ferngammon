/* The game in a browser: a small HTTP server on the loopback interface that
 * serves one page, with the board drawn as SVG over a prompt. Lines typed
 * at the page's prompt run as fern's commands, as if typed at the terminal,
 * and the page is sent back what they printed and every board the game
 * drew on the way, as JSON, so that it can animate one board into the next.
 * One command runs at a time. While one waits for the quiz's judging
 * (docs/quiz.md), the page can still ask for the state, and end the wait. */
#ifndef FERN_GUI_H
#define FERN_GUI_H

#include <stddef.h>

#include "stop.h"
#include "table.h"

/* What the server runs the page's commands with. */
typedef struct {
    /* Runs one line, which it may modify. Returns NULL, a message to
     * print, or "quit". */
    const char *(*run)(void *ctx, char *line);
    /* The prompt to show for the next line. */
    void (*prompt)(void *ctx, char *buf, size_t size);
    Table *table; /* whose boards are sent to the page */
    void *ctx;
} GuiHost;

/* Serves on 127.0.0.1 at port, or a free port if port is 0, and logs the
 * address. Returns once *stop is set or the page runs quit: NULL on a stop,
 * "quit" on quit, and otherwise why it could not serve. While serving, the
 * process's stdout and stderr are redirected during each command. */
const char *gui_serve(int port, const StopFlag *stop, const GuiHost *host);

#endif
