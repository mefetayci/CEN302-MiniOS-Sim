#!/bin/sh
set -eu

actual=$(mktemp)
trap 'rm -f "$actual"' EXIT

check() {
    expected=$1
    shift
    if ./minios sched -a fcfs "$@" > "$actual" && diff -u "$expected" "$actual"; then
        printf 'PASS %s\n' "$expected"
    else
        printf 'FAIL %s\n' "$expected"
        return 1
    fi
}

check tests/sched-single.gantt tests/sched-single.txt
check tests/sched-io.gantt tests/sched-io.txt
check tests/sched-io.csv --csv tests/sched-io.txt
check tests/sched-tie.gantt tests/sched-tie.txt
