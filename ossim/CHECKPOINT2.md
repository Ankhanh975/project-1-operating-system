# Checkpoint 2 implementation and design note

## Scope

Checkpoint 2 completes global page replacement, moving-head disk scheduling,
workload generation, and the theme 6 RAID-0 striping extension.

## Memory replacement

- LRU compares `frame_t.last_used` and evicts the smallest timestamp.
  `mem_access()` updates a timestamp on every hit, and `mem_install()` sets
  the timestamp for a new page.
- Clock maintains a circular `clock_hand`. A referenced frame has its
  reference bit cleared and is skipped; the first unreferenced evictable
  frame is selected. Free frames and frames still loading are skipped.
- `mem_usable_frames()` counts free frames and frames whose page-in is
  complete. The kernel uses this to avoid evicting an active loading frame.

Validation:

- `paging_p1.txt` gives 15 faults under FIFO and 12 under LRU with 3 frames.
- `clock_hand.txt` gives 7 faults for the hand-computed reference string
  `1,2,3,4,1,2,1,5`.

## Disk scheduling

The existing FCFS, SSTF, SCAN, and C-LOOK policies receive a per-disk pending
queue. Each disk maintains an independent head and direction. SCAN uses
`via[]` to record an edge trip, and C-LOOK wraps to the first request in the
selected direction.

Validation uses `disk_textbook.txt` from head 53:

- FCFS: 640 cylinders
- SSTF: 236
- SCAN, down: 236
- C-LOOK, up: 322

The Theme 6 hand check uses the same textbook queue with `--disks 2` and
`--head 53`. With `disk = cylinder % 2` and `local = cylinder / 2`, the
FCFS queues are `[49, 61, 7, 62]` on disk 0 and `[91, 18, 32, 33]` on disk 1.
Their movements are 125 and 126 cylinders respectively, for a total of 251.
The separate two- and three-disk workloads check that independent requests
complete in parallel: a three-tick transfer submitted at tick 0 reports
`ticks=4` when all requests are complete.

## Workload generator

`generator/workload_generator.py` produces deterministic text workloads. Its
options control process count, random seed, CPU burst bounds, I/O ticks,
page locality, address-space size, arrival range, operation count, and disk
request pattern (`random`, `local`, `sequential`, or `striped`).

## Theme 6: striping across two or more disks

Logical cylinder `c` maps to disk `c % --disks` and local cylinder
`c / --disks`. Every disk has its own queue, head, direction, active request,
and movement accounting. `disk_kick()` starts one request on every free disk,
so requests on different disks run concurrently.

The experiment will vary one disk versus multiple disks under memory pressure,
compare `avg_fault_service`, and compare disk schedulers after the request
stream is split by the stripe mapping. `striping_two_disks.txt`,
`striping_three_disks.txt`, and the matching tests provide a deterministic
parallelism check.

## Progress-report contribution record

Add the group members' names and their actual contributions here before
submission; this cannot be inferred reliably from the source tree.
