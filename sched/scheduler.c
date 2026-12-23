#include "scheduler.h"

#include <errno.h>
#include <limits.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef enum { NEW, READY, RUNNING, WAITING, TERMINATED } State;

static const char *const state_names[] = {
    "NEW", "READY", "RUNNING", "WAITING", "TERMINATED"
};

typedef struct {
    char *pid;
    long long arrival;
    long long original_priority;
    long long priority;
    long long *bursts;
    size_t burst_count;
    size_t burst_capacity;

    State state;
    size_t burst_index;
    long long remaining;
    long long io_end;
    long long ready_since;
    long long first_start;
    long long completion;
    long long waiting;
    bool requeued;
} Process;

typedef struct {
    const Process *process;
    long long start;
    long long end;
} Segment;

typedef struct {
    double turnaround;
    double waiting;
    double response;
    double utilization;
    double throughput;
    long long switches;
} Summary;

typedef struct Simulation Simulation;

typedef struct {
    const char *name;
    long long (*score)(const Process *, const Simulation *);
    int (*compare_ready)(const Process *, const Process *, const Simulation *);
    bool preemptive;
    bool time_slice;
    bool age_priority;
} Policy;

struct Simulation {
    const Policy *policy;
    const ScheduleOptions *options;
    Process *processes;
    size_t count;
    size_t finished;
    Process *running;
    Process *last_running;
    Process *pending;
    long long switch_end;
    long long slice_left;
    long long now;
    long long busy;
    long long switches;
    Segment *segments;
    size_t segment_count;
    size_t segment_capacity;
};

static long long remaining_score(const Process *process, const Simulation *sim)
{
    (void)sim;
    return process->remaining;
}

static long long priority_score(const Process *process, const Simulation *sim)
{
    if (process->state != READY || sim->options->aging == 0) {
        return process->priority;
    }

    long long levels = (sim->now - process->ready_since) / sim->options->aging;
    return levels >= process->priority ? 0 : process->priority - levels;
}

static int compare_response_ratios(const Process *a, const Process *b, const Simulation *sim)
{
    /* GCC's wider integer keeps the comparison exact for large valid bursts. */
    __int128 a_total = (__int128)(sim->now - a->ready_since) + a->remaining;
    __int128 b_total = (__int128)(sim->now - b->ready_since) + b->remaining;
    __int128 left = a_total * b->remaining;
    __int128 right = b_total * a->remaining;
    return (left < right) - (left > right);
}

enum { BASE_POLICIES = 5 };

static const Policy policies[] = {
    { .name = "fcfs" },
    { .name = "sjf", .score = remaining_score },
    { .name = "srtf", .score = remaining_score, .preemptive = true },
    { .name = "prio", .score = priority_score, .preemptive = true, .age_priority = true },
    { .name = "rr", .time_slice = true },
    { .name = "hrrn", .compare_ready = compare_response_ratios }
};

bool find_policy(const char *name, size_t *index)
{
    for (size_t i = 0; i < sizeof policies / sizeof policies[0]; ++i) {
        if (strcmp(name, policies[i].name) == 0) {
            *index = i;
            return true;
        }
    }
    return false;
}

static void *grow(void *items, size_t *capacity, size_t item_size)
{
    if (*capacity > SIZE_MAX / item_size / 2) {
        return NULL;
    }

    size_t next_capacity = *capacity == 0 ? 2 : *capacity * 2;
    void *expanded = realloc(items, next_capacity * item_size);
    if (expanded != NULL) {
        *capacity = next_capacity;
    }
    return expanded;
}

