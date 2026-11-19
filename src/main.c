#include <stdbool.h>
#include <stdio.h>
#include <string.h>

#include "../sched/fcfs.h"

int main(int argc, char **argv)
{
    if ((argc != 5 && argc != 6) ||
        strcmp(argv[1], "sched") != 0 ||
        strcmp(argv[2], "-a") != 0 ||
        strcmp(argv[3], "fcfs") != 0 ||
        (argc == 6 && strcmp(argv[4], "--csv") != 0)) {
        fputs("Usage: ./minios sched -a fcfs [--csv] workload\n", stderr);
        return 1;
    }

    return run_fcfs(argv[argc - 1], argc == 6);
}
