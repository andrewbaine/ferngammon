#define _POSIX_C_SOURCE 200809L

#include "bench.h"

#include <ctype.h>
#include <errno.h>
#include <inttypes.h>
#include <limits.h>
#include <math.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>

#include "log.h"
#include "hash.h"

enum {
    KEY_WIDTH = 24, /* the longest key, which the values line up after */
    FIELDS_MAX = 6 + 3 * ROLL_PLAYS_MAX
};

static void *alloc(size_t align, size_t size) {
    void *p = aligned_alloc(align, (size + align - 1) / align * align);
    if (p == NULL) {
        log_line(stderr, "out of memory");
        abort();
    }
    return p;
}

/* ---- hashes ---- */

uint64_t bench_fnv1a(uint64_t hash, const void *data, size_t n) {
    return hash_fnv1a(hash, data, n);
}

bool bench_file_hash(const char *path, uint64_t *hash) {
    FILE *f = fopen(path, "rb");
    if (f == NULL)
        return false;
    unsigned char buf[65536];
    uint64_t h = BENCH_FNV_OFFSET;
    size_t n;
    while ((n = fread(buf, 1, sizeof buf, f)) > 0)
        h = bench_fnv1a(h, buf, n);
    bool ok = !ferror(f);
    fclose(f);
    if (ok)
        *hash = h;
    return ok;
}

uint64_t bench_build_hash(int lanes, const char *cc, const char *cpu) {
    char text[3 * BENCH_TEXT_MAX];
    int n = snprintf(text, sizeof text, "%d\n%s\n%s", lanes, cc, cpu);
    return bench_fnv1a(BENCH_FNV_OFFSET, text, (size_t)n);
}

/* ---- records ---- */

BenchRecord *bench_record_new(void) {
    BenchRecord *r = alloc(alignof(BenchRecord), sizeof *r);
    memset(r, 0, sizeof *r);
    r->cand = alloc(32, ROLL_PLAYS_MAX * sizeof *r->cand);
    r->value = alloc(8, ROLL_PLAYS_MAX * sizeof *r->value);
    r->se = alloc(8, ROLL_PLAYS_MAX * sizeof *r->se);
    return r;
}

void bench_record_free(BenchRecord *r) {
    if (r == NULL)
        return;
    free(r->cand);
    free(r->value);
    free(r->se);
    free(r);
}

/* The cube's location from the side of the player on turn. */
static char cube_letter(const GameState *s) {
    return s->cube == CUBE_CENTERED ? 'c' : s->cube == s->turn ? 'm' : 'o';
}

static const char *const ACTIONS[] = {"nd", "dt", "dp"};

int bench_decision_text(BenchType type, const GameState *s, const int *dice,
                        char *buf, size_t size) {
    char id[STATE_ID_LEN + 1];
    state_to_id(s, id);
    if (type == BENCH_CUBE)
        return snprintf(buf, size, "c %s %c", id, cube_letter(s));
    int hi = dice[0] > dice[1] ? dice[0] : dice[1];
    int lo = dice[0] > dice[1] ? dice[1] : dice[0];
    return snprintf(buf, size, "m %s %c %d%d", id, cube_letter(s), hi, lo);
}

static int decision_text(const BenchRecord *r, char *buf, size_t size) {
    return bench_decision_text(r->type, &r->state, r->dice, buf, size);
}

uint64_t bench_mix(uint64_t a, uint64_t b) {
    uint64_t x = a + 0x9e3779b97f4a7c15ULL * b;
    x = (x ^ (x >> 30)) * 0xbf58476d1ce4e5b9ULL;
    x = (x ^ (x >> 27)) * 0x94d049bb133111ebULL;
    return x ^ (x >> 31);
}

uint64_t bench_decision_key(const BenchRecord *r) {
    char text[64];
    int n = decision_text(r, text, sizeof text);
    return bench_fnv1a(BENCH_FNV_OFFSET, text, (size_t)n);
}

void bench_write_record(FILE *f, const BenchRecord *r) {
    char text[64], id[STATE_ID_LEN + 1];
    decision_text(r, text, sizeof text);
    fputs(text, f);
    if (r->type == BENCH_CUBE) {
        fprintf(f, " %ld %s", r->weight, ACTIONS[r->action]);
        if (r->rolled)
            fprintf(f, " %.6f %.6f %.6f %.6f %.6f", r->nd, r->nd_se, r->dt,
                    r->dt_se, r->diff_se);
    } else {
        fprintf(f, " %ld %d", r->weight, r->legal);
        for (int i = 0; i < r->ncand; i++) {
            state_to_id(&r->cand[i], id);
            fprintf(f, " %s", id);
            if (r->rolled)
                fprintf(f, " %.6f %.6f", r->value[i], r->se[i]);
        }
    }
    fputc('\n', f);
}

