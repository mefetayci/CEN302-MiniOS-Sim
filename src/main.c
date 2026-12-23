#include <errno.h>
#include <stdint.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "../deadlock/deadlock.h"
#include "../mem/memory.h"
#include "../run/kernel.h"
#include "../sched/scheduler.h"
#include "../sync/sync.h"
#include "variant.h"

static pthread_mutex_t deadline_mutex = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t deadline_changed = PTHREAD_COND_INITIALIZER;
static bool command_done;

static void *watch_command(void *argument)
{
    const struct timespec *deadline = argument;
    pthread_mutex_lock(&deadline_mutex);
    while (!command_done) {
        int status = pthread_cond_timedwait(&deadline_changed, &deadline_mutex, deadline);
        if (status != 0 && !command_done) {
            fputs(status == ETIMEDOUT ? "Simulation exceeded its time limit.\n"
                                      : "Could not monitor the simulation time limit.\n", stderr);
            _Exit(1);
        }
    }
    pthread_mutex_unlock(&deadline_mutex);
    return NULL;
}

static bool read_option_number(int argc, char **argv, int *index,
                               long long *value, long long minimum)
{
    if (++*index >= argc - 1 || *value != -1) {
        return false;
    }

    const char *text = argv[*index];
    char *end;
    errno = 0;
    long long number = strtoll(text, &end, 10);
    if (errno != 0 || end == text || *end != '\0' || number < minimum) {
        return false;
    }

    *value = number;
    return true;
}

static bool parse_scheduler(int argc, char **argv, ScheduleOptions *options)
{
    if (argc < 4 || strcmp(argv[1], "sched") != 0) {
        return false;
    }

    int first_option;
    if (strcmp(argv[2], "--compare") == 0) {
        options->compare = true;
        first_option = 3;
    } else if (argc >= 5 && strcmp(argv[2], "-a") == 0 &&
               find_policy(argv[3], &options->policy)) {
        first_option = 4;
    } else {
        return false;
    }

    long long quantum = -1;
    long long switch_cost = -1;
    long long aging = -1;
    long long seed = -1;
    for (int i = first_option; i < argc - 1; ++i) {
        const char *flag = argv[i];
        if (strcmp(flag, "-q") == 0) {
            if (!read_option_number(argc, argv, &i, &quantum, 1)) {
                return false;
            }
        } else if (options->compare) {
            return false;
        } else if (strcmp(flag, "-c") == 0) {
            if (!read_option_number(argc, argv, &i, &switch_cost, 0)) {
                return false;
            }
        } else if (strcmp(flag, "--aging") == 0) {
            if (!read_option_number(argc, argv, &i, &aging, 1)) {
                return false;
            }
        } else if (strcmp(flag, "--seed") == 0 && strcmp(argv[3], "hrrn") == 0) {
            if (!read_option_number(argc, argv, &i, &seed, 0) || seed > UINT32_MAX) {
                return false;
            }
        } else if (strcmp(flag, "--trace") == 0 && !options->trace) {
            options->trace = true;
        } else if (strcmp(flag, "--csv") == 0 && !options->csv) {
            options->csv = true;
        } else {
            return false;
        }
    }

    options->quantum = quantum < 0 ? 4 : quantum;
    options->switch_cost = switch_cost < 0 ? 0 : switch_cost;
    options->aging = aging < 0 ? 0 : aging;
    options->path = argv[argc - 1];
    return options->path[0] != '-';
}

static int run_command(int argc, char **argv)
{
    if (argc < 2) {
        fputs("Usage: ./minios {sched|sync|deadlock|variant|mem|run} ...\n", stderr);
        return 1;
    }
    if (strcmp(argv[1], "sync") == 0) {
        return run_sync(argc - 2, argv + 2);
    }
    if (strcmp(argv[1], "deadlock") == 0) {
        return run_deadlock(argc - 2, argv + 2);
    }
    if (strcmp(argv[1], "variant") == 0) {
        return run_variant(argc - 2, argv + 2);
    }
    if (strcmp(argv[1], "mem") == 0) {
        return run_memory(argc - 2, argv + 2);
    }
    if (strcmp(argv[1], "run") == 0) {
        return run_kernel(argc - 2, argv + 2);
    }
    if (strcmp(argv[1], "fs") == 0) {
        puts("not implemented");
        return 1;
    }
    if (strcmp(argv[1], "sched") != 0) {
        fputs("Usage: ./minios {sched|sync|deadlock|variant|mem|run} ...\n", stderr);
        return 1;
    }
    if (argc >= 4 && strcmp(argv[2], "-a") == 0 &&
        (strcmp(argv[3], "lottery") == 0 || strcmp(argv[3], "mlfq") == 0)) {
        puts("not implemented");
        return 1;
    }

    ScheduleOptions options = {0};
    if (!parse_scheduler(argc, argv, &options)) {
        fputs("Usage: ./minios sched {-a fcfs|sjf|srtf|prio|rr|hrrn [-q QUANTUM] [-c COST] "
              "[--aging N] [--trace] [--csv] | --compare [-q QUANTUM]} FILE\n", stderr);
        return 1;
    }
    return run_scheduler(&options);
}

int main(int argc, char **argv)
{
    struct timespec deadline;
    if (timespec_get(&deadline, TIME_UTC) != TIME_UTC) {
        fputs("Could not read the clock for the simulation time limit.\n", stderr);
        return 1;
    }
    /* Leave one second of margin under the project-wide 30-second limit. */
    deadline.tv_sec += 29;
    pthread_t watchdog;
    if (pthread_create(&watchdog, NULL, watch_command, &deadline) != 0) {
        fputs("Could not start the simulation time limit.\n", stderr);
        return 1;
    }

    int status = run_command(argc, argv);
    if (fflush(stdout) == EOF && status == 0) {
        fputs("Could not finish writing simulation output.\n", stderr);
        status = 1;
    }
    pthread_mutex_lock(&deadline_mutex);
    command_done = true;
    pthread_cond_signal(&deadline_changed);
    pthread_mutex_unlock(&deadline_mutex);
    pthread_join(watchdog, NULL);
    return status;
}
