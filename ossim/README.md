# ossim

`ossim` is the kernel simulator of the COMP2040 Operating Systems group
project. Processes, CPU scheduling, demand paging, a disk with its own
scheduler, and semaphores and resources all run together, one tick at a time.
A workload file describes the processes, and the command line chooses the
policies. The tasks are in the project handout on Canvas; this file is the
overview of the code. The design note of each checkpoint is in
[`CHECKPOINT1.md`](CHECKPOINT1.md) and [`CHECKPOINT2.md`](CHECKPOINT2.md).

## Build and run

You need `make` and `gcc` or `clang` on Linux, macOS or WSL; no external
library is used. Everything builds with `-std=c99 -Wall -Wextra -Werror`.

```sh
make          # builds ./ossim and the workload generator gen/wlgen
make test     # runs every check in tests/run.sh
make clean    # removes build/, ./ossim and gen/wlgen
./ossim --help
```

Some runs to start with:

```sh
./ossim workloads/basic.txt --sched rr --quantum 4 --no-paging --gantt
./ossim workloads/paging_p1.txt --frames 3 --replace fifo --trace
./ossim workloads/disk_textbook.txt --no-paging --head 53 --disk sstf
./ossim workloads/striping_two_disks.txt --no-paging --cylinders 2 --disks 2 --seek-cost 0 --transfer-cost 3
gen/wlgen --procs 8 --seed 42 --output /tmp/w.txt
./ossim /tmp/w.txt --sched mlfq --quantum 2 --frames 16 --replace fifo --disk scan
```

`--trace` prints every change of state, `--gantt` the CPU timeline, and
`--csv out.csv` the numbers of each process. The summary lines of the report
are `key=value` pairs, easy to read from a script.

## What is implemented

| Part | Policies | Where | Status |
|---|---|---|---|
| CPU scheduling | FCFS and RR (given); SJF, SRTF, preemptive priority with round robin among equal priorities, three-level MLFQ | `src/sched.c` | done (Checkpoint 1) |
| Deadlock detection | multi-instance detection algorithm, `--deadlock-every N` | `src/sync.c` | done (Checkpoint 1) |
| Page replacement | FIFO (given); LRU and Clock | `src/mem.c` | LRU and Clock in pull request #2 |
| Disk scheduling | FCFS (given); SSTF, SCAN, C-LOOK | `src/disk.c` | done (Checkpoint 2) |
| Workload generator | `gen/wlgen` | `gen/` | done (Checkpoint 2) |
| Theme 6: striping across disks | `--disks N` | `src/disk.c` | option and mapping done; experiment planned |

## Project structure

| Path | Contents |
|---|---|
| `include/sim.h`, `src/util.c` | settings of the run, the clock, limits; `die()` and `trace()` |
| `include/process.h`, `src/process.c` | operations, process states and the PCB |
| `include/queue.h`, `src/queue.c` | FIFO of PCBs, with removal of the element with the smallest key |
| `include/event.h`, `src/event.c` | queue of future events (a min-heap ordered by time) |
| `include/kernel.h`, `src/kernel.c` | the tick loop and the life of a process: **read this file first** |
| `include/sched.h`, `src/sched.c` | CPU scheduler interface and the six schedulers |
| `include/sync.h`, `src/sync.c` | semaphores, resources and deadlock detection |
| `include/mem.h`, `src/mem.c` | frames, page tables and page replacement |
| `include/disk.h`, `src/disk.c` | disks, request queues, disk schedulers and striping |
| `include/workload.h`, `src/workload.c` | workload file format and its parser |
| `include/metrics.h`, `src/metrics.c` | final report, Gantt chart and CSV output |
| `src/main.c` | command-line options |
| `gen/` | the workload generator: [`wlgen.c`](gen/wlgen.c) and its manual [`README.md`](gen/README.md) |
| `tests/run.sh` | every check, run by `make test` |
| `workloads/` | test workloads; `workloads/gen/` holds generated samples ([list](workloads/gen/README.md)) |
| `CHECKPOINT1.md`, `CHECKPOINT2.md` | design notes and validation of each checkpoint |

The kernel calls every policy through an interface of function pointers:
`scheduler_t` (`sched.h`), `replacer_t` (`mem.h`) and `disk_sched_t`
(`disk.h`). Keep these interfaces stable, so that the kernel does not depend
on any particular policy.

## Workload generator

`gen/wlgen` writes random workloads in the format of `include/workload.h`.
Its options set the number of processes, the length of the CPU bursts, how
much I/O they do, the locality of their page references and the pattern of
their disk requests. The same options and seed always give the same file.

```sh
gen/wlgen --help
gen/wlgen --procs 6 --io-prob 80 --locality 50 --disk-pattern local --seed 3
```

See [`gen/README.md`](gen/README.md) for every option and how each part of a
workload is built.

## Disk striping (theme 6)

`--disks N` spreads the disk requests over `N` disks (default 1, which
behaves exactly like a single disk). The stripe unit is one logical cylinder:
logical cylinder `c` goes to disk `c % N`, at local cylinder `c / N`. Each
disk has its own queue, head, direction and active request, and the policy
chosen with `--disk` runs separately on each queue, so requests on different
disks are served at the same time. `--cylinders` is the size of the logical
address space, and `--head` is the starting head position on every disk.

The mapping is an independent implementation of a RAID-0 interleave. OpenZFS
was a design reference for the idea of several devices, but this simulator
uses a much simpler static mapping and copies no OpenZFS code. Reference:
[OpenZFS](https://github.com/openzfs/zfs).

## Tests

`make test` runs `tests/run.sh`: the textbook examples, our own cases
computed by hand, and the checks of the generator. Each line is `PASS`,
`FAIL` (with the expected value and the output) or `SKIP` when the policy it
needs is not implemented yet; the last line counts them. On `main`, LRU and
Clock still show SKIP until pull request #2 is merged; the details are in
[`CHECKPOINT2.md`](CHECKPOINT2.md).
