#include "sync.h"

#include <assert.h>
#include <inttypes.h>
#include <stdio.h>

typedef struct {
    pthread_mutex_t mutex;
    pthread_cond_t changed;
    csem_t record_gate;
    unsigned readers;
    unsigned writers;
    unsigned operations;
    unsigned active_readers;
    unsigned waiting_writers;
    bool active_writer;
    uint64_t record;
    unsigned maximum_readers;
    double longest_writer_wait;
    double start;
    uint32_t seed;
} SharedRecord;

static void check_admission(const SharedRecord *state)
{
    assert(!state->active_writer || state->active_readers == 0);
    assert(state->active_readers <= state->readers);
    assert(state->waiting_writers <= state->writers);
}

static void log_event(const SharedRecord *state, char kind, unsigned id, const char *event)
{
    check_admission(state);
    printf("[%.4f] %c%u %s (readers=%u, writer=%u, waiting_writers=%u)\n",
           monotonic_seconds() - state->start, kind, id + 1, event,
           state->active_readers, (unsigned)state->active_writer, state->waiting_writers);
}

static uint64_t read_record(SharedRecord *state, unsigned id, uint32_t *seed)
{
    require_pthread(pthread_mutex_lock(&state->mutex));
    while (state->active_writer || state->waiting_writers > 0) {
        require_pthread(pthread_cond_wait(&state->changed, &state->mutex));
    }
    assert(state->waiting_writers == 0);
    if (state->active_readers == 0) {
        csem_wait(&state->record_gate);
    }
    ++state->active_readers;
    if (state->active_readers > state->maximum_readers) {
        state->maximum_readers = state->active_readers;
    }
    log_event(state, 'R', id, "begin read");
    require_pthread(pthread_mutex_unlock(&state->mutex));

    uint64_t value = state->record;
    seeded_pause(seed);

    require_pthread(pthread_mutex_lock(&state->mutex));
    assert(state->active_readers > 0 && !state->active_writer);
    --state->active_readers;
    log_event(state, 'R', id, "end read");
    if (state->active_readers == 0) {
        csem_post(&state->record_gate);
        require_pthread(pthread_cond_broadcast(&state->changed));
    }
    require_pthread(pthread_mutex_unlock(&state->mutex));
    return value;
}

static void write_record(SharedRecord *state, unsigned id, uint32_t *seed)
{
    double begin_wait = monotonic_seconds();
    require_pthread(pthread_mutex_lock(&state->mutex));
    ++state->waiting_writers;
    log_event(state, 'W', id, "wait");
    while (state->active_writer || state->active_readers > 0) {
        require_pthread(pthread_cond_wait(&state->changed, &state->mutex));
    }
    --state->waiting_writers;
    csem_wait(&state->record_gate);
    state->active_writer = true;
    double wait = monotonic_seconds() - begin_wait;
    if (wait > state->longest_writer_wait) {
        state->longest_writer_wait = wait;
    }
    log_event(state, 'W', id, "begin write");
    require_pthread(pthread_mutex_unlock(&state->mutex));

    ++state->record;
    seeded_pause(seed);

    require_pthread(pthread_mutex_lock(&state->mutex));
    assert(state->active_writer && state->active_readers == 0);
    state->active_writer = false;
    log_event(state, 'W', id, "end write");
    csem_post(&state->record_gate);
    require_pthread(pthread_cond_broadcast(&state->changed));
    require_pthread(pthread_mutex_unlock(&state->mutex));
}

static void access_record(void *shared, unsigned id)
{
    SharedRecord *state = shared;
    uint32_t seed = worker_seed(state->seed, id);
    uint64_t previous = 0;
    for (unsigned operation = 0; operation < state->operations; ++operation) {
        seeded_pause(&seed);
        if (id < state->readers) {
            uint64_t value = read_record(state, id, &seed);
            assert(value >= previous);
            previous = value;
        } else {
            write_record(state, id - state->readers, &seed);
        }
    }
}

int sync_rw(unsigned readers, unsigned writers, unsigned operations, uint32_t seed)
{
    SharedRecord state = {
        .mutex = PTHREAD_MUTEX_INITIALIZER, .changed = PTHREAD_COND_INITIALIZER,
        .readers = readers, .writers = writers, .operations = operations, .seed = seed
    };
    csem_init(&state.record_gate, 1);
    state.start = monotonic_seconds();
    run_workers(readers + writers, access_record, &state);

    uint64_t expected = (uint64_t)writers * operations;
    check_admission(&state);
    bool valid = state.record == expected && state.waiting_writers == 0 &&
                 state.active_readers == 0 && !state.active_writer;
    printf("Record: %" PRIu64 "/%" PRIu64 "\nMaximum simultaneous readers: %u\n"
           "Longest writer wait: %.6f s\n%s\n",
           state.record, expected, state.maximum_readers, state.longest_writer_wait,
           valid ? "VERIFIED" : "FAILED");
    csem_destroy(&state.record_gate);
    require_pthread(pthread_cond_destroy(&state.changed));
    require_pthread(pthread_mutex_destroy(&state.mutex));
    return valid ? 0 : 1;
}
