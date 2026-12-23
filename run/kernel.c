#include "kernel.h"
#include "kernel_types.h"
#include "../common/input.h"
#include "../deadlock/banker.h"

#include <inttypes.h>
#include <limits.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    Process *head;
    Process *tail;
} Queue;

typedef struct {
    const Process *process;
    long long start;
    long long end;
} Slice;

typedef struct {
    KernelInput *input;
    MemoryPool pool;
    Queue waiting_memory;
    Queue ready;
    Queue blocked;
    Process **arrivals;
    size_t next_arrival;
    Process *running;
    long long now;
    long long slice_left;
    size_t terminated;

    long long *need;
    long long *allocation;
    long long *work;
    bool *finished;
    Slice *gantt;
    size_t gantt_size;
    size_t gantt_capacity;
} Kernel;

typedef enum { GRANTED, UNAVAILABLE, UNSAFE, EXCEEDS_MAX } RequestResult;

static void push(Queue *queue, Process *process)
{
    process->next = NULL;
    if (queue->tail == NULL) {
        queue->head = process;
    } else {
        queue->tail->next = process;
    }
    queue->tail = process;
}

static Process *pop(Queue *queue)
{
    Process *process = queue->head;
    if (process != NULL) {
        queue->head = process->next;
        if (queue->head == NULL) {
            queue->tail = NULL;
        }
        process->next = NULL;
    }
    return process;
}

static void ready(Kernel *kernel, Process *process)
{
    process->state = READY;
    push(&kernel->ready, process);
}

static int by_arrival(const void *left, const void *right)
{
    const Process *a = *(Process *const *)left;
    const Process *b = *(Process *const *)right;
    if (a->arrival != b->arrival) {
        return a->arrival < b->arrival ? -1 : 1;
    }
    return strcmp(a->pid, b->pid);
}

static bool initialize(Kernel *kernel, KernelInput *input)
{
    kernel->input = input;
    if (input->count > SIZE_MAX / (size_t)input->resources / sizeof(long long) ||
        input->count > SIZE_MAX / sizeof *kernel->arrivals ||
        !pool_init(&kernel->pool, input->memory, FIRST_FIT)) {
        return false;
    }
    size_t cells = input->count * (size_t)input->resources;
    kernel->need = malloc(cells * sizeof *kernel->need);
    kernel->allocation = calloc(cells, sizeof *kernel->allocation);
    kernel->work = malloc((size_t)input->resources * sizeof *kernel->work);
    kernel->finished = malloc(input->count * sizeof *kernel->finished);
    kernel->arrivals = malloc(input->count * sizeof *kernel->arrivals);
    if (kernel->need == NULL || kernel->allocation == NULL || kernel->work == NULL ||
        kernel->finished == NULL || kernel->arrivals == NULL) {
        return false;
    }
    for (size_t i = 0; i < input->count; ++i) {
        Process *process = &input->processes[i];
        kernel->arrivals[i] = process;
        memcpy(kernel->need + i * (size_t)input->resources, process->maximum,
               (size_t)input->resources * sizeof *kernel->need);
        process->remaining = process->steps[0].duration;
    }
    qsort(kernel->arrivals, input->count, sizeof *kernel->arrivals, by_arrival);
    return true;
}

static void destroy(Kernel *kernel)
{
    pool_destroy(&kernel->pool);
    free(kernel->need);
    free(kernel->allocation);
    free(kernel->work);
    free(kernel->finished);
    free(kernel->arrivals);
    free(kernel->gantt);
}

static void show_resource_event(const Kernel *kernel, const Process *process, const Step *step,
                                const char *status)
{
    printf("t=%lld %s %s", kernel->now, process->pid, step->type == REQUEST ? "REQ" : "REL");
    for (int r = 0; r < kernel->input->resources; ++r) {
        printf(" %lld", step->amount[r]);
    }
    if (status != NULL) {
        printf(" %s", status);
    }
    putchar('\n');
}

static void change_allocation(Kernel *kernel, const Process *process, const long long *amount, int sign)
{
    int resources = kernel->input->resources;
    size_t row = process->row * (size_t)resources;
    for (int r = 0; r < resources; ++r) {
        long long delta = sign * amount[r];
        kernel->input->available[r] -= delta;
        kernel->allocation[row + (size_t)r] += delta;
        kernel->need[row + (size_t)r] -= delta;
    }
}

