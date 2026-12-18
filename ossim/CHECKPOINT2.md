# Checkpoint 2: progress report and design note

**COMP2040 Operating Systems, group project `ossim` - progress report 2 (Week 12)**

| Member | Student ID |
|---|---|
| Nguyen Huy An Khanh | *to be filled in the submitted PDF* |
| Daniela Méndez Ramírez | *to be filled in the submitted PDF* |
| Pham Duy Phat | *to be filled in the submitted PDF* |

- **Group:** 06
- **Repository:** <https://github.com/Ankhanh975/project-1-operating-system>
- **Commit of the zip:** *the commit hash of `main` when the zip is made*

## Abstract

This checkpoint adds memory and storage to the simulator: LRU and Clock page
replacement, SSTF, SCAN and C-LOOK disk scheduling, and a workload generator
(`gen/wlgen`) that writes reproducible random workloads. Every textbook check
of Checkpoint 2 passes (FIFO 15 and LRU 12 faults; head movement 640, 236, 236
and 322), together with our own hand-computed cases for Clock and for a disk
that receives requests while it is busy. LRU and Clock are in pull request #2,
which is not merged yet, so on `main` their five checks still show SKIP; with
its code all 52 checks pass. The theme is number 6, striping across two disks
(RAID-0), switched on with `--disks N`.

## 1. Introduction

Checkpoint 1 covered the CPU schedulers and deadlock detection. Checkpoint 2
covers paging and the disk: two replacement policies, three disk schedulers,
a workload generator, and the tests that check them against hand-computed
values. Changes since Checkpoint 1:

- The disk module now supports several disks, each with its own queue, head
  and direction (`--disks N`, default 1). This is the base of the theme.
- `.gitattributes` keeps every text file with LF line endings. A test script
  saved with Windows line endings stops with a syntax error under `sh`.
- Two workloads that the striping checks need had been removed by a revert,
  so three checks failed; they are back, and the checks pass.
- No rule chosen in Checkpoint 1 changed: MLFQ still boosts every process to
  level 0 every 20 ticks, and SJF and SRTF still break ties in queue order.

*Group: if the Checkpoint 1 feedback asked for fixes, list each one here
with the check that now passes.*

## 2. Design and implementation

### 2.1 Page replacement (Pham Duy Phat, pull request #2)

Replacement is global: all processes share `--frames` frames. `mem_access()`
handles every reference. On a hit it records the use for the policy:
`last_used = now` for LRU, the reference bit `referenced` for Clock. On a
fault it takes a free frame or, if no frame is free, asks the policy for a
victim; the frame is marked `loading` until the page-in finishes. Then
`mem_install()` makes the page valid and the policy records it as just used
(`last_used` for LRU, the reference bit for Clock).

- **LRU** evicts the evictable frame with the smallest `last_used`, the page
  that has gone longest without a reference. Pull request #2 also keeps the
  frames in a recency list so that the victim is found in constant time; both
  give the same victims.
- **Clock** (second chance) keeps a hand that stays where it is between
  faults. At a fault the hand moves round the frames: a free or loading frame
  is skipped; a frame with `referenced` set has the bit cleared and is passed
  (its second chance); the first frame with the bit clear is the victim, and
  the hand stops on the next frame.
- **A frame that is still loading** can never be a victim. If every frame is
  loading, the kernel does not call the policy: the process waits in
  `frame_waiters` and retries the reference when a page-in ends.

### 2.2 Disk scheduling (Nguyen Huy An Khanh, `src/disk.c`)

A policy is a `pick()` function. It receives the pending requests of one disk,
the head position, the disk size and the direction, returns the index of the
request to serve, and may change the direction. `disk_submit()` only queues a
request; `disk_kick()` runs after the events of a tick and again after the
tick, so a request that arrives while the disk is busy waits in the queue and
competes at the next choice.

- **FCFS** returns the oldest request.
- **SSTF** returns the request with the smallest `|cylinder - head|`. On a tie
  the older request wins, because the scan keeps the first minimum. A request
  far from the head can starve while new requests keep arriving near it.
- **SCAN** serves the nearest request in the current direction. When no
  request is left that way, it writes the edge of the disk (cylinder 0 or
  `cylinders - 1`) in `via[0]`, turns around and serves the nearest request on
  the other side; `disk_kick()` counts the trip head, edge, request.
- **C-LOOK** serves the nearest request ahead of the head in the current
  direction, never going past the last one. When none is left, it jumps to the
  lowest pending request when moving up (the highest when moving down) and
  keeps its direction; the jump counts as head movement.

