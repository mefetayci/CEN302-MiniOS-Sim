#ifndef MINIOS_SYNC_H
#define MINIOS_SYNC_H

#include <stdbool.h>
#include <stdint.h>
#include <pthread.h>

enum { MAX_SYNC_WORKERS = 62 };

typedef struct {
    pthread_mutex_t mutex;
    pthread_cond_t changed;
    unsigned count;
} csem_t;

typedef enum { PHILO_NAIVE, PHILO_ORDERED, PHILO_WAITER } PhiloStrategy;

void csem_init(csem_t *sem, unsigned count);
void csem_destroy(csem_t *sem);
void csem_wait(csem_t *sem);
void csem_post(csem_t *sem);
void require_pthread(int status);
void run_workers(unsigned count, void (*work)(void *, unsigned), void *shared);
double monotonic_seconds(void);
uint32_t worker_seed(uint32_t seed, unsigned id);
void seeded_pause(uint32_t *seed);

int sync_race(unsigned threads, unsigned operations, bool unsafe);
int sync_pc(unsigned producers, unsigned consumers, unsigned capacity,
            unsigned items, uint32_t seed);
int sync_philo(unsigned philosophers, unsigned meals, PhiloStrategy strategy, uint32_t seed);
int sync_rw(unsigned readers, unsigned writers, unsigned operations, uint32_t seed);
int run_sync(int argc, char **argv);

#endif
