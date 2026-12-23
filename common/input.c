#define _POSIX_C_SOURCE 200809L

#include "input.h"

#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>

void *reserve_array(void *items, size_t *capacity, size_t item_size, size_t needed)
{
    if (needed <= *capacity) {
        return items;
    }
    size_t limit = SIZE_MAX / item_size;
    if (needed > limit) {
        return NULL;
    }
    size_t next = *capacity ? *capacity : 8;
    if (next > limit / 2) {
        next = limit;
    } else {
        next *= 2;
    }
    if (next < needed) {
        next = needed;
    }
    void *expanded = realloc(items, next * item_size);
    if (expanded != NULL) {
        *capacity = next;
    }
    return expanded;
}

int read_fields(FILE *file, Fields *fields)
{
    const char *whitespace = " \t\r\n\v\f";
    for (;;) {
        fields->count = 0;
        ssize_t length = getline(&fields->line, &fields->line_capacity, file);
        if (length < 0) {
            return feof(file) && !ferror(file) ? 0 : -1;
        }
        if (memchr(fields->line, '\0', (size_t)length) != NULL) {
            return -1;
        }
        char *comment = strchr(fields->line, '#');
        if (comment != NULL) {
            *comment = '\0';
        }
        char *save = NULL;
        for (char *word = strtok_r(fields->line, whitespace, &save); word != NULL;
             word = strtok_r(NULL, whitespace, &save)) {
            char **words = reserve_array(fields->words, &fields->capacity,
                                         sizeof *fields->words, fields->count + 1);
            if (words == NULL) {
                return -1;
            }
            fields->words = words;
            fields->words[fields->count++] = word;
        }
        if (fields->count != 0) {
            return 1;
        }
    }
}

void destroy_fields(Fields *fields)
{
    free(fields->line);
    free(fields->words);
}

bool read_uint(const char *text, uint64_t minimum, uint64_t maximum, uint64_t *value)
{
    if (text == NULL || text[0] < '0' || text[0] > '9') {
        return false;
    }
    char *end;
    errno = 0;
    unsigned long long parsed = strtoull(text, &end, 10);
    if (errno != 0 || *end != '\0' || parsed < minimum || parsed > maximum) {
        return false;
    }
    *value = (uint64_t)parsed;
    return true;
}