static RequestResult try_request(Kernel *kernel, const Process *process, const Step *step)
{
    KernelInput *input = kernel->input;
    int resources = input->resources;
    if (!resources_fit(step->amount, kernel->need + process->row * (size_t)resources, resources)) {
        return EXCEEDS_MAX;
    }
    if (!resources_fit(step->amount, input->available, resources)) {
        return UNAVAILABLE;
    }

    change_allocation(kernel, process, step->amount, 1);
    memcpy(kernel->work, input->available, (size_t)resources * sizeof *kernel->work);
    int admitted = 0;
    for (size_t i = 0; i < input->count; ++i) {
        KernelState state = input->processes[i].state;
        kernel->finished[i] = state == NEW || state == TERMINATED;
        admitted += !kernel->finished[i];
    }
    if (finish_sequence((int)input->count, resources, kernel->need, kernel->allocation,
                        kernel->work, kernel->finished, NULL) != admitted) {
        change_allocation(kernel, process, step->amount, -1);
        return UNSAFE;
    }
    return GRANTED;
}

static void load_cpu(Process *process)
{
    process->remaining = process->steps[process->step].duration;
}

static void terminate(Kernel *kernel, Process *process)
{
    int resources = kernel->input->resources;
    long long *allocation = kernel->allocation + process->row * (size_t)resources;
    for (int r = 0; r < resources; ++r) {
        kernel->input->available[r] += allocation[r];
        allocation[r] = 0;
    }
    pool_free(&kernel->pool, process->pid);
    process->state = TERMINATED;
    process->completion = kernel->now;
    kernel->running = NULL;
    ++kernel->terminated;
    printf("t=%lld %s TERMINATED\n", kernel->now, process->pid);
}

static bool finish_cpu(Kernel *kernel)
{
    Process *process = kernel->running;
    if (++process->step == process->step_count) {
        terminate(kernel, process);
        return true;
    }

    const Step *step = &process->steps[process->step];
    if (step->type == CPU) {
        load_cpu(process);
        return false;
    }
    if (step->type == RELEASE) {
        int resources = kernel->input->resources;
        const long long *held = kernel->allocation + process->row * (size_t)resources;
        if (!resources_fit(step->amount, held, resources)) {
            show_resource_event(kernel, process, step, "ERROR (exceeds allocation)");
            terminate(kernel, process);
            return true;
        }
        change_allocation(kernel, process, step->amount, -1);
        show_resource_event(kernel, process, step, NULL);
        ++process->step;
        load_cpu(process);
        return true;
    }

    RequestResult result = try_request(kernel, process, step);
    if (result == GRANTED) {
        show_resource_event(kernel, process, step, "GRANTED");
        ++process->step;
        load_cpu(process);
    } else if (result == EXCEEDS_MAX) {
        show_resource_event(kernel, process, step, "ERROR (exceeds max)");
        terminate(kernel, process);
        return true;
    } else {
        show_resource_event(kernel, process, step, result == UNSAFE ? "BLOCKED (unsafe)" : "BLOCKED (not available)");
        process->state = BLOCKED;
        process->blocked_since = kernel->now;
        kernel->running = NULL;
        push(&kernel->blocked, process);
    }
    return false;
}

static void retry_blocked(Kernel *kernel)
{
    Queue retry = kernel->blocked;
    kernel->blocked = (Queue){0};
    Process *process;
    while ((process = pop(&retry)) != NULL) {
        const Step *request = &process->steps[process->step];
        if (try_request(kernel, process, request) == GRANTED) {
            show_resource_event(kernel, process, request, "GRANTED");
            process->blocked_ticks += kernel->now - process->blocked_since;
            ++process->step;
            load_cpu(process);
            ready(kernel, process);
        } else {
            push(&kernel->blocked, process);
        }
    }
}

static bool admit(Kernel *kernel)
{
    while (kernel->next_arrival < kernel->input->count &&
           kernel->arrivals[kernel->next_arrival]->arrival == kernel->now) {
        push(&kernel->waiting_memory, kernel->arrivals[kernel->next_arrival++]);
    }
    while (kernel->waiting_memory.head != NULL) {
        Process *process = kernel->waiting_memory.head;
        uint64_t start;
        AllocationResult result = pool_allocate(&kernel->pool, process->pid, process->memory, &start);
        if (result != ALLOCATED) {
            return result == NO_SPACE;
        }
        pop(&kernel->waiting_memory);
        process->admitted = kernel->now;
        printf("t=%lld %s ADMITTED [%" PRIu64 "-%" PRIu64 "]\n",
               kernel->now, process->pid, start, start + process->memory - 1);
        ready(kernel, process);
    }
    return true;
}