/* 1 for a line, 0 for end of file, -1 for a read or allocation error. */
static int read_line(FILE *input, char **line, size_t *capacity)
{
    size_t length = 0;
    int ch;

    while ((ch = fgetc(input)) != EOF && ch != '\n') {
        if (ch == '\0') {
            return -1;
        }
        if (*capacity <= length + 1) {
            char *expanded = grow(*line, capacity, sizeof **line);
            if (expanded == NULL) {
                return -1;
            }
            *line = expanded;
        }
        (*line)[length++] = (char)ch;
    }

    if (ch == EOF && ferror(input)) {
        return -1;
    }
    if (length == 0 && ch == EOF) {
        return 0;
    }
    if (*line == NULL) {
        *line = grow(NULL, capacity, sizeof **line);
        if (*line == NULL) {
            return -1;
        }
    }

    (*line)[length] = '\0';
    return 1;
}

static bool parse_number(const char *token, long long *value)
{
    if (token == NULL) {
        return false;
    }

    char *end;
    errno = 0;
    *value = strtoll(token, &end, 10);
    return errno == 0 && end != token && *end == '\0';
}

static bool parse_process(Process *process, const char *pid,
                          long long *total_bursts)
{
    const char *separators = " \t\r\v\f";
    if (strchr(pid, ',') != NULL ||
        !parse_number(strtok(NULL, separators), &process->arrival) ||
        process->arrival < 0 ||
        !parse_number(strtok(NULL, separators), &process->original_priority) ||
        process->original_priority < 0) {
        return false;
    }

    process->pid = malloc(strlen(pid) + 1);
    if (process->pid == NULL) {
        return false;
    }
    strcpy(process->pid, pid);

    for (char *token = strtok(NULL, separators); token != NULL;
         token = strtok(NULL, separators)) {
        long long duration;
        if (!parse_number(token, &duration) || duration <= 0 ||
            duration > LLONG_MAX - *total_bursts) {
            return false;
        }
        if (process->burst_count == process->burst_capacity) {
            long long *expanded = grow(process->bursts, &process->burst_capacity,
                                       sizeof *process->bursts);
            if (expanded == NULL) {
                return false;
            }
            process->bursts = expanded;
        }
        process->bursts[process->burst_count++] = duration;
        *total_bursts += duration;
    }

    return process->burst_count % 2 == 1;
}

static int by_pid(const void *left, const void *right)
{
    const Process *first = left;
    const Process *second = right;
    return strcmp(first->pid, second->pid);
}

static bool read_workload(FILE *input, Process **processes, size_t *count)
{
    char *line = NULL;
    size_t line_capacity = 0;
    size_t process_capacity = 0;
    long long total_bursts = 0;
    long long last_arrival = 0;
    int read_status;

    while ((read_status = read_line(input, &line, &line_capacity)) > 0) {
        char *pid = strtok(line, " \t\r\v\f");
        if (pid == NULL || pid[0] == '#') {
            continue;
        }

        if (*count == process_capacity) {
            Process *expanded = grow(*processes, &process_capacity, sizeof **processes);
            if (expanded == NULL) {
                read_status = -1;
                break;
            }
            *processes = expanded;
        }

        Process *process = &(*processes)[(*count)++];
        *process = (Process){0};
        if (!parse_process(process, pid, &total_bursts)) {
            read_status = -1;
            break;
        }
        if (process->arrival > last_arrival) {
            last_arrival = process->arrival;
        }
    }

    free(line);
    if (read_status < 0 || *count == 0 || total_bursts > LLONG_MAX - last_arrival) {
        return false;
    }

    qsort(*processes, *count, sizeof **processes, by_pid);
    for (size_t i = 1; i < *count; ++i) {
        if (strcmp((*processes)[i - 1].pid, (*processes)[i].pid) == 0) {
            return false;
        }
    }

    return true;
}

static bool record_segment(Simulation *sim, long long end)
{
    if (sim->options->csv || sim->options->compare) {
        return true;
    }

    if (sim->segment_count > 0) {
        Segment *previous = &sim->segments[sim->segment_count - 1];
        if (previous->process == sim->running) {
            previous->end = end;
            return true;
        }
    }
    if (sim->segment_count == sim->segment_capacity) {
        Segment *expanded = grow(sim->segments, &sim->segment_capacity, sizeof *sim->segments);
        if (expanded == NULL) {
            return false;
        }
        sim->segments = expanded;
    }
    sim->segments[sim->segment_count++] = (Segment){ sim->running, sim->now, end };
    return true;
}

