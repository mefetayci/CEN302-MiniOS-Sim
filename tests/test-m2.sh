#!/bin/sh
set -eu

minios=${MINIOS:-./minios}
work=$(mktemp -d)
trap 'rm -f "$work/output" "$work/error" "$work/puts" "$work/takes" "$work/expected"; rmdir "$work"' EXIT

check() {
    name=$1
    shift
    if "$@" ; then
        printf 'PASS %s\n' "$name"
    else
        printf 'FAIL %s\n' "$name" >&2
        cat "$work/error" >&2
        exit 1
    fi
}

run() {
    "$minios" "$@" > "$work/output" 2> "$work/error" && test ! -s "$work/error"
}

exact() {
    expected=$1
    shift
    run "$@" && diff -u "$expected" "$work/output"
}

safe_counter() {
    run sync race -t 4 -n 1000 &&
    grep -qx 'Expected: 4000' "$work/output" &&
    grep -qx 'Actual: 4000' "$work/output" &&
    grep -Eq '^Elapsed: [0-9]+\.[0-9]+ s$' "$work/output"
}

unsafe_counter() {
    run sync race -t 2 -n 1 --unsafe &&
    grep -qx 'Expected: 2' "$work/output" &&
    grep -qx 'Actual: 1' "$work/output"
}

bounded_buffer() {
    run sync pc -p 2 -c 2 -b 1 -n 7 --seed 7 || return 1
    grep -qx 'Consumed: 7/7' "$work/output" &&
    grep -qx 'Checksum: 28/28' "$work/output" &&
    grep -qx VERIFIED "$work/output" || return 1
    awk '$3 == "put" { print $5 }' "$work/output" | sort -n > "$work/puts"
    awk '$3 == "take" { print $5 }' "$work/output" | sort -n > "$work/takes"
    printf '%s\n' 1 2 3 4 5 6 7 > "$work/expected"
    diff -u "$work/expected" "$work/puts" &&
    diff -u "$work/expected" "$work/takes" &&
    awk '/ (put|take) item / && $6 !~ /^\(count=[01]\/1\)$/ { exit 1 }' "$work/output"
}

safe_philosophers() {
    run sync philo -n 5 -m 3 --strategy "$1" --seed 7 &&
    test "$(grep -Ec '^P[0-4] meals: 3/3;' "$work/output")" -eq 5 &&
    grep -q '^Longest waiting time:' "$work/output" &&
    grep -qx VERIFIED "$work/output"
}

naive_philosophers() {
    status=0
    "$minios" sync philo -n 5 -m 1 --strategy naive --seed 7 \
        > "$work/output" 2> "$work/error" || status=$?
    test "$status" -eq 2 && test ! -s "$work/error" &&
    grep -qx 'DEADLOCK suspected' "$work/output" &&
    test "$(grep -Ec '^P[0-4] holds F[0-4]; waits for F[0-4]$' "$work/output")" -eq 5
}

readers_writers() {
    run sync rw -r 4 -w 2 -n 12 --seed 8 || return 1
    grep -qx 'Record: 24/24' "$work/output" &&
    grep -qx VERIFIED "$work/output" &&
    grep -q '^Longest writer wait:' "$work/output" &&
    test "$(grep -c 'begin read' "$work/output")" -eq 48 &&
    test "$(grep -c 'begin write' "$work/output")" -eq 24 &&
    awk '/begin read/ && ($0 !~ /writer=0,/ || $0 !~ /waiting_writers=0\)$/) { exit 1 }
         /begin write/ && ($0 !~ /readers=0,/ || $0 !~ /writer=1,/) { exit 1 }' "$work/output"
}

invalid_arguments() {
    status=0
    "$minios" sync pc -p 63 -c 2 -b 1 -n 7 > "$work/output" 2> "$work/error" || status=$?
    test "$status" -eq 1 && test ! -s "$work/output" &&
    test "$(wc -l < "$work/error")" -eq 1
}

check 'B1 safe shared counter' safe_counter
check 'B2 bounded buffer capacity 1 and exactly-once item IDs' bounded_buffer
check 'B3 ordered philosophers' safe_philosophers ordered
check 'B3 waiter philosophers' safe_philosophers waiter
check 'B4 writer-preference readers-writers and invariants' readers_writers

if [ "${1:-}" = --safe-sync ]; then
    exit 0
fi

check 'B1 unsafe lost update' unsafe_counter
check 'B3 naive deadlock watchdog exit 2' naive_philosophers
check 'sync rejects an excessive worker count' invalid_arguments
check 'C1 Classroom Banker four outcomes and state rollback' exact \
    tests/bank-classroom.out deadlock bank tests/bank-classroom.txt
check 'C2 no deadlock' exact tests/detect-none.out deadlock detect tests/detect-none.txt
check 'C2 victim with fewest held resources and higher PID tie-break' exact \
    tests/detect-victim.out deadlock detect tests/detect-victim.txt
check 'Classroom variant choices' exact tests/variant-classroom.out variant 220201047
check 'Classroom variant workload draw order' exact tests/variant-classroom.workload \
    variant 220201047 --workload
check 'Classroom variant page references' exact tests/variant-classroom.refs \
    variant 220201047 --refs
