# MiniOS-Sim

CEN 302 operating systems simulator in C11. Module A simulates CPU scheduling
with FCFS, SJF, SRTF, preemptive priority and Round Robin.

- Student: Muhammed Efe Taycı (220706019)
- Personal variant: 27 (HRRN scheduling, readers–writers, buddy allocation,
  LFU page replacement)
- Planned final capstone: Integrated Kernel (`run`)
- Bonuses attempted: none

## Build and run on Ubuntu 24.04

The M1 build was verified on Ubuntu 24.04 under WSL2 in a clean checkout.
Use GCC and GNU Make from the repository root. `make` builds `./minios` with
C11, `-Wall`, `-Wextra`, and `-pthread`.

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

### Run from Windows PowerShell with WSL2

Open PowerShell in the repository folder before running these commands.
Replace `Ubuntu-24.04` with the distribution name shown by `wsl -l -v` if
yours has a different name.

~~~powershell
wsl -d Ubuntu-24.04 -- make test
wsl -d Ubuntu-24.04 -- ./minios sched -a fcfs --trace tests/sched-io.txt
wsl -d Ubuntu-24.04 -- ./minios sched -a rr -q 2 --trace tests/sched-rr.txt
wsl -d Ubuntu-24.04 -- ./minios sched --compare -q 2 tests/sched-rr.txt
~~~

## Scheduler behavior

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

An unusually long simulation stops with an error after 29 seconds to stay
within the project's 30-second command limit.

## Verify Milestone 1

`make test` reports 21 `PASS` results. The suite checks all five algorithms,
I/O return and ties, priority aging, preemption, simultaneous arrival and
quantum expiry, context-switch cost, output formats, and invalid input.
`make asan` runs the same checks with AddressSanitizer and
UndefinedBehaviorSanitizer enabled.

### FCFS with an I/O wait

~~~sh
./minios sched -a fcfs --trace tests/sched-io.txt
./minios sched -a fcfs --csv tests/sched-io.txt
~~~

P1 uses the CPU from 0 to 2 and then waits for I/O until tick 4. P2, which
arrives at tick 1, runs from 2 to 3. The CPU is idle until P1 returns at 4.
P1 then runs its last CPU tick and finishes at 5. P1 spends zero ticks in
READY, while P2 spends one tick in READY.

~~~text
| P1 0-2 | P2 2-3 | IDLE 3-4 | P1 4-5 |
~~~

### Round Robin with a two-tick quantum

~~~sh
./minios sched -a rr -q 2 --trace tests/sched-rr.txt
~~~

At t=2, P3 enters READY, then P1's quantum expires and P1 rejoins at the
tail. P2 was already waiting. The queue is P2, P3, P1, and P2 runs next.

~~~text
| P1 0-2 | P2 2-4 | P3 4-5 | P1 5-7 | P2 7-8 | P1 8-9 |
~~~

The completion times for P1, P2 and P3 are 9, 8 and 5. The average waiting
time is 3.33 ticks, and the run makes five context switches.

### Priority ordering and ties

~~~sh
./minios sched -a prio tests/sched-tie.txt
./minios sched -a prio tests/sched-prio-equal.txt
~~~

In the first input, P1 completes its I/O at tick 3 as P2 arrives. P2 runs
first at that tick because priority 1 ranks above priority 3. In the second
input, both processes arrive at tick 0 with priority 1. P1 runs before P2,
even though the file lists P2 first. The expected Gantt lines are
`| IDLE 0-1 | P1 1-2 | IDLE 2-3 | P2 3-4 | P1 4-5 |` and
`| P1 0-1 | P2 1-2 |`, respectively.

### Round Robin completion on the quantum boundary

~~~sh
./minios sched -a rr --trace tests/sched-rr-boundary.txt
~~~

At tick 4 the trace shows P2 entering READY, P1 moving from RUNNING to
TERMINATED, and P2 starting. P1 completes exactly as its default
four-tick quantum expires. The expected Gantt line is `| P1 0-4 | P2 4-5 |`.
