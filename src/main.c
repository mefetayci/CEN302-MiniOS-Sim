#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../sched/scheduler.h"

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

int main(int argc, char **argv)
{
    ScheduleOptions options = {0};
    if (!parse_scheduler(argc, argv, &options)) {
        fputs("Usage: ./minios sched {-a fcfs|sjf|srtf|prio|rr [-q QUANTUM] [-c COST] "
              "[--aging N] [--trace] [--csv] | --compare [-q QUANTUM]} FILE\n", stderr);
        return 1;
    }

    return run_scheduler(&options);
}
