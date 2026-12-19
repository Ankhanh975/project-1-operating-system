/*
 * disk.c: independently scheduled disks with one-cylinder RAID-0 striping.
 *
 * A logical cylinder maps to disk = cylinder % disks and local cylinder =
 * cylinder / disks. Each disk has its own head, queue, direction and active
 * request, so requests assigned to different disks run concurrently.
 */
#include <stdlib.h>
#include <string.h>
#include "disk.h"
#include "event.h"
#include "kernel.h"
#include "mem.h"

typedef struct disk_state {
    dreq_t pending[MAX_DISK_REQ];
    int npending;
    dreq_t active;
    bool busy;
    int head;
    int direction;
    long movement;
    long served;
} disk_state_t;

disk_sched_t *disk_sched = NULL;
long disk_total_movement = 0, disk_served = 0, disk_wait_total = 0;

static disk_state_t disks[MAX_DISKS];

/* FCFS */
static void fcfs_init(void) {}
static int fcfs_pick(const dreq_t *p, int n, int h, int cylinders,
                     int *dir, int via[2])
{
    (void)p; (void)n; (void)h; (void)cylinders; (void)dir; (void)via;
    return 0;
}
static disk_sched_t ds_fcfs = { "fcfs", fcfs_init, fcfs_pick };

/* SSTF */
static void sstf_init(void) {}
static int sstf_pick(const dreq_t *p, int n, int h, int cylinders,
                     int *dir, int via[2])
{
    (void)cylinders; (void)dir; (void)via;
    int best = 0;
    long distance = labs((long)p[0].cylinder - h);
    for (int i = 1; i < n; i++) {
        long candidate = labs((long)p[i].cylinder - h);
        if (candidate < distance) {
            best = i;
            distance = candidate;
        }
    }
    return best;
}
static disk_sched_t ds_sstf = { "sstf", sstf_init, sstf_pick };

/* SCAN */
static void scan_init(void) {}
static int scan_pick(const dreq_t *p, int n, int h, int cylinders,
                     int *dir, int via[2])
{
    int best = -1;
    long distance = 0;
    for (int i = 0; i < n; i++) {
        long delta = (long)p[i].cylinder - h;
        if ((*dir > 0 && delta >= 0) || (*dir < 0 && delta <= 0)) {
            long candidate = labs(delta);
            if (best < 0 || candidate < distance) {
                best = i;
                distance = candidate;
            }
        }
    }
    if (best >= 0) return best;

    *dir = -*dir;
    via[0] = *dir > 0 ? 0 : cylinders - 1;
    for (int i = 0; i < n; i++) {
        long delta = (long)p[i].cylinder - h;
        if ((*dir > 0 && delta >= 0) || (*dir < 0 && delta <= 0)) {
            long candidate = labs(delta);
            if (best < 0 || candidate < distance) {
                best = i;
                distance = candidate;
            }
        }
    }
    if (best < 0) die("SCAN could not select a pending request");
    return best;
}
static disk_sched_t ds_scan = { "scan", scan_init, scan_pick };

/* C-LOOK */
static void clook_init(void) {}
static int clook_pick(const dreq_t *p, int n, int h, int cylinders,
                      int *dir, int via[2])
{
    (void)cylinders; (void)via;
    int best = -1;
    for (int i = 0; i < n; i++) {
        if ((*dir > 0 && p[i].cylinder >= h) ||
            (*dir < 0 && p[i].cylinder <= h)) {
            if (best < 0 ||
                (*dir > 0 && p[i].cylinder < p[best].cylinder) ||
                (*dir < 0 && p[i].cylinder > p[best].cylinder))
                best = i;
        }
    }
    if (best >= 0) return best;
    best = 0;
    for (int i = 1; i < n; i++) {
        if ((*dir > 0 && p[i].cylinder < p[best].cylinder) ||
            (*dir < 0 && p[i].cylinder > p[best].cylinder))
            best = i;
    }
    return best;
}
static disk_sched_t ds_clook = { "clook", clook_init, clook_pick };

static disk_sched_t *all[] = { &ds_fcfs, &ds_sstf, &ds_scan, &ds_clook };

static int disk_cylinders(void)
{
    return (cfg.cylinders - 1) / cfg.disks + 1;
}

void disk_select_sched(const char *name)
{
    for (size_t i = 0; i < sizeof(all) / sizeof(all[0]); i++)
        if (strcmp(all[i]->name, name) == 0) {
            disk_sched = all[i];
            disk_sched->init();
            return;
        }
    die("unknown disk scheduler '%s' (fcfs, sstf, scan, clook)", name);
}

