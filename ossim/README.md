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
```

`make bench` runs the benchmark for a side-by-side comparison between just completing the TODO list and a more optimized version.

`--trace` prints every change of state, `--gantt` the CPU timeline, and
`--csv out.csv` the numbers of each process.

## Current scope: Checkpoint 1 and disk striping

Implemented checkpoint 1 features and the disk striping theme:

- SJF (non-preemptive)
- SRTF
- preemptive priority scheduling with round-robin ties
- three-level MLFQ with quanta `q`, `2q`, and `4q`
- periodic MLFQ priority boosts
- multi-instance deadlock detection
- RAID-0-style striping across `--disks N` disks (default `1`)
- hand-computed workload tests and a short design note

LRU and Clock replacement and workload generation remain checkpoint 2 work.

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

The mapping is an independently implemented RAID-0-style interleave. OpenZFS
is a design reference for the multi-vdev concept, but this simulator uses a
simpler static mapping rather than reproducing its allocator. No OpenZFS source
code is copied into this simulator. Reference:
[OpenZFS](https://github.com/openzfs/zfs).

## Checkpoint 1 status

The hand-computed scheduler comparison and regression results are documented
in [`CHECKPOINT1.md`](CHECKPOINT1.md).
