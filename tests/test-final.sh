#!/bin/sh
set -eu

minios=${MINIOS:-./minios}
work=$(mktemp -d)
trap 'rm -f "$work/out" "$work/err" "$work/gantt"; rmdir "$work"' EXIT

check() {
    name=$1
    shift
    if "$@"; then
        printf 'PASS %s\n' "$name"
    else
        printf 'FAIL %s\n' "$name" >&2
        cat "$work/err" >&2
        exit 1
    fi
}

run() {
    "$minios" "$@" > "$work/out" 2> "$work/err" && test ! -s "$work/err"
}

exact() {
    expected=$1
    shift
    run "$@" && diff -u "$expected" "$work/out"
}

row() {
    expected=$1
    shift
    run "$@" && grep -Fxq "$expected" "$work/out"
}

invalid() {
    status=0
    "$minios" "$@" > "$work/out" 2> "$work/err" || status=$?
    test "$status" -eq 1 && test ! -s "$work/out" &&
    test "$(wc -l < "$work/err")" -eq 1
}

unassigned() {
    status=0
    "$minios" "$@" > "$work/out" 2> "$work/err" || status=$?
    test "$status" -eq 1 && test ! -s "$work/err" &&
    test "$(cat "$work/out")" = 'not implemented'
}

gantt() {
    expected=$1
    shift
    run sched "$@" &&
    head -n 1 "$work/out" > "$work/gantt" &&
    diff -u "$expected" "$work/gantt"
}

faults() {
    count=$1
    policy=$2
    frames=$3
    file=$4
    row "Page faults: $count" mem page -a "$policy" -f "$frames" --pages "$file"
}

check 'A variant HRRN Classroom Gantt' gantt tests/sched-hrrn.gantt -a hrrn tests/sched-rr.txt
check 'A personal SRTF prediction' gantt tests/sched-personal-srtf.gantt -a srtf tests/variant27.workload
check 'A personal SRTF mean waiting prediction' row 'Average waiting: 32.00' sched -a srtf tests/variant27.workload
check 'C1 predicted independent Banker request' row 'REQ T3 0 1 1: GRANTED' deadlock bank tests/bank-prediction.txt
check 'D2 personal LRU prediction' faults 19 lru 3 tests/mem-personal-pages.txt
check 'D2 personal LFU prediction' faults 22 lfu 3 tests/mem-personal-pages.txt
check 'D1 first fit uses the first adequate hole' row '[0-6 P5][7-9 FREE][10-15 P2][16-23 FREE][24-29 P4][30-49 FREE]' \
    mem alloc -a first -m 50 tests/mem-alloc-fits.txt
check 'D1 best fit uses the smallest adequate hole' row '[0-9 FREE][10-15 P2][16-22 P5][23-23 FREE][24-29 P4][30-49 FREE]' \
    mem alloc -a best -m 50 tests/mem-alloc-fits.txt
check 'D1 worst fit uses the largest adequate hole' row '[0-9 FREE][10-15 P2][16-23 FREE][24-29 P4][30-36 P5][37-49 FREE]' \
    mem alloc -a worst -m 50 tests/mem-alloc-fits.txt
check 'D1 allocation failure preserves the map and frees merge' row '[0-23 FREE][24-29 P4][30-36 P5][37-49 FREE]' \
    mem alloc -a worst -m 50 tests/mem-alloc-fits.txt
check 'D1 buddy Classroom split, merge and fragmentation' exact tests/mem-buddy.out \
    mem alloc -a buddy -m 64 tests/mem-buddy.txt
check 'D1 buddy rejects a non-power-of-two pool' invalid mem alloc -a buddy -m 63 tests/mem-buddy.txt
check 'D2 address translation and LRU trace' exact tests/mem-logical.out \
    mem page -a lru -f 2 -p 16 --trace tests/mem-logical.txt
check 'D2 Classroom FIFO faults' faults 15 fifo 3 tests/mem-classroom-pages.txt
check 'D2 Classroom LRU faults' faults 12 lru 3 tests/mem-classroom-pages.txt
check 'D2 Classroom OPT faults' faults 9 opt 3 tests/mem-classroom-pages.txt
check 'D2 Classroom LFU faults' faults 13 lfu 3 tests/mem-classroom-pages.txt
check 'D2 Belady with three frames' faults 9 fifo 3 tests/mem-belady.txt
check 'D2 Belady with four frames' faults 10 fifo 4 tests/mem-belady.txt
check 'D2 OPT evicts the lower page number on a tie' row 'page=3 FAULT victim=1 frames=[2 3]' \
    mem page -a opt -f 2 --pages --trace tests/mem-opt-tie.txt
check 'D2 LFU evicts the earliest loaded page on a tie' row 'page=4 FAULT victim=7 frames=[4 2]' \
    mem page -a lfu -f 2 --pages --trace tests/mem-lfu-tie.txt
check 'D2 rejects simultaneous --pages and -p' invalid \
    mem page -a lfu -f 2 -p 16 --pages tests/mem-lfu-tie.txt
check 'Capstone Classroom admission, requests, release, Gantt and metrics' exact tests/run-classroom.out \
    run tests/run-classroom.txt
check 'Capstone IDLE and head-of-line memory admission' exact tests/run-admission.out \
    run tests/run-admission.txt
check 'Capstone rejects a maximum above total resources' invalid run tests/run-invalid.txt
check 'Unassigned variant reports not implemented' unassigned \
    mem page -a clock -f 2 --pages tests/mem-lfu-tie.txt
check 'Unselected filesystem capstone reports not implemented' unassigned fs ls unused.img
