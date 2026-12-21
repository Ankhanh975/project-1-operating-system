#!/bin/sh
# Tests against hand-computed textbook and checkpoint numbers.
#
# A check whose command stops with "not implemented yet" prints SKIP: the
# expected value is already here, waiting for your implementation. Every SKIP
# must have become PASS by the deadline of its checkpoint.
BIN=./ossim
fail=0; pass=0; skip=0

check() {   # check <description> <command> <expected-word>
    out=$($2 2>&1) || true
    if echo "$out" | grep -q "not implemented yet"; then
        echo "SKIP  $1"; skip=$((skip + 1))
    elif echo "$out" | grep -qw -- "$3"; then
        echo "PASS  $1"; pass=$((pass + 1))
    else
        echo "FAIL  $1"; echo "      expected: $3"; echo "$out" | sed 's/^/      /'; fail=1
    fi
}

check_contains() {   # check_contains <description> <command> <expected-text>
    out=$($2 2>&1) || true
    if echo "$out" | grep -q "not implemented yet"; then
        echo "SKIP  $1"; skip=$((skip + 1))
    elif echo "$out" | grep -Fq -- "$3"; then
        echo "PASS  $1"
        pass=$((pass + 1))
    else
        echo "FAIL  $1"; echo "      expected: $3"; echo "$out" | sed 's/^/      /'; fail=1
    fi
}

# --- reference policies (must pass from day one) --------------------------
check "FCFS textbook example: avg waiting 17.00" \
      "$BIN workloads/basic.txt --sched fcfs --no-paging" "avg_waiting=17.00"

check "RR q=4 textbook example: avg waiting 5.67" \
      "$BIN workloads/basic.txt --sched rr --quantum 4 --no-paging" "avg_waiting=5.67"

check "RR q=4: context switches = 4 (P1,P2,P3,P1)" \
      "$BIN workloads/basic.txt --sched rr --quantum 4 --no-paging" "context_switches=4"

check "Paging: P1 alone, FIFO, 3 frames -> 15 faults (textbook Sec. 10.4.2)" \
      "$BIN workloads/paging_p1.txt --frames 3 --replace fifo" "page_faults=15"

check "Disk: FCFS, head 53 -> 640 cylinders (textbook Sec. 11.2.1)" \
      "$BIN workloads/disk_textbook.txt --no-paging --head 53 --disk fcfs" "head_movement=640"

check "Producer/consumer completes" \
      "$BIN workloads/producer_consumer.txt --sched rr --quantum 2 --no-paging" "finished=2/2"

check "Deadlock workload without detection: A and B stall, C finishes" \
      "$BIN workloads/deadlock.txt --sched rr --quantum 2 --max-ticks 60 --no-paging" "finished=1/3"

check "Mixed workload finishes" \
      "$BIN workloads/mixed.txt --sched rr --quantum 3 --frames 6" "finished=4/4"

check "Mixed workload finishes with 1 frame (faults wait for a frame)" \
      "$BIN workloads/mixed.txt --sched rr --quantum 3 --frames 1" "finished=4/4"

# --- checkpoint 1 ----------------------------------------------------------
check "Deadlock detection reports A and B (pids 1 2)" \
      "$BIN workloads/deadlock.txt --sched rr --quantum 2 --deadlock-every 5 --max-ticks 60 --no-paging" "pids: 1 2"

check "Multi-instance deadlock reports A and B" \
      "$BIN workloads/deadlock_multi.txt --deadlock-every 1 --max-ticks 10 --no-paging" "pids: 1 2"

# Hand-computed results for arrivals.txt; compare waiting/response, dispatch
# behavior, and Gantt segments rather than merely checking termination.
check "FCFS arrivals: waiting 14.83, response 10.17" \
      "$BIN workloads/arrivals.txt --sched fcfs --no-paging --gantt" "avg_waiting=14.83 avg_response=10.17"
check_contains "FCFS arrivals: starts J1 and runs through t=6" \
      "$BIN workloads/arrivals.txt --sched fcfs --no-paging --gantt" "[0-6] P1"

check "RR q=2 arrivals: waiting 18.33, response 3.17" \
      "$BIN workloads/arrivals.txt --sched rr --quantum 2 --no-paging --gantt" "avg_waiting=18.33 avg_response=3.17"
check_contains "RR q=2 arrivals: first slice is J1" \
      "$BIN workloads/arrivals.txt --sched rr --quantum 2 --no-paging --gantt" "[0-1] P1"

check "SJF arrivals: waiting 10.00, response 9.00" \
      "$BIN workloads/arrivals.txt --sched sjf --no-paging --gantt" "avg_waiting=10.00 avg_response=9.00"
check_contains "SJF arrivals: first job runs non-preemptively" \
      "$BIN workloads/arrivals.txt --sched sjf --no-paging --gantt" "[0-6] P1"

check "SRTF arrivals: waiting 9.83, response 9.00" \
      "$BIN workloads/arrivals.txt --sched srtf --no-paging --gantt" "avg_waiting=9.83 avg_response=9.00"
