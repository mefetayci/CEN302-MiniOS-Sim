CC = gcc
CFLAGS = -std=c11 -Wall -Wextra -pthread
LDLIBS = -lm
TSAN_LAUNCH ?= setarch $(shell uname -m) -R
SOURCES = src/main.c src/variant.c sched/scheduler.c deadlock/deadlock.c \
          sync/sync.c sync/race_buffer.c sync/philosophers.c sync/readers_writers.c \
          common/input.c deadlock/banker.c mem/allocate.c mem/pool.c mem/paging.c \
          run/kernel.c run/kernel_input.c
HEADERS = src/variant.h sched/scheduler.h deadlock/deadlock.h sync/sync.h \
          common/input.h deadlock/banker.h mem/memory.h mem/pool.h run/kernel.h run/kernel_types.h

.PHONY: all test asan tsan clean

all: minios

minios: $(SOURCES) $(HEADERS)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(LDFLAGS) -o $@ $(SOURCES) $(LDLIBS)

test: minios
	sh tests/test-scheduler.sh
	sh tests/test-m2.sh
	sh tests/test-final.sh

minios-asan: $(SOURCES) $(HEADERS)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(LDFLAGS) -g -fsanitize=address,undefined \
		-fno-sanitize-recover=all -fno-omit-frame-pointer -no-pie -o $@ $(SOURCES) $(LDLIBS)

asan: minios-asan
	MINIOS=./minios-asan sh tests/test-scheduler.sh
	MINIOS=./minios-asan sh tests/test-m2.sh
	MINIOS=./minios-asan sh tests/test-final.sh

minios-tsan: $(SOURCES) $(HEADERS)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(LDFLAGS) -g -O1 -fsanitize=thread \
		-fno-omit-frame-pointer -no-pie -o $@ $(SOURCES) $(LDLIBS)

tsan: minios-tsan
	$(TSAN_LAUNCH) env MINIOS=./minios-tsan TSAN_OPTIONS=halt_on_error=1 sh tests/test-m2.sh --safe-sync

clean:
	rm -f minios minios-asan minios-tsan
