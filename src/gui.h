/* A board in the browser: a small HTTP server on the loopback interface that
 * serves one page, which draws the board as SVG, and the position it shows
 * as JSON. It holds no game yet; it draws the start position. One request
 * is served at a time, which is all a single page needs. */
#ifndef FERN_GUI_H
#define FERN_GUI_H

#include "stop.h"

/* Serves on 127.0.0.1 at port, or a free port if port is 0, and logs the
 * address. Returns once *stop is set, NULL on a stop and otherwise why it
 * could not serve. */
const char *gui_serve(int port, const StopFlag *stop);

#endif