check_contains "SRTF arrivals: equal remaining time does not preempt J1" \
      "$BIN workloads/arrivals.txt --sched srtf --no-paging --gantt" "[0-6] P1"
check_contains "SRTF arrivals: J3 preempts J5 when strictly shorter" \
      "$BIN workloads/arrivals.txt --sched srtf --no-paging --gantt" "[16-16] P5 | [17-19] P3"

check "PRIO arrivals: waiting 12.83, response 8.33" \
      "$BIN workloads/arrivals.txt --sched prio --quantum 2 --no-paging --gantt" "avg_waiting=12.83 avg_response=8.33"
check_contains "PRIO arrivals: highest-priority J2 preempts J1" \
      "$BIN workloads/arrivals.txt --sched prio --quantum 2 --no-paging --gantt" "[0-1] P1"

check "MLFQ arrivals: waiting 15.00, response 0.00" \
      "$BIN workloads/arrivals.txt --sched mlfq --quantum 2 --no-paging --gantt" "avg_waiting=15.00 avg_response=0.00"
check_contains "MLFQ arrivals: starts with J1 at level 0" \
      "$BIN workloads/arrivals.txt --sched mlfq --quantum 2 --no-paging --gantt" "[0-1] P1"
check_contains "MLFQ arrivals: tick-20 boost resets the running quantum" \
      "$BIN workloads/arrivals.txt --sched mlfq --quantum 2 --no-paging --gantt" "[19-21] P5 | [22-23] P1"

check "PRIO q=2 rotates equal priorities" \
      "$BIN workloads/prio_ties.txt --sched prio --quantum 2 --no-paging --gantt" "avg_waiting=4.50 avg_response=1.00"
check_contains "PRIO q=2 tie order is round robin" \
      "$BIN workloads/prio_ties.txt --sched prio --quantum 2 --no-paging --gantt" "[0-1] P1 | [2-3] P2 | [4-5] P1"

for s in sjf srtf prio mlfq; do
    check "Producer/consumer completes under $s" \
          "$BIN workloads/producer_consumer.txt --sched $s --quantum 2 --no-paging" "finished=2/2"
done

# --- checkpoint 2 ----------------------------------------------------------
check "Paging: LRU, 3 frames -> 12 faults (textbook Sec. 10.4.4)" \
      "$BIN workloads/paging_p1.txt --frames 3 --replace lru" "page_faults=12"
# TODO: a Clock case you computed by hand (the textbook has none, make one).
check "Paging: Clock, 3 frames -> 14 faults" \
      "$BIN workloads/paging_p1.txt --frames 3 --replace clock" "page_faults=14"

check "Disk: SSTF, head 53 -> 236" \
      "$BIN workloads/disk_textbook.txt --no-paging --head 53 --disk sstf" "head_movement=236"
check "Disk: SCAN moving down, head 53 -> 236" \
      "$BIN workloads/disk_textbook.txt --no-paging --head 53 --direction down --disk scan" "head_movement=236"
check "Disk: C-LOOK moving up, head 53 -> 322" \
      "$BIN workloads/disk_textbook.txt --no-paging --head 53 --direction up --disk clook" "head_movement=322"

# Own cases, computed by hand before running ossim. The traces are in the
# workload files and in CHECKPOINT2.md, Appendix A.
# paging_own.txt: 16 references, 4 frames. Expected faults FIFO 14, LRU 12,
# Clock 13 (Clock gives a second chance at reference 7, and evicts a page
# that was just used at reference 14).
check "Paging (own case): FIFO, 4 frames -> 14 faults" \
      "$BIN workloads/paging_own.txt --frames 4 --replace fifo" "page_faults=14"
check "Paging (own case): LRU, 4 frames -> 12 faults" \
      "$BIN workloads/paging_own.txt --frames 4 --replace lru" "page_faults=12"
check "Paging (own case): Clock, 4 frames -> 13 faults" \
      "$BIN workloads/paging_own.txt --frames 4 --replace clock" "page_faults=13"
# disk_busy.txt: C and D arrive while the disk serves the first request.
# Head 50 moving up; the expected movement and average wait of each policy:
check "Disk (own case, busy disk): FCFS -> 220 cylinders, wait 8.25" \
      "$BIN workloads/disk_busy.txt --no-paging --head 50 --disk fcfs" "head_movement=220 avg_disk_wait=8.25"
check "Disk (own case, busy disk): SSTF -> 150 cylinders, wait 4.50" \
      "$BIN workloads/disk_busy.txt --no-paging --head 50 --disk sstf" "head_movement=150 avg_disk_wait=4.50"
check "Disk (own case, busy disk): SCAN up -> 338 cylinders, wait 17.75" \
      "$BIN workloads/disk_busy.txt --no-paging --head 50 --direction up --disk scan" "head_movement=338 avg_disk_wait=17.75"
check "Disk (own case, busy disk): C-LOOK up -> 230 cylinders, wait 12.00" \
      "$BIN workloads/disk_busy.txt --no-paging --head 50 --direction up --disk clook" "head_movement=230 avg_disk_wait=12.00"

