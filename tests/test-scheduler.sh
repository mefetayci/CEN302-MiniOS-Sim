#!/bin/sh
set -eu

minios=${MINIOS:-./minios}
actual=$(mktemp)
output=$(mktemp)
trap 'rm -f "$actual" "$output"' EXIT
failed=0

check() {
    expected=$1
    format=$2
    shift 2
    if "$minios" sched "$@" > "$output"; then
        case "$format" in
            gantt) sed -n '/^|/p' "$output" > "$actual" ;;
            trace) sed -n '/^t=/p' "$output" > "$actual" ;;
            exact) cp "$output" "$actual" ;;
        esac
        if diff -u "$expected" "$actual"; then
            printf 'PASS %s\n' "$expected"
            return
        fi
    fi
    printf 'FAIL %s\n' "$expected"
    failed=1
}

check tests/sched-single.gantt gantt -a fcfs tests/sched-single.txt
check tests/sched-io.gantt gantt -a fcfs tests/sched-io.txt
check tests/sched-io.csv exact -a fcfs --csv tests/sched-io.txt
check tests/sched-io.trace trace -a fcfs --trace tests/sched-io.txt
check tests/sched-tie.gantt gantt -a fcfs tests/sched-tie.txt
check tests/sched-tie-prio.gantt gantt -a prio tests/sched-tie.txt
check tests/sched-prio-equal.gantt gantt -a prio tests/sched-prio-equal.txt
check tests/sched-sjf.csv exact -a sjf --csv tests/sched-rr.txt
check tests/sched-srtf.csv exact -a srtf --csv tests/sched-rr.txt
check tests/sched-rr.gantt gantt -a rr -q 2 tests/sched-rr.txt
check tests/sched-rr.trace trace -a rr -q 2 --trace tests/sched-rr.txt
check tests/sched-rr.csv exact -a rr -q 2 --trace --csv tests/sched-rr.txt
check tests/sched-rr.summary exact -a rr -q 2 tests/sched-rr.txt
check tests/sched-rr-boundary.gantt gantt -a rr tests/sched-rr-boundary.txt
check tests/sched-rr-boundary.trace trace -a rr --trace tests/sched-rr-boundary.txt
check tests/sched-prio.csv exact -a prio --csv tests/sched-aging.txt
check tests/sched-aging.csv exact -a prio --aging 2 --csv tests/sched-aging.txt
check tests/sched-switch.csv exact -a fcfs -c 1 --csv tests/sched-io.txt
check tests/sched-switch-prio.csv exact -a prio -c 3 --csv tests/sched-switch-prio.txt
check tests/sched-compare.tsv exact --compare -q 2 tests/sched-rr.txt
if "$minios" sched -a fcfs tests/sched-invalid.txt > "$output" 2> "$actual"; then
    status=0
else
    status=$?
fi
if [ "$status" -eq 1 ] && [ ! -s "$output" ] && [ "$(wc -l < "$actual")" -eq 1 ] &&
   [ -n "$(cat "$actual")" ]; then
    printf 'PASS %s\n' tests/sched-invalid.txt
else
    printf 'FAIL %s\n' tests/sched-invalid.txt
    failed=1
fi
exit "$failed"
