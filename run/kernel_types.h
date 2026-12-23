#ifndef MINIOS_KERNEL_TYPES_H
#define MINIOS_KERNEL_TYPES_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

#include "../mem/pool.h"

typedef enum { CPU, REQUEST, RELEASE } Instruction;
typedef enum { NEW, READY, RUNNING, BLOCKED, TERMINATED } KernelState;

typedef struct {
    Instruction type;
    long long duration;
    long long *amount;
} Step;

typedef struct Process {
    char *pid;
    long long arrival;
    uint64_t memory;
    long long *maximum;
    Step *steps;
    size_t step_count;

    KernelState state;
    size_t step;
    size_t row;
    long long remaining;
    long long admitted;
    long long completion;
    long long blocked_since;
    long long blocked_ticks;
    struct Process *next;
} Process;

typedef struct {
    uint64_t memory;
    int resources;
    long long *available;
    long long quantum;
    Process *processes;
    size_t count;
} KernelInput;

bool read_kernel_input(FILE *file, KernelInput *input);
void free_kernel_input(KernelInput *input);
bool simulate_kernel(KernelInput *input);

#endif
