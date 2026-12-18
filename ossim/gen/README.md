# wlgen: the workload generator of ossim

`wlgen` writes random workload files for `ossim`, in the format described in
[`include/workload.h`](../include/workload.h). It is the workload generator of
Checkpoint 2, written by Daniela Méndez Ramírez.

- **Language:** C99, one source file ([`wlgen.c`](wlgen.c)), no external
  libraries. It reads the limits of the simulator from `include/sim.h`, so every
  file it writes can be loaded by `ossim`.
- **Build:** `make` in the `ossim` folder builds both `./ossim` and
  `gen/wlgen`, with the same flags (`-std=c99 -Wall -Wextra -Werror`).
- **Same seed, same file:** the same options and the same `--seed` always give
  exactly the same file, on every computer.

## Quick start

Run these commands from the `ossim` folder:

```sh
make
gen/wlgen --help
gen/wlgen --procs 6 --seed 42 --output /tmp/w.txt
./ossim /tmp/w.txt --sched rr --quantum 3 --frames 16
```

Without `--output`, the workload goes to standard output, so
`gen/wlgen --seed 42 > /tmp/w.txt` works too.

## What a generated file looks like

This is `workloads/gen/short_example.txt`, written by
`gen/wlgen --seed 7 --procs 3 --bursts 3`:

```text
# ossim workload written by wlgen 1.0 (COMP2040 group project).
# Write the same file again, from the ossim folder, with:
#   gen/wlgen --seed 7 --procs 3 --arrival-gap 3 --prio-max 5 --bursts 3 --cpu-min 2 ...
# Run it with the same disk size: ./ossim <file> --cylinders 200

process P1 arrive=0 prio=2 pages=8
    cpu 7 refs=4,2,2,4,3,2,4
    io 8
    cpu 9 refs=4,4,2,4,4,2,2,2,3
    cpu 9 refs=2,3,4,2,4,3,4,3,4
end

process P2 arrive=6 prio=5 pages=8
    ...
end

# Summary: 3 processes, 9 cpu bursts (69 ticks), 1 io, 2 disk requests, 0 critical sections.
```

- The second comment line is the full command, with every option, that writes
  the same file again.
- Process `P<n>` gets pid `n` in `ossim`, because pids follow the file order.
- `refs=` lists one page per CPU tick, so a burst of 7 ticks has 7 references.
- The last line counts what the file contains.

## Options and defaults

| Option | Meaning | Default | Range |
|---|---|---|---|
| `--procs N` | number of processes | 8 | 1 to 64 |
| `--arrival-gap N` | mean number of ticks between two arrivals (0 = all arrive at tick 0) | 3 | 0 to 10000 |
| `--prio-max N` | priorities are drawn from 1 to N (1 is the highest) | 5 | 1 to 99 |
| `--bursts N` | CPU bursts per process | 4 | 1 to 32 |
| `--cpu-min N` | shortest CPU burst, in ticks | 2 | 1 to 512 |
| `--cpu-max N` | longest CPU burst, in ticks | 10 | 1 to 512 |
| `--io-prob P` | % of the gaps between two bursts where the process blocks | 50 | 0 to 100 |
| `--disk-prob P` | % of those blocks that are disk requests (the rest are generic I/O) | 50 | 0 to 100 |
| `--io-min N` | shortest generic I/O, in ticks | 2 | 1 to 10000 |
| `--io-max N` | longest generic I/O, in ticks | 8 | 1 to 10000 |
| `--pages N` | virtual pages of each process | 8 | 1 to 1024 |
| `--locality P` | % of page references inside the working set | 90 | 0 to 100 |
| `--ws-size N` | pages in the working-set window (at most `--pages`) | 3 | 1 to 1024 |
| `--phase N` | references before the window moves (0 = never) | 25 | 0 to 10000 |
| `--cylinders N` | disk size; give `ossim` the same `--cylinders` | 200 | 1 to 1000000 |
| `--disk-pattern X` | `random`, `local` or `sequential` | `random` | |
| `--disk-spread N` | largest step of `local` and `sequential` requests (at most `--cylinders`) | 10 | 1 to 1000000 |
| `--lock-prob P` | % of CPU bursts inside a critical section on a shared lock | 0 | 0 to 100 |
| `--seed S` | seed of the random number generator | 1 | 0 to 2^64-1 |
| `--output FILE`, `-o FILE` | write to FILE instead of standard output | standard output | |
| `--help`, `-h` | print the list of options and exit | | |

A value outside its range, a minimum larger than its maximum, or an unknown
option stops the generator with a message and exit status 1. A working-set
window larger than the address space, or a disk step larger than the disk, is
reduced to the whole address space or the whole disk, and the header shows the
value that was used.

## How a workload is built

**Processes and arrivals.** Processes are written in order, `P1` to `Pn`. `P1`
arrives at tick 0, and the gap to the next arrival is uniform in
`0..2*arrival-gap`, so its mean is `--arrival-gap`. Each process gets a
priority uniform in `1..--prio-max`, and `--pages` virtual pages.

