# ossim

The starting code of the COMP2040 group project: a small simulator in which
processes, CPU scheduling, paging, a disk and semaphores run together, one
tick at a time. The tasks are in the project handout on Canvas. This file is
the implementation overview; the Checkpoint 1 plan and design note are in
[`CHECKPOINT1.md`](CHECKPOINT1.md).

## Build and run

```
make
make test
./ossim --help
./ossim workloads/basic.txt --sched rr --quantum 4 --no-paging --gantt
./ossim workloads/striping_two_disks.txt --no-paging --cylinders 2 --disks 2 --seek-cost 0 --transfer-cost 3
python3 tools/generate_workload.py --seed 2040 --processes 8 --bursts 5 --output workloads/generated.txt
./ossim workloads/generated.txt --frames 4 --replace lru
```

`--trace` prints every change of state, `--gantt` the CPU timeline, and
`--csv out.csv` the numbers of each process.

## Current scope: Checkpoint 1, Checkpoint 2, and disk striping

Implemented checkpoint 1 features and the disk striping theme:

- SJF (non-preemptive)
- SRTF
- preemptive priority scheduling with round-robin ties
- three-level MLFQ with quanta `q`, `2q`, and `4q`
- periodic MLFQ priority boosts
- multi-instance deadlock detection
- LRU and Clock page replacement
- FCFS, SSTF, SCAN, and C-LOOK disk scheduling
- RAID-0-style striping across `--disks N` disks (default `1`)
- hand-computed tests and a deterministic workload generator

The Checkpoint 2 textbook checks cover 15 FIFO and 12 LRU faults with three
frames, and disk head movement of 640, 236, 236, and 322 for FCFS, SSTF, SCAN,
and C-LOOK. A separate hand-computed workload checks Clock's second-chance
behavior.

## Project structure

| File | Responsibility |
|---|---|
| `include/process.h` | PCB fields shared by all schedulers and synchronization |
| `include/queue.h` | FIFO ready/waiting queues and min-key operations |
| `include/sched.h` | scheduler hook interface |
| `src/sched.c` | Checkpoint 1 CPU scheduler implementations |
| `include/disk.h`, `src/disk.c` | Per-disk queues, schedulers, and striping |
| `include/sync.h` | semaphore/resource state and detection inputs |
| `src/sync.c` | Checkpoint 1 deadlock detection |
| `src/kernel.c` | tick loop and lifecycle integration; change only when needed |
| `tests/run.sh` | regression and hand-computed checkpoint tests |
| `workloads/` | deterministic test workloads |
| `tools/generate_workload.py` | seeded workload generator |
| `CHECKPOINT1.md` | implementation plan, invariants, and validation plan |

Read `src/kernel.c` first because it owns the tick loop and calls the scheduler
hooks. The workload format is in `include/workload.h`. Keep the existing
`scheduler_t` and synchronization APIs stable so the kernel remains policy
independent.

## Disk striping

Disk requests use a one-logical-cylinder stripe unit: logical cylinder `c`
maps to disk `c % N` and local cylinder `c / N`. Each disk has its own queue,
head, direction, and active request; the selected disk policy is applied
separately to each queue. Requests assigned to different disks can execute at
the same time. `--cylinders` is the logical address-space size, while
`--head` is the initial local head position on each disk.

The mapping is an independently implemented RAID-0-style interleave. The
checkpoint 2 theme asks for two disks; `--disks N` generalizes the same
one-cylinder stripe to N independent queues. The hand-computed striping
workloads verify two- and three-disk parallel service and the serialized
one-disk baseline.

OpenZFS is a design reference for multi-device storage, but its RAID-Z layout
includes parity and is not the static RAID-0 mapping used here. No OpenZFS
source code is copied into this simulator. Reference:
[OpenZFS](https://github.com/openzfs/zfs).

## Workload generation

`tools/generate_workload.py` writes reproducible process workloads using a
seeded random number generator. It emits CPU bursts with page-reference streams
and I/O between bursts. Use `--output -` to print to standard output, or set a
path to save the workload. Options include `--processes`, `--pages`, `--bursts`,
`--refs-per-burst`, `--max-arrival`, `--min-cpu`, `--max-cpu`, and `--max-io`.
Run `python3 tools/generate_workload.py --help` for defaults and limits.

## Checkpoint 1 status

The hand-computed scheduler comparison and regression results are documented
in [`CHECKPOINT1.md`](CHECKPOINT1.md).
