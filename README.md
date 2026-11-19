# MiniOS-Sim

CEN 302 operating systems simulator in C11. This first development version
runs FCFS on workloads with alternating CPU and I/O bursts.

## Build and run on Ubuntu 24.04

```sh
make
./minios sched -a fcfs tests/sched-single.txt
./minios sched -a fcfs tests/sched-io.txt
./minios sched -a fcfs --csv tests/sched-io.txt
make test
```

Each workload row contains a process ID, arrival tick, priority and one or more
bursts. Bursts start and end with CPU and alternate with I/O. Blank lines and
comment lines beginning with `#` are ignored.

FCFS picks the process that entered READY first, breaking simultaneous arrivals
and I/O returns by PID. A CPU burst runs to completion before the next dispatch.
The simulator can jump directly over idle intervals and completed CPU bursts.
Waiting time counts time between entry into READY and dispatch. I/O time is
tracked separately through the next READY timestamp.