A request on the cylinder of the head counts as "ahead" in both directions.

### 2.3 Workload generator (Daniela Méndez Ramírez, `gen/wlgen.c`)

The generator is a separate C99 program, built by `make` as `gen/wlgen` with
the same strict flags as `ossim`. It reads the limits of the simulator from
`include/sim.h`, so every file it writes can be loaded. Run it from the
`ossim` folder:

```sh
gen/wlgen --procs 8 --seed 42 --output /tmp/w.txt
./ossim /tmp/w.txt --sched rr --quantum 3 --frames 16
```

| Option | Meaning | Default |
|---|---|---|
| `--procs N` | number of processes (at most 64) | 8 |
| `--arrival-gap N` | mean ticks between two arrivals | 3 |
| `--prio-max N` | priorities drawn from 1..N | 5 |
| `--bursts N` | CPU bursts per process (at most 32) | 4 |
| `--cpu-min N`, `--cpu-max N` | length of a CPU burst, in ticks | 2, 10 |
| `--io-prob P` | % of the gaps between bursts that block | 50 |
| `--disk-prob P` | % of those blocks that are disk requests | 50 |
| `--io-min N`, `--io-max N` | length of a generic I/O, in ticks | 2, 8 |
| `--pages N` | virtual pages per process | 8 |
| `--locality P` | % of references inside the working set | 90 |
| `--ws-size N` | pages in the working-set window | 3 |
| `--phase N` | references before the window moves (0 = never) | 25 |
| `--cylinders N` | disk size (give `ossim` the same value) | 200 |
| `--disk-pattern X` | `random`, `local` or `sequential` | `random` |
| `--disk-spread N` | largest step of local and sequential requests | 10 |
| `--lock-prob P` | % of CPU bursts inside a shared lock | 0 |
| `--seed S` | seed of the random number generator | 1 |
| `--output FILE` | write to a file instead of standard output | stdout |

**Structure of a process.** A process has `--bursts` CPU bursts and ends with
one. In each gap between two bursts it blocks with probability `--io-prob`;
the block is a disk request with probability `--disk-prob`, otherwise a
generic I/O. With `--lock-prob`, a burst runs between `wait lock` and
`signal lock`.

**Locality of page references.** Every CPU tick references one page
(`refs=`). Each process has a window of `--ws-size` neighbouring pages, its
working set. A reference is a page inside the window with probability
`--locality`, and any page otherwise; after `--phase` references the window
jumps to a new random place, like a program that moves to another function
(the locality model, textbook Sec. 10.6.1). High locality gives few faults;
low locality spreads the references over all pages.

**Disk request patterns.** `random` picks any cylinder. `local` picks a home
cylinder for each process and keeps its requests within `--disk-spread` of
it, like a process working on one file. `sequential` moves each request
1..`--disk-spread` cylinders past the previous one, like a file read in
order.

**The same seed gives the same file.** The generator has its own random
number generator, SplitMix64, which uses only 64-bit integer arithmetic
instead of the C library's `rand()`, so every computer gives the same
numbers. Each part of the workload (processes, I/O, disk cylinders, page
references, locks) draws from its own stream, so changing one option changes
only its part: a sweep over `--io-prob` keeps the same CPU bursts. The file
starts with the exact command that writes it again. The full manual is
[`gen/README.md`](gen/README.md).

### 2.4 Choices

| Open rule | What we chose |
|---|---|
| Reference bit when a page is loaded | set by `mem_install()`. The faulting reference is retried as a hit right after the page-in, so it would be set anyway. |
| Clock hand at the start and after a fault | starts at frame 0; filling a free frame does not move it; after an eviction it points to the frame after the victim. |
| Which free frame a fault uses | at the start, frames 0, 1, 2, ... in order, so the first pages fill the frames from frame 0. |
| Frame still loading | never a victim; if all frames are loading, the process waits for a frame. |
| SSTF tie (same distance) | the older request. |
| Request on the head's cylinder (SCAN, C-LOOK) | served in either direction. |
| SCAN at the end of a sweep | goes to the edge of the disk only when no request is left in the current direction, then turns around; the trip counts as movement. |
| C-LOOK wrap-around | jumps to the lowest pending request (moving up) without changing direction; the jump counts as movement. |
| Disk with an empty queue | the head stays on the last cylinder it served and keeps its direction. |
| Generator: end of a process | always a CPU burst. |
| Generator: gap without I/O | two `cpu` operations in a row; the process keeps the CPU. |

