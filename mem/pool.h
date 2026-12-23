#ifndef MINIOS_POOL_H
#define MINIOS_POOL_H

#include <stdbool.h>
#include <stdint.h>

typedef enum { FIRST_FIT, BEST_FIT, WORST_FIT, BUDDY } AllocationPolicy;
typedef enum { ALLOCATED, NO_SPACE, POOL_ERROR } AllocationResult;

typedef struct Block {
    uint64_t start;
    uint64_t length;
    uint64_t requested;
    const char *owner;
    struct Block *next;
} Block;

typedef struct {
    Block *head;
    AllocationPolicy policy;
} MemoryPool;

bool pool_init(MemoryPool *pool, uint64_t size, AllocationPolicy policy);
void pool_destroy(MemoryPool *pool);
bool pool_contains(const MemoryPool *pool, const char *owner);
AllocationResult pool_allocate(MemoryPool *pool, const char *owner, uint64_t size, uint64_t *start);
bool pool_free(MemoryPool *pool, const char *owner);

#endif