/* ---- the header's keys ---- */

typedef enum {
    K_TEXT,
    K_HASH,
    K_U64,
    K_LONG,
    K_INT,
    K_FIXED,
    K_DOUBLE,
    K_RULES,
    K_ENCODING,
    K_HIDDEN,
    K_ACTIVATION,
    K_ONOFF,
    K_TRUNCATE,
    K_BEAROFF,
    K_SAMPLE_BEAROFF,
    K_SHARD
} KeyKind;

typedef struct {
    const char *name;
    KeyKind kind;
    size_t off;
    long min;            /* K_LONG, K_INT: the least; K_FIXED: the value */
    const char *comment; /* written before the key */
} Key;

static const char OPENING[] =
    "# A fern rollout benchmark, or the sample of decisions it is made from:\n"
    "# hard decisions from self-play by one net. docs/rollouts.md in\n"
    "# ferngammon describes the format.\n";

#define F(field) offsetof(BenchHeader, field)

/* Every key in the order it is written. The sample part ends at
 * sample.records, and rollout.shard is written only in a shard. */
static const Key KEYS[] = {
    {"net.file", K_TEXT, F(net_file), 0,
     "#\n# The net. Rollouts play under its rules, and equities are in its "
     "units.\n"},
    {"net.hash", K_HASH, F(net_hash), 0, NULL},
    {"net.games", K_U64, F(net_games), 0, NULL},
    {"net.rules", K_RULES, F(rules), 0, NULL},
    {"net.encoding", K_ENCODING, F(shape), 0, NULL},
    {"net.hidden", K_HIDDEN, F(shape), 0, NULL},
    {"net.activation", K_ACTIVATION, F(shape), 0, NULL},
    {"sample.ply", K_INT, F(ply), 0,
     "#\n# The sample: self-play that found the decisions.\n"},
    {"sample.play-candidates", K_INT, F(play_candidates), 1, NULL},
    {"sample.play-delta", K_DOUBLE, F(play_delta), 0, NULL},
    {"sample.candidate-ply", K_FIXED, 0, BENCH_CANDIDATE_PLY, NULL},
    {"sample.candidates", K_INT, F(candidates), 2, NULL},
    {"sample.delta", K_DOUBLE, F(delta), 0, NULL},
    {"sample.cube-screen-ply", K_FIXED, 0, BENCH_CUBE_SCREEN_PLY, NULL},
    {"sample.cube-delta", K_DOUBLE, F(cube_delta), 0, NULL},
    {"sample.seed", K_U64, F(sample_seed), 0, NULL},
    {"sample.games", K_LONG, F(games), 1, NULL},
    {"sample.plies", K_LONG, F(plies), 0, NULL},
    {"sample.cube-met", K_LONG, F(cube_met), 0, NULL},
    {"sample.cube-kept", K_LONG, F(cube_kept), 0, NULL},
    {"sample.move-met", K_LONG, F(move_met), 0, NULL},
    {"sample.move-kept", K_LONG, F(move_kept), 0, NULL},
    {"sample.bearoff", K_SAMPLE_BEAROFF, 0, 0, NULL},
    {"sample.records", K_LONG, F(records), 0, NULL},
    {"rollout.sample-hash", K_HASH, F(sample_hash), 0,
     "#\n# The rollout: how the equities were measured.\n"},
    {"rollout.games", K_LONG, F(rollout_games), BENCH_BLOCK, NULL},
    {"rollout.stratified-rolls", K_FIXED, 0, BENCH_STRATIFIED_ROLLS, NULL},
    {"rollout.checker-ply", K_FIXED, 0, BENCH_CHECKER_PLY, NULL},
    {"rollout.cube-ply", K_FIXED, 0, BENCH_CUBE_PLY, NULL},
    {"rollout.start-cube-turns", K_FIXED, 0, BENCH_START_CUBE_TURNS, NULL},
    {"rollout.vr", K_ONOFF, F(vr), 0, NULL},
    {"rollout.truncate", K_TRUNCATE, F(truncate), 0, NULL},
    {"rollout.seed", K_U64, F(rollout_seed), 0, NULL},
    {"rollout.bearoff", K_BEAROFF, 0, 0, NULL},
    {"rollout.build", K_HASH, F(build), 0, NULL},
    {"rollout.build-lanes", K_INT, F(build_lanes), 1, NULL},
    {"rollout.build-cc", K_TEXT, F(build_cc), 0, NULL},
    {"rollout.build-cpu", K_TEXT, F(build_cpu), 0, NULL},
    {"rollout.shard", K_SHARD, 0, 0, NULL},
};

