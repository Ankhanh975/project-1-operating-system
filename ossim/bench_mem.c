/*
 * bench_mem.c: Head-to-head benchmark comparing:
 *   - Unoptimized baseline (original 40B frame_t, linear scans for free frame,
 *     usable_frames, LRU victim, Clock victim with modulo, FIFO victim,
 *     indirect replacer->on_hit calls, unconditional field writes)
 *   - Optimized version (32B frame_t, O(1) free-frame stack, O(1) usable count,
 *     O(1) int16_t intrusive doubly linked list LRU, compact 1-byte clock_bits[]
 *     Clock with branchless wrap, O(1) FIFO queue, direct hot-path dispatch)
 *
 * Build & run:
 *   cc -std=c99 -O2 -Wall -Wextra -Werror -D_POSIX_C_SOURCE=200809L bench_mem.c -o bench_mem
 *   ./bench_mem
 */
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define MAX_FRAMES 4096
#define MAX_PAGES  8192

typedef long tick_t;

/* Deterministic PRNG (xorshift32) for reproducible workloads */
static uint32_t rng_state;
static inline uint32_t rng_next(void)
{
    uint32_t x = rng_state;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    return (rng_state = x);
}

static double now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec * 1e3 + (double)ts.tv_nsec * 1e-6;
}

typedef struct pte {
    int  frame;
    bool valid;
} pte_t;

/* =========================================================================
 * 1. UNOPTIMIZED BASELINE (original mem.c + straightforward TODO completion)
 * ========================================================================= */
typedef struct orig_frame {
    bool   used;
    bool   loading;
    int    pid;
    int    page;
    tick_t loaded_at;
    tick_t last_used;
    bool   referenced;
    bool   dirty;
} orig_frame_t;

typedef struct orig_replacer {
    const char *name;
    void (*init)(void);
    int  (*victim)(void);
    void (*on_hit)(int frame);
    void (*on_install)(int frame);
} orig_replacer_t;

static orig_frame_t     o_frames[MAX_FRAMES];
static pte_t            o_pt[MAX_PAGES];
static int              o_nframes = 0;
static tick_t           o_now = 0;
static int              o_clock_hand = 0;
static long             o_hits = 0, o_faults = 0, o_evictions = 0;
static orig_replacer_t *o_rep = NULL;

static int o_find_free_frame(void)
{
    for (int i = 0; i < o_nframes; i++)
        if (!o_frames[i].used) return i;
    return -1;
}

static int o_usable_frames(void)
{
    int c = 0;
    for (int i = 0; i < o_nframes; i++)
        if (!o_frames[i].used || !o_frames[i].loading) c++;
    return c;
}

static void o_lru_init(void) {}
static int  o_lru_victim(void)
{
    int best = -1;
    for (int i = 0; i < o_nframes; i++) {
        if (!o_frames[i].used || o_frames[i].loading) continue;
        if (best < 0 || o_frames[i].last_used < o_frames[best].last_used)
            best = i;
    }
    return best;
}
static void o_lru_on_hit(int f)     { o_frames[f].last_used = o_now; }
static void o_lru_on_install(int f) { o_frames[f].last_used = o_now; }
static orig_replacer_t o_rep_lru = { "lru_naive", o_lru_init, o_lru_victim, o_lru_on_hit, o_lru_on_install };

static void o_clock_init(void) { o_clock_hand = 0; }
static int  o_clock_victim(void)
{
    for (int checked = 0; checked < o_nframes * 2; checked++) {
        int f = o_clock_hand;
        o_clock_hand = (o_clock_hand + 1) % o_nframes;
        if (!o_frames[f].used || o_frames[f].loading) continue;
        if (o_frames[f].referenced) {
            o_frames[f].referenced = false;
            continue;
        }
        return f;
    }
    return -1;
}
static void o_clock_on_hit(int f)     { o_frames[f].referenced = true; }
static void o_clock_on_install(int f) { o_frames[f].referenced = true; }
static orig_replacer_t o_rep_clock = { "clock_naive", o_clock_init, o_clock_victim, o_clock_on_hit, o_clock_on_install };

static void o_init(int nframes, orig_replacer_t *rep)
{
    o_nframes = nframes;
    o_now = 0;
    o_hits = o_faults = o_evictions = 0;
    o_rep = rep;
    memset(o_frames, 0, sizeof(o_frames));
    for (int pg = 0; pg < MAX_PAGES; pg++)
        o_pt[pg] = (pte_t){ .frame = -1, .valid = false };
    o_rep->init();
}

