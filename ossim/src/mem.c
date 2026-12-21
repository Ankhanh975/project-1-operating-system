/*
 * mem.c: paging with global replacement.
 *
 * Implemented policies & key optimizations:
 *   1. LRU   - O(1) lookup, insertion, deletion, hit-promotion, and eviction
 *              via an intrusive, array-indexed doubly linked list (int16_t
 *              prev/next: 4 bytes/node, 16 KB total, zero malloc/free).
 *   2. Clock - Second-chance policy using a persistent hand and a compact
 *              1-byte-per-frame flag array (4 KB total, 64 frames/cache line)
 *              with branchless wrap instead of modulo.
 *   3. FIFO  - Upgraded from O(nframes) scan to an O(1) array-indexed queue.
 *   4. Unoptimized reference policies (lru_naive, clock_naive) - Direct
 *              completions of the original TODO comments with no optimizations,
 *              selectable via --replace lru_naive / --replace clock_naive.
 *   5. Free-frame stack      - O(1) find_free_frame() & mem_free_frames().
 *   6. Usable-frame counter  - O(1) mem_usable_frames() for kernel.c.
 *   7. Per-process frame list - O(frames_owned) mem_release() instead of
 *              O(nframes + p->pages).
 *   8. Hot-path dispatch     - Eliminates indirect replacer->on_hit() calls
 *              and redundant writes inside mem_access().
 *   9. Bounded mem_init()    - Only zeroes active frames[0..nframes-1] and
 *              procs[i].page_table[0..pages-1].
 */
#include <stdint.h>
#include <string.h>
#include "mem.h"

frame_t     frames[MAX_FRAMES];
int         nframes = 0;
replacer_t *replacer = NULL;
long        mem_hits = 0, mem_faults = 0, mem_evictions = 0;

/* Policy selector tag for branch-predicted direct dispatch on hot paths */
typedef enum {
    POL_FIFO = 0,
    POL_LRU = 1,
    POL_CLOCK = 2,
    POL_LRU_NAIVE = 3,
    POL_CLOCK_NAIVE = 4
} policy_id_t;
static policy_id_t active_policy = POL_FIFO;

/* Sentinels for array-indexed doubly linked lists (MAX_FRAMES = 4096 fits int16_t) */
#define LINK_NONE     ((int16_t)-1)
#define LINK_UNLINKED ((int16_t)-2)

typedef struct dlink {
    int16_t prev;
    int16_t next;
} dlink_t;

/* Free-frame LIFO stack (O(1) alloc/free/count) */
static int16_t free_stack[MAX_FRAMES];
static int     free_top = 0;
static int     usable_count = 0;

/* Per-process intrusive frame list (O(frames_owned) mem_release) */
static dlink_t proc_links[MAX_FRAMES];
static int16_t proc_frame_head[MAX_PROCS];

/* Shared intrusive list storage for FIFO (head=oldest) and LRU (head=MRU, tail=LRU) */
static dlink_t pol_links[MAX_FRAMES];
static int16_t pol_head = LINK_NONE;
static int16_t pol_tail = LINK_NONE;

/* Compact Clock metadata: 1 byte per frame (64 frames per 64B cache line) */
#define CLK_EVICTABLE ((uint8_t)(1u << 0))   /* frame has used && !loading */
#define CLK_REF       ((uint8_t)(1u << 1))   /* second-chance reference bit */
static uint8_t clock_bits[MAX_FRAMES];
static int     clock_hand = 0;

/* Separate hand for unoptimized Clock reference policy */
static int     clock_naive_hand = 0;

/* -------------------------------------------------------------------------
 * Generic O(1) array-indexed doubly linked list helpers
 * ------------------------------------------------------------------------- */
static inline void list_remove(dlink_t *links, int16_t *head, int16_t *tail, int f)
{
    int16_t p = links[f].prev;
    int16_t n = links[f].next;
    if (p == LINK_UNLINKED) return;

    if (p != LINK_NONE) links[p].next = n;
    else                *head = n;

    if (n != LINK_NONE) links[n].prev = p;
    else                *tail = p;

    links[f].prev = LINK_UNLINKED;
    links[f].next = LINK_UNLINKED;
}

static inline void list_push_head(dlink_t *links, int16_t *head, int16_t *tail, int f)
{
    int16_t h = *head;
    links[f].prev = LINK_NONE;
    links[f].next = h;
    if (h != LINK_NONE) links[h].prev = (int16_t)f;
    else                *tail = (int16_t)f;
    *head = (int16_t)f;
}

