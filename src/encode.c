/* speedy's include/speedy/tesauro_encoder.hpp. */
#include "encode.h"

#include <string.h>

#define EMIT(i, v)                                                          \
    do {                                                                    \
        float v_ = (v);                                                     \
        if (v_ != 0.0f) {                                                   \
            idx[n] = (uint16_t)(i);                                         \
            val[n++] = v_;                                                  \
        }                                                                   \
    } while (0)

int tesauro_encode(const GameState *s, uint16_t idx[TESAURO_ACTIVE_MAX],
                   float val[TESAURO_ACTIVE_MAX]) {
    int n = 0;
    for (int p = 1; p <= 24; p++) {
        int c = s->checkers[p], base = (p - 1) * 8;
        if (c > 0)
            EMIT(c <= 3 ? base + c - 1 : base + 3,
                 c <= 3 ? 1.0f : (float)(c - 3));
        else if (c < 0)
            EMIT(c >= -3 ? base + 3 - c : base + 7,
                 c >= -3 ? -1.0f : (float)(c + 3));
    }
    EMIT(TESAURO_BAR, (float)s->checkers[BAR] * 0.5f);
    EMIT(TESAURO_BAR + 1, (float)s->checkers[OPP_BAR] * 0.5f);
    GameState opp = state_next(s);
    EMIT(TESAURO_OFF, (float)(CHECKERS - state_checkers(s)) / 15.0f);
    EMIT(TESAURO_OFF + 1, -(float)(CHECKERS - state_checkers(&opp)) / 15.0f);
    return n;
}
#undef EMIT

void tesauro_encode_dense(const GameState *s, float out[TESAURO_FEATURES]) {
    uint16_t idx[TESAURO_ACTIVE_MAX];
    float val[TESAURO_ACTIVE_MAX];
    memset(out, 0, TESAURO_FEATURES * sizeof *out);
    for (int i = 0, n = tesauro_encode(s, idx, val); i < n; i++)
        out[idx[i]] = val[i];
}
