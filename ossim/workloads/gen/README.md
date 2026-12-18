# Generated workloads

Every file in this folder was written by the workload generator
[`gen/wlgen`](../../gen/README.md). The second comment line of each file is
the exact command that writes it again, and `make test` checks two things for
every file here:

1. running that command gives a file identical to the one in this folder, so
   the same seed gives the same file on every computer;
2. `ossim` runs the file and every process finishes.

Run the commands from the `ossim` folder.

| File | Options (besides the defaults) | What it is for | Example run |
|---|---|---|---|
| `short_example.txt` | `--seed 7 --procs 3 --bursts 3` | a short file to read; it is the example in the report | `./ossim workloads/gen/short_example.txt --gantt` |
| `cpu_bound.txt` | `--seed 1 --procs 8 --io-prob 0` | CPU-bound processes, no I/O at all | `./ossim workloads/gen/cpu_bound.txt --sched sjf --no-paging` |
| `io_bound.txt` | `--seed 1 --procs 8 --io-prob 100 --cpu-min 1 --cpu-max 4` | I/O-bound processes: short bursts, a block after every burst | `./ossim workloads/gen/io_bound.txt --sched rr --quantum 2` |
| `low_locality.txt` | `--seed 1 --procs 8 --pages 16 --locality 40 --ws-size 4` | poor locality over 128 pages in total: page faults and thrashing | `./ossim workloads/gen/low_locality.txt --frames 8 --replace fifo` |
| `disk_random.txt` | `--seed 1 --procs 8 --io-prob 100 --disk-prob 100 --disk-pattern random` | 24 disk requests spread over the whole disk | `./ossim workloads/gen/disk_random.txt --no-paging --disk sstf` |
| `disk_local.txt` | `--seed 1 --procs 8 --io-prob 100 --disk-prob 100 --disk-pattern local` | the same 24 requests, but each process stays within 10 cylinders of its own home cylinder | `./ossim workloads/gen/disk_local.txt --no-paging --disk scan` |
| `critical_sections.txt` | `--seed 1 --procs 6 --lock-prob 50` | about half of the CPU bursts inside a shared lock | `./ossim workloads/gen/critical_sections.txt --sched prio --trace` |

`cpu_bound.txt`, `low_locality.txt`, `disk_random.txt` and `disk_local.txt`
use the same seed, so they have the same arrivals, priorities and CPU bursts:
the generator draws each part of a workload from its own random stream, and an
option only changes its own part. For example, `disk_random.txt` and
`disk_local.txt` differ only in the cylinders of their disk requests, so a
difference in head movement between them comes from the request pattern alone.
