# M2 verification notes

Ubuntu 24.04 under WSL2, GCC 13.3.0. Times are wall-clock observations of
individual runs on this machine.

## Shared counter

~~~sh
./minios sync race -t 4 -n 200000
./minios sync race -t 4 -n 200000 --unsafe
~~~

Each run expected 800,000 increments.

| Run | Mutex actual | Mutex seconds | Unsafe actual | Unsafe seconds |
|---|---:|---:|---:|---:|
| 1 | 800,000 | 0.043078 | 237,856 | 0.001837 |
| 2 | 800,000 | 0.036839 | 310,908 | 0.002407 |
| 3 | 800,000 | 0.036704 | 349,840 | 0.001739 |
| 4 | 800,000 | 0.036371 | 220,921 | 0.002615 |
| 5 | 800,000 | 0.034676 | 260,134 | 0.002629 |

An increment loads the old value, adds one, and stores the result. If two
workers load the same value before either stores, their two stores can
leave only one increment. The unsafe example coordinates the first reads
so that the lost update is observable even in the two-worker, one-increment
test. The protected example holds a mutex around the entire increment.

## Bounded buffer and readers–writers

- The two-producer, two-consumer test with capacity 1 produced and consumed
  IDs 1 through 7 exactly once. The count was 7 and the checksum was 28.
- In the readers–writers test, four readers and two writers each executed
  12 operations. The final record was 24. The trace was checked for writer
  exclusivity and for readers starting only when no writer was waiting.

## Dining philosophers

With five philosophers, 20 meals each and seed 7, every philosopher
completed every meal under both ordered and waiter strategies.

| Strategy | Meals | Longest observed wait |
|---|---:|---:|
| Ordered | 100/100 | 0.000853 s |
| Waiter | 100/100 | 0.000930 s |

The ordered strategy prevents circular wait by taking forks in index order.
The waiter limits seats to four so all five philosophers cannot hold their
first fork at once. The measurements describe one run per strategy. The
implementation provides no FIFO ordering guarantee for blocked workers.

The naive strategy stalled for 2.016 seconds and exited with status 2. P0
held F0 and waited for F1, P1 held F1 and waited for F2, P2 held F2 and waited
for F3, P3 held F3 and waited for F4, and P4 held F4 and waited for F0.

## Banker, detection and variant

- The Classroom Banker example gave Available `3 3 2` and safe sequence
  `T1 T3 T0 T2 T4`. The test covers granted, exceeds need, unavailable and
  unsafe, with a later grant proving the unsafe attempt left state intact.
- Detection verified a safe case and a deadlock with three processes. T2
  held one resource unit, tied with T1 for the fewest. Its higher PID made
  it the victim. Detection then reported `NO DEADLOCK`.
- The Classroom variant choices, eight workload rows and 30 page references
  matched the fixture outputs. The personal variant is HRRN,
  readers–writers, buddy allocation and LFU.

`make test` and `make asan` each passed 35 checks. `make tsan` passed the
five safe synchronization checks. The two intentionally unsafe demonstrations
run in the regular and address/undefined sanitizer suites.