static inline void list_push_tail(dlink_t *links, int16_t *head, int16_t *tail, int f)
{
    int16_t t = *tail;
    links[f].prev = t;
    links[f].next = LINK_NONE;
    if (t != LINK_NONE) links[t].next = (int16_t)f;
    else                *head = (int16_t)f;
    *tail = (int16_t)f;
}

/* -------------------------------------------------------------------------
 * Per-process frame ownership list helpers (O(1) attach/detach)
 * ------------------------------------------------------------------------- */
static inline int proc_index(const pcb_t *p)
{
    return (int)(p - procs);
}

static inline void proc_frame_attach(int pidx, int f)
{
    int16_t h = proc_frame_head[pidx];
    proc_links[f].prev = LINK_NONE;
    proc_links[f].next = h;
    if (h != LINK_NONE) proc_links[h].prev = (int16_t)f;
    proc_frame_head[pidx] = (int16_t)f;
}

static inline void proc_frame_detach(int pidx, int f)
{
    int16_t p = proc_links[f].prev;
    int16_t n = proc_links[f].next;
    if (p == LINK_UNLINKED) return;

    if (p != LINK_NONE) proc_links[p].next = n;
    else                proc_frame_head[pidx] = n;

    if (n != LINK_NONE) proc_links[n].prev = p;

    proc_links[f].prev = LINK_UNLINKED;
    proc_links[f].next = LINK_UNLINKED;
}

/* -------------------------------------------------------------------------
 * FIFO policy (O(1) queue: head = oldest installed, tail = newest)
 * ------------------------------------------------------------------------- */
static void fifo_init(void)        { active_policy = POL_FIFO; }
static int  fifo_victim(void)      { return (int)pol_head; }
static void fifo_on_hit(int f)     { (void)f; }
static void fifo_on_install(int f)
{
    if (pol_links[f].prev != LINK_UNLINKED)
        list_remove(pol_links, &pol_head, &pol_tail, f);
    list_push_tail(pol_links, &pol_head, &pol_tail, f);
}

static replacer_t rep_fifo = { "fifo", fifo_init, fifo_victim, fifo_on_hit, fifo_on_install };

/* -------------------------------------------------------------------------
 * LRU policy (O(1) doubly linked list: head = MRU, tail = LRU)
 * ------------------------------------------------------------------------- */
static void lru_init(void)         { active_policy = POL_LRU; }
static int  lru_victim(void)       { return (int)pol_tail; }

static inline void lru_touch(int f)
{
    if (f == pol_head || pol_links[f].prev == LINK_UNLINKED) return;
    list_remove(pol_links, &pol_head, &pol_tail, f);
    list_push_head(pol_links, &pol_head, &pol_tail, f);
}

static void lru_on_hit(int f)      { lru_touch(f); }
static void lru_on_install(int f)
{
    if (pol_links[f].prev != LINK_UNLINKED)
        list_remove(pol_links, &pol_head, &pol_tail, f);
    list_push_head(pol_links, &pol_head, &pol_tail, f);
}

static replacer_t rep_lru = { "lru", lru_init, lru_victim, lru_on_hit, lru_on_install };

/* -------------------------------------------------------------------------
 * Clock policy (second chance with compact 1-byte clock_bits[] scan)
 * ------------------------------------------------------------------------- */
static void clock_init(void)       { active_policy = POL_CLOCK; clock_hand = 0; }

static int clock_victim(void)
{
    /* Scan at most 2 full revolutions (guaranteed termination if any frame is evictable) */
    int limit = nframes * 2;
    int hand  = clock_hand;
    for (int i = 0; i < limit; i++) {
        int f = hand;
        if (++hand == nframes) hand = 0;   /* branchless-friendly wrap, no modulo */

        uint8_t b = clock_bits[f];
        if (!(b & CLK_EVICTABLE)) continue;
        if (b & CLK_REF) {
            clock_bits[f] = (uint8_t)(b & ~CLK_REF);
            frames[f].referenced = false;
            continue;
        }
        clock_hand = hand;
        return f;
    }
    clock_hand = hand;
    return -1;
}

static void clock_on_hit(int f)
{
    clock_bits[f] |= CLK_REF;
}