## 3. Validation

Every expected value below was computed by hand, or taken from the textbook,
before running `ossim`, and every case is a check in `tests/run.sh`.

### 3.1 Page replacement

`workloads/paging_p1.txt` (the textbook string, 3 frames) gives 15 faults under
FIFO and 12 under LRU. Our own case, `workloads/paging_own.txt`, runs the
string `1,2,3,4,5,2,6,2,3,1,4,5,3,6,3,1` on 4 frames. It shows both sides of
Clock: at reference 7 the hit on page 2 earns it a second chance, so Clock
keeps page 2 and FIFO does not; at reference 14 every bit is set, the hand
clears them all and evicts page 3, which was just used, so Clock faults on
page 3 at reference 15 where LRU hits. The full Clock table is in Appendix A.1.

### 3.2 Disk scheduling

`workloads/disk_textbook.txt` with `--head 53` gives the textbook movements.
Our own case, `workloads/disk_busy.txt`, starts with requests A (cylinder 30)
and B (120) at t = 0, while C (60) and D (10) arrive at t = 1 and t = 2, when
the disk is already busy with the first request. The head starts at 50 moving
up, and a request takes `ceil(moved / 10) + 1` ticks. Each check compares the
head movement and the average disk wait, so it also tests when each request
starts (Appendix A.2).

| Case | Option | Expected | `ossim` | Source of the expected value |
|---|---|---|---|---|
| `paging_p1.txt`, 3 frames | `--replace fifo` | 15 | 15 | textbook, Sec. 10.4.2 |
| `paging_p1.txt`, 3 frames | `--replace lru` | 12 | 12 * | textbook, Sec. 10.4.4 |
| own string, 4 frames | `--replace fifo` | 14 | 14 | by hand |
| own string, 4 frames | `--replace lru` | 12 | 12 * | by hand |
| own string, 4 frames | `--replace clock` | 13 | 13 * | by hand, Appendix A.1 |
| `disk_textbook.txt`, head 53 | `--disk fcfs` | 640 | 640 | textbook, Sec. 11.2 |
| `disk_textbook.txt`, head 53 | `--disk sstf` | 236 | 236 | textbook, Sec. 11.2 |
| `disk_textbook.txt`, head 53 | `--disk scan --direction down` | 236 | 236 | textbook, Sec. 11.2 |
| `disk_textbook.txt`, head 53 | `--disk clook --direction up` | 322 | 322 | textbook, Sec. 11.2 |
| `disk_busy.txt`, head 50 | `--disk fcfs` | 220, wait 8.25 | 220, 8.25 | by hand, Appendix A.2 |
| `disk_busy.txt`, head 50 | `--disk sstf` | 150, wait 4.50 | 150, 4.50 | by hand, Appendix A.2 |
| `disk_busy.txt`, head 50 | `--disk scan` | 338, wait 17.75 | 338, 17.75 | by hand, Appendix A.2 |
| `disk_busy.txt`, head 50 | `--disk clook` | 230, wait 12.00 | 230, 12.00 | by hand, Appendix A.2 |

\* With the `mem.c` of pull request #2. On `main` these checks show SKIP until
that pull request is merged.

### 3.3 Generator

`workloads/gen/short_example.txt` is a short generated file
(`gen/wlgen --seed 7 --procs 3 --bursts 3`); P3, for example, is

```text
process P3 arrive=12 prio=1 pages=8
    cpu 4 refs=7,7,5,5
    disk 102
    cpu 10 refs=7,7,7,7,7,6,6,5,5,5
    disk 64
    cpu 7 refs=5,5,6,7,5,6,6
end
```

and `ossim` runs the whole file to the end (`finished=3/3`, 12 page faults
with 16 frames). `make test` checks that the same seed gives the same file,
that each of the seven files in `workloads/gen/` is identical to the output of
the command in its header, and that 100 generated workloads (seeds 1 to 100,
eight processes each) finish for every replacement policy, with seed `i`
using CPU scheduler `i mod 6`, disk scheduler `i mod 4` and disk pattern
`i mod 3`. Every process of all 100 workloads finishes.

### 3.4 Test output

On `main` with this pull request, the last line of `make test` is:

```text
47 passed, 5 skipped (not implemented yet), 0 failed
```