static bool advance(Kernel *kernel)
{
    bool has_arrival = kernel->next_arrival < kernel->input->count;
    if (kernel->running == NULL && !has_arrival) {
        return false;
    }
    long long end = LLONG_MAX;
    if (kernel->running != NULL) {
        long long ticks = kernel->running->remaining < kernel->slice_left ?
                          kernel->running->remaining : kernel->slice_left;
        end = kernel->now + ticks;
    }
    if (has_arrival && kernel->arrivals[kernel->next_arrival]->arrival < end) {
        end = kernel->arrivals[kernel->next_arrival]->arrival;
    }
    if (kernel->gantt_size != 0 && kernel->gantt[kernel->gantt_size - 1].process == kernel->running) {
        kernel->gantt[kernel->gantt_size - 1].end = end;
    } else {
        Slice *expanded = reserve_array(kernel->gantt, &kernel->gantt_capacity,
                                       sizeof *kernel->gantt, kernel->gantt_size + 1);
        if (expanded == NULL) {
            return false;
        }
        kernel->gantt = expanded;
        kernel->gantt[kernel->gantt_size++] = (Slice){kernel->running, kernel->now, end};
    }
    if (kernel->running != NULL) {
        kernel->running->remaining -= end - kernel->now;
        kernel->slice_left -= end - kernel->now;
    }
    kernel->now = end;
    return true;
}

static bool run_simulation(Kernel *kernel)
{
    while (kernel->terminated < kernel->input->count) {
        if (kernel->running != NULL && kernel->running->remaining == 0 && finish_cpu(kernel)) {
            retry_blocked(kernel);
        }
        Process *expired = NULL;
        if (kernel->running != NULL && kernel->slice_left == 0) {
            expired = kernel->running;
            kernel->running = NULL;
        }
        if (!admit(kernel)) {
            return false;
        }
        if (expired != NULL) {
            ready(kernel, expired);
        }
        if (kernel->running == NULL && kernel->ready.head != NULL) {
            kernel->running = pop(&kernel->ready);
            kernel->running->state = RUNNING;
            kernel->slice_left = kernel->input->quantum;
        }
        if (kernel->terminated < kernel->input->count && !advance(kernel)) {
            return false;
        }
    }
    return true;
}

static void print_summary(const Kernel *kernel)
{
    putchar('|');
    for (size_t i = 0; i < kernel->gantt_size; ++i) {
        const Slice *slice = &kernel->gantt[i];
        printf(" %s %lld-%lld |", slice->process == NULL ? "IDLE" : slice->process->pid,
               slice->start, slice->end);
    }
    puts("\nPID\tArrival\tAdmission\tCompletion\tBLOCKED");
    for (size_t i = 0; i < kernel->input->count; ++i) {
        const Process *process = &kernel->input->processes[i];
        printf("%s\t%lld\t%lld\t%lld\t%lld\n", process->pid, process->arrival,
               process->admitted, process->completion, process->blocked_ticks);
    }
}

bool simulate_kernel(KernelInput *input)
{
    Kernel kernel = {0};
    bool success = initialize(&kernel, input) && run_simulation(&kernel);
    if (success) {
        print_summary(&kernel);
    }
    destroy(&kernel);
    return success;
}

int run_kernel(int argc, char **argv)
{
    if (argc != 1 || argv[0][0] == '-') {
        fputs("Usage: ./minios run FILE\n", stderr);
        return 1;
    }
    FILE *file = fopen(argv[0], "r");
    if (file == NULL) {
        fputs("Could not open integrated kernel input.\n", stderr);
        return 1;
    }
    KernelInput input = {0};
    bool valid = read_kernel_input(file, &input);
    fclose(file);
    bool success = valid && simulate_kernel(&input);
    free_kernel_input(&input);
    if (!success) {
        fputs(valid ? "Integrated kernel could not complete.\n" : "Invalid or unreadable integrated kernel input.\n",
              stderr);
    }
    return success ? 0 : 1;
}
