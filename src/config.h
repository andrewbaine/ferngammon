/* The flat JSON objects written as a run's configuration. */
#ifndef FERN_CONFIG_H
#define FERN_CONFIG_H

#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>

enum { CONFIG_FIELDS = 32, CONFIG_VALUE = 2048 };
typedef enum {
    CONFIG_STRING = 1, CONFIG_NUMBER = 2,
    CONFIG_STRINGS = 4, CONFIG_NUMBERS = 8
} ConfigType;

typedef struct {
    char key[64], value[CONFIG_VALUE];
    ConfigType type;
} ConfigField;

typedef struct {
    int count;
    ConfigField field[CONFIG_FIELDS];
} Config;

/* Parses the whole document, rejecting duplicates, malformed JSON and
 * values outside the flat string/number/homogeneous-array format. Array
 * values become comma lists; strings retain spaces and decoded escapes. */
bool config_parse(Config *c, const char *text);

/* The named field, or NULL if absent. */
const ConfigField *config_find(const Config *c, const char *key);

/* Writes a JSON string, including quotes and escaping control characters. */
bool config_string(FILE *f, const char *text);

#endif
