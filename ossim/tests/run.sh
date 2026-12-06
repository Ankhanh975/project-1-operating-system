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
check "Paging: Clock, 3 frames -> 6 faults (hand-computed second-chance case)" \
      "$BIN workloads/paging_clock.txt --frames 3 --replace clock" "page_faults=6"
check "Paging: Clock hand case, FIFO comparison -> 5 faults" \
      "$BIN workloads/paging_clock.txt --frames 3 --replace fifo" "page_faults=5"
check "Paging: Clock hand case, LRU comparison -> 7 faults" \
      "$BIN workloads/paging_clock.txt --frames 3 --replace lru" "page_faults=7"

check "Disk: SSTF, head 53 -> 236" \
      "$BIN workloads/disk_textbook.txt --no-paging --head 53 --disk sstf" "head_movement=236"
check "Disk: SCAN moving down, head 53 -> 236" \
      "$BIN workloads/disk_textbook.txt --no-paging --head 53 --direction down --disk scan" "head_movement=236"
check "Disk: C-LOOK moving up, head 53 -> 322" \
      "$BIN workloads/disk_textbook.txt --no-paging --head 53 --direction up --disk clook" "head_movement=322"

# --- RAID-0 striping theme -------------------------------------------------
check "Two striped disks serve independent requests in parallel" \
      "$BIN workloads/striping_two_disks.txt --no-paging --cylinders 2 --disks 2 --seek-cost 0 --transfer-cost 3" \
      "ticks=5 finished=2/2"
check_contains "Two-way striping maps cylinder 0 to disk 0" \
      "$BIN workloads/striping_two_disks.txt --no-paging --cylinders 2 --disks 2 --seek-cost 0 --transfer-cost 3" \
      "disk0_requests=1"
check_contains "Two-way striping maps cylinder 1 to disk 1" \
      "$BIN workloads/striping_two_disks.txt --no-paging --cylinders 2 --disks 2 --seek-cost 0 --transfer-cost 3" \
      "disk1_requests=1"
check "Three-way striping maps requests to three independent disks" \
      "$BIN workloads/striping_three_disks.txt --no-paging --cylinders 3 --disks 3 --seek-cost 0 --transfer-cost 3" \
      "ticks=6 finished=3/3"
check_contains "Three-way striping uses all three disks" \
      "$BIN workloads/striping_three_disks.txt --no-paging --cylinders 3 --disks 3 --seek-cost 0 --transfer-cost 3" \
      "disk0_requests=1 disk0_movement=0 disk0_head=0"
check_contains "Three-way striping maps the second request to disk 1" \
      "$BIN workloads/striping_three_disks.txt --no-paging --cylinders 3 --disks 3 --seek-cost 0 --transfer-cost 3" \
      "disk1_requests=1 disk1_movement=0 disk1_head=0"
check_contains "Three-way striping maps the third request to disk 2" \
      "$BIN workloads/striping_three_disks.txt --no-paging --cylinders 3 --disks 3 --seek-cost 0 --transfer-cost 3" \
      "disk2_requests=1 disk2_movement=0 disk2_head=0"
check "One disk keeps the same requests serialized by default" \
      "$BIN workloads/striping_two_disks.txt --no-paging --cylinders 2 --seek-cost 0 --transfer-cost 3" \
      "ticks=7 finished=2/2"

# --- workload generator ----------------------------------------------------
generated_a=$(mktemp "${TMPDIR:-/tmp}/ossim-generated.XXXXXX")
generated_b=$(mktemp "${TMPDIR:-/tmp}/ossim-generated.XXXXXX")
trap 'rm -f "$generated_a" "$generated_b"' 0 HUP INT TERM
if python3 tools/generate_workload.py --seed 2040 --processes 3 --bursts 2 \
        --output "$generated_a" &&
   python3 tools/generate_workload.py --seed 2040 --processes 3 --bursts 2 \
        --output "$generated_b" &&
   cmp -s "$generated_a" "$generated_b"; then
    generated_output=$("$BIN" "$generated_a" --frames 4 2>&1) || true
    if echo "$generated_output" | grep -qw "finished=3/3"; then
        echo "PASS  Workload generator is deterministic and creates runnable workloads"
        pass=$((pass + 1))
    else
        echo "FAIL  Workload generator is deterministic and creates runnable workloads"
        echo "$generated_output" | sed 's/^/      /'
        fail=1
    fi
else
    echo "FAIL  Workload generator is deterministic and creates runnable workloads"
    fail=1
fi

echo "---"
echo "$pass passed, $skip skipped (not implemented yet), $([ $fail = 0 ] && echo 0 || echo some) failed"
exit $fail