static void transition(const Simulation *sim, Process *process, State next)
{
    if (sim->options->trace && !sim->options->csv) {
        printf("t=%lld %s %s -> %s\n", sim->now, process->pid,
               state_names[process->state], state_names[next]);
    }
    process->state = next;
}

static void enqueue(const Simulation *sim, Process *process, bool requeued)
{
    process->ready_since = sim->now;
    process->requeued = requeued;
    transition(sim, process, READY);
}

static void admit_ready(const Simulation *sim)
{
    for (size_t i = 0; i < sim->count; ++i) {
        Process *process = &sim->processes[i];
        if ((process->state == NEW && process->arrival == sim->now) ||
            (process->state == WAITING && process->io_end == sim->now)) {
            enqueue(sim, process, false);
        }
    }
}

static Process *choose_next(const Simulation *sim)
{
    Process *best = NULL;
    long long best_score = 0;
    for (size_t i = 0; i < sim->count; ++i) {
        Process *candidate = &sim->processes[i];
        if (candidate->state != READY) {
            continue;
        }

        long long score = sim->policy->score == NULL ? 0 : sim->policy->score(candidate, sim);
        bool earlier_ready = best != NULL && candidate->ready_since < best->ready_since;
        bool ahead_in_fifo = sim->policy->score == NULL && sim->policy->compare_ready == NULL &&
                             best != NULL && candidate->ready_since == best->ready_since &&
                             best->requeued && !candidate->requeued;
        int rank = (score > best_score) - (score < best_score);
        if (best != NULL && sim->policy->compare_ready != NULL) {
            rank = sim->policy->compare_ready(candidate, best, sim);
        }
        /* PID-sorted traversal supplies the last tie-break. */
        if (best == NULL || rank < 0 || (rank == 0 && (earlier_ready || ahead_in_fifo))) {
            best = candidate;
            best_score = score;
        }
    }
    return best;
}

static bool finish_burst(Simulation *sim)
{
    Process *process = sim->running;
    sim->running = NULL;
    ++process->burst_index;
    if (process->burst_index == process->burst_count) {
        process->completion = sim->now;
        transition(sim, process, TERMINATED);
        ++sim->finished;
        return true;
    }

    long long io = process->bursts[process->burst_index++];
    if (io > LLONG_MAX - sim->now) {
        return false;
    }
    process->io_end = sim->now + io;
    process->remaining = process->bursts[process->burst_index];
    transition(sim, process, WAITING);
    return true;
}

static bool should_preempt(const Simulation *sim, const Process *next)
{
    return sim->policy->preemptive && next != NULL &&
           sim->policy->score(next, sim) < sim->policy->score(sim->running, sim);
}

static void dispatch(Simulation *sim, Process *process)
{
    if (sim->last_running != NULL && sim->last_running != process) {
        ++sim->switches;
    }
    sim->last_running = process;
    sim->running = process;
    sim->slice_left = sim->options->quantum;
    if (sim->policy->age_priority) {
        process->priority = priority_score(process, sim);
    }
    process->waiting += sim->now - process->ready_since;
    if (process->first_start == -1) {
        process->first_start = sim->now;
    }
    transition(sim, process, RUNNING);
}

static bool select_cpu(Simulation *sim, Process *next)
{
    if (sim->pending != NULL) {
        if (sim->now == sim->switch_end) {
            dispatch(sim, sim->pending);
            sim->pending = NULL;
        }
    } else if (sim->running == NULL && next != NULL) {
        if (sim->last_running == NULL || next == sim->last_running ||
            sim->options->switch_cost == 0) {
            dispatch(sim, next);
        } else {
            if (sim->options->switch_cost > LLONG_MAX - sim->now) {
                return false;
            }
            sim->pending = next;
            sim->switch_end = sim->now + sim->options->switch_cost;
        }
    }
    return true;
}