The five SKIP lines are LRU and Clock. With the `mem.c` of pull request #2 the
same suite gives `52 passed, 0 skipped (not implemented yet), 0 failed`, so no
SKIP is left once both pull requests are merged. The full output is in
Appendix B.

## 4. Status and known problems

- **LRU and Clock are not on `main` yet.** They are in pull request #2, and
  their five checks show SKIP until it is merged. They pass with its code.
- **Thrashing with very little memory.** With 2 frames for 8 processes of
  8 pages and 50% locality, 2 of 20 generated workloads (seeds 1 and 11) do not
  finish within 100000 ticks under RR and FIFO: about 180 references run
  against almost 60000 page faults. A page that has just been loaded can be
  evicted before its owner runs again, because global replacement does not
  protect it, so with more ready processes than frames every process faults
  again as soon as it is dispatched. With 3 frames or more every workload
  finishes. This is thrashing in its extreme form; the generator tests use
  16 frames, and the frames experiment will show where it starts.
- **SSTF can starve a far request** while new requests keep arriving near the
  head. It does not happen in our checks, whose queues are short.

## 5. Theme: striping across two disks (theme 6)

When memory is scarce, page-ins queue at the disk, and a second disk could
serve half of them in parallel.

- **Option.** `--disks N` (default 1). Logical cylinder `c` goes to disk
  `c mod N`, at local cylinder `c div N`: a stripe unit of one cylinder. Each
  disk has its own queue, head, direction and the policy chosen with `--disk`.
  With `--disks 1` the simulation is exactly as before. The mapping and the
  per-disk queues are already implemented, and three checks cover them.
- **Check computed by hand.** The textbook queue, split with `--disks 2`:
  disk 0 receives the even cylinders 98, 122, 14, 124 at local cylinders
  49, 61, 7, 62, and disk 1 the odd ones 183, 37, 65, 67 at 91, 18, 32, 33.
  With both heads at 53, FCFS moves 125 + 126 = 251 cylinders and SSTF
  72 + 108 = 180 (Appendix A.3), against 640 and 236 with one disk.
- **Experiment.** How much does a second disk shorten page-fault service and
  turnaround under memory pressure, and does the choice of disk scheduler still
  matter once the load is split? Method: generated workloads with low locality
  and many disk requests (`gen/wlgen --locality 40 --pages 16 --io-prob 80
  --disk-prob 100`), seeds 1 to 10, a small number of frames, `--disks 1`
  against `--disks 2`, each of the four disk schedulers. Metrics:
  `avg_fault_service`, `avg_turnaround`, `avg_disk_wait`, `head_movement` (in
  total and per disk) and CPU utilization.

## 6. Work split and plan