static void clock_on_install(int f)
{
    clock_bits[f] = (uint8_t)(CLK_EVICTABLE | CLK_REF);
}

static replacer_t rep_clock = { "clock", clock_init, clock_victim, clock_on_hit, clock_on_install };

/* -------------------------------------------------------------------------
 * Unoptimized LRU (direct TODO completion: O(nframes) scan over last_used)
 * ------------------------------------------------------------------------- */
static void lru_naive_init(void)   { active_policy = POL_LRU_NAIVE; }

static int lru_naive_victim(void)
{
    int best = -1;
    for (int i = 0; i < nframes; i++) {
        if (!frames[i].used || frames[i].loading) continue;
        if (best < 0 || frames[i].last_used < frames[best].last_used)
            best = i;
    }
    return best;
}

static void lru_naive_on_hit(int f)     { frames[f].last_used = now; }
static void lru_naive_on_install(int f) { frames[f].last_used = now; }

static replacer_t rep_lru_naive = {
    "lru_naive", lru_naive_init, lru_naive_victim, lru_naive_on_hit, lru_naive_on_install
};

/* -------------------------------------------------------------------------
 * Unoptimized Clock (direct TODO completion: scans full frame_t with %)
 * ------------------------------------------------------------------------- */
static void clock_naive_init(void)      { active_policy = POL_CLOCK_NAIVE; clock_naive_hand = 0; }

static int clock_naive_victim(void)
{
    for (int checked = 0; checked < nframes * 2; checked++) {
        int f = clock_naive_hand;
        clock_naive_hand = (clock_naive_hand + 1) % nframes;
        if (!frames[f].used || frames[f].loading) continue;
        if (frames[f].referenced) {
            frames[f].referenced = false;
            continue;
        }
        return f;
    }
    return -1;
}

static void clock_naive_on_hit(int f)     { frames[f].referenced = true; }
static void clock_naive_on_install(int f) { frames[f].referenced = true; }

static replacer_t rep_clock_naive = {
    "clock_naive", clock_naive_init, clock_naive_victim, clock_naive_on_hit, clock_naive_on_install
};

static replacer_t *all[] = { &rep_fifo, &rep_lru, &rep_clock, &rep_lru_naive, &rep_clock_naive };

void mem_select_replacer(const char *name)
{
    for (size_t i = 0; i < sizeof(all) / sizeof(all[0]); i++) {
        if (strcmp(all[i]->name, name) == 0) {
            replacer = all[i];
            replacer->init();
            return;
        }
    }
    die("unknown replacement policy '%s' (fifo, lru, clock, lru_naive, clock_naive)", name);
}

void mem_init(void)
{
    nframes = cfg.frames;
    if (nframes <= 0 || nframes > MAX_FRAMES) die("--frames must be in 1..%d", MAX_FRAMES);

    /* Zero only the active portion of frames[] and clock_bits[] */
    memset(frames, 0, sizeof(frame_t) * (size_t)nframes);
    memset(clock_bits, 0, sizeof(uint8_t) * (size_t)nframes);
    clock_hand = 0;
    clock_naive_hand = 0;

    pol_head = LINK_NONE;
    pol_tail = LINK_NONE;
    for (int i = 0; i < nframes; i++) {
        pol_links[i].prev  = LINK_UNLINKED;
        pol_links[i].next  = LINK_UNLINKED;
        proc_links[i].prev = LINK_UNLINKED;
        proc_links[i].next = LINK_UNLINKED;
    }

    /* Push in reverse order so frame 0 is popped first (matches original order) */
    free_top = nframes;
    for (int i = 0; i < nframes; i++)
        free_stack[i] = (int16_t)(nframes - 1 - i);
    usable_count = nframes;

    for (int i = 0; i < nprocs; i++) {
        proc_frame_head[i] = LINK_NONE;
        int np = procs[i].pages;
        if (np > MAX_PAGES) np = MAX_PAGES;
        for (int pg = 0; pg < np; pg++)
            procs[i].page_table[pg] = (pte_t){ .frame = -1, .valid = false };
    }
}

int mem_free_frames(void)
{
    return free_top;
}

int mem_usable_frames(void)
{
    return usable_count;
}

static inline int find_free_frame(void)
{
    return free_top > 0 ? (int)free_stack[--free_top] : -1;
}