enum {
    NKEYS = sizeof KEYS / sizeof KEYS[0],
    KEY_SAMPLE_BEAROFF = 22, /* sample.bearoff, optional */
    KEY_RECORDS = 23,        /* sample.records, the last of the sample part */
    KEY_SHARD = NKEYS - 1,   /* rollout.shard, optional */
    KEY_BEAROFF = 33         /* rollout.bearoff, optional */
};

static_assert(KEY_BEAROFF < NKEYS, "rollout.bearoff is a key");

/* The keys that may be left out: written only when they say something. */
static bool key_optional(int key) {
    return key == KEY_SAMPLE_BEAROFF || key == KEY_BEAROFF || key == KEY_SHARD;
}

static const char SAMPLE_RECORDS[] =
    "#\n"
    "# Records, one decision a line, from the side of the player on roll (the\n"
    "# mover); cube is the cube's location: c centred, m mover's, o\n"
    "# opponent's.\n"
    "# c <id> <cube> <weight> <action>\n"
    "#   a cube decision; action is what the sampler did: nd, dt or dp.\n"
    "# m <id> <cube> <dice> <weight> <legal> <cand>...\n"
    "#   a move decision; candidates are positions' IDs, in the net's\n"
    "#   order.\n";

static const char BENCH_RECORDS[] =
    "#\n"
    "# Records, one decision a line. Equities are for the player on roll at the\n"
    "# decision (the mover), per unit of the cube there; cube is the cube's\n"
    "# location from the mover's side: c centred, m mover's, o opponent's.\n"
    "# c <id> <cube> <weight> <action> <nd> <nd-se> <dt> <dt-se> <diff-se>\n"
    "#   a cube decision: double when min(dt, 1) > nd, take when dt < 1.\n"
    "# m <id> <cube> <dice> <weight> <legal> <best> <eq> <se> [<cand> <loss> "
    "<se>]...\n"
    "#   a move decision: the best play with its equity, then the other\n"
    "#   candidates by ascending loss. A candidate is its position's ID.\n";

static const char *const RULES_NAMES[] = {"cubeless", "dmp", "jacoby",
                                          "cubeful"};

static void write_value(FILE *f, const BenchHeader *h, const Key *k) {
    const char *p = (const char *)h + k->off;
    switch (k->kind) {
    case K_TEXT:
        fputs(p, f);
        break;
    case K_HASH:
        fprintf(f, "%016" PRIx64, *(const uint64_t *)p);
        break;
    case K_U64:
        fprintf(f, "%" PRIu64, *(const uint64_t *)p);
        break;
    case K_LONG:
        fprintf(f, "%ld", *(const long *)p);
        break;
    case K_INT:
        fprintf(f, "%d", *(const int *)p);
        break;
    case K_FIXED:
        fprintf(f, "%ld", k->min);
        break;
    case K_DOUBLE:
        fprintf(f, "%.6f", *(const double *)p);
        break;
    case K_RULES:
        fputs(RULES_NAMES[h->rules], f);
        break;
    case K_ENCODING:
        fputs(encoding_name(h->shape.encoding), f);
        break;
    case K_HIDDEN:
        for (int i = 0; i < h->shape.layers; i++)
            fprintf(f, "%s%d", i ? "," : "", h->shape.width[i]);
        break;
    case K_ACTIVATION:
        for (int i = 0; i < h->shape.layers; i++)
            fprintf(f, "%s%s", i ? "," : "", activation_name(h->shape.act[i]));
        break;
    case K_ONOFF:
        fputs(*(const bool *)p ? "on" : "off", f);
        break;
    case K_TRUNCATE:
        if (h->truncate == 0)
            fputs("off", f);
        else
            fprintf(f, "%d", h->truncate);
        break;
    case K_BEAROFF:
        fprintf(f, "%d %d %016" PRIx64, h->bearoff_checkers,
                h->bearoff_points, h->bearoff_hash);
        break;
    case K_SAMPLE_BEAROFF:
        fprintf(f, "%d %d %016" PRIx64, h->sample_bearoff_checkers,
                h->sample_bearoff_points, h->sample_bearoff_hash);
        break;
    case K_SHARD:
        fprintf(f, "%d/%d", h->shard, h->shards);
        break;
    }
}

static bool key_written(const BenchHeader *h, int key) {
    if (key == KEY_SHARD)
        return h->shards > 0;
    if (key == KEY_BEAROFF)
        return h->bearoff_checkers > 0;
    if (key == KEY_SAMPLE_BEAROFF)
        return h->sample_bearoff_checkers > 0;
    return true;
}

static void write_key(FILE *f, const BenchHeader *h, const Key *k) {
    if (k->comment != NULL)
        fputs(k->comment, f);
    fprintf(f, "%-*s ", KEY_WIDTH, k->name);
    write_value(f, h, k);
    fputc('\n', f);
}

