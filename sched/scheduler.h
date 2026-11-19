#ifndef MINIOS_SCHEDULER_H
#define MINIOS_SCHEDULER_H

#include <stdbool.h>
#include <stddef.h>

typedef struct {
    size_t policy;
    long long quantum;
    long long switch_cost;
    long long aging;
    bool trace;
    bool csv;
    bool compare;
    const char *path;
} ScheduleOptions;

bool find_policy(const char *name, size_t *index);
int run_scheduler(const ScheduleOptions *options);

#endif
