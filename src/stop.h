/* Cooperative cancellation shared by a signal handler and worker threads. */
#ifndef FERN_STOP_H
#define FERN_STOP_H

#include <stdbool.h>
#include <stddef.h>
#include <stdatomic.h>

/* Unlike volatile sig_atomic_t, a lock-free atomic is also safe to read
 * from threads other than the one that ran the signal handler. */
_Static_assert(ATOMIC_INT_LOCK_FREE == 2, "signal flags must be lock-free");
typedef atomic_int StopFlag;

/* A NULL flag means that the operation cannot be cancelled. */
static inline bool stop_requested(const StopFlag *stop) {
    return stop != NULL && atomic_load_explicit(stop, memory_order_relaxed);
}

#endif