void bench_write_header(FILE *f, const BenchHeader *h) {
    if (h->sample_part != NULL) {
        fputs(h->sample_part, f);
    } else {
        fputs("fernbm 2\n", f);
        fputs(OPENING, f);
        for (int i = 0; i <= KEY_RECORDS; i++)
            if (key_written(h, i))
                write_key(f, h, &KEYS[i]);
    }
    if (h->rolled)
        for (int i = KEY_RECORDS + 1; i < NKEYS; i++)
            if (key_written(h, i))
                write_key(f, h, &KEYS[i]);
    fputs(h->rolled ? BENCH_RECORDS : SAMPLE_RECORDS, f);
    fputs("end\n", f);
}

void bench_header_free(BenchHeader *h) {
    free(h->sample_part);
    h->sample_part = NULL;
}

/* ---- reading ---- */

void bench_reader_init(BenchReader *r, FILE *f) {
    memset(r, 0, sizeof *r);
    r->f = f;
    r->fields = alloc(8, FIELDS_MAX * sizeof *r->fields);
    r->e = expansion_new();
    r->ids = alloc(8, ROLL_PLAYS_MAX * sizeof *r->ids);
    r->used = alloc(8, ROLL_PLAYS_MAX);
}

void bench_reader_free(BenchReader *r) {
    free(r->text);
    free(r->fields);
    expansion_free(r->e);
    free(r->ids);
    free(r->used);
}

static void fail(char *err, size_t size, long line, const char *fmt, ...)
    __attribute__((format(printf, 4, 5)));

static void fail(char *err, size_t size, long line, const char *fmt, ...) {
    int n = snprintf(err, size, "line %ld: ", line);
    va_list ap;
    va_start(ap, fmt);
    if (n >= 0 && (size_t)n < size)
        vsnprintf(err + n, size - (size_t)n, fmt, ap);
    va_end(ap);
}

/* The next line without its newline: 1, 0 at the end of the file, or -1. */
static int next_line(BenchReader *r, char *err, size_t size) {
    errno = 0;
    ssize_t n = getline(&r->text, &r->size, r->f);
    if (n < 0) {
        if (ferror(r->f)) {
            fail(err, size, r->line + 1, "cannot read: %s", strerror(errno));
            return -1;
        }
        return 0;
    }
    r->line++;
    if (n == 0 || r->text[n - 1] != '\n') {
        fail(err, size, r->line, "the line is incomplete");
        return -1;
    }
    r->text[n - 1] = '\0';
    if (strlen(r->text) != (size_t)n - 1) {
        fail(err, size, r->line, "the line has a NUL byte");
        return -1;
    }
    return 1;
}

static bool parse_u64(const char *text, int base, uint64_t *out) {
    if (!isxdigit((unsigned char)text[0]))
        return false;
    char *end;
    errno = 0;
    unsigned long long v = strtoull(text, &end, base);
    if (errno != 0 || *end != '\0')
        return false;
    *out = (uint64_t)v;
    return true;
}

static bool parse_long(const char *text, long min, long max, long *out) {
    if (!isdigit((unsigned char)text[0]) && text[0] != '-')
        return false;
    char *end;
    errno = 0;
    long v = strtol(text, &end, 10);
    if (errno != 0 || end == text || *end != '\0' || v < min || v > max)
        return false;
    *out = v;
    return true;
}

static bool parse_double(const char *text, double *out) {
    if (text[0] == '\0' || isspace((unsigned char)text[0]))
        return false;
    char *end;
    errno = 0;
    double v = strtod(text, &end);
    if (errno != 0 || *end != '\0' || !isfinite(v))
        return false;
    *out = v;
    return true;
}

static bool parse_hash(const char *text, uint64_t *out) {
    if (strlen(text) != 16)
        return false;
    for (int i = 0; i < 16; i++)
        if (!isdigit((unsigned char)text[i]) &&
            (text[i] < 'a' || text[i] > 'f'))
            return false;
    return parse_u64(text, 16, out);
}

/* A comma-separated list into at most max words. The count, or -1. */
static int split_list(const char *value, char words[][32], int max) {
    int n = 0;
    const char *p = value;
    for (;;) {
        const char *comma = strchr(p, ',');
        size_t len = comma ? (size_t)(comma - p) : strlen(p);
        if (len == 0 || len >= 32 || n == max)
            return -1;
        memcpy(words[n], p, len);
        words[n++][len] = '\0';
        if (comma == NULL)
            return n;
        p = comma + 1;
    }
}

