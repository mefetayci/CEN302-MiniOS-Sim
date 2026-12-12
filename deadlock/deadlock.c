#include "deadlock.h"

#include <ctype.h>
#include <errno.h>
#include <limits.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    FILE *file;
    char token[64];
    bool invalid;
} Input;

typedef struct {
    int processes;
    int resources;
    long long *available;
    long long *allocation;
    long long *claims;
    long long *work;
    int *sequence;
    bool *finished;
    bool *removed;
} System;

typedef struct {
    int pid;
    long long *amount;
} Request;

static bool read_token(Input *input)
{
    int ch;
    do {
        ch = fgetc(input->file);
        if (ch == '#') {
            while ((ch = fgetc(input->file)) != '\n' && ch != EOF) {
            }
        }
    } while (ch != EOF && isspace(ch));

    if (ch == EOF) {
        input->invalid |= ferror(input->file) != 0;
        input->token[0] = '\0';
        return false;
    }

    size_t length = 0;
    do {
        if (ch == 0 || length == sizeof input->token - 1) {
            input->invalid = true;
            return false;
        }
        input->token[length++] = (char)ch;
        ch = fgetc(input->file);
    } while (ch != EOF && !isspace(ch));
    input->token[length] = '\0';
    return true;
}

static bool equals_label(const char *token, const char *label)
{
    while (*token != '\0' && *label != '\0' &&
           tolower((unsigned char)*token) == tolower((unsigned char)*label)) {
        ++token;
        ++label;
    }
    return *label == '\0' && (*token == '\0' || strcmp(token, ":") == 0);
}

static bool number(const char *token, long long *value)
{
    char *end;
    errno = 0;
    *value = strtoll(token, &end, 10);
    return end != token && *end == '\0' && errno == 0 && *value >= 0 && *value <= INT_MAX;
}

static bool read_vector(Input *input, long long *values, int count,
                        const char *label, int pid)
{
    if (!read_token(input)) {
        return false;
    }
    if (label != NULL && equals_label(input->token, label) && !read_token(input)) {
        return false;
    }
    if (pid >= 0 && (input->token[0] == 'T' || input->token[0] == 't')) {
        char expected[24];
        snprintf(expected, sizeof expected, "%d", pid);
        if (!equals_label(input->token + 1, expected) || !read_token(input)) {
            return false;
        }
    }

    for (int r = 0; r < count; ++r) {
        if ((r > 0 && !read_token(input)) || !number(input->token, &values[r])) {
            return false;
        }
    }
    return true;
}

static bool read_matrix(Input *input, const System *system, const char *label,
                        long long *values)
{
    for (int pid = 0; pid < system->processes; ++pid) {
        if (!read_vector(input, values + (size_t)pid * system->resources,
                         system->resources, pid == 0 ? label : NULL, pid)) {
            return false;
        }
    }
    return true;
}

static bool read_system(Input *input, System *system, bool bank)
{
    long long n, m;
    if (!read_token(input) || !number(input->token, &n) || n == 0 ||
        !read_token(input) || !number(input->token, &m) || m == 0 ||
        (size_t)n > SIZE_MAX / (size_t)m / sizeof(long long)) {
        return false;
    }

    system->processes = (int)n;
    system->resources = (int)m;
    size_t cells = (size_t)n * (size_t)m;
    system->available = malloc((size_t)m * sizeof *system->available);
    system->allocation = malloc(cells * sizeof *system->allocation);
    system->claims = malloc(cells * sizeof *system->claims);
    system->work = malloc((size_t)m * sizeof *system->work);
    system->sequence = malloc((size_t)n * sizeof *system->sequence);
    system->finished = malloc((size_t)n * sizeof *system->finished);
    system->removed = calloc((size_t)n, sizeof *system->removed);
    if (!system->available || !system->allocation || !system->claims ||
        !system->work || !system->sequence || !system->finished || !system->removed) {
        return false;
    }

    if (!read_vector(input, system->available, system->resources,
                     bank ? "Total" : "Available", -1)) {
        return false;
    }
    if (bank && !read_matrix(input, system, "Max", system->claims)) {
        return false;
    }
    if (!read_matrix(input, system, "Allocation", system->allocation)) {
        return false;
    }
    if (!bank) {
        return read_matrix(input, system, "Request", system->claims);
    }

    for (size_t i = 0; i < cells; ++i) {
        int r = (int)(i % (size_t)m);
        long long allocated = system->allocation[i];
        if (allocated > system->claims[i] || allocated > system->available[r]) {
            return false;
        }
        system->available[r] -= allocated;
        system->claims[i] -= allocated;
    }
    return true;
}

static void destroy_system(System *system)
{
    free(system->available);
    free(system->allocation);
    free(system->claims);
    free(system->work);
    free(system->sequence);
    free(system->finished);
    free(system->removed);
}

static bool read_requests(Input *input, const System *system,
                          Request **requests, size_t *count)
{
    size_t capacity = 0;
    while (read_token(input)) {
        long long pid;
        if (!equals_label(input->token, "REQ") || !read_token(input) ||
            toupper((unsigned char)input->token[0]) != 'T' ||
            !number(input->token + 1, &pid) || pid >= system->processes) {
            return false;
        }
        if (*count == capacity) {
            size_t next = capacity == 0 ? 8 : capacity * 2;
            if (next < capacity || next > (size_t)-1 / sizeof **requests) {
                return false;
            }
            Request *entries = realloc(*requests, next * sizeof **requests);
            if (entries == NULL) {
                return false;
            }
            *requests = entries;
            capacity = next;
        }
        Request *request = &(*requests)[(*count)++];
        request->pid = (int)pid;
        request->amount = malloc((size_t)system->resources * sizeof *request->amount);
        if (request->amount == NULL ||
            !read_vector(input, request->amount, system->resources, NULL, -1)) {
            return false;
        }
    }
    return !input->invalid;
}