static long long aging_boundary(const Simulation *sim, const Process *process)
{
    if (!sim->policy->age_priority || sim->options->aging == 0 ||
        sim->running == NULL || sim->running->priority == 0 || process->state != READY) {
        return LLONG_MAX;
    }

    /* Skip aging increments until this process could overtake the running one. */
    long long levels = process->priority - sim->running->priority + 1;
    if (levels <= 0 || levels > (LLONG_MAX - process->ready_since) / sim->options->aging) {
        return LLONG_MAX;
    }
    long long boundary = process->ready_since + levels * sim->options->aging;
    return boundary > sim->now ? boundary : LLONG_MAX;
}

static long long next_event(const Simulation *sim)
{
    long long end = sim->pending != NULL ? sim->switch_end : LLONG_MAX;
    bool has_ready = false;
    for (size_t i = 0; i < sim->count; ++i) {
        const Process *process = &sim->processes[i];
        long long boundary = LLONG_MAX;
        if (process->state == NEW) {
            boundary = process->arrival;
        } else if (process->state == WAITING) {
            boundary = process->io_end;
        } else if (process->state == READY) {
            has_ready = true;
            if (sim->running != NULL && should_preempt(sim, process)) {
                /* A process may have outranked the reserved dispatch during a switch. */
                boundary = sim->now + 1;
            } else {
                boundary = aging_boundary(sim, process);
            }
        }
        if (boundary < end) {
            end = boundary;
        }
    }

    if (sim->running != NULL) {
        long long duration = sim->running->remaining;
        bool show_requeues = sim->options->trace && !sim->options->csv;
        if (sim->policy->time_slice && (has_ready || show_requeues) &&
            sim->slice_left < duration) {
            duration = sim->slice_left;
        }
        if (duration < end - sim->now) {
            end = sim->now + duration;
        }
    }
    return end;
}

static bool advance_clock(Simulation *sim)
{
    if (sim->now == LLONG_MAX) {
        return false;
    }
    long long end = next_event(sim);
    if (end <= sim->now || !record_segment(sim, end)) {
        return false;
    }

    if (sim->running != NULL) {
        long long elapsed = end - sim->now;
        sim->busy += elapsed;
        sim->running->remaining -= elapsed;
        if (sim->policy->time_slice) {
            if (elapsed <= sim->slice_left) {
                sim->slice_left -= elapsed;
            } else {
                /* With an empty READY queue, one process can span several slices. */
                long long past = (elapsed - sim->slice_left) % sim->options->quantum;
                sim->slice_left = past == 0 ? 0 : sim->options->quantum - past;
            }
        }
    }

    sim->now = end;
    return true;
}

static bool simulate(Simulation *sim)
{
    while (sim->finished < sim->count) {
        admit_ready(sim);
        if (sim->running != NULL && sim->running->remaining == 0 && !finish_burst(sim)) {
            return false;
        }

        Process *next = choose_next(sim);
        if (sim->running != NULL &&
            ((sim->policy->time_slice && sim->slice_left == 0) || should_preempt(sim, next))) {
            enqueue(sim, sim->running, true);
            sim->running = NULL;
            next = choose_next(sim);
        }

        if (!select_cpu(sim, next) ||
            (sim->finished < sim->count && !advance_clock(sim))) {
            return false;
        }
    }
    return true;
}

static Summary summarize(const Simulation *sim)
{
    Summary result = { .switches = sim->switches };
    for (size_t i = 0; i < sim->count; ++i) {
        const Process *process = &sim->processes[i];
        result.turnaround += (double)(process->completion - process->arrival);
        result.waiting += (double)process->waiting;
        result.response += (double)(process->first_start - process->arrival);
    }
    result.turnaround /= sim->count;
    result.waiting /= sim->count;
    result.response /= sim->count;
    result.utilization = 100.0 * sim->busy / sim->now;
    result.throughput = 100.0 * sim->count / sim->now;
    return result;
}