/* What a key's value must be, for the error message. */
static const char *expects(const Key *k, char *buf, size_t size) {
    switch (k->kind) {
    case K_TEXT:
        return "text of up to 1023 bytes";
    case K_HASH:
        return "16 lowercase hex digits";
    case K_U64:
        return "a whole number";
    case K_LONG:
    case K_INT:
        snprintf(buf, size, "a whole number of at least %ld", k->min);
        return buf;
    case K_FIXED:
        snprintf(buf, size, "%ld in version 2", k->min);
        return buf;
    case K_DOUBLE:
        return "a number of at least 0";
    case K_RULES:
        return "dmp, cubeless, cubeful or jacoby";
    case K_ENCODING:
        return "tesauro";
    case K_HIDDEN:
        return "up to 8 widths, each a multiple of 16";
    case K_ACTIVATION:
        return "relu, sigmoid or tanh, one for each hidden layer";
    case K_ONOFF:
        return "on or off";
    case K_TRUNCATE:
        return "off, or a number of plies of at least 2";
    case K_BEAROFF:
    case K_SAMPLE_BEAROFF:
        return "<checkers> <points> <hash>";
    case K_SHARD:
        return "<i>/<k> with 0 <= i < k";
    }
    return "";
}

/* Parses a key's value into h. */
static bool parse_value(BenchHeader *h, const Key *k, const char *value) {
    char *p = (char *)h + k->off;
    long n;
    switch (k->kind) {
    case K_TEXT:
        if (strlen(value) >= BENCH_TEXT_MAX)
            return false;
        strcpy(p, value);
        return true;
    case K_HASH:
        return parse_hash(value, (uint64_t *)p);
    case K_U64:
        return isdigit((unsigned char)value[0]) &&
               parse_u64(value, 10, (uint64_t *)p);
    case K_LONG:
        return parse_long(value, k->min, LONG_MAX, (long *)p);
    case K_INT:
        if (!parse_long(value, k->min, INT_MAX, &n))
            return false;
        *(int *)p = (int)n;
        return true;
    case K_FIXED:
        return parse_long(value, k->min, k->min, &n);
    case K_DOUBLE:
        return parse_double(value, (double *)p) && *(double *)p >= 0;
    case K_RULES:
        for (int i = 0; i < 4; i++) {
            if (strcmp(value, RULES_NAMES[i]) == 0) {
                h->rules = (Rules)i;
                return true;
            }
        }
        return false;
    case K_ENCODING:
        return encoding_parse(value, &h->shape.encoding);
    case K_HIDDEN: {
        char words[NET_MAX_LAYERS][32];
        int count = split_list(value, words, NET_MAX_LAYERS);
        if (count < 0)
            return false;
        for (int i = 0; i < count; i++) {
            if (!parse_long(words[i], NET_WIDTH_STEP, NET_MAX_UNITS, &n) ||
                n % NET_WIDTH_STEP != 0)
                return false;
            h->shape.width[i] = (int)n;
        }
        h->shape.layers = count;
        return true;
    }
    case K_ACTIVATION: {
        char words[NET_MAX_LAYERS][32];
        int count = split_list(value, words, NET_MAX_LAYERS);
        if (count != h->shape.layers)
            return false;
        for (int i = 0; i < count; i++)
            if (!activation_parse(words[i], &h->shape.act[i]))
                return false;
        return true;
    }
    case K_ONOFF:
        if (strcmp(value, "on") != 0 && strcmp(value, "off") != 0)
            return false;
        *(bool *)p = strcmp(value, "on") == 0;
        return true;
    case K_TRUNCATE:
        if (strcmp(value, "off") == 0) {
            h->truncate = 0;
            return true;
        }
        if (!parse_long(value, 2, INT_MAX, &n))
            return false;
        h->truncate = (int)n;
        return true;
    case K_BEAROFF:
    case K_SAMPLE_BEAROFF: {
        char c[8], p[8], hash[24], extra;
        long checkers, points;
        uint64_t hv;
        if (sscanf(value, "%7s %7s %23s %c", c, p, hash, &extra) != 3 ||
            !parse_long(c, 1, 15, &checkers) ||
            !parse_long(p, 1, 12, &points) || !parse_hash(hash, &hv))
            return false;
        bool sample = k->kind == K_SAMPLE_BEAROFF;
        *(sample ? &h->sample_bearoff_checkers : &h->bearoff_checkers) =
            (int)checkers;
        *(sample ? &h->sample_bearoff_points : &h->bearoff_points) =
            (int)points;
        *(sample ? &h->sample_bearoff_hash : &h->bearoff_hash) = hv;
        return true;
    }
    case K_SHARD: {
        const char *slash = strchr(value, '/');
        char left[32];
        long i, count;
        if (slash == NULL || slash == value || (size_t)(slash - value) >= 32)
            return false;
        memcpy(left, value, (size_t)(slash - value));
        left[slash - value] = '\0';
        if (!parse_long(left, 0, INT_MAX, &i) ||
            !parse_long(slash + 1, 1, INT_MAX, &count) || i >= count)
            return false;
        h->shard = (int)i;
        h->shards = (int)count;
        return true;
    }
    }
    return false;
}

