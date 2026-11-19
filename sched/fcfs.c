#include "fcfs.h"

#include <errno.h>
#include <limits.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    char *pid;
    long long arrival;
    long long ready_at;
    long long first_start;
    long long waiting;
    long long completion;
    long long *bursts;
    size_t burst_count;
    size_t burst_capacity;
    size_t next_cpu;
} Process;

static void *grow(void *items, size_t *capacity, size_t item_size)
{
    if (*capacity > SIZE_MAX / item_size / 2) {
        return NULL;
    }

    size_t next_capacity = *capacity == 0 ? 2 : *capacity * 2;
    void *expanded = realloc(items, next_capacity * item_size);
    if (expanded != NULL) {
        *capacity = next_capacity;
    }
    return expanded;
}

/* 1 for a line, 0 for end of file, -1 for a read or allocation error. */
static int read_line(FILE *input, char **line, size_t *capacity)
{
    size_t length = 0;
    int ch;

    while ((ch = fgetc(input)) != EOF && ch != '\n') {
        if (ch == '\0') {
            return -1;
        }
        if (*capacity <= length + 1) {
            char *expanded = grow(*line, capacity, sizeof **line);
            if (expanded == NULL) {
                return -1;
            }
            *line = expanded;
        }
        (*line)[length++] = (char)ch;
    }

    if (ch == EOF && ferror(input)) {
        return -1;
    }
    if (length == 0 && ch == EOF) {
        return 0;
    }
    if (*line == NULL) {
        *line = grow(NULL, capacity, sizeof **line);
        if (*line == NULL) {
            return -1;
        }
    }

    (*line)[length] = '\0';
    return 1;
}

static bool parse_number(const char *token, long long *value)
{
    if (token == NULL) {
        return false;
    }

    char *end;
    errno = 0;
    *value = strtoll(token, &end, 10);
    return errno == 0 && end != token && *end == '\0';
}

static bool parse_process(Process *process, const char *pid,
                          long long *total_bursts)
{
    const char *separators = " \t\r\v\f";
    long long priority;
    if (strchr(pid, ',') != NULL ||
        !parse_number(strtok(NULL, separators), &process->arrival) ||
        process->arrival < 0 ||
        !parse_number(strtok(NULL, separators), &priority)) {
        return false;
    }

    process->pid = malloc(strlen(pid) + 1);
    if (process->pid == NULL) {
        return false;
    }
    strcpy(process->pid, pid);
    process->ready_at = process->arrival;
    process->first_start = -1;

    for (char *token = strtok(NULL, separators); token != NULL;
         token = strtok(NULL, separators)) {
        long long duration;
        if (!parse_number(token, &duration) || duration <= 0 ||
            duration > LLONG_MAX - *total_bursts) {
            return false;
        }
        if (process->burst_count == process->burst_capacity) {
            long long *expanded = grow(process->bursts, &process->burst_capacity,
                                       sizeof *process->bursts);
            if (expanded == NULL) {
                return false;
            }
            process->bursts = expanded;
        }
        process->bursts[process->burst_count++] = duration;
        *total_bursts += duration;
    }

    return process->burst_count % 2 == 1;
}

static int by_pid(const void *left, const void *right)
{
    const Process *first = left;
    const Process *second = right;
    return strcmp(first->pid, second->pid);
}

static bool read_workload(FILE *input, Process **processes, size_t *count)
{
    char *line = NULL;
    size_t line_capacity = 0;
    size_t process_capacity = 0;
    long long total_bursts = 0;
    long long last_arrival = 0;
    int read_status;

    while ((read_status = read_line(input, &line, &line_capacity)) > 0) {
        char *pid = strtok(line, " \t\r\v\f");
        if (pid == NULL || pid[0] == '#') {
            continue;
        }

        if (*count == process_capacity) {
            Process *expanded = grow(*processes, &process_capacity, sizeof **processes);
            if (expanded == NULL) {
                read_status = -1;
                break;
            }
            *processes = expanded;
        }

        Process *process = &(*processes)[(*count)++];
        *process = (Process){0};
        if (!parse_process(process, pid, &total_bursts)) {
            read_status = -1;
            break;
        }
        if (process->arrival > last_arrival) {
            last_arrival = process->arrival;
        }
    }

    free(line);
    if (read_status < 0 || *count == 0 || total_bursts > LLONG_MAX - last_arrival) {
        return false;
    }

    qsort(*processes, *count, sizeof **processes, by_pid);
    for (size_t i = 1; i < *count; ++i) {
        if (strcmp((*processes)[i - 1].pid, (*processes)[i].pid) == 0) {
            return false;
        }
    }

    return true;
}

static void simulate(Process *processes, size_t count, bool csv)
{
    long long now = 0;
    size_t finished = 0;

    while (finished < count) {
        Process *next = NULL;
        for (size_t i = 0; i < count; ++i) {
            Process *process = &processes[i];
            if (process->completion == 0 &&
                (next == NULL || process->ready_at < next->ready_at)) {
                next = process;
            }
        }

        /* PID-sorted traversal resolves ties. FCFS runs a CPU burst to completion. */
        if (now < next->ready_at) {
            if (!csv) {
                printf("| IDLE %lld-%lld ", now, next->ready_at);
            }
            now = next->ready_at;
        }
        if (next->first_start < 0) {
            next->first_start = now;
        }
        next->waiting += now - next->ready_at;

        long long end = now + next->bursts[next->next_cpu++];
        if (!csv) {
            printf("| %s %lld-%lld ", next->pid, now, end);
        }
        now = end;

        if (next->next_cpu == next->burst_count) {
            next->completion = now;
            ++finished;
        } else {
            next->ready_at = now + next->bursts[next->next_cpu++];
        }
    }

    if (!csv) {
        puts("|");
        return;
    }

    puts("pid,arrival,completion,turnaround,waiting,response");
    for (size_t i = 0; i < count; ++i) {
        const Process *process = &processes[i];
        printf("%s,%lld,%lld,%lld,%lld,%lld\n", process->pid, process->arrival,
               process->completion, process->completion - process->arrival,
               process->waiting, process->first_start - process->arrival);
    }
}

int run_fcfs(const char *path, bool csv)
{
    FILE *input = fopen(path, "r");
    if (input == NULL) {
        fputs("Could not open workload file.\n", stderr);
        return 1;
    }

    Process *processes = NULL;
    size_t count = 0;
    bool valid = read_workload(input, &processes, &count);
    fclose(input);

    if (valid) {
        simulate(processes, count, csv);
    } else {
        fputs("Invalid or unreadable workload.\n", stderr);
    }
    for (size_t i = 0; i < count; ++i) {
        free(processes[i].pid);
        free(processes[i].bursts);
    }
    free(processes);
    return valid ? 0 : 1;
}
