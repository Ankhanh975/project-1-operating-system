# ossim: an operating-system kernel simulator

Group project of COMP2040 Operating Systems (VinUniversity, Fall 2026).

`ossim` is a tick-driven simulator, written in C, in which the main parts of
an operating-system kernel run together: CPU scheduling, semaphores and
resources with deadlock detection, demand paging with page replacement, and
disk scheduling. A page fault stops a process and becomes a disk request; the
end of that request is an interrupt that makes the process ready again. The
simulator is also the instrument for the experiments of the final report.

## Team

| Member | Main parts |
|---|---|
| Nguyen Huy An Khanh | CPU schedulers and deadlock detection (Checkpoint 1); disk schedulers and striping over several disks (Checkpoint 2, theme) |
| Daniela Méndez Ramírez | workload generator, its tests and the Checkpoint 2 validation cases; Checkpoint 1 report |
| Pham Duy Phat | page replacement: LRU and Clock (Checkpoint 2) |

## Quick start

```sh
cd ossim
make
make test
./ossim --help
```
`make bench` runs the benchmark for a side-by-side comparison between just completing the TODO list and a more optimized version.

The simulator needs `make` and `gcc` or `clang` on Linux, macOS or WSL.

## Repository layout

| Path | Contents |
|---|---|
| [`ossim/`](ossim/) | the simulator, the workload generator, the tests and the workloads; start with [`ossim/README.md`](ossim/README.md) |
| [`ossim/CHECKPOINT1.md`](ossim/CHECKPOINT1.md) | Checkpoint 1 design note: schedulers and deadlock detection |
| [`ossim/CHECKPOINT2.md`](ossim/CHECKPOINT2.md) | Checkpoint 2 design note and progress report: memory, disk, generator and theme |
| [`ossim/gen/README.md`](ossim/gen/README.md) | manual of the workload generator |
| [`COMP2040_Project_2026 (2).pdf`](COMP2040_Project_2026%20%282%29.pdf) | project handout and themes |
| [`OperatingSystem_Project.pdf`](OperatingSystem_Project.pdf) | Checkpoint 1 report |
| [`checkpoint1-build-run.log`](checkpoint1-build-run.log) | build and test log of Checkpoint 1 |

## Checkpoints

| Checkpoint | Content | Status |
|---|---|---|
| 1 (Week 7) | SJF, SRTF, priority, MLFQ, deadlock detection, hand-computed tests | done |
| 2 (Week 12) | LRU and Clock, SSTF, SCAN and C-LOOK, workload generator, theme choice | done; LRU and Clock waiting for pull request #2 |
| Final (Week 15) | theme 6 (striping across two disks), three experiments, report and demo | in progress |

## Working on the repository

- Work on a branch and open a pull request into `main`; `make test` must end
  with `0 failed`.
- Each member commits their own work from their own account: the commit
  history is part of the grade.
- Every text file uses LF line endings ([`.gitattributes`](.gitattributes)
  enforces it), because `sh` cannot run a script with Windows line endings.
- Do not commit build output (`ossim/build/`, `ossim/ossim`, `ossim/gen/wlgen`);
  `make clean` removes it.
