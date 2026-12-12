#define _POSIX_C_SOURCE 200809L
#include "sync.h"

#include "../src/variant.h"

#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

void require_pthread(int status)
{
    if (status != 0) {
        fprintf(stderr, "Thread operation failed: %s\n", strerror(status));
        _Exit(1);
    }
}

void csem_init(csem_t *sem, unsigned count)
{
    require_pthread(pthread_mutex_init(&sem->mutex, NULL));
    require_pthread(pthread_cond_init(&sem->changed, NULL));
    sem->count = count;
}

void csem_destroy(csem_t *sem)
{
    require_pthread(pthread_cond_destroy(&sem->changed));
    require_pthread(pthread_mutex_destroy(&sem->mutex));
}

void csem_wait(csem_t *sem)
{
    require_pthread(pthread_mutex_lock(&sem->mutex));
    while (sem->count == 0) {
        require_pthread(pthread_cond_wait(&sem->changed, &sem->mutex));
    }
    --sem->count;
    require_pthread(pthread_mutex_unlock(&sem->mutex));
}

void csem_post(csem_t *sem)
{
    require_pthread(pthread_mutex_lock(&sem->mutex));
    ++sem->count;
    require_pthread(pthread_cond_signal(&sem->changed));
    require_pthread(pthread_mutex_unlock(&sem->mutex));
}

typedef struct {
    pthread_mutex_t mutex;
    pthread_cond_t changed;
    bool ready;
    bool cancelled;
    void (*work)(void *, unsigned);
    void *shared;
} Group;

typedef struct {
    Group *group;
    unsigned id;
} Worker;

static void *enter_worker(void *argument)
{
    Worker *worker = argument;
    Group *group = worker->group;
    require_pthread(pthread_mutex_lock(&group->mutex));
    while (!group->ready) {
        require_pthread(pthread_cond_wait(&group->changed, &group->mutex));
    }
    bool cancelled = group->cancelled;
    require_pthread(pthread_mutex_unlock(&group->mutex));
    if (!cancelled) {
        group->work(group->shared, worker->id);
    }
    return NULL;
}

void run_workers(unsigned count, void (*work)(void *, unsigned), void *shared)
{
    Group group = {
        .mutex = PTHREAD_MUTEX_INITIALIZER,
        .changed = PTHREAD_COND_INITIALIZER,
        .work = work,
        .shared = shared
    };
    Worker workers[MAX_SYNC_WORKERS];
    pthread_t threads[MAX_SYNC_WORKERS];
    unsigned started = 0;
    int failure = 0;
    while (started < count) {
        workers[started] = (Worker){ &group, started };
        failure = pthread_create(&threads[started], NULL, enter_worker, &workers[started]);
        if (failure != 0) {
            break;
        }
        ++started;
    }

    require_pthread(pthread_mutex_lock(&group.mutex));
    group.cancelled = failure != 0;
    group.ready = true;
    require_pthread(pthread_cond_broadcast(&group.changed));
    require_pthread(pthread_mutex_unlock(&group.mutex));

    for (unsigned i = 0; i < started; ++i) {
        require_pthread(pthread_join(threads[i], NULL));
    }
    require_pthread(pthread_cond_destroy(&group.changed));
    require_pthread(pthread_mutex_destroy(&group.mutex));
    require_pthread(failure);
}

double monotonic_seconds(void)
{
    struct timespec stamp;
    if (clock_gettime(CLOCK_MONOTONIC, &stamp) != 0) {
        require_pthread(errno);
    }
    return stamp.tv_sec + stamp.tv_nsec / 1000000000.0;
}

uint32_t worker_seed(uint32_t seed, unsigned id)
{
    return seed ^ ((uint32_t)(id + 1) * UINT32_C(2654435761));
}

void seeded_pause(uint32_t *seed)
{
    struct timespec delay = {.tv_nsec = (long)generator_next(seed, 161) * 1000};
    while (nanosleep(&delay, &delay) != 0 && errno == EINTR) {
    }
}

typedef enum { RACE, BUFFER, PHILO, READERS_WRITERS } Mode;
typedef enum { THREADS, OPERATIONS, PRODUCERS, CONSUMERS, CAPACITY, PHILOSOPHERS,
               MEALS, READERS, WRITERS, SEED, STRATEGY, UNSAFE, OPTION_COUNT } Option;

typedef struct {
    const char *name;
    unsigned required;
    unsigned allowed;
} Command;

#define BIT(option) (1u << (option))

