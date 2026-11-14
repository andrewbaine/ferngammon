#include "config.h"

#include <stdint.h>
#include <string.h>

static void space(const char **p) {
    *p += strspn(*p, " \t\r\n");
}

static bool append(char *out, size_t size, size_t *n, unsigned char c) {
    if (*n + 1 >= size || c == 0)
        return false;
    out[(*n)++] = (char)c;
    out[*n] = '\0';
    return true;
}

static bool hex4(const char **p, uint32_t *out) {
    *out = 0;
    for (int i = 0; i < 4; i++) {
        unsigned char c = (unsigned char)**p;
        int d = c >= '0' && c <= '9' ? c - '0'
                : c >= 'a' && c <= 'f' ? c - 'a' + 10
                : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
        if (d < 0)
            return false;
        (*p)++;
        *out = 16 * *out + (unsigned)d;
    }
    return true;
}

static bool string(const char **p, char *out, size_t size) {
    if (**p != '"')
        return false;
    (*p)++;
    size_t n = 0;
    out[0] = '\0';
    while (**p != '"') {
        unsigned char c = (unsigned char)**p;
        if (c < 32)
            return false;
        (*p)++;
        if (c == '\\') {
            c = (unsigned char)**p;
            if (c == 0)
                return false;
            (*p)++;
            if (c == 'u') {
                uint32_t u;
                if (!hex4(p, &u))
                    return false;
                if (u >= 0xd800 && u <= 0xdbff) {
                    uint32_t low;
                    if (strncmp(*p, "\\u", 2) != 0)
                        return false;
                    *p += 2;
                    if (!hex4(p, &low) || low < 0xdc00 || low > 0xdfff)
                        return false;
                    u = 0x10000 + ((u - 0xd800) << 10) + low - 0xdc00;
                } else if (u >= 0xdc00 && u <= 0xdfff) {
                    return false;
                }
                int extra = u < 0x80 ? 0 : u < 0x800 ? 1 : u < 0x10000 ? 2 : 3;
                unsigned lead = extra == 0 ? u
                                : (0xf0u << (3 - extra)) & 0xffu;
                if (extra != 0)
                    lead |= u >> (6 * extra);
                if (!append(out, size, &n, (unsigned char)lead))
                    return false;
                for (int i = extra - 1; i >= 0; i--)
                    if (!append(out, size, &n, 0x80 | ((u >> (6 * i)) & 63)))
                        return false;
                continue;
            }
            switch (c) {
            case '"': case '\\': case '/': break;
            case 'b': c = '\b'; break;
            case 'f': c = '\f'; break;
            case 'n': c = '\n'; break;
            case 'r': c = '\r'; break;
            case 't': c = '\t'; break;
            default: return false;
            }
        } else if (c >= 0x80) {
            int extra = c >= 0xc2 && c <= 0xdf ? 1
                        : c >= 0xe0 && c <= 0xef ? 2
                        : c >= 0xf0 && c <= 0xf4 ? 3 : -1;
            if (extra < 0 || !append(out, size, &n, c))
                return false;
            unsigned char first = (unsigned char)**p;
            if ((c == 0xe0 && first < 0xa0) || (c == 0xed && first >= 0xa0) ||
                (c == 0xf0 && first < 0x90) || (c == 0xf4 && first >= 0x90))
                return false;
            for (int i = 0; i < extra; i++) {
                c = (unsigned char)**p;
                if (c < 0x80 || c > 0xbf || !append(out, size, &n, c))
                    return false;
                (*p)++;
            }
            continue;
        }
        if (!append(out, size, &n, c))
            return false;
    }
    (*p)++;
    return true;
}

static bool digit(char c) { return c >= '0' && c <= '9'; }

static bool number(const char **p, char *out, size_t size) {
    const char *start = *p;
    if (**p == '-')
        (*p)++;
    if (**p == '0') {
        (*p)++;
    } else {
        if (**p < '1' || **p > '9')
            return false;
        while (digit(**p))
            (*p)++;
    }
    if (**p == '.') {
        (*p)++;
        if (!digit(**p))
            return false;
        while (digit(**p))
            (*p)++;
    }
    if (**p == 'e' || **p == 'E') {
        (*p)++;
        if (**p == '+' || **p == '-')
            (*p)++;
        if (!digit(**p))
            return false;
        while (digit(**p))
            (*p)++;
    }
    size_t n = (size_t)(*p - start);
    if (n >= size)
        return false;
    memcpy(out, start, n);
    out[n] = '\0';
    return true;
}

static bool value(const char **p, ConfigField *f) {
    bool array = **p == '[';
    if (array) {
        (*p)++;
        space(p);
    }
    bool quoted = **p == '"';
    f->type = quoted ? (array ? CONFIG_STRINGS : CONFIG_STRING)
                     : (array ? CONFIG_NUMBERS : CONFIG_NUMBER);
    size_t n = 0;
    do {
        char item[CONFIG_VALUE];
        if ((**p == '"') != quoted ||
            !(quoted ? string(p, item, sizeof item)
                     : number(p, item, sizeof item)))
            return false;
        if (array && (item[0] == '\0' || strchr(item, ',') != NULL))
            return false;
        size_t len = strlen(item);
        if (n + len >= sizeof f->value)
            return false;
        memcpy(f->value + n, item, len + 1);
        n += len;
        space(p);
        if (!array)
            return true;
        if (**p == ']') {
            (*p)++;
            return true;
        }
        if (**p != ',' || !append(f->value, sizeof f->value, &n, ','))
            return false;
        (*p)++;
        space(p);
    } while (true);
}

const ConfigField *config_find(const Config *c, const char *key) {
    for (int i = 0; i < c->count; i++)
        if (strcmp(c->field[i].key, key) == 0)
            return &c->field[i];
    return NULL;
}

bool config_parse(Config *c, const char *text) {
    c->count = 0;
    space(&text);
    if (*text != '{')
        return false;
    text++;
    space(&text);
    if (*text != '}') {
        for (;;) {
            if (c->count == CONFIG_FIELDS)
                return false;
            ConfigField *f = &c->field[c->count];
            if (!string(&text, f->key, sizeof f->key) ||
                config_find(c, f->key) != NULL)
                return false;
            space(&text);
            if (*text != ':')
                return false;
            text++;
            space(&text);
            if (!value(&text, f))
                return false;
            c->count++;
            space(&text);
            if (*text == '}')
                break;
            if (*text != ',')
                return false;
            text++;
            space(&text);
        }
    }
    text++;
    space(&text);
    return *text == '\0';
}

bool config_string(FILE *f, const char *text) {
    if (fputc('"', f) == EOF)
        return false;
    for (const unsigned char *p = (const unsigned char *)text; *p; p++) {
        if (*p < 32) {
            if (fprintf(f, "\\u%04x", *p) < 0)
                return false;
        } else {
            if ((*p == '"' || *p == '\\') && fputc('\\', f) == EOF)
                return false;
            if (fputc(*p, f) == EOF)
                return false;
        }
    }
    return fputc('"', f) != EOF;
}