# --- RAID-0 striping theme -------------------------------------------------
check "Two striped disks serve independent requests in parallel" \
      "$BIN workloads/striping_two_disks.txt --no-paging --cylinders 2 --disks 2 --seek-cost 0 --transfer-cost 3" \
      "ticks=5 finished=2/2"
check "Three-way striping maps requests to three independent disks" \
      "$BIN workloads/striping_three_disks.txt --no-paging --cylinders 3 --disks 3 --seek-cost 0 --transfer-cost 3" \
      "ticks=6 finished=3/3"
check "One disk keeps the same requests serialized by default" \
      "$BIN workloads/striping_two_disks.txt --no-paging --cylinders 2 --seek-cost 0 --transfer-cost 3" \
      "ticks=7 finished=2/2"

# --- workload generator (checkpoint 2) --------------------------------------
# gen/wlgen writes random workloads (see gen/README.md). Its checks need no
# hand-computed numbers: the same seed must give the same file, and ossim must
# finish every process of every generated workload.
GEN=./gen/wlgen
tmp=${TMPDIR:-/tmp}/ossim_gen_$$.txt

ok()  { echo "PASS  $1"; pass=$((pass + 1)); }        # ok <description>
bad() { echo "FAIL  $1"; echo "      $2"; fail=1; }   # bad <description> <reason>
nth() { shift $(($1 + 1)); echo "$1"; }               # nth <i> <word0> <word1> ...

if [ ! -x "$GEN" ]; then
    echo "SKIP  Generator: $GEN is not built (run make)"; skip=$((skip + 1))
else
    # Same seed, same file; another seed, another file.
    a=$($GEN --seed 42 --lock-prob 20 --disk-pattern local)
    b=$($GEN --seed 42 --lock-prob 20 --disk-pattern local)
    c=$($GEN --seed 43 --lock-prob 20 --disk-pattern local)
    name="Generator: the same seed gives the same file, another seed another file"
    if [ "$a" = "$b" ] && [ "$a" != "$c" ]; then ok "$name"
    else bad "$name" "seed 42 gave two different files, or seed 43 gave the same file"; fi

    # Every sample in workloads/gen/ is exactly what the command in its header
    # writes, and ossim finishes every process of it.
    differ=""; unfinished=""
    for f in workloads/gen/*.txt; do
        args=$(sed -n 's/^#   gen\/wlgen //p' "$f")
        $GEN $args | cmp -s - "$f" || differ="$differ $f"
        $BIN "$f" --frames 16 --sched rr --quantum 3 | grep -q 'finished=\([0-9]*\)/\1 ' ||
            unfinished="$unfinished $f"
    done
    name="Generator: each file in workloads/gen/ is rewritten exactly by the command in its header"
    if [ -z "$differ" ]; then ok "$name"; else bad "$name" "different:$differ"; fi
    name="Generator: ossim finishes every file in workloads/gen/"
    if [ -z "$unfinished" ]; then ok "$name"; else bad "$name" "unfinished:$unfinished"; fi

    # 100 seeds for each replacement policy. Seed i uses CPU scheduler i mod 6,
    # disk scheduler i mod 4 and disk pattern i mod 3, so every combination of
    # policies runs. A policy that is not implemented yet makes the check SKIP.
    for r in fifo lru clock; do
        name="Generator: 100 seeds with --replace $r, every process finishes"
        i=1; failed=""; missing=no
        while [ $i -le 100 ]; do
            s=$(nth $((i % 6)) fcfs rr sjf srtf prio mlfq)
            d=$(nth $((i % 4)) fcfs sstf scan clook)
            p=$(nth $((i % 3)) random local sequential)
            $GEN --seed $i --procs 8 --lock-prob 20 --disk-pattern $p --output "$tmp"
            out=$($BIN "$tmp" --sched $s --quantum 3 --frames 16 --replace $r --disk $d 2>&1)
            if echo "$out" | grep -q "not implemented yet"; then missing=yes; break; fi
            echo "$out" | grep -q 'finished=8/8 ' || failed="$failed $i($s,$d,$p)"
            i=$((i + 1))
        done
        if [ $missing = yes ]; then echo "SKIP  $name"; skip=$((skip + 1))
        elif [ -z "$failed" ]; then ok "$name"
        else bad "$name" "unfinished seeds:$failed"; fi
    done
    rm -f "$tmp"

    # Invalid command lines must stop the generator with an error.
    rejected=0
    for args in "--procs 0" "--cpu-min 9 --cpu-max 2" "--disk-pattern zigzag" "--seed -1" "--bogus 1"; do
        $GEN $args > /dev/null 2>&1 || rejected=$((rejected + 1))
    done
    name="Generator: rejects invalid options"
    if [ $rejected = 5 ]; then ok "$name"; else bad "$name" "only $rejected of 5 invalid command lines failed"; fi
fi

echo "---"
echo "$pass passed, $skip skipped (not implemented yet), $([ $fail = 0 ] && echo 0 || echo some) failed"
exit $fail