static const Command commands[] = {
    [RACE] = {"race", BIT(THREADS) | BIT(OPERATIONS), BIT(UNSAFE)},
    [BUFFER] = {"pc", BIT(PRODUCERS) | BIT(CONSUMERS) | BIT(CAPACITY) | BIT(OPERATIONS), BIT(SEED)},
    [PHILO] = {"philo", BIT(PHILOSOPHERS) | BIT(MEALS) | BIT(STRATEGY), BIT(SEED)},
    [READERS_WRITERS] = {"rw", BIT(READERS) | BIT(WRITERS) | BIT(OPERATIONS), BIT(SEED)}
};

static const char *const flag_names[] = {
    [THREADS]="-t", [OPERATIONS]="-n", [PRODUCERS]="-p", [CONSUMERS]="-c",
    [CAPACITY]="-b", [PHILOSOPHERS]="-n", [MEALS]="-m", [READERS]="-r",
    [WRITERS]="-w", [SEED]="--seed", [STRATEGY]="--strategy", [UNSAFE]="--unsafe"
};

static bool read_value(Option option, const char *text, uint32_t *result)
{
    if (option == STRATEGY) {
        static const char *const strategies[] = {"naive", "ordered", "waiter"};
        for (unsigned i = 0; i < sizeof strategies / sizeof strategies[0]; ++i) {
            if (strcmp(text, strategies[i]) == 0) {
                *result = i;
                return true;
            }
        }
        return false;
    }

    if (*text == '\0' || text[strspn(text, "0123456789")] != '\0') {
        return false;
    }
    errno = 0;
    unsigned long value = strtoul(text, NULL, 10);
    unsigned long limit = option == SEED ? UINT32_MAX : INT_MAX;
    if (errno != 0 || value > limit || (value == 0 && option != SEED)) {
        return false;
    }
    *result = (uint32_t)value;
    return true;
}

static bool parse_options(const Command *command, int argc, char **argv, uint32_t *values)
{
    unsigned seen = 0;
    unsigned eligible = command->allowed | command->required;
    values[SEED] = 1;
    for (int i = 0; i < argc; ++i) {
        unsigned flag = 0;
        while (flag < OPTION_COUNT &&
               (!(eligible & BIT(flag)) || strcmp(argv[i], flag_names[flag]) != 0)) {
            ++flag;
        }
        if (flag == OPTION_COUNT || (seen & BIT(flag))) {
            return false;
        }
        seen |= BIT(flag);
        if (flag == UNSAFE) {
            values[UNSAFE] = 1;
        } else if (++i == argc || !read_value((Option)flag, argv[i], &values[flag])) {
            return false;
        }
    }
    return (seen & command->required) == command->required;
}

int run_sync(int argc, char **argv)
{
    if (argc > 0 && (strcmp(argv[0], "barber") == 0 || strcmp(argv[0], "smokers") == 0)) {
        puts("not implemented");
        return 1;
    }

    uint32_t value[OPTION_COUNT] = {0};
    unsigned mode = 0;
    while (mode < sizeof commands / sizeof commands[0] &&
           (argc == 0 || strcmp(argv[0], commands[mode].name) != 0)) {
        ++mode;
    }
    if (mode < sizeof commands / sizeof commands[0] &&
        parse_options(&commands[mode], argc - 1, argv + 1, value)) {
        switch ((Mode)mode) {
        case RACE:
            if (value[THREADS] <= MAX_SYNC_WORKERS) {
                return sync_race(value[THREADS], value[OPERATIONS], value[UNSAFE] != 0);
            }
            break;
        case BUFFER:
            if ((uint64_t)value[PRODUCERS] + value[CONSUMERS] <= MAX_SYNC_WORKERS) {
                return sync_pc(value[PRODUCERS], value[CONSUMERS], value[CAPACITY],
                               value[OPERATIONS], value[SEED]);
            }
            break;
        case PHILO:
            if (value[PHILOSOPHERS] >= 2 &&
                value[PHILOSOPHERS] + (value[STRATEGY] == PHILO_NAIVE) <= MAX_SYNC_WORKERS) {
                return sync_philo(value[PHILOSOPHERS], value[MEALS],
                                  (PhiloStrategy)value[STRATEGY], value[SEED]);
            }
            break;
        case READERS_WRITERS:
            if ((uint64_t)value[READERS] + value[WRITERS] <= MAX_SYNC_WORKERS) {
                return sync_rw(value[READERS], value[WRITERS], value[OPERATIONS], value[SEED]);
            }
            break;
        }
    }

    fputs("Invalid sync command or options; see the README for usage and thread limits.\n", stderr);
    return 1;
}
