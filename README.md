# MiniOS-Sim

CEN 302 operating systems simulator in C11. Module A simulates CPU scheduling
with FCFS, SJF, SRTF, preemptive priority and Round Robin.

## Build and run on Ubuntu 24.04

~~~sh
make
./minios sched -a fcfs tests/sched-io.txt
./minios sched -a srtf --trace tests/sched-rr.txt
./minios sched -a rr -q 2 --csv tests/sched-rr.txt
./minios sched -a prio --aging 2 -c 1 tests/sched-aging.txt
./minios sched --compare -q 2 tests/sched-rr.txt
make test
make asan
~~~

Each non-comment row contains a process ID, arrival tick, nonnegative priority
and a sequence of positive burst lengths. Bursts alternate CPU and I/O, starting
and ending with CPU. Round Robin defaults to four ticks per time slice.

All policies share one event loop. At a given tick, arrivals and I/O returns
enter READY in PID order before a completion, preemption or quantum expiry is
handled. An interrupted process goes to the back of the ready queue. Equal SRTF
or priority scores leave the current process running. Process IDs sort as text.

With `--aging N`, every N ticks in READY improve a process's current priority
by one level, down to zero. Processes retain improvements earned before
dispatch. `-c C` adds C idle ticks when dispatch switches from the previous
PID to a different PID, including across idle gaps. The chosen process stays
READY during this delay and runs at its end. The initial dispatch incurs no cost.

`--trace` logs state transitions before the Gantt chart and metrics. `--csv`
prints only the PID-sorted metric rows and header, even when both flags are
present. `--compare` reports the five policies in a single table.

To check simultaneous events by hand, run Round Robin with `-q 2 --trace`
on `tests/sched-rr.txt`. At t=2, P3 enters READY, then P1's quantum expires
and P1 rejoins at the tail. P2 was already waiting. The queue at that moment
is P2, P3, P1, and P2 is dispatched next.

An unusually long simulation stops with an error after 29 seconds to stay
within the project's 30-second command limit.

## Milestone 1 scope

This milestone covers the five baseline scheduling policies. The personal
variant and capstone are pending. No bonus features are claimed for M1.