static long long held(const System *system, int pid)
{
    long long total = 0;
    for (int r = 0; r < system->resources; ++r) {
        total += system->allocation[(size_t)pid * system->resources + r];
    }
    return total;
}

static bool fits(const long long *claim, const long long *work, int count)
{
    for (int r = 0; r < count; ++r) {
        if (claim[r] > work[r]) {
            return false;
        }
    }
    return true;
}

static int finish_possible(System *system, bool detect)
{
    int m = system->resources;
    memcpy(system->work, system->available, (size_t)m * sizeof *system->work);
    for (int pid = 0; pid < system->processes; ++pid) {
        system->finished[pid] = system->removed[pid] || (detect && held(system, pid) == 0);
    }

    int count = 0;
    for (;;) {
        int next = 0;
        while (next < system->processes &&
               (system->finished[next] ||
                !fits(system->claims + (size_t)next * m, system->work, m))) {
            ++next;
        }
        if (next == system->processes) {
            return count;
        }
        system->sequence[count++] = next;
        system->finished[next] = true;
        for (int r = 0; r < m; ++r) {
            system->work[r] += system->allocation[(size_t)next * m + r];
        }
    }
}

static void print_vector(const long long *values, int count)
{
    for (int i = 0; i < count; ++i) {
        printf(" %lld", values[i]);
    }
    putchar('\n');
}

static void apply_request(System *system, const Request *request, int sign)
{
    size_t row = (size_t)request->pid * system->resources;
    for (int r = 0; r < system->resources; ++r) {
        long long amount = sign * request->amount[r];
        system->available[r] -= amount;
        system->allocation[row + r] += amount;
        system->claims[row + r] -= amount;
    }
}

static void run_banker(System *system, const Request *requests, size_t count)
{
    int m = system->resources;
    fputs("Available:", stdout);
    print_vector(system->available, m);
    puts("Need:");
    for (int pid = 0; pid < system->processes; ++pid) {
        printf("T%d:", pid);
        print_vector(system->claims + (size_t)pid * m, m);
    }

    if (finish_possible(system, false) == system->processes) {
        fputs("Safe sequence:", stdout);
        for (int i = 0; i < system->processes; ++i) {
            printf(" T%d", system->sequence[i]);
        }
        putchar('\n');
    } else {
        puts("UNSAFE");
    }

    for (size_t i = 0; i < count; ++i) {
        const Request *request = &requests[i];
        printf("REQ T%d", request->pid);
        for (int r = 0; r < m; ++r) {
            printf(" %lld", request->amount[r]);
        }
        fputs(": ", stdout);
        if (!fits(request->amount, system->claims + (size_t)request->pid * m, m)) {
            puts("DENIED: exceeds need");
        } else if (!fits(request->amount, system->available, m)) {
            puts("WAIT: resources not available");
        } else {
            apply_request(system, request, 1);
            if (finish_possible(system, false) == system->processes) {
                puts("GRANTED");
            } else {
                apply_request(system, request, -1);
                puts("DENIED: unsafe state");
            }
        }
    }
}

static void run_detection(System *system)
{
    for (;;) {
        finish_possible(system, true);
        int victim = -1;
        long long minimum = LLONG_MAX;
        for (int pid = 0; pid < system->processes; ++pid) {
            if (!system->finished[pid]) {
                printf(victim < 0 ? "DEADLOCK: T%d" : " T%d", pid);
                long long total = held(system, pid);
                if (total <= minimum) {
                    minimum = total;
                    victim = pid;
                }
            }
        }
        if (victim < 0) {
            puts("NO DEADLOCK");
            return;
        }

        int m = system->resources;
        printf("\nTerminate T%d; release:", victim);
        long long *allocation = system->allocation + (size_t)victim * m;
        print_vector(allocation, m);
        for (int r = 0; r < m; ++r) {
            system->available[r] += allocation[r];
            allocation[r] = 0;
        }
        system->removed[victim] = true;
    }
}

int run_deadlock(int argc, char **argv)
{
    if (argc != 2 || (strcmp(argv[0], "bank") != 0 && strcmp(argv[0], "detect") != 0)) {
        fputs("Usage: ./minios deadlock {bank|detect} FILE\n", stderr);
        return 1;
    }

    FILE *file = fopen(argv[1], "r");
    Input input = {.file = file};
    System system = {0};
    Request *requests = NULL;
    size_t count = 0;
    bool bank = strcmp(argv[0], "bank") == 0;
    bool valid = file != NULL && read_system(&input, &system, bank);
    if (valid) {
        valid = bank ? read_requests(&input, &system, &requests, &count)
                     : !read_token(&input) && !input.invalid;
    }
    if (file != NULL) {
        fclose(file);
    }

    if (!valid) {
        fputs("Invalid or unreadable resource file.\n", stderr);
    } else if (bank) {
        run_banker(&system, requests, count);
    } else {
        run_detection(&system);
    }

    for (size_t i = 0; i < count; ++i) {
        free(requests[i].amount);
    }
    free(requests);
    destroy_system(&system);
    return valid ? 0 : 1;
}