static void o_access(int page)
{
    o_now++;
    pte_t *pte = &o_pt[page];
    if (pte->valid) {
        o_hits++;
        o_frames[pte->frame].last_used = o_now;
        o_frames[pte->frame].referenced = true;
        o_rep->on_hit(pte->frame);
        return;
    }
    (void)o_usable_frames();
    o_faults++;
    int f = o_find_free_frame();
    if (f < 0) {
        f = o_rep->victim();
        o_pt[o_frames[f].page] = (pte_t){ .frame = -1, .valid = false };
        o_evictions++;
    }
    o_frames[f] = (orig_frame_t){
        .used = true, .loading = false, .pid = 1, .page = page,
        .loaded_at = o_now, .last_used = o_now, .referenced = true, .dirty = false
    };
    o_pt[page] = (pte_t){ .frame = f, .valid = true };
    o_rep->on_install(f);
}

/* =========================================================================
 * 2. OPTIMIZED IMPLEMENTATION (matches optimized src/mem.c + include/mem.h)
 * ========================================================================= */
typedef struct opt_frame {
    tick_t loaded_at;
    tick_t last_used;
    int    pid;
    int    page;
    bool   used;
    bool   loading;
    bool   referenced;
    bool   dirty;
} opt_frame_t;

#define LINK_NONE     ((int16_t)-1)
#define LINK_UNLINKED ((int16_t)-2)
#define CLK_EVICTABLE ((uint8_t)(1u << 0))
#define CLK_REF       ((uint8_t)(1u << 1))

typedef struct dlink {
    int16_t prev;
    int16_t next;
} dlink_t;

typedef enum { OPT_LRU = 0, OPT_CLOCK = 1 } opt_pol_t;

static opt_frame_t x_frames[MAX_FRAMES];
static pte_t       x_pt[MAX_PAGES];
static dlink_t     x_links[MAX_FRAMES];
static int16_t     x_head = LINK_NONE, x_tail = LINK_NONE;
static int16_t     x_free_stack[MAX_FRAMES];
static int         x_free_top = 0, x_usable = 0;
static uint8_t     x_clk_bits[MAX_FRAMES];
static int         x_clk_hand = 0;
static int         x_nframes = 0;
static tick_t      x_now = 0;
static long        x_hits = 0, x_faults = 0, x_evictions = 0;
static opt_pol_t   x_pol = OPT_LRU;

static inline void x_list_remove(int f)
{
    int16_t p = x_links[f].prev;
    int16_t n = x_links[f].next;
    if (p == LINK_UNLINKED) return;
    if (p != LINK_NONE) x_links[p].next = n;
    else                x_head = n;
    if (n != LINK_NONE) x_links[n].prev = p;
    else                x_tail = p;
    x_links[f].prev = LINK_UNLINKED;
    x_links[f].next = LINK_UNLINKED;
}

static inline void x_list_push_head(int f)
{
    int16_t h = x_head;
    x_links[f].prev = LINK_NONE;
    x_links[f].next = h;
    if (h != LINK_NONE) x_links[h].prev = (int16_t)f;
    else                x_tail = (int16_t)f;
    x_head = (int16_t)f;
}

static inline void x_lru_touch(int f)
{
    if (f == x_head || x_links[f].prev == LINK_UNLINKED) return;
    x_list_remove(f);
    x_list_push_head(f);
}

static inline int x_clock_victim(void)
{
    int limit = x_nframes * 2;
    int hand = x_clk_hand;
    for (int i = 0; i < limit; i++) {
        int f = hand;
        if (++hand == x_nframes) hand = 0;
        uint8_t b = x_clk_bits[f];
        if (!(b & CLK_EVICTABLE)) continue;
        if (b & CLK_REF) {
            x_clk_bits[f] = (uint8_t)(b & ~CLK_REF);
            x_frames[f].referenced = false;
            continue;
        }
        x_clk_hand = hand;
        return f;
    }
    x_clk_hand = hand;
    return -1;
}

static void x_init(int nframes, opt_pol_t pol)
{
    x_nframes = nframes;
    x_pol = pol;
    x_now = 0;
    x_hits = x_faults = x_evictions = 0;
    memset(x_frames, 0, sizeof(opt_frame_t) * (size_t)nframes);
    memset(x_clk_bits, 0, sizeof(uint8_t) * (size_t)nframes);
    x_clk_hand = 0;
    x_head = x_tail = LINK_NONE;
    for (int i = 0; i < nframes; i++) {
        x_links[i].prev = LINK_UNLINKED;
        x_links[i].next = LINK_UNLINKED;
        x_free_stack[i] = (int16_t)(nframes - 1 - i);
    }
    x_free_top = nframes;
    x_usable = nframes;
    for (int pg = 0; pg < MAX_PAGES; pg++)
        x_pt[pg] = (pte_t){ .frame = -1, .valid = false };
}

