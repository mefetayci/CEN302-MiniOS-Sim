#define _POSIX_C_SOURCE 200809L

#include "kernel_types.h"
#include "../common/input.h"

#include <limits.h>
#include <stdlib.h>
#include <string.h>

static bool read_nonnegative(const char *text, uint64_t minimum, long long *value)
{
    uint64_t number;
    if (!read_uint(text, minimum, LLONG_MAX, &number)) {
        return false;
    }
    *value = (long long)number;
    return true;
}

static long long *read_vector(char **words, int size)
{
    if ((size_t)size > SIZE_MAX / sizeof(long long)) {
        return NULL;
    }
    long long *values = malloc((size_t)size * sizeof *values);
    if (values != NULL) {
        for (int r = 0; r < size; ++r) {
            if (!read_nonnegative(words[r], 0, &values[r])) {
                free(values);
                return NULL;
            }
        }
    }
    return values;
}

static bool read_header(FILE *file, Fields *fields, KernelInput *input)
{
    if (read_fields(file, fields) != 1 || fields->count != 2 ||
        strcmp(fields->words[0], "MEM") != 0 ||
        !read_uint(fields->words[1], 1, UINT64_MAX, &input->memory)) {
        return false;
    }
    if (read_fields(file, fields) != 1 || fields->count < 2 ||
        fields->count - 1 > INT_MAX || strcmp(fields->words[0], "RES") != 0) {
        return false;
    }
    input->resources = (int)(fields->count - 1);
    input->available = read_vector(fields->words + 1, input->resources);
    return input->available != NULL && read_fields(file, fields) == 1 &&
           fields->count == 2 && strcmp(fields->words[0], "QUANTUM") == 0 &&
           read_nonnegative(fields->words[1], 1, &input->quantum);
}

static bool read_steps(const Fields *fields, const KernelInput *input, Process *process,
                       long long *total_cpu)
{
    size_t offset = 3 + (size_t)input->resources;
    size_t capacity = 0;
    bool require_cpu = true;
    while (offset < fields->count) {
        const char *operation = fields->words[offset++];
        Step *expanded = reserve_array(process->steps, &capacity,
                                       sizeof *process->steps, process->step_count + 1);
        if (expanded == NULL) {
            return false;
        }
        process->steps = expanded;
        Step *step = &process->steps[process->step_count++];
        *step = (Step){0};

        if (strcmp(operation, "CPU") == 0) {
            if (offset == fields->count ||
                !read_nonnegative(fields->words[offset++], 1, &step->duration) ||
                step->duration > LLONG_MAX - *total_cpu) {
                return false;
            }
            *total_cpu += step->duration;
            require_cpu = false;
            continue;
        }
        if (require_cpu || fields->count - offset < (size_t)input->resources) {
            return false;
        }
        if (strcmp(operation, "REQ") == 0) {
            step->type = REQUEST;
        } else if (strcmp(operation, "REL") == 0) {
            step->type = RELEASE;
        } else {
            return false;
        }
        step->amount = read_vector(fields->words + offset, input->resources);
        if (step->amount == NULL) {
            return false;
        }
        offset += (size_t)input->resources;
        require_cpu = true;
    }
    return !require_cpu;
}

static bool read_process(const Fields *fields, const KernelInput *input, Process *process,
                         long long *total_cpu)
{
    if (fields->count < 5u + (size_t)input->resources ||
        strcmp(fields->words[0], "IDLE") == 0 || strpbrk(fields->words[0], "|[]") != NULL ||
        !read_nonnegative(fields->words[1], 0, &process->arrival) ||
        !read_uint(fields->words[2], 1, input->memory, &process->memory)) {
        return false;
    }
    process->pid = strdup(fields->words[0]);
    process->maximum = read_vector(fields->words + 3, input->resources);
    if (process->pid == NULL || process->maximum == NULL) {
        return false;
    }
    for (int r = 0; r < input->resources; ++r) {
        if (process->maximum[r] > input->available[r]) {
            return false;
        }
    }
    return read_steps(fields, input, process, total_cpu);
}

static int by_pid(const void *left, const void *right)
{
    const Process *a = left;
    const Process *b = right;
    return strcmp(a->pid, b->pid);
}

bool read_kernel_input(FILE *file, KernelInput *input)
{
    Fields fields = {0};
    size_t capacity = 0;
    long long total_cpu = 0;
    long long latest = 0;
    int status = read_header(file, &fields, input) ? 1 : -1;
    if (status == 1) {
        while ((status = read_fields(file, &fields)) > 0) {
            Process *expanded = reserve_array(input->processes, &capacity,
                                              sizeof *input->processes, input->count + 1);
            if (expanded == NULL || input->count == INT_MAX) {
                if (expanded != NULL) {
                    input->processes = expanded;
                }
                status = -1;
                break;
            }
            input->processes = expanded;
            Process *process = &input->processes[input->count++];
            *process = (Process){0};
            if (!read_process(&fields, input, process, &total_cpu)) {
                status = -1;
                break;
            }
            if (process->arrival > latest) {
                latest = process->arrival;
            }
        }
    }
    destroy_fields(&fields);
    if (status < 0 || input->count == 0 || total_cpu > LLONG_MAX - latest) {
        return false;
    }
    qsort(input->processes, input->count, sizeof *input->processes, by_pid);
    for (size_t i = 0; i < input->count; ++i) {
        Process *process = &input->processes[i];
        if (i != 0 && strcmp(input->processes[i - 1].pid, process->pid) == 0) {
            return false;
        }
        process->row = i;
    }
    return true;
}

void free_kernel_input(KernelInput *input)
{
    for (size_t i = 0; i < input->count; ++i) {
        Process *process = &input->processes[i];
        for (size_t j = 0; j < process->step_count; ++j) {
            free(process->steps[j].amount);
        }
        free(process->steps);
        free(process->maximum);
        free(process->pid);
    }
    free(input->processes);
    free(input->available);
}