mem_result_t mem_access(pcb_t *p, int page, int *frame_out)
{
    if (page < 0 || page >= p->pages)
        die("P%d referenced page %d outside its address space (pages=%d)", p->pid, page, p->pages);

    pte_t *pte = &p->page_table[page];
    if (pte->valid) {
        int f = pte->frame;
        mem_hits++;
        /* Direct hot-path dispatch: avoid indirect call & unused field writes */
        if (active_policy == POL_LRU) {
            frames[f].last_used = now;
            lru_touch(f);
        } else if (active_policy == POL_CLOCK) {
            frames[f].referenced = true;
            clock_bits[f] |= CLK_REF;
        } else if (active_policy == POL_LRU_NAIVE) {
            replacer->on_hit(f);
        } else if (active_policy == POL_CLOCK_NAIVE) {
            replacer->on_hit(f);
        }
        *frame_out = f;
        return MEM_HIT;
    }

    /* Page fault. Take a free frame (O(1)), or evict a page if there is none. */
    mem_faults++;
    p->page_faults++;
    int f = find_free_frame();
    if (f < 0) {
        f = replacer->victim();
        if (f < 0) die("no evictable frame: every frame is loading (frames=%d too small?)", nframes);

        /* Detach victim from replacement policy structures in O(1) */
        if (active_policy == POL_CLOCK)
            clock_bits[f] = 0;
        else if (active_policy == POL_FIFO || active_policy == POL_LRU)
            list_remove(pol_links, &pol_head, &pol_tail, f);

        pcb_t *owner = proc_by_pid(frames[f].pid);
        if (owner) {
            owner->page_table[frames[f].page] = (pte_t){ .frame = -1, .valid = false };
            proc_frame_detach(proc_index(owner), f);
        }
        mem_evictions++;
        trace("P%d page %d FAULT: evict P%d page %d from frame %d",
              p->pid, page, frames[f].pid, frames[f].page, f);
    } else {
        trace("P%d page %d FAULT: free frame %d", p->pid, page, f);
    }

    usable_count--;
    frames[f] = (frame_t){ .loaded_at = now, .last_used = now, .pid = p->pid, .page = page,
                           .used = true, .loading = true, .referenced = false, .dirty = false };
    proc_frame_attach(proc_index(p), f);
    *frame_out = f;
    return MEM_FAULT;
}

void mem_install(int f)
{
    frame_t *fr = &frames[f];
    if (!fr->used || !fr->loading) die("mem_install on frame %d that is not loading", f);
    pcb_t *p = proc_by_pid(fr->pid);
    if (!p) die("mem_install: unknown pid %d", fr->pid);

    fr->loading    = false;
    fr->loaded_at  = now;
    fr->last_used  = now;
    fr->referenced = true;
    usable_count++;

    p->page_table[fr->page] = (pte_t){ .frame = f, .valid = true };

    if (active_policy == POL_CLOCK)
        clock_bits[f] = (uint8_t)(CLK_EVICTABLE | CLK_REF);
    else if (active_policy == POL_LRU)
        lru_on_install(f);
    else if (active_policy == POL_FIFO)
        fifo_on_install(f);
    else
        replacer->on_install(f);

    trace("P%d page %d installed in frame %d", p->pid, fr->page, f);
}

void mem_release(pcb_t *p)
{
    int pidx = proc_index(p);
    int16_t cur = proc_frame_head[pidx];
    proc_frame_head[pidx] = LINK_NONE;

    /* Walk only frames owned by p: O(frames_owned) instead of O(nframes + p->pages) */
    while (cur != LINK_NONE) {
        int f = (int)cur;
        int16_t next = proc_links[f].next;
        proc_links[f].prev = LINK_UNLINKED;
        proc_links[f].next = LINK_UNLINKED;

        frame_t *fr = &frames[f];
        if (fr->loading) {
            usable_count++;   /* was not usable while loading; now becomes free */
        } else {
            if (active_policy == POL_CLOCK)
                clock_bits[f] = 0;
            else if (active_policy == POL_FIFO || active_policy == POL_LRU)
                list_remove(pol_links, &pol_head, &pol_tail, f);
        }

        if (fr->page >= 0 && fr->page < p->pages)
            p->page_table[fr->page] = (pte_t){ .frame = -1, .valid = false };

        *fr = (frame_t){ 0 };
        free_stack[free_top++] = (int16_t)f;
        cur = next;
    }
}