/* The checks between keys, made once the later key is read. NULL if all is
 * well, else what is wrong. */
static const char *check_key(const BenchHeader *h, int key, char *buf,
                             size_t size) {
    const char *name = KEYS[key].name;
    if (strcmp(name, "net.activation") == 0) {
        const char *bad = shape_check(&h->shape);
        if (bad != NULL) {
            snprintf(buf, size, "the net's shape: %s", bad);
            return buf;
        }
    } else if (strcmp(name, "sample.cube-kept") == 0) {
        if (h->cube_kept > h->cube_met)
            return "sample.cube-kept is more than sample.cube-met";
        if (!rules_has_cube(h->rules) && h->cube_met > 0) {
            snprintf(buf, size, "sample.cube-met is 0 under %s, which has no "
                     "cube", RULES_NAMES[h->rules]);
            return buf;
        }
    } else if (strcmp(name, "sample.move-kept") == 0) {
        if (h->move_kept > h->move_met)
            return "sample.move-kept is more than sample.move-met";
    } else if (strcmp(name, "rollout.games") == 0) {
        if (h->rollout_games % BENCH_BLOCK != 0)
            return "rollout.games is a multiple of 1296";
    } else if (strcmp(name, "rollout.build-cpu") == 0) {
        if (h->build !=
            bench_build_hash(h->build_lanes, h->build_cc, h->build_cpu))
            return "rollout.build is not the hash of the three build keys";
    }
    return NULL;
}

static void append(char **buf, size_t *len, size_t *cap, const char *text) {
    size_t n = strlen(text);
    if (*len + n + 2 > *cap) {
        *cap = (*len + n + 2) * 2;
        char *grown = realloc(*buf, *cap);
        if (grown == NULL) {
            log_line(stderr, "out of memory");
            abort();
        }
        *buf = grown;
    }
    memcpy(*buf + *len, text, n);
    *len += n;
    (*buf)[(*len)++] = '\n';
    (*buf)[*len] = '\0';
}

static int find_key(const char *name) {
    for (int i = 0; i < NKEYS; i++)
        if (strcmp(KEYS[i].name, name) == 0)
            return i;
    return -1;
}

bool bench_read_header(BenchReader *r, BenchHeader *h, char *err,
                       size_t size) {
    memset(h, 0, sizeof *h);
    char *part = NULL;
    size_t len = 0, cap = 0;
    int next = 0; /* the key expected next */
    char buf[128];

    int got = next_line(r, err, size);
    if (got == 0)
        fail(err, size, 1, "the file is empty");
    if (got <= 0)
        goto bad;
    if (strcmp(r->text, "fernbm 1") == 0) {
        fail(err, size, r->line, "a fernbm 1 file, whose cube was decided at "
             "1-ply: sample and roll out again");
        goto bad;
    }
    if (strcmp(r->text, "fernbm 2") != 0) {
        fail(err, size, r->line, "not a fernbm 2 file");
        goto bad;
    }
    append(&part, &len, &cap, r->text);

    for (;;) {
        got = next_line(r, err, size);
        if (got == 0)
            fail(err, size, r->line + 1, "the header has no end");
        if (got <= 0)
            goto bad;
        bool in_part = next <= KEY_RECORDS;
        if (r->text[0] == '#') {
            if (in_part)
                append(&part, &len, &cap, r->text);
            continue;
        }
        if (strcmp(r->text, "end") == 0) {
            /* A sample ends after its part, a benchmark at the end of the
             * keys; optional keys may be missing before either. */
            int want = next;
            while (want < NKEYS && key_optional(want))
                want++;
            if (want == KEY_RECORDS + 1 || want == NKEYS)
                break;
            fail(err, size, r->line, "missing key %s", KEYS[want].name);
            goto bad;
        }

        char *space = strchr(r->text, ' ');
        if (space == NULL) {
            fail(err, size, r->line, "a key without a value");
            goto bad;
        }
        *space = '\0';
        char *value = space + 1;
        while (*value == ' ')
            value++;
        int key = find_key(r->text);
        if (key < 0) {
            fail(err, size, r->line, "unknown key %s", r->text);
            goto bad;
        }
        if (key < next) {
            fail(err, size, r->line, "%s is repeated or out of order",
                 r->text);
            goto bad;
        }
        while (key > next && key_optional(next))
            next++; /* not written, so not used */
        if (key > next) {
            fail(err, size, r->line, "missing key %s", KEYS[next].name);
            goto bad;
        }
        if (*value == '\0' || !parse_value(h, &KEYS[key], value)) {
            fail(err, size, r->line, "%s is %s", KEYS[key].name,
                 expects(&KEYS[key], buf, sizeof buf));
            goto bad;
        }
        const char *wrong = check_key(h, key, buf, sizeof buf);
        if (wrong != NULL) {
            fail(err, size, r->line, "%s", wrong);
            goto bad;
        }
        *space = ' '; /* the line as it was, for the sample part */
        if (in_part)
            append(&part, &len, &cap, r->text);
        next = key + 1;
    }
    h->rolled = next > KEY_RECORDS + 1;
    h->sample_part = part;
    return true;

bad:
    free(part);
    return false;
}