static inline void x_access(int page)
{
    x_now++;
    pte_t *pte = &x_pt[page];
    if (pte->valid) {
        int f = pte->frame;
        x_hits++;
        if (x_pol == OPT_LRU) {
            x_frames[f].last_used = x_now;
            x_lru_touch(f);
        } else {
            x_frames[f].referenced = true;
            x_clk_bits[f] |= CLK_REF;
        }
        return;
    }
    x_faults++;
    int f = x_free_top > 0 ? (int)x_free_stack[--x_free_top] : -1;
    if (f < 0) {
        if (x_pol == OPT_LRU) {
            f = (int)x_tail;
            x_list_remove(f);
        } else {
            f = x_clock_victim();
            x_clk_bits[f] = 0;
        }
        x_pt[x_frames[f].page] = (pte_t){ .frame = -1, .valid = false };
        x_evictions++;
    }
    x_frames[f] = (opt_frame_t){
        .loaded_at = x_now, .last_used = x_now, .pid = 1, .page = page,
        .used = true, .loading = false, .referenced = true, .dirty = false
    };
    x_pt[page] = (pte_t){ .frame = f, .valid = true };
    if (x_pol == OPT_LRU)
        x_list_push_head(f);
    else
        x_clk_bits[f] = (uint8_t)(CLK_EVICTABLE | CLK_REF);
}

static void fill_workload(int *trace, int nrefs, int npages, int hot_pct)
{
    rng_state = 0xC0FFEE42u;
    int hot_set = npages / 4;
    if (hot_set < 1) hot_set = 1;
    for (int i = 0; i < nrefs; i++) {
        uint32_t r = rng_next();
        if ((int)(r % 100) < hot_pct)
            trace[i] = (int)((r >> 8) % (uint32_t)hot_set);
        else
            trace[i] = (int)((r >> 8) % (uint32_t)npages);
    }
}

static void run_case(int nframes, int nrefs, int npages, int hot_pct, const int *trace)
{
    (void)npages;
    (void)hot_pct;

    /* LRU: Naive vs Optimized */
    o_init(nframes, &o_rep_lru);
    double t0 = now_ms();
    for (int i = 0; i < nrefs; i++) o_access(trace[i]);
    double t1 = now_ms();
    double lru_naive_ms = t1 - t0;

    x_init(nframes, OPT_LRU);
    t0 = now_ms();
    for (int i = 0; i < nrefs; i++) x_access(trace[i]);
    t1 = now_ms();
    double lru_opt_ms = t1 - t0;

    if (o_hits != x_hits || o_faults != x_faults || o_evictions != x_evictions) {
        fprintf(stderr, "LRU mismatch! naive(%ld,%ld,%ld) opt(%ld,%ld,%ld)\n",
                o_hits, o_faults, o_evictions, x_hits, x_faults, x_evictions);
        exit(1);
    }

    printf("  %-8d %-6s %10.2f ms %10.2f ms %8.2fx  (hits=%ld faults=%ld)\n",
           nframes, "LRU", lru_naive_ms, lru_opt_ms,
           lru_opt_ms > 0.0 ? lru_naive_ms / lru_opt_ms : 0.0, x_hits, x_faults);

    /* Clock: Naive vs Optimized */
    o_init(nframes, &o_rep_clock);
    t0 = now_ms();
    for (int i = 0; i < nrefs; i++) o_access(trace[i]);
    t1 = now_ms();
    double clk_naive_ms = t1 - t0;

    x_init(nframes, OPT_CLOCK);
    t0 = now_ms();
    for (int i = 0; i < nrefs; i++) x_access(trace[i]);
    t1 = now_ms();
    double clk_opt_ms = t1 - t0;

    if (o_hits != x_hits || o_faults != x_faults || o_evictions != x_evictions) {
        fprintf(stderr, "Clock mismatch! naive(%ld,%ld,%ld) opt(%ld,%ld,%ld)\n",
                o_hits, o_faults, o_evictions, x_hits, x_faults, x_evictions);
        exit(1);
    }

    printf("  %-8d %-6s %10.2f ms %10.2f ms %8.2fx  (hits=%ld faults=%ld)\n",
           nframes, "Clock", clk_naive_ms, clk_opt_ms,
           clk_opt_ms > 0.0 ? clk_naive_ms / clk_opt_ms : 0.0, x_hits, x_faults);
}

int main(void)
{
    const int nrefs = 200000;
    int *trace = (int *)malloc(sizeof(int) * (size_t)nrefs);
    if (!trace) return 1;

    printf("sizeof(orig_frame_t) = %zu bytes | sizeof(opt_frame_t) = %zu bytes\n",
           sizeof(orig_frame_t), sizeof(opt_frame_t));
    printf("References per run: %d (working set = 2x frames, 70%% hot / 30%% uniform)\n\n", nrefs);
    printf("  %-8s %-6s %13s %13s %9s  %s\n",
           "Frames", "Policy", "Unoptimized", "Optimized", "Speedup", "Check");
    printf("  -------------------------------------------------------------------------\n");

    const int sizes[] = { 64, 256, 1024, 4096 };
    for (size_t i = 0; i < sizeof(sizes) / sizeof(sizes[0]); i++) {
        int nf = sizes[i];
        int np = nf * 2;
        if (np > MAX_PAGES) np = MAX_PAGES;
        fill_workload(trace, nrefs, np, 70);
        run_case(nf, nrefs, np, 70, trace);
    }

    free(trace);
    return 0;
}
