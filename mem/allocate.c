#define _POSIX_C_SOURCE 200809L

#include "memory.h"
#include "pool.h"
#include "../common/input.h"

#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    bool allocate;
    char *pid;
    uint64_t size;
} Request;

static bool read_requests(FILE *input, Request **requests, size_t *count)
{
    Fields fields = {0};
    size_t capacity = 0;
    int status;
    while ((status = read_fields(input, &fields)) > 0) {
        bool allocate = strcmp(fields.words[0], "A") == 0;
        bool release = strcmp(fields.words[0], "F") == 0;
        uint64_t size = 0;
        if ((!allocate && !release) || fields.count != (allocate ? 3u : 2u) ||
            (allocate && !read_uint(fields.words[2], 1, UINT64_MAX, &size)) ||
            strpbrk(fields.words[1], "[]") != NULL || strcmp(fields.words[1], "FREE") == 0) {
            status = -1;
            break;
        }
        Request *expanded = reserve_array(*requests, &capacity, sizeof **requests, *count + 1);
        if (expanded == NULL) {
            status = -1;
            break;
        }
        *requests = expanded;
        char *pid = strdup(fields.words[1]);
        if (pid == NULL) {
            status = -1;
            break;
        }
        (*requests)[(*count)++] = (Request){allocate, pid, size};
    }
    destroy_fields(&fields);
    return status == 0 && *count != 0;
}

static void print_map(const MemoryPool *pool)
{
    for (const Block *block = pool->head; block != NULL; block = block->next) {
        printf("[%" PRIu64 "-%" PRIu64 " %s]", block->start, block->start + block->length - 1,
               block->owner == NULL ? "FREE" : block->owner);
    }
    putchar('\n');
}

static void print_summary(const MemoryPool *pool, size_t failures)
{
    uint64_t free_size = 0;
    uint64_t largest = 0;
    uint64_t internal = 0;
    size_t holes = 0;
    for (const Block *block = pool->head; block != NULL; block = block->next) {
        if (block->owner == NULL) {
            ++holes;
            free_size += block->length;
            if (block->length > largest) {
                largest = block->length;
            }
        } else {
            internal += block->length - block->requested;
        }
    }
    double fragmentation = free_size == 0 ? 0.0 : (double)(free_size - largest) / (double)free_size;
    printf("Failed requests: %zu\nTotal free: %" PRIu64 " KB\nLargest hole: %" PRIu64
           " KB\nHoles: %zu\nExternal fragmentation: %.4f\n",
           failures, free_size, largest, holes, fragmentation);
    if (pool->policy == BUDDY) {
        printf("Internal fragmentation: %" PRIu64 " KB\n", internal);
    }
}

static bool simulate(MemoryPool *pool, const Request *requests, size_t count)
{
    size_t failures = 0;
    for (size_t i = 0; i < count; ++i) {
        const Request *request = &requests[i];
        if (request->allocate) {
            uint64_t start;
            AllocationResult result = pool_contains(pool, request->pid) ? NO_SPACE :
                                      pool_allocate(pool, request->pid, request->size, &start);
            if (result == POOL_ERROR) {
                return false;
            }
            if (result == NO_SPACE) {
                ++failures;
                printf("FAIL A %s %" PRIu64 "\n", request->pid, request->size);
            }
        } else if (!pool_free(pool, request->pid)) {
            ++failures;
            printf("FAIL F %s\n", request->pid);
        }
        print_map(pool);
    }
    print_summary(pool, failures);
    return true;
}

int run_memory(int argc, char **argv)
{
    if (argc > 0 && strcmp(argv[0], "page") == 0) {
        return run_paging(argc - 1, argv + 1);
    }
    const char *name = NULL;
    uint64_t size = 0;
    if (argc == 6 && strcmp(argv[0], "alloc") == 0 && argv[5][0] != '-') {
        for (int i = 1; i < 5; i += 2) {
            if (strcmp(argv[i], "-a") == 0 && name == NULL) {
                name = argv[i + 1];
            } else if (strcmp(argv[i], "-m") != 0 || size != 0 ||
                       !read_uint(argv[i + 1], 1, UINT64_MAX, &size)) {
                size = 0;
                break;
            }
        }
    }

    const char *const names[] = {"first", "best", "worst", "buddy"};
    size_t policy = 0;
    if (name != NULL && size != 0) {
        if (strcmp(name, "next") == 0) {
            puts("not implemented");
            return 1;
        }
        while (policy < sizeof names / sizeof names[0] && strcmp(name, names[policy]) != 0) {
            ++policy;
        }
    }
    if (name == NULL || size == 0 || policy == sizeof names / sizeof names[0] ||
        (policy == BUDDY && (size & (size - 1)) != 0)) {
        fputs("Usage: ./minios mem alloc -a first|best|worst|buddy -m SIZE_KB FILE (buddy needs a power of two).\n", stderr);
        return 1;
    }

    FILE *input = fopen(argv[5], "r");
    if (input == NULL) {
        fputs("Could not open allocation input.\n", stderr);
        return 1;
    }
    Request *requests = NULL;
    size_t count = 0;
    bool valid = read_requests(input, &requests, &count);
    fclose(input);
    MemoryPool pool = {0};
    bool success = valid && pool_init(&pool, size, (AllocationPolicy)policy) && simulate(&pool, requests, count);
    pool_destroy(&pool);
    for (size_t i = 0; i < count; ++i) {
        free(requests[i].pid);
    }
    free(requests);
    if (!success) {
        fputs(valid ? "Could not complete memory allocation.\n" : "Invalid or unreadable allocation input.\n", stderr);
    }
    return success ? 0 : 1;
}
