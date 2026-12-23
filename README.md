# MiniOS-Sim

CEN 302 operating systems simulator in C11. Module A simulates CPU scheduling,
Module B demonstrates thread synchronization, and Module C simulates deadlock
avoidance, detection, and recovery. Module D simulates contiguous memory and
paging. The integrated kernel combines Round Robin, first-fit admission and
Banker's resource checks.

- Student: Muhammed Efe Taycı (220706019)
- Personal variant: 27 (HRRN scheduling, readers–writers, buddy allocation,
  LFU page replacement)
- Final capstone: Integrated Kernel (`run`)
- Bonuses attempted: none
- [Final demo on Google Drive](https://drive.google.com/file/d/1VLoR9IiH2iSDTlm8Nzs0sxbdJRaUMXMn/view) (2:21, captioned, no audio)

## Build and run on Ubuntu 24.04

The build was verified on Ubuntu 24.04 under WSL2 in a clean checkout.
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

The scheduler suite reports 21 `PASS` results. It checks all five algorithms,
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

## Run and verify Milestone 2

### Synchronization

~~~sh
./minios sync race -t 4 -n 200000
./minios sync race -t 4 -n 200000 --unsafe
./minios sync pc -p 2 -c 2 -b 1 -n 7 --seed 7
./minios sync philo -n 5 -m 3 --strategy naive --seed 7
./minios sync philo -n 5 -m 3 --strategy ordered --seed 7
./minios sync philo -n 5 -m 3 --strategy waiter --seed 7
./minios sync rw -r 4 -w 2 -n 12 --seed 8
~~~

The race command prints expected and actual counts and elapsed time. The
buffer uses a mutex/condition-variable counting semaphore and verifies every
item ID exactly once. Naive philosophers reproduce the first-round deadlock.
The watchdog lists held and awaited forks after two seconds and returns 2.
Ordered and waiter strategies report meals and longest waits. The assigned
readers–writers variant admits multiple readers together, admits writers
exclusively, and blocks new readers while a writer is queued.

The synchronization commands reserve two of the 64 thread slots for the
main thread and the command timer. The naive philosopher watchdog also uses
one slot. Invalid inputs exit with status 1.

### Deadlock

~~~sh
./minios deadlock bank tests/bank-classroom.txt
./minios deadlock detect tests/detect-none.txt
./minios deadlock detect tests/detect-victim.txt
~~~

Each input starts with the process and resource counts. Banker reads the
total-resource vector, the Max and Allocation matrices, then zero or more
`REQ Tn amount ...` lines. Detection reads the Available vector, the Allocation
matrix and the Request matrix. Matrix rows are in T0, T1, ... order. Section
labels and row labels in the example files are optional. Lines beginning with
`#` are comments.

Banker prints Available, Need and the safe sequence or `UNSAFE`, then handles
each request using the state left by previous grants. Detection prints the
deadlocked set, releases the victim's resources and checks again. It chooses
the process with the fewest held units and breaks ties by higher PID.

### Personal variant and test suite

~~~sh
# Set STUDENT_NO to the decimal number in the Student entry above.
./minios variant "$STUDENT_NO"
./minios variant "$STUDENT_NO" --workload
./minios variant "$STUDENT_NO" --refs
make test
make asan
make tsan
~~~

The personal inputs are saved in [variant27.workload](tests/variant27.workload)
and [variant27.refs](tests/variant27.refs). The tests also compare all three
variant outputs against the Classroom example.

`make test` and `make asan` each run 62 checks for Modules A–D, the variant
generator and the integrated kernel. `make tsan` runs the five safe synchronization cases.
The ThreadSanitizer target uses a process-local `setarch -R` launch to avoid
the GCC 13 shadow-memory layout conflict on Ubuntu/WSL2. It requires no
system-wide configuration. With a compatible sanitizer runtime or when
process personality changes are unavailable, use `make tsan TSAN_LAUNCH=`.

The [M2 verification notes](docs/M2-verification.md) contain the five
counter runs in each mode, the philosopher observations, and the check
results for the resource simulations.

## Final report and commands

The [final report](docs/REPORT.pdf) contains the design, experiments, worked
predictions, sanitizer results and integrated kernel walkthrough.

~~~sh
./minios sched -a hrrn --trace tests/sched-rr.txt
./minios mem alloc -a first -m 50 tests/mem-alloc-fits.txt
./minios mem alloc -a best -m 50 tests/mem-alloc-fits.txt
./minios mem alloc -a worst -m 50 tests/mem-alloc-fits.txt
./minios mem alloc -a buddy -m 64 tests/mem-buddy.txt
./minios mem page -a lru -f 2 -p 16 --trace tests/mem-logical.txt
./minios mem page -a fifo -f 3 --pages tests/mem-belady.txt
./minios mem page -a opt -f 3 --pages tests/mem-classroom-pages.txt
./minios mem page -a lfu -f 3 --pages --trace tests/mem-personal-pages.txt
./minios run tests/run-classroom.txt
~~~

HRRN dispatches the READY process with the greatest (wait + CPU burst) /
CPU burst ratio. It uses integer comparison and the usual READY-time and PID
ties. The five-policy comparison remains available with `sched --compare`.

Allocation reads `A PID KB` and `F PID`. It prints an inclusive memory map
after each request and reports failed requests, total free memory, the
largest hole, hole count and external fragmentation. A full pool's external
fragmentation is reported as zero. Buddy requires a power-of-two pool and
adds internal fragmentation in KB. A repeated allocation for a live PID or
a free of an unknown PID counts as a failed request.

Paging reads one decimal logical address per line. Provide `-p PAGE_SIZE`
to print physical addresses or `--pages` for page-number inputs. With
`--trace`, each reference shows the hit or fault, any victim, and the frame
contents. The variant generator emits page numbers on one line, so use
`tr ' ' '\n'` to convert its output to a paging input. The personal
one-page-per-line input is available in
[tests/mem-personal-pages.txt](tests/mem-personal-pages.txt).

The integrated kernel reads a `MEM`, `RES`, and `QUANTUM` header followed
by process lines. A process gives its PID, arrival tick, memory requirement,
one maximum claim per resource, and CPU/REQ/REL steps. Resources are requested
or released between CPU steps. The output includes admissions, grants,
blocks, releases, terminations, the Gantt chart and each process's arrival,
admission, completion and BLOCKED time. Comments begin with `#`.
[Classroom capstone input](tests/run-classroom.txt) and its
[expected output](tests/run-classroom.out) are included.

Alternatives assigned to other variants and the filesystem capstone report
`not implemented` and exit with status 1.
