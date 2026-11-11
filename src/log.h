/* Log lines: status and diagnostics, each stamped with the local time, so a
 * training job's output says when each thing happened. Output that is data
 * (show, moves, help) and the games at the keyboard are not log lines. */
#ifndef FERN_LOG_H
#define FERN_LOG_H

#include <stdio.h>

/* Writes one line to f: the time as ISO 8601 with its UTC offset, a space,
 * then the formatted text and a newline, and flushes it. fmt has no newline
 * of its own. */
void log_line(FILE *f, const char *fmt, ...)
    __attribute__((format(printf, 2, 3)));

#endif
