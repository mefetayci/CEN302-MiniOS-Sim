#define _POSIX_C_SOURCE 200809L
#include "sync.h"

#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <time.h>

typedef struct {
    pthread_mutex_t mutex;
    pthread_cond_t changed;
    csem_t seats;
    unsigned count;
    unsigned meals;
    unsigned first_left;
    uint64_t completed;
    int owner[MAX_SYNC_WORKERS];
    int waiting_for[MAX_SYNC_WORKERS];
    unsigned eaten[MAX_SYNC_WORKERS];
    double longest_wait[MAX_SYNC_WORKERS];
    double last_progress;
    bool stopped;
    PhiloStrategy strategy;
    uint32_t seed;
} Table;

static bool take_fork(Table *table, unsigned id, unsigned fork)
{
    require_pthread(pthread_mutex_lock(&table->mutex));
    table->waiting_for[id] = (int)fork;
    while (!table->stopped && table->owner[fork] != -1) {
        require_pthread(pthread_cond_wait(&table->changed, &table->mutex));
    }
    bool acquired = !table->stopped;
    if (acquired) {
        table->owner[fork] = (int)id;
        table->waiting_for[id] = -1;
    }
    require_pthread(pthread_mutex_unlock(&table->mutex));
    return acquired;
}

static void release_fork(Table *table, unsigned id, unsigned fork)
{
    require_pthread(pthread_mutex_lock(&table->mutex));
    assert(table->owner[fork] == (int)id);
    table->owner[fork] = -1;
    require_pthread(pthread_cond_broadcast(&table->changed));
    require_pthread(pthread_mutex_unlock(&table->mutex));
}

static void wait_for_all_left_forks(Table *table)
{
    require_pthread(pthread_mutex_lock(&table->mutex));
    ++table->first_left;
    require_pthread(pthread_cond_broadcast(&table->changed));
    while (!table->stopped && table->first_left < table->count) {
        require_pthread(pthread_cond_wait(&table->changed, &table->mutex));
    }
    require_pthread(pthread_mutex_unlock(&table->mutex));
}

static void watch_table(Table *table)
{
    uint64_t total = (uint64_t)table->count * table->meals;
    for (;;) {
        struct timespec delay = {.tv_nsec = 10000000};
        while (nanosleep(&delay, &delay) != 0 && errno == EINTR) {
        }

        require_pthread(pthread_mutex_lock(&table->mutex));
        if (table->completed == total) {
            require_pthread(pthread_mutex_unlock(&table->mutex));
            return;
        }
        if (monotonic_seconds() - table->last_progress >= 2.0) {
            table->stopped = true;
            puts("DEADLOCK suspected");
            for (unsigned id = 0; id < table->count; ++id) {
                printf("P%u holds", id);
                bool holds = false;
                for (unsigned fork = 0; fork < table->count; ++fork) {
                    if (table->owner[fork] == (int)id) {
                        printf(" F%u", fork);
                        holds = true;
                    }
                }
                fputs(holds ? "; waits for " : " none; waits for ", stdout);
                if (table->waiting_for[id] >= 0) {
                    printf("F%d\n", table->waiting_for[id]);
                } else {
                    puts("none");
                }
            }
            require_pthread(pthread_cond_broadcast(&table->changed));
            require_pthread(pthread_mutex_unlock(&table->mutex));
            return;
        }
        require_pthread(pthread_mutex_unlock(&table->mutex));
    }
}

static void dine(void *shared, unsigned id)
{
    Table *table = shared;
    if (id == table->count) {
        watch_table(table);
        return;
    }

    unsigned left = id;
    unsigned right = (id + 1) % table->count;
    if (table->strategy == PHILO_ORDERED && left > right) {
        unsigned swap = left;
        left = right;
        right = swap;
    }

    uint32_t seed = worker_seed(table->seed, id);
    for (unsigned meal = 0; meal < table->meals; ++meal) {
        seeded_pause(&seed);
        double start = monotonic_seconds();
        if (table->strategy == PHILO_WAITER) {
            csem_wait(&table->seats);
        }

        bool first = take_fork(table, id, left);
        bool second = false;
        if (first) {
            if (table->strategy == PHILO_NAIVE && meal == 0) {
                wait_for_all_left_forks(table);
            }
            second = take_fork(table, id, right);
        }

        if (second) {
            double wait = monotonic_seconds() - start;
            if (wait > table->longest_wait[id]) {
                table->longest_wait[id] = wait;
            }
            seeded_pause(&seed);
            ++table->eaten[id];

            require_pthread(pthread_mutex_lock(&table->mutex));
            ++table->completed;
            table->last_progress = monotonic_seconds();
            require_pthread(pthread_mutex_unlock(&table->mutex));
            release_fork(table, id, right);
        }
        if (first) {
            release_fork(table, id, left);
        }
        if (table->strategy == PHILO_WAITER) {
            csem_post(&table->seats);
        }
        if (!second) {
            return;
        }
    }
}

int sync_philo(unsigned philosophers, unsigned meals, PhiloStrategy strategy, uint32_t seed)
{
    Table table = {
        .mutex = PTHREAD_MUTEX_INITIALIZER, .changed = PTHREAD_COND_INITIALIZER,
        .count = philosophers, .meals = meals, .strategy = strategy, .seed = seed
    };
    for (unsigned fork = 0; fork < philosophers; ++fork) {
        table.owner[fork] = -1;
        table.waiting_for[fork] = -1;
    }
    csem_init(&table.seats, philosophers - 1);
    table.last_progress = monotonic_seconds();
    run_workers(philosophers + (strategy == PHILO_NAIVE), dine, &table);
    csem_destroy(&table.seats);
    require_pthread(pthread_cond_destroy(&table.changed));
    require_pthread(pthread_mutex_destroy(&table.mutex));

    if (table.stopped) {
        return 2;
    }

    double longest = 0;
    bool valid = true;
    for (unsigned id = 0; id < philosophers; ++id) {
        printf("P%u meals: %u/%u; longest wait: %.6f s\n",
               id, table.eaten[id], meals, table.longest_wait[id]);
        if (table.longest_wait[id] > longest) {
            longest = table.longest_wait[id];
        }
        valid &= table.eaten[id] == meals;
    }
    printf("Longest waiting time: %.6f s\n%s\n", longest, valid ? "VERIFIED" : "FAILED");
    return valid ? 0 : 1;
}
