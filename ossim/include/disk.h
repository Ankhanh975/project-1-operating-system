/*
 * disk.h: independently scheduled disks with a moving head and request queue.
 *
 * Requests come from page faults (DR_PAGEIN) and from `disk C` operations
 * in the workload (DR_FILEIO). The disk serves one request at a time. A
 * request takes
 *     ceil(cylinders moved * seek_cost / seek_speed) + transfer_cost
 * ticks. When it is done the kernel gets an EV_DISK_DONE event and calls
 * disk_on_complete().
 *
 * disk_submit() only adds the request to its striped disk queue. The kernel
 * calls disk_kick() after the events of a tick and again after the tick has
 * run, so requests that arrive at the same time can be scheduled together.
 *
 * A disk policy is a pick() function. It gets the pending requests, the
 * head position, disk size and direction (+1 up, -1 down, which it may
 * change), and returns the index of the request to serve next. SCAN can
 * request movement to a disk boundary through via[0].
 *
 * Every disk uses the selected policy with independent scheduler state.
 */
#ifndef OSSIM_DISK_H
#define OSSIM_DISK_H

#include "process.h"

typedef enum { DR_PAGEIN, DR_FILEIO } dreq_type_t;

typedef struct dreq {
    dreq_type_t type;
    int    pid;
    int    page;        /* DR_PAGEIN only */
    int    frame;       /* DR_PAGEIN only: the frame mem_access() kept for it */
    int    cylinder;
    tick_t submitted;
} dreq_t;

typedef struct disk_sched {
    const char *name;
    void (*init)(void);
    int  (*pick)(const dreq_t *pending, int n, int head, int cylinders,
                 int *direction, int via[2]);
} disk_sched_t;

extern disk_sched_t *disk_sched;

void disk_init(void);
void disk_select_sched(const char *name);
void disk_submit(dreq_t r);      /* adds to the queue, does not start the disk */
void disk_kick(void);            /* starts requests on every free disk */
void disk_on_complete(int disk); /* called on EV_DISK_DONE */
int  disk_head(void);
int  disk_head_at(int disk);
int  disk_count(void);
int  disk_pending(void);
bool disk_busy(void);
long disk_movement_at(int disk);
long disk_served_at(int disk);

/* Statistics */
extern long disk_total_movement;
extern long disk_served;
extern long disk_wait_total;     /* sum of (start - submitted) */

#endif