**CPU bursts.** Each process has `--bursts` CPU bursts, each with a length
uniform in `--cpu-min..--cpu-max` ticks. A process always ends with a CPU
burst.

**I/O.** In each gap between two bursts the process blocks with probability
`--io-prob`. The block is a disk request (`disk C`) with probability
`--disk-prob`, otherwise a generic I/O (`io N`) of `--io-min..--io-max` ticks.
A gap that does not block leaves two `cpu` operations in a row, which `ossim`
runs one after the other while the process keeps the CPU. `--io-prob 0` gives
CPU-bound processes and `--io-prob 100` I/O-bound ones.

**Locality of page references.** One page is referenced per CPU tick, and the
pages follow the working-set (locality) model of the textbook (Sec. 10.6.1):

1. Each process has a window of `--ws-size` neighbouring pages: its current
   working set. The window starts at a random place.
2. Each reference is a page inside the window with probability `--locality`,
   and any page of the process otherwise.
3. After every `--phase` references, the window jumps to a new random place,
   like a program that moves on to another function or loop.

With the defaults (8 pages, window of 3, 90% locality) a process touches about
3 pages at a time, so a few frames per process are enough. With
`--locality 40 --pages 16` the references spread over all 16 pages, which is
what the page-fault and thrashing experiments need. Page faults then become
disk requests inside `ossim`; their cylinder is chosen by the kernel
(`(pid*31 + page*17) % cylinders`), not by the generator.

**Disk request patterns.** `--disk-pattern` chooses the cylinder of each
`disk C` request of a process:

| Pattern | First request | Next requests | Models |
|---|---|---|---|
| `random` | any cylinder | any cylinder | unrelated files all over the disk |
| `local` | picks a home cylinder `h` | `h - spread .. h + spread` (kept inside the disk) | a process that works on one file |
| `sequential` | any cylinder | `1..spread` cylinders after the previous request, wrapping at the end of the disk | a file read in order |

**Critical sections.** With `--lock-prob P`, each CPU burst is written between
`wait lock` and `signal lock` with probability P%, and the file declares
`semaphore lock 1`. There is only one lock and it is always released before the
process blocks, so a generated workload cannot deadlock.

## Same seed, same file

- **Own random number generator.** `wlgen` does not use `rand()`, whose
  numbers depend on the C library. It uses SplitMix64, which needs only 64-bit
  integer arithmetic and gives the same numbers on every computer. A uniform
  number in `lo..hi` is the remainder of a 64-bit number divided by the size of
  the range; for ranges this small the bias is below one in 10^12.
- **One random stream per part.** Arrivals, priorities and burst lengths;
  I/O decisions; disk cylinders; page references; and lock decisions each have
  their own stream, and a master generator seeded with `--seed` gives each
  stream its start. Changing one option therefore changes only its own part of
  the file. For example, `--io-prob 0` and `--io-prob 100` with the same seed
  give the same CPU bursts and the same page references, so an experiment over
  `--io-prob` changes one thing at a time.
- **The command is in the file.** The header lists every option in a fixed
  order, and leaves out `--output`, so the content of a file never depends on
  where it was saved.

## Limits

The ranges come from the limits of `ossim` in `include/sim.h`:

| Limit in `sim.h` | Value | Effect on `wlgen` |
|---|---|---|
| `MAX_PROCS` | 64 | `--procs` is at most 64 |
| `MAX_OPS` | 128 operations per process | a burst needs at most 4 operations (`wait`, `cpu`, `signal`, `io` or `disk`), so `--bursts` is at most 128 / 4 = 32 |
| `MAX_REFS` | 512 references per `cpu` operation | `--cpu-max` is at most 512 (one reference per tick) |
| `MAX_PAGES` | 1024 pages per process | `--pages` is at most 1024 |

The largest possible file (64 processes, 32 bursts of 512 ticks, 1024 pages,
`--io-prob 100 --lock-prob 100`) loads in `ossim`, and runs to the end with
`--no-paging --max-ticks 2000000`. Keep in mind that `ossim` stops after
`--max-ticks` (100000 by default), so very long workloads need a larger
`--max-ticks`.

## Tests

`make test` runs these checks on the generator (see `tests/run.sh`):

- the same options and seed give the same file, and another seed gives a
  different file;
- every file in `workloads/gen/` is identical to the output of the command in
  its header;
- every file in `workloads/gen/` finishes in `ossim`;
- 100 generated workloads (seeds 1 to 100, all six CPU schedulers, all four
  disk schedulers and all three disk patterns) finish in `ossim` with every
  page-replacement policy that is implemented;
- invalid options are rejected.

## References

- G. L. Steele Jr., D. Lea and C. H. Flood, "Fast splittable pseudorandom
  number generators", OOPSLA 2014. The `rng_next()` function follows the
  public-domain SplitMix64 code by Sebastiano Vigna:
  <https://prng.di.unimi.it/splitmix64.c>.
- A. Silberschatz, P. B. Galvin and G. Gagne, *Operating System Concepts*,
  10th ed.: Sec. 10.6.1 (locality model and working sets) and Sec. 11.2 (disk
  scheduling).
