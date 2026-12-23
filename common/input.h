#ifndef MINIOS_INPUT_H
#define MINIOS_INPUT_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

typedef struct {
    char *line;
    size_t line_capacity;
    char **words;
    size_t count;
    size_t capacity;
} Fields;

void *reserve_array(void *items, size_t *capacity, size_t item_size, size_t needed);
int read_text_line(FILE *file, char **line, size_t *capacity);
int read_fields(FILE *file, Fields *fields);
char *copy_text(const char *text);
void destroy_fields(Fields *fields);
bool read_uint(const char *text, uint64_t minimum, uint64_t maximum, uint64_t *value);

#endif