void disk_init(void)
{
    if (cfg.cylinders <= 0) die("--cylinders must be positive");
    if (cfg.disks <= 0 || cfg.disks > MAX_DISKS)
        die("--disks must be in 1..%d", MAX_DISKS);
    if (cfg.head < 0 || cfg.head >= disk_cylinders())
        die("--head must be in 0..%d", disk_cylinders() - 1);
    if (cfg.seek_speed <= 0) die("--seek-speed must be positive");
    if (cfg.seek_cost < 0 || cfg.transfer_cost < 0) die("disk costs must be >= 0");
    memset(disks, 0, sizeof(disks));
    disk_total_movement = disk_served = disk_wait_total = 0;
    for (int i = 0; i < cfg.disks; i++) {
        disks[i].head = cfg.head;
        disks[i].direction = cfg.direction;
    }
}

int disk_count(void) { return cfg.disks; }
int disk_head(void) { return disks[0].head; }
int disk_head_at(int disk) { return disks[disk].head; }
long disk_movement_at(int disk) { return disks[disk].movement; }
long disk_served_at(int disk) { return disks[disk].served; }

int disk_pending(void)
{
    int count = 0;
    for (int i = 0; i < cfg.disks; i++) count += disks[i].npending;
    return count;
}

bool disk_busy(void)
{
    for (int i = 0; i < cfg.disks; i++)
        if (disks[i].busy) return true;
    return false;
}

void disk_kick(void)
{
    for (int d = 0; d < cfg.disks; d++) {
        disk_state_t *disk = &disks[d];
        if (disk->busy || disk->npending == 0) continue;

        int via[2] = { -1, -1 };
        int i = disk_sched->pick(disk->pending, disk->npending, disk->head,
                                 disk_cylinders(), &disk->direction, via);
        if (i < 0 || i >= disk->npending)
            die("disk scheduler returned bad index %d", i);
        disk->active = disk->pending[i];
        for (int j = i; j < disk->npending - 1; j++)
            disk->pending[j] = disk->pending[j + 1];
        disk->npending--;

        long move = 0;
        int at = disk->head;
        for (int k = 0; k < 2; k++) {
            if (via[k] < 0) continue;
            if (via[k] >= disk_cylinders())
                die("disk scheduler: via cylinder %d out of range", via[k]);
            move += labs((long)via[k] - at);
            at = via[k];
        }
        move += labs((long)disk->active.cylinder - at);
        disk->movement += move;
        disk_total_movement += move;
        disk_wait_total += now - disk->active.submitted;
        disk->head = disk->active.cylinder;
        disk->busy = true;
        tick_t service = (move * cfg.seek_cost + cfg.seek_speed - 1) / cfg.seek_speed
                         + cfg.transfer_cost;
        if (service < 1) service = 1;
        trace("DISK%d start %s P%d cyl %d (move %ld, done at t=%ld)",
              d, disk->active.type == DR_PAGEIN ? "page-in" : "file-io",
              disk->active.pid, disk->active.cylinder, move, now + service);
        event_push_disk(now + service, disk->active.pid, d);
    }
}

void disk_submit(dreq_t r)
{
    if (r.cylinder < 0 || r.cylinder >= cfg.cylinders)
        die("P%d: cylinder %d out of range 0..%d", r.pid, r.cylinder, cfg.cylinders - 1);
    int disk_id = r.cylinder % cfg.disks;
    r.cylinder /= cfg.disks;
    disk_state_t *disk = &disks[disk_id];
    if (disk->npending >= MAX_DISK_REQ) die("disk queue overflow");
    r.submitted = now;
    disk->pending[disk->npending++] = r;
    pcb_t *p = proc_by_pid(r.pid);
    if (p) p->disk_requests++;
    trace("DISK%d submit %s P%d cyl %d (queue %d)",
          disk_id, r.type == DR_PAGEIN ? "page-in" : "file-io",
          r.pid, r.cylinder, disk->npending);
}

void disk_on_complete(int disk_id)
{
    if (disk_id < 0 || disk_id >= cfg.disks)
        die("EV_DISK_DONE has invalid disk index %d", disk_id);
    disk_state_t *disk = &disks[disk_id];
    if (!disk->busy) die("EV_DISK_DONE while disk %d is idle", disk_id);
    disk->busy = false;
    disk->served++;
    disk_served++;
    pcb_t *p = proc_by_pid(disk->active.pid);
    if (!p) die("disk completion for unknown pid %d", disk->active.pid);

    if (disk->active.type == DR_PAGEIN) {
        mem_install(disk->active.frame);
        kernel_make_ready(p);
    } else {
        kernel_advance(p);
    }
}
