#include "variant.h"

#include <errno.h>
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

uint32_t generator_next(uint32_t *state, uint32_t limit)
{
    *state = (uint32_t)(*state * UINT32_C(1103515245) + UINT32_C(12345)) &
             UINT32_C(0x7fffffff);
    return (*state >> 16) % limit;
}

static void print_workload(uint32_t state)
{
    uint32_t arrival = 0;
    for (unsigned process = 1; process <= 8; ++process) {
        arrival += generator_next(&state, 4);
        uint32_t priority = generator_next(&state, 5);
        uint32_t bursts = 1 + 2 * generator_next(&state, 3);
        printf("P%u %" PRIu32 " %" PRIu32, process, arrival, priority);
        for (uint32_t burst = 0; burst < bursts; ++burst) {
            printf(" %" PRIu32, 1 + generator_next(&state, 8));
        }
        putchar('\n');
    }
}

int run_variant(int argc, char **argv)
{
    if (argc == 1 || argc == 2) {
        const char *text = argv[0];
        if (*text != '\0' && text[strspn(text, "0123456789")] == '\0') {
            errno = 0;
            uintmax_t student = strtoumax(text, NULL, 10);
            if (errno == 0 && student <= UINT32_MAX) {
                uint32_t seed = (uint32_t)student & UINT32_C(0x7fffffff);
                if (argc == 1) {
                    static const char *const schedulers[] = {"hrrn", "lottery", "mlfq"};
                    static const char *const sync[] = {"rw", "barber", "smokers"};
                    static const char *const allocators[] = {"next", "buddy"};
                    static const char *const page_policies[] = {"clock", "lfu"};
                    unsigned v = (unsigned)(student % 36);
                    printf("v=%u\nscheduler=%s\nsync=%s\nallocator=%s\npage=%s\n",
                           v, schedulers[v % 3], sync[(v / 3) % 3],
                           allocators[(v / 9) % 2], page_policies[(v / 18) % 2]);
                    return 0;
                }
                if (strcmp(argv[1], "--workload") == 0) {
                    print_workload(seed);
                    return 0;
                }
                if (strcmp(argv[1], "--refs") == 0) {
                    for (unsigned i = 0; i < 30; ++i) {
                        printf("%s%" PRIu32, i == 0 ? "" : " ", generator_next(&seed, 8));
                    }
                    putchar('\n');
                    return 0;
                }
            }
        }
    }

    fputs("Usage: ./minios variant STUDENT_NO [--workload | --refs]\n", stderr);
    return 1;
}