/* Splits a record at single spaces. The count, or -1 for an empty field. */
static int split_fields(char *text, char **fields) {
    int n = 0;
    char *p = text;
    for (;;) {
        if (*p == '\0' || *p == ' ' || n == FIELDS_MAX)
            return -1;
        fields[n++] = p;
        p = strchr(p, ' ');
        if (p == NULL)
            return n;
        *p++ = '\0';
    }
}

/* The decision's state, rebuilt as the spec says. */
static bool rebuild(const char *id, char cube, bool can_double,
                    GameState *s) {
    if (strlen(id) != STATE_ID_LEN || !state_from_id(id, s))
        return false;
    GameState other = state_next(s);
    if (state_checkers(s) == 0 || state_checkers(&other) == 0)
        return false; /* the game is over */
    s->cube = cube == 'c' ? CUBE_CENTERED : cube == 'm' ? s->turn : !s->turn;
    s->cube_turns = 0;
    s->can_double = can_double;
    return true;
}

static int read_cube(BenchReader *r, const BenchHeader *h, BenchRecord *rec,
                     int n, char *err, size_t size) {
    char **f = r->fields;
    int want = h->rolled ? 10 : 5;
    if (!rules_has_cube(h->rules)) {
        fail(err, size, r->line, "a cube decision under %s, which has no cube",
             RULES_NAMES[h->rules]);
        return -1;
    }
    if (n != want) {
        fail(err, size, r->line, "a cube decision has %d fields, not %d",
             want, n);
        return -1;
    }
    if (f[2][0] == 'o') {
        fail(err, size, r->line, "a cube decision's cube is c or m, since "
             "the mover may double");
        return -1;
    }
    if (!rebuild(f[1], f[2][0], true, &rec->state)) {
        fail(err, size, r->line, "%s is not a position of a game in play",
             f[1]);
        return -1;
    }
    if (!parse_long(f[3], 1, LONG_MAX, &rec->weight)) {
        fail(err, size, r->line, "the weight is a whole number of at least 1");
        return -1;
    }
    int a = 0;
    while (a < 3 && strcmp(f[4], ACTIONS[a]) != 0)
        a++;
    if (a == 3) {
        fail(err, size, r->line, "the action is nd, dt or dp");
        return -1;
    }
    rec->action = (BenchAction)a;
    if (h->rolled) {
        double *v[] = {&rec->nd, &rec->nd_se, &rec->dt, &rec->dt_se,
                       &rec->diff_se};
        for (int i = 0; i < 5; i++) {
            bool is_se = i == 1 || i == 3 || i == 4;
            if (!parse_double(f[5 + i], v[i]) || (is_se && *v[i] < 0)) {
                fail(err, size, r->line, "field %d is %s", 6 + i,
                     i == 0 || i == 2 ? "a number"
                                      : "a standard error, at least 0");
                return -1;
            }
        }
    }
    return 1;
}