| Member | Parts written | Commits |
|---|---|---|
| Nguyen Huy An Khanh | repository setup; Checkpoint 1: SJF, SRTF, PRIO, MLFQ, deadlock detection, their tests and design note; Checkpoint 2: SSTF, SCAN, C-LOOK and the multi-disk disk module for the theme, with its checks | 12 on `main` (10 without merges) |
| Daniela Méndez Ramírez | Checkpoint 1: independent implementation and check of the schedulers and the Checkpoint 1 report (pull request #1); Checkpoint 2: the workload generator, its manual, tests and sample workloads, the own Clock and busy-disk cases, this note | 9 on `main` (pull request #1) and 18 in pull request #3 |
| Pham Duy Phat | Checkpoint 2: LRU and Clock replacement and a memory benchmark (pull request #2) | 1 in pull request #2 |

*Each member commits their own work from their own account. Group: confirm
this table before the submission.*

Plan for Weeks 13 to 15 (proposed, to be confirmed by the group):

| Week | Task | Who |
|---|---|---|
| 13 | Merge pull request #2 after restoring LF line endings and removing the compiled `bench_mem` and the `Group06_CP1/` copy; check that `make test` has no SKIP | Phat, reviewed by Daniela |
| 13 | Theme: add the two-disk checks of Appendix A.3 to `tests/run.sh`; print the per-disk lines of the report only when `--disks` is above 1 | Khanh |
| 13-14 | Experiment scripts with `wlgen`: schedulers under rising I/O (`--io-prob` 0 to 100); page faults and CPU utilization as frames shrink, and the onset of thrashing; disk schedulers under random and local requests | Daniela |
| 14 | Theme experiment: one disk against two, four disk schedulers, ten seeds | Khanh and Daniela |
| 14-15 | Final report (8 to 10 pages): design, validation, the three experiments with plots and discussion | all |
| 15 | Demo rehearsal (each member explains their own part and one more), peer assessment | all |

## 7. Conclusion

Every check of Checkpoint 2 passes with the code that exists, and the five
LRU and Clock checks pass as soon as pull request #2 is merged. The generator
gives repeatable workloads for the experiments, and the theme already has its
option, its mapping and a hand-computed check, so Weeks 13 to 15 can focus on
the experiments and the report.

## References

1. A. Silberschatz, P. B. Galvin and G. Gagne, *Operating System Concepts*,
   10th ed., Wiley: Sec. 10.4 (page replacement), Sec. 10.6.1 (locality and
   working sets), Sec. 11.2 (disk scheduling).
2. G. L. Steele Jr., D. Lea and C. H. Flood, "Fast splittable pseudorandom
   number generators", OOPSLA 2014. SplitMix64 in `gen/wlgen.c` follows the
   public-domain code of S. Vigna, <https://prng.di.unimi.it/splitmix64.c>.
3. OpenZFS, <https://github.com/openzfs/zfs>, cited in `README.md` as the
   design reference for several disks; no code was copied.

## Appendix A: hand traces

### A.1 Clock, own string, 4 frames

`*` marks a set reference bit; "hand" is the frame the hand points to after
the reference.

| # | Ref | F0 | F1 | F2 | F3 | Hand | Result |
|---|---|---|---|---|---|---|---|
| 1 | 1 | 1* | - | - | - | 0 | fault (free frame) |
| 2 | 2 | 1* | 2* | - | - | 0 | fault (free frame) |
| 3 | 3 | 1* | 2* | 3* | - | 0 | fault (free frame) |
| 4 | 4 | 1* | 2* | 3* | 4* | 0 | fault (free frame) |
| 5 | 5 | 5* | 2 | 3 | 4 | 1 | fault: a full turn clears 1, 2, 3, 4; evict 1 |
| 6 | 2 | 5* | 2* | 3 | 4 | 1 | hit |
| 7 | 6 | 5* | 2 | 6* | 4 | 3 | fault: 2 gets a second chance; evict 3 |
| 8 | 2 | 5* | 2* | 6* | 4 | 3 | hit (FIFO faults here) |
| 9 | 3 | 5* | 2* | 6* | 3* | 0 | fault: evict 4 |
| 10 | 1 | 1* | 2 | 6 | 3 | 1 | fault: a full turn; evict 5 |
| 11 | 4 | 1* | 4* | 6 | 3 | 2 | fault: evict 2 |
| 12 | 5 | 1* | 4* | 5* | 3 | 3 | fault: evict 6 |
| 13 | 3 | 1* | 4* | 5* | 3* | 3 | hit |
| 14 | 6 | 1 | 4 | 5 | 6* | 0 | fault: a full turn; evict 3, just used (LRU evicts 1) |
| 15 | 3 | 3* | 4 | 5 | 6* | 1 | fault: evict 1 (LRU hits here) |
| 16 | 1 | 3* | 1* | 5 | 6* | 2 | fault: evict 4 |

Clock: 13 faults. The same string gives 14 faults under FIFO (only references
6 and 13 hit) and 12 under LRU (references 6, 8, 13 and 15 hit).

### A.2 Busy disk (`disk_busy.txt`)

Head at 50, moving up. Service time = `ceil(moved / 10) + 1` ticks. Wait =
start - arrival.

| Policy | Request (start tick, cylinders moved) | Movement | Average wait |
|---|---|---|---|
| FCFS | A (0, 20), B (3, 90), C (13, 60), D (20, 50) | 220 | (0 + 3 + 12 + 18) / 4 = 8.25 |
| SSTF | A (0, 20), D (3, 20), C (6, 50), B (12, 60) | 150 | (0 + 1 + 5 + 12) / 4 = 4.50 |
| SCAN | B (0, 70), C (8, 79 + 139 through the edge 199), A (31, 30), D (35, 20) | 338 | (0 + 7 + 31 + 33) / 4 = 17.75 |
| C-LOOK | B (0, 70), D (8, 110), A (20, 20), C (23, 30) | 230 | (0 + 6 + 20 + 22) / 4 = 12.00 |

C and D arrive while the first request is served. SSTF then serves D before
the older B, because D is closer; SCAN and C-LOOK first finish the upward
sweep with B, and only then see C and D.

### A.3 Theme check: textbook queue on two disks

Local cylinder = cylinder div 2; both heads start at 53.

| Disk | Requests (local cylinders) | FCFS | SSTF |
|---|---|---|---|
| 0 (even) | 49, 61, 7, 62 | 4 + 12 + 54 + 55 = 125 | 49, 61, 62, 7: 4 + 12 + 1 + 55 = 72 |
| 1 (odd) | 91, 18, 32, 33 | 38 + 73 + 14 + 1 = 126 | 33, 32, 18, 91: 20 + 1 + 14 + 73 = 108 |
| Total | | 251 | 180 |

## Appendix B: output of `make test`

```text
PASS  FCFS textbook example: avg waiting 17.00
PASS  RR q=4 textbook example: avg waiting 5.67
PASS  RR q=4: context switches = 4 (P1,P2,P3,P1)
PASS  Paging: P1 alone, FIFO, 3 frames -> 15 faults (textbook Sec. 10.4.2)
PASS  Disk: FCFS, head 53 -> 640 cylinders (textbook Sec. 11.2.1)
PASS  Producer/consumer completes
PASS  Deadlock workload without detection: A and B stall, C finishes
PASS  Mixed workload finishes
PASS  Mixed workload finishes with 1 frame (faults wait for a frame)
PASS  Deadlock detection reports A and B (pids 1 2)
PASS  Multi-instance deadlock reports A and B
PASS  FCFS arrivals: waiting 14.83, response 10.17
PASS  FCFS arrivals: starts J1 and runs through t=6
PASS  RR q=2 arrivals: waiting 18.33, response 3.17
PASS  RR q=2 arrivals: first slice is J1
PASS  SJF arrivals: waiting 10.00, response 9.00
PASS  SJF arrivals: first job runs non-preemptively
PASS  SRTF arrivals: waiting 9.83, response 9.00
PASS  SRTF arrivals: equal remaining time does not preempt J1
PASS  SRTF arrivals: J3 preempts J5 when strictly shorter
PASS  PRIO arrivals: waiting 12.83, response 8.33
PASS  PRIO arrivals: highest-priority J2 preempts J1
PASS  MLFQ arrivals: waiting 15.00, response 0.00
PASS  MLFQ arrivals: starts with J1 at level 0
PASS  MLFQ arrivals: tick-20 boost resets the running quantum
PASS  PRIO q=2 rotates equal priorities
PASS  PRIO q=2 tie order is round robin
PASS  Producer/consumer completes under sjf
PASS  Producer/consumer completes under srtf
PASS  Producer/consumer completes under prio
PASS  Producer/consumer completes under mlfq
SKIP  Paging: LRU, 3 frames -> 12 faults (textbook Sec. 10.4.4)
PASS  Disk: SSTF, head 53 -> 236
PASS  Disk: SCAN moving down, head 53 -> 236
PASS  Disk: C-LOOK moving up, head 53 -> 322
PASS  Paging (own case): FIFO, 4 frames -> 14 faults
SKIP  Paging (own case): LRU, 4 frames -> 12 faults
SKIP  Paging (own case): Clock, 4 frames -> 13 faults
PASS  Disk (own case, busy disk): FCFS -> 220 cylinders, wait 8.25
PASS  Disk (own case, busy disk): SSTF -> 150 cylinders, wait 4.50
PASS  Disk (own case, busy disk): SCAN up -> 338 cylinders, wait 17.75
PASS  Disk (own case, busy disk): C-LOOK up -> 230 cylinders, wait 12.00
PASS  Two striped disks serve independent requests in parallel
PASS  Three-way striping maps requests to three independent disks
PASS  One disk keeps the same requests serialized by default
PASS  Generator: the same seed gives the same file, another seed another file
PASS  Generator: each file in workloads/gen/ is rewritten exactly by the command in its header
PASS  Generator: ossim finishes every file in workloads/gen/
PASS  Generator: 100 seeds with --replace fifo, every process finishes
SKIP  Generator: 100 seeds with --replace lru, every process finishes
SKIP  Generator: 100 seeds with --replace clock, every process finishes
PASS  Generator: rejects invalid options
---
47 passed, 5 skipped (not implemented yet), 0 failed
```

## Appendix C: AI tools

Daniela Méndez Ramírez used the AI assistant Claude (Anthropic) in this
checkpoint to help write and review the workload generator, its tests and
documentation, the two own hand-computed cases and this note, and to check the
hand traces against an independent model. She reviewed and tested all of it
before committing it. *Group: each member adds here any AI tool they used and
what they used it for.*
