#include "input.h"

#include <errno.h>
#include <stdlib.h>
#include <string.h>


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

/* 1 for a line, 0 for end of file, -1 for a read or allocation error. */
int read_text_line(FILE *file, char **line, size_t *capacity)
{
    size_t used = 0;
    int ch;
    while ((ch = fgetc(file)) != EOF && ch != '\n') {
        if (ch == '\0' || used > SIZE_MAX - 2) {
            return -1;
        }
        char *expanded = reserve_array(*line, capacity, sizeof **line, used + 2);
        if (expanded == NULL) {
            return -1;
        }
        *line = expanded;
        (*line)[used++] = (char)ch;
    }
    if (ch == EOF && ferror(file)) {
        return -1;
    }
    if (ch == EOF && used == 0) {
        return 0;
    }
    if (*line == NULL) {
        *line = reserve_array(NULL, capacity, sizeof **line, 1);
        if (*line == NULL) {
            return -1;
        }
    }
    (*line)[used] = '\0';
    return 1;
}

int read_fields(FILE *file, Fields *fields)
{
    const char *whitespace = " \t\r\n\v\f";
    for (;;) {
        fields->count = 0;
        int status = read_text_line(file, &fields->line, &fields->line_capacity);
        if (status <= 0) {
            return status;
        }
        char *comment = strchr(fields->line, '#');
        if (comment != NULL) {
            *comment = '\0';
        }
        for (char *word = strtok(fields->line, whitespace); word != NULL;
             word = strtok(NULL, whitespace)) {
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

char *copy_text(const char *text)
{
    size_t size = strlen(text) + 1;
    char *copy = malloc(size);
    if (copy != NULL) {
        memcpy(copy, text, size);
    }
    return copy;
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
