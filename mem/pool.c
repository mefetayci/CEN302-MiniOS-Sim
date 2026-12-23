#include "pool.h"

#include <stdlib.h>
#include <string.h>

bool pool_init(MemoryPool *pool, uint64_t size, AllocationPolicy policy)
{
    pool->policy = policy;
    pool->head = malloc(sizeof *pool->head);
    if (pool->head == NULL) {
        return false;
    }
    *pool->head = (Block){.length = size};
    return true;
}

void pool_destroy(MemoryPool *pool)
{
    while (pool->head != NULL) {
        Block *head = pool->head;
        pool->head = head->next;
        free(head);
    }
}

bool pool_contains(const MemoryPool *pool, const char *owner)
{
    for (Block *block = pool->head; block != NULL; block = block->next) {
        if (block->owner != NULL && strcmp(block->owner, owner) == 0) {
            return true;
        }
    }
    return false;
}

static bool split_block(Block *block, uint64_t length)
{
    Block *right = malloc(sizeof *right);
    if (right == NULL) {
        return false;
    }
    *right = (Block){
        .start = block->start + length, .length = block->length - length, .next = block->next
    };
    block->length = length;
    block->next = right;
    return true;
}

static Block *find_hole(const MemoryPool *pool, uint64_t length)
{
    Block *choice = NULL;
    for (Block *block = pool->head; block != NULL; block = block->next) {
        if (block->owner != NULL || block->length < length) {
            continue;
        }
        if (pool->policy == FIRST_FIT) {
            return block;
        }
        if (choice == NULL || (pool->policy == WORST_FIT && block->length > choice->length) ||
            (pool->policy != WORST_FIT && block->length < choice->length)) {
            choice = block;
        }
    }
    return choice;
}

AllocationResult pool_allocate(MemoryPool *pool, const char *owner, uint64_t size, uint64_t *start)
{
    uint64_t length = size;
    if (pool->policy == BUDDY) {
        length = 1;
        while (length < size) {
            if (length > UINT64_MAX / 2) {
                return NO_SPACE;
            }
            length *= 2;
        }
    }
    Block *block = find_hole(pool, length);
    if (block == NULL) {
        return NO_SPACE;
    }
    while (block->length > length) {
        uint64_t split = pool->policy == BUDDY ? block->length / 2 : length;
        if (!split_block(block, split)) {
            return POOL_ERROR;
        }
    }
    block->owner = owner;
    block->requested = size;
    *start = block->start;
    return ALLOCATED;
}

static void merge_next(Block *left)
{
    Block *right = left->next;
    left->length += right->length;
    left->next = right->next;
    free(right);
}

static void merge_buddies(const MemoryPool *pool, Block *block)
{
    for (;;) {
        uint64_t address = block->start ^ block->length;
        Block *buddy = pool->head;
        while (buddy != NULL && buddy->start < address) {
            buddy = buddy->next;
        }
        if (buddy == NULL || buddy->start != address || buddy->owner != NULL ||
            buddy->length != block->length) {
            return;
        }
        if (buddy->start < block->start) {
            block = buddy;
        }
        merge_next(block);
    }
}

bool pool_free(MemoryPool *pool, const char *owner)
{
    Block *previous = NULL;
    Block *block = pool->head;
    while (block != NULL && (block->owner == NULL || strcmp(block->owner, owner) != 0)) {
        previous = block;
        block = block->next;
    }
    if (block == NULL) {
        return false;
    }

    block->owner = NULL;
    block->requested = 0;
    if (pool->policy == BUDDY) {
        merge_buddies(pool, block);
        return true;
    }
    if (block->next != NULL && block->next->owner == NULL) {
        merge_next(block);
    }
    if (previous != NULL && previous->owner == NULL) {
        merge_next(previous);
    }
    return true;
}
