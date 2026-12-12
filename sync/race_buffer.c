#define _POSIX_C_SOURCE 200809L
#include "sync.h"

#include <assert.h>
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>

typedef struct {
    pthread_mutex_t mutex;
    pthread_barrier_t first_read;
    uint64_t counter;
    volatile uint64_t unsafe_counter;
    unsigned operations;
    bool unsafe;
} Counter;

static void increment(void *shared, unsigned worker)
{
    (void)worker;
    Counter *counter = shared;
    if (counter->unsafe) {
        /* Deliberate demonstration: every worker reads before any first store. */
        uint64_t before = counter->unsafe_counter;
        int status = pthread_barrier_wait(&counter->first_read);
        if (status != PTHREAD_BARRIER_SERIAL_THREAD) {
            require_pthread(status);
        }
        counter->unsafe_counter = before + 1;
        for (unsigned i = 1; i < counter->operations; ++i) {
            counter->unsafe_counter = counter->unsafe_counter + 1;
        }
        return;
    }

    for (unsigned i = 0; i < counter->operations; ++i) {
        require_pthread(pthread_mutex_lock(&counter->mutex));
        ++counter->counter;
        require_pthread(pthread_mutex_unlock(&counter->mutex));
    }
}

int sync_race(unsigned threads, unsigned operations, bool unsafe)
{
    Counter counter = {
        .mutex = PTHREAD_MUTEX_INITIALIZER,
        .operations = operations,
        .unsafe = unsafe
    };
    if (unsafe) {
        require_pthread(pthread_barrier_init(&counter.first_read, NULL, threads));
    }
    double start = monotonic_seconds();
    run_workers(threads, increment, &counter);
    double elapsed = monotonic_seconds() - start;
    uint64_t expected = (uint64_t)threads * operations;
    uint64_t actual = unsafe ? counter.unsafe_counter : counter.counter;
    printf("Expected: %" PRIu64 "\nActual: %" PRIu64 "\nElapsed: %.6f s\n",
           expected, actual, elapsed);
    if (unsafe) {
        require_pthread(pthread_barrier_destroy(&counter.first_read));
    }
    require_pthread(pthread_mutex_destroy(&counter.mutex));
    return !unsafe && actual != expected;
}

typedef struct {
    pthread_mutex_t mutex;
    csem_t free_slots;
    csem_t items_ready;
    unsigned *queue;
    unsigned char *seen;
    unsigned capacity;
    unsigned head;
    unsigned tail;
    unsigned count;
    unsigned items;
    unsigned producers;
    unsigned consumers;
    unsigned taken;
    uint64_t checksum;
    bool duplicate;
    uint32_t seed;
    double start;
} Buffer;

static void produce(Buffer *buffer, unsigned actor, uint32_t seed)
{
    for (unsigned i = actor; i < buffer->items; i += buffer->producers) {
        unsigned item = i + 1;
        seeded_pause(&seed);
        csem_wait(&buffer->free_slots);
        require_pthread(pthread_mutex_lock(&buffer->mutex));
        assert(buffer->count < buffer->capacity);
        buffer->queue[buffer->tail] = item;
        buffer->tail = (buffer->tail + 1) % buffer->capacity;
        ++buffer->count;
        assert(buffer->count <= buffer->capacity);
        printf("[%.4f] P%u put item %u (count=%u/%u)\n", monotonic_seconds() - buffer->start,
               actor + 1, item, buffer->count, buffer->capacity);
        require_pthread(pthread_mutex_unlock(&buffer->mutex));
        csem_post(&buffer->items_ready);
    }
}

static void consume(Buffer *buffer, unsigned actor, uint32_t seed)
{
    for (unsigned i = actor; i < buffer->items; i += buffer->consumers) {
        seeded_pause(&seed);
        csem_wait(&buffer->items_ready);
        require_pthread(pthread_mutex_lock(&buffer->mutex));
        assert(buffer->count > 0 && buffer->count <= buffer->capacity);
        unsigned item = buffer->queue[buffer->head];
        buffer->head = (buffer->head + 1) % buffer->capacity;
        --buffer->count;
        assert(buffer->count <= buffer->capacity && item > 0 && item <= buffer->items);
        if (buffer->seen[item] != 0) {
            buffer->duplicate = true;
        }
        buffer->seen[item] = 1;
        ++buffer->taken;
        buffer->checksum += item;
        printf("[%.4f] C%u take item %u (count=%u/%u)\n", monotonic_seconds() - buffer->start,
               actor + 1, item, buffer->count, buffer->capacity);
        require_pthread(pthread_mutex_unlock(&buffer->mutex));
        csem_post(&buffer->free_slots);
    }
}

static void buffer_worker(void *shared, unsigned id)
{
    Buffer *buffer = shared;
    uint32_t seed = worker_seed(buffer->seed, id);
    if (id < buffer->producers) {
        produce(buffer, id, seed);
    } else {
        consume(buffer, id - buffer->producers, seed);
    }
}

int sync_pc(unsigned producers, unsigned consumers, unsigned capacity,
            unsigned items, uint32_t seed)
{
    Buffer buffer = {
        .mutex = PTHREAD_MUTEX_INITIALIZER,
        .queue = calloc(capacity, sizeof *buffer.queue),
        .seen = calloc((size_t)items + 1, sizeof *buffer.seen),
        .capacity = capacity, .items = items, .producers = producers,
        .consumers = consumers, .seed = seed
    };
    if (buffer.queue == NULL || buffer.seen == NULL) {
        free(buffer.queue);
        free(buffer.seen);
        require_pthread(pthread_mutex_destroy(&buffer.mutex));
        fputs("Could not allocate producer-consumer buffer.\n", stderr);
        return 1;
    }

    csem_init(&buffer.free_slots, capacity);
    csem_init(&buffer.items_ready, 0);
    buffer.start = monotonic_seconds();
    run_workers(producers + consumers, buffer_worker, &buffer);

    uint64_t expected = (uint64_t)items * (items + UINT64_C(1)) / 2;
    bool valid = !buffer.duplicate && buffer.taken == items && buffer.count == 0 &&
                 buffer.checksum == expected;
    for (unsigned item = 1; valid && item <= items; ++item) {
        valid = buffer.seen[item] == 1;
    }
    printf("Consumed: %u/%u\nChecksum: %" PRIu64 "/%" PRIu64 "\n%s\n",
           buffer.taken, items, buffer.checksum, expected,
           valid ? "VERIFIED" : "FAILED: item accounting");

    csem_destroy(&buffer.items_ready);
    csem_destroy(&buffer.free_slots);
    require_pthread(pthread_mutex_destroy(&buffer.mutex));
    free(buffer.seen);
    free(buffer.queue);
    return valid ? 0 : 1;
}