static int read_move(BenchReader *r, const BenchHeader *h, BenchRecord *rec,
                     int n, char *err, size_t size) {
    char **f = r->fields;
    int per = h->rolled ? 3 : 1;
    if (n < 6 + 2 * per || (n - 6) % per != 0) {
        fail(err, size, r->line, "a move decision has 6 fields, then %s for "
             "each of at least 2 candidates", h->rolled ? "3" : "1");
        return -1;
    }
    rec->ncand = (n - 6) / per;
    if (f[2][0] != 'c' && !rules_has_cube(h->rules)) {
        fail(err, size, r->line, "the cube is c under %s",
             RULES_NAMES[h->rules]);
        return -1;
    }
    if (!rebuild(f[1], f[2][0], false, &rec->state)) {
        fail(err, size, r->line, "%s is not a position of a game in play",
             f[1]);
        return -1;
    }
    const char *d = f[3];
    if (strlen(d) != 2 || d[0] < '1' || d[0] > '6' || d[1] < '1' ||
        d[1] > d[0]) {
        fail(err, size, r->line, "the dice are two digits, high die first");
        return -1;
    }
    rec->dice[0] = d[0] - '0';
    rec->dice[1] = d[1] - '0';
    if (!parse_long(f[4], 1, LONG_MAX, &rec->weight)) {
        fail(err, size, r->line, "the weight is a whole number of at least 1");
        return -1;
    }

    int roll = roll_index(rec->dice[0], rec->dice[1]);
    expand_roll(&rec->state, roll, r->e);
    int plays = roll_passes(r->e, roll) ? 0 : roll_plays(r->e, roll);
    long legal;
    if (!parse_long(f[5], 0, INT_MAX, &legal) || legal != plays) {
        fail(err, size, r->line, "the roll has %d legal plays", plays);
        return -1;
    }
    rec->legal = plays;
    if (rec->ncand > h->candidates) {
        fail(err, size, r->line, "more than sample.candidates (%d) "
             "candidates", h->candidates);
        return -1;
    }
    for (int i = 0; i < plays; i++) {
        state_to_id(roll_state(r->e, roll, i), r->ids[i]);
        r->used[i] = 0;
    }
    for (int c = 0; c < rec->ncand; c++) {
        const char *id = f[6 + c * per];
        int i = 0;
        while (i < plays && strcmp(id, r->ids[i]) != 0)
            i++;
        if (i == plays) {
            fail(err, size, r->line, "candidate %d, %s, is not a legal play",
                 c + 1, id);
            return -1;
        }
        if (r->used[i]) {
            fail(err, size, r->line, "candidate %d, %s, is repeated", c + 1,
                 id);
            return -1;
        }
        r->used[i] = 1;
        rec->cand[c] = *roll_state(r->e, roll, i);
        if (!h->rolled)
            continue;
        if (!parse_double(f[7 + c * 3], &rec->value[c]) ||
            !parse_double(f[8 + c * 3], &rec->se[c]) || rec->se[c] < 0) {
            fail(err, size, r->line, "candidate %d needs %s and a standard "
                 "error of at least 0", c + 1, c ? "a loss" : "an equity");
            return -1;
        }
        if (c > 0 && rec->value[c] < 0) {
            fail(err, size, r->line, "candidate %d's loss is negative", c + 1);
            return -1;
        }
        if (c > 1 && rec->value[c] < rec->value[c - 1]) {
            fail(err, size, r->line, "candidate %d's loss is less than the "
                 "one before", c + 1);
            return -1;
        }
    }
    return 1;
}

int bench_read_record(BenchReader *r, const BenchHeader *h, BenchRecord *rec,
                      char *err, size_t size) {
    int got;
    do
        got = next_line(r, err, size);
    while (got > 0 && r->text[0] == '#');
    if (got <= 0)
        return got;

    char **f = r->fields;
    int n = split_fields(r->text, f);
    if (n < 0) {
        fail(err, size, r->line, "fields are separated by single spaces");
        return -1;
    }
    if (n < 3 || strlen(f[0]) != 1 || (f[0][0] != 'c' && f[0][0] != 'm')) {
        fail(err, size, r->line, "a record starts c or m");
        return -1;
    }
    if (strlen(f[2]) != 1 || strchr("cmo", f[2][0]) == NULL) {
        fail(err, size, r->line, "the cube is c, m or o");
        return -1;
    }
    rec->type = (BenchType)f[0][0];
    rec->rolled = h->rolled;
    rec->ncand = 0;
    got = rec->type == BENCH_CUBE ? read_cube(r, h, rec, n, err, size)
                                  : read_move(r, h, rec, n, err, size);
    if (got < 0)
        return -1;
    long *weights = rec->type == BENCH_CUBE ? &r->cube_weights
                                            : &r->move_weights;
    if (r->nrecords == LONG_MAX || rec->weight > LONG_MAX - *weights) {
        fail(err, size, r->line, "record counts or weights overflow");
        return -1;
    }
    r->nrecords++;
    *weights += rec->weight;
    return 1;
}

bool bench_reader_finish(const BenchReader *r, const BenchHeader *h,
                         char *err, size_t size) {
    long want = h->records;
    if (h->shards > 0)
        want = h->records / h->shards + (h->shard < h->records % h->shards);
    if (r->nrecords != want) {
        fail(err, size, r->line, "%ld records, not the %ld the header says",
             r->nrecords, want);
        return false;
    }
    if (h->shards == 0 && (r->cube_weights != h->cube_kept ||
                           r->move_weights != h->move_kept)) {
        fail(err, size, r->line, "the weights sum to %ld cube and %ld move "
             "decisions, not sample.cube-kept and sample.move-kept",
             r->cube_weights, r->move_weights);
        return false;
    }
    return true;
}
