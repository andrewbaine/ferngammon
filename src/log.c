#define _POSIX_C_SOURCE 200809L
#include "log.h"

#include <stdarg.h>
#include <time.h>

void log_line(FILE *f, const char *fmt, ...) {
    char stamp[32];
    time_t now = time(NULL);
    struct tm local;

    /* 2026-11-11T10:54:55-0500 */
    if (localtime_r(&now, &local) == NULL ||
        strftime(stamp, sizeof stamp, "%Y-%m-%dT%H:%M:%S%z", &local) == 0)
        stamp[0] = '\0';

    va_list ap;
    va_start(ap, fmt);
    fprintf(f, "%s ", stamp);
    vfprintf(f, fmt, ap);
    fputc('\n', f);
    va_end(ap);
    fflush(f);
}
