CC = gcc
CFLAGS = -std=c11 -Wall -Wextra -pthread
LDLIBS = -lm
SOURCES = src/main.c sched/scheduler.c
HEADERS = sched/scheduler.h

.PHONY: all test asan clean

all: minios

minios: $(SOURCES) $(HEADERS)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(LDFLAGS) -o $@ $(SOURCES) $(LDLIBS)

test: minios
	sh tests/test-scheduler.sh

minios-asan: $(SOURCES) $(HEADERS)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(LDFLAGS) -g -fsanitize=address,undefined \
		-fno-sanitize-recover=all -fno-omit-frame-pointer -no-pie -o $@ $(SOURCES) $(LDLIBS)

asan: minios-asan
	MINIOS=./minios-asan sh tests/test-scheduler.sh

clean:
	rm -f minios minios-asan
