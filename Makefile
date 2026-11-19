CC = gcc
CFLAGS = -std=c11 -Wall -Wextra -pthread
LDLIBS = -lm

.PHONY: all test clean

all: minios

minios: src/main.c sched/fcfs.c sched/fcfs.h
	$(CC) $(CPPFLAGS) $(CFLAGS) $(LDFLAGS) -o $@ src/main.c sched/fcfs.c $(LDLIBS)

test: minios
	sh tests/test-fcfs.sh

clean:
	rm -f minios