static void print_process_table(const Simulation *sim)
{
    bool csv = sim->options->csv;
    puts(csv ? "pid,arrival,completion,turnaround,waiting,response"
             : "PID\tArrival\tCompletion\tTurnaround\tWaiting\tResponse");
    const char *format = csv ? "%s,%lld,%lld,%lld,%lld,%lld\n"
                             : "%s\t%lld\t%lld\t%lld\t%lld\t%lld\n";
    for (size_t i = 0; i < sim->count; ++i) {
        const Process *process = &sim->processes[i];
        printf(format, process->pid, process->arrival, process->completion,
               process->completion - process->arrival, process->waiting,
               process->first_start - process->arrival);
    }
}

static void print_run(const Simulation *sim, Summary result)
{
    for (size_t i = 0; i < sim->segment_count; ++i) {
        const Segment *segment = &sim->segments[i];
        const char *pid = segment->process == NULL ? "IDLE" : segment->process->pid;
        printf("| %s %lld-%lld ", pid, segment->start, segment->end);
    }
    if (!sim->options->csv) {
        puts("|");
    }
    print_process_table(sim);
    if (!sim->options->csv) {
        printf("Average turnaround: %.2f\nAverage waiting: %.2f\nAverage response: %.2f\n"
               "CPU utilization: %.2f%%\nThroughput (per 100 ticks): %.2f\n"
               "Context switches: %lld\n",
               result.turnaround, result.waiting, result.response, result.utilization,
               result.throughput, result.switches);
    }
}

static int run_policies(Process *processes, size_t count, const ScheduleOptions *options)
{
    Summary results[BASE_POLICIES];
    size_t run_count = options->compare ? BASE_POLICIES : 1;
    for (size_t run = 0; run < run_count; ++run) {
        const Policy *policy = &policies[options->compare ? run : options->policy];
        for (size_t i = 0; i < count; ++i) {
            Process *process = &processes[i];
            process->state = NEW;
            process->priority = process->original_priority;
            process->burst_index = 0;
            process->remaining = process->bursts[0];
            process->first_start = -1;
            process->waiting = 0;
        }

        Simulation sim = {
            .policy = policy, .options = options, .processes = processes, .count = count
        };
        bool valid = simulate(&sim);
        if (valid) {
            results[run] = summarize(&sim);
            if (!options->compare) {
                print_run(&sim, results[run]);
            }
        }
        free(sim.segments);
        if (!valid) {
            fputs("Simulation exceeds available time range or memory.\n", stderr);
            return 1;
        }
    }

    if (options->compare) {
        puts("Policy\tAvg turnaround\tAvg waiting\tAvg response\tCPU utilization\t"
             "Throughput/100 ticks\tContext switches");
        for (size_t i = 0; i < run_count; ++i) {
            Summary result = results[i];
            printf("%s\t%.2f\t%.2f\t%.2f\t%.2f%%\t%.2f\t%lld\n", policies[i].name,
                   result.turnaround, result.waiting, result.response, result.utilization,
                   result.throughput, result.switches);
        }
    }
    return 0;
}

int run_scheduler(const ScheduleOptions *options)
{
    FILE *input = fopen(options->path, "r");
    if (input == NULL) {
        fputs("Could not open workload file.\n", stderr);
        return 1;
    }

    Process *processes = NULL;
    size_t count = 0;
    bool valid = read_workload(input, &processes, &count);
    fclose(input);

    int status = 1;
    if (valid) {
        status = run_policies(processes, count, options);
    } else {
        fputs("Invalid or unreadable workload.\n", stderr);
    }
    for (size_t i = 0; i < count; ++i) {
        free(processes[i].pid);
        free(processes[i].bursts);
    }
    free(processes);
    return status;
}
