/**
 * @file wlgen.c
 * @author Daniela Mendez Ramirez
 * @date 2026-12-18
 * @version 1.0
 * @brief Random workload generator for the ossim kernel simulator.
 * @details wlgen writes a workload file in the format that ossim reads (see
 *          include/workload.h). Each process is a list of CPU bursts. Between
 *          two bursts a process may block on generic I/O ("io N") or on a disk
 *          request ("disk C"), and a burst may run inside a critical section
 *          protected by a shared semaphore ("wait lock" ... "signal lock").
 *          Every CPU burst lists one page reference per tick ("refs=..."),
 *          chosen by a working-set model of locality.
 *
 *          The options control the number of processes, their arrivals and
 *          priorities, the number and length of the CPU bursts, the amount of
 *          I/O, the locality of the page references and the pattern of the disk
 *          requests. "gen/wlgen --help" lists every option with its default.
 *
 *          Same seed, same file: wlgen has its own random number generator
 *          (SplitMix64) that uses only 64-bit integer arithmetic, so the same
 *          options and the same --seed give exactly the same file on every
 *          computer. The first lines of the file show the command that writes
 *          it again.
 *
 *          One random stream per part: processes, I/O, disk cylinders, page
 *          references and locks each draw from their own stream. Changing one
 *          option therefore changes only its own part of the file. For example,
 *          a sweep over --io-prob keeps the same CPU bursts and page references,
 *          which makes the experiments fair.
 * @note Compilation command (the Makefile runs it with "make"):
 *       cc -std=c99 -Wall -Wextra -Werror -O2 -g -Iinclude -o gen/wlgen gen/wlgen.c
 *       -std=c99: compiles the code as ISO C99, as the course rules require
 *       -Wall: enables common compiler warnings
 *       -Wextra: enables extra warning flags
 *       -Werror: turns every warning into an error
 *       -Iinclude: lets wlgen read the limits of ossim from include/sim.h
 *       -o: specifies the output executable name
 *       Example, from the ossim folder:
 *       gen/wlgen --procs 6 --seed 42 --output workloads/gen/example.txt
 */

/* Library Includes */
#include <errno.h>    /* errno: tells when a number is too large */
#include <limits.h>   /* ULLONG_MAX: the largest seed */
#include <stdarg.h>   /* va_list: the variable arguments of die() */
#include <stdbool.h>  /* bool, true, false */
#include <stdint.h>   /* uint64_t: the state of the random generator */
#include <stdio.h>    /* printf, fprintf, fopen, fclose */
#include <stdlib.h>   /* strtol, strtoull, exit */
#include <string.h>   /* strcmp, memset */
#include "sim.h"      /* MAX_PROCS, MAX_OPS, MAX_REFS, MAX_PAGES: limits of ossim */


/* Structure Definitions */

/* How the cylinders of the "disk C" requests of one process are chosen. */
typedef enum disk_pattern {
    DISK_RANDOM,        /* every request goes to any cylinder */
    DISK_LOCAL,         /* requests stay close to a home cylinder of the process */
    DISK_SEQUENTIAL     /* every request is a few cylinders after the previous one */
} disk_pattern_t;

/* Every command-line option, after parsing and checking. */
typedef struct options {
    int procs;                    /* number of processes */
    int arrival_gap;              /* mean number of ticks between two arrivals */
    int prio_max;                 /* priorities are drawn from 1..prio_max */
    int bursts;                   /* CPU bursts per process */
    int cpu_min;                  /* shortest CPU burst, in ticks */
    int cpu_max;                  /* longest CPU burst, in ticks */
    int io_prob;                  /* % of the gaps between bursts that block */
    int disk_prob;                /* % of those blocks that are disk requests */
    int io_min;                   /* shortest generic I/O, in ticks */
    int io_max;                   /* longest generic I/O, in ticks */
    int pages;                    /* virtual pages of every process */
    int locality;                 /* % of references inside the working set */
    int ws_size;                  /* pages in the working-set window */
    int phase;                    /* references before the window moves, 0 = never */
    int cylinders;                /* disk size, the same as ossim --cylinders */
    disk_pattern_t disk_pattern;  /* random, local or sequential */
    int disk_spread;              /* largest step of local and sequential requests */
    int lock_prob;                /* % of CPU bursts inside the shared lock */
    unsigned long long seed;      /* seed of the random generator */
    const char *output;           /* file to write, NULL = standard output */
} options_t;

/* State of one SplitMix64 random number generator. */
typedef struct rng {
    uint64_t state;               /* moves forward every time a number is drawn */
} rng_t;

/* One random stream for each part of the workload (see @details). */
typedef struct streams {
    rng_t proc;                   /* arrivals, priorities and CPU burst lengths */
    rng_t io;                     /* if a gap blocks, disk or io, and the io length */
    rng_t disk;                   /* cylinders of the disk requests */
    rng_t mem;                    /* page references */
    rng_t lock;                   /* which CPU bursts are critical sections */
} streams_t;

/* What the generator remembers about the process it is writing. */
typedef struct proc_state {
    int ws_base;                  /* first page of the current working-set window */
    int refs_in_phase;            /* references made since the window last moved */
    int anchor;                   /* home or last disk cylinder, -1 = none yet */
} proc_state_t;

/* Totals written in the last line of the file. */
typedef struct summary {
    int  cpu_bursts;              /* number of "cpu" operations */
    long cpu_ticks;               /* sum of their lengths */
    int  io_ops;                  /* number of "io" operations */
    int  disk_ops;                /* number of "disk" operations */
    int  critical_sections;       /* bursts between "wait lock" and "signal lock" */
} summary_t;

/* Everything the generator needs while it writes one file. */
typedef struct generator {
    options_t opt;                /* the checked options */
    streams_t rng;                /* the random streams */
    summary_t sum;                /* the totals so far */
    FILE     *out;                /* where the workload is written */
} generator_t;


/* Constants */
#define WLGEN_VERSION  "1.0"      /* printed in the first line of every file */
#define LOCK_NAME      "lock"     /* name of the shared semaphore */
#define PHASE_NEVER    0          /* --phase 0: the working-set window never moves */

/* Default value of every option, also shown by --help. */
#define DEF_PROCS         8
#define DEF_ARRIVAL_GAP   3
#define DEF_PRIO_MAX      5
#define DEF_BURSTS        4
#define DEF_CPU_MIN       2
#define DEF_CPU_MAX       10
#define DEF_IO_PROB       50
#define DEF_DISK_PROB     50
#define DEF_IO_MIN        2
#define DEF_IO_MAX        8
#define DEF_PAGES         8
#define DEF_LOCALITY      90
#define DEF_WS_SIZE       3
#define DEF_PHASE         25
#define DEF_CYLINDERS     200
#define DEF_DISK_PATTERN  DISK_RANDOM
#define DEF_DISK_SPREAD   10
#define DEF_LOCK_PROB     0
#define DEF_SEED          1

/* Largest values accepted, so that every file fits the limits of ossim. */
#define MAX_BURSTS     (MAX_OPS / 4)  /* one burst needs at most 4 operations:
                                         wait, cpu, signal and io or disk */
#define MAX_PRIO       99             /* largest priority number */
#define MAX_LENGTH     10000          /* longest arrival gap or I/O, in ticks */
#define MAX_CYLINDERS  1000000        /* largest disk */


/* Prototype Functions */
void die(const char *fmt, ...);       /* also declared in sim.h */
static void set_defaults(options_t *o);
static void parse_options(int argc, char **argv, options_t *o);
static const char *need_value(int argc, char **argv, int *i);
static int  parse_int(const char *name, const char *text, int lo, int hi);
static unsigned long long parse_seed(const char *text);
static disk_pattern_t parse_pattern(const char *text);
static void check_options(options_t *o);
static void print_usage(void);
static uint64_t rng_next(rng_t *r);
static void rng_seed_all(streams_t *s, unsigned long long seed);
static int  rng_range(rng_t *r, int lo, int hi);
static bool rng_chance(rng_t *r, int percent);
static void write_header(generator_t *g);
static void write_process(generator_t *g, int number, int arrival);
static void write_cpu_burst(generator_t *g, proc_state_t *st, int length);
static int  next_page(generator_t *g, proc_state_t *st);
static int  next_cylinder(generator_t *g, proc_state_t *st);
static void write_summary(generator_t *g);
static const char *pattern_name(disk_pattern_t p);
static int  clamp(int value, int lo, int hi);


/* Main Function */
int main(int argc, char **argv)
{
    generator_t g;                /* the whole state of this run */
    int arrival = 0;              /* arrival tick of the next process */

    memset(&g, 0, sizeof(g));
    set_defaults(&g.opt);
    parse_options(argc, argv, &g.opt);
    check_options(&g.opt);

    /* Write to the file given with --output, otherwise to standard output. */
    g.out = stdout;
    if (g.opt.output != NULL) {
        g.out = fopen(g.opt.output, "w");
        if (g.out == NULL) die("cannot write '%s'", g.opt.output);
    }

    rng_seed_all(&g.rng, g.opt.seed);
    write_header(&g);

    /* The processes, one after the other. The gap between two arrivals is
     * uniform in 0..2*arrival_gap, so on average it is arrival_gap ticks. */
    for (int number = 1; number <= g.opt.procs; number++) {
        write_process(&g, number, arrival);
        if (number < g.opt.procs)
            arrival += rng_range(&g.rng.proc, 0, 2 * g.opt.arrival_gap);
    }
    write_summary(&g);

    /* A failed write (full disk, closed pipe) is an error, not a short file. */
    if (ferror(g.out)) die("error while writing the workload");
    if (g.out != stdout && fclose(g.out) != 0) die("cannot finish writing '%s'", g.opt.output);
    return 0;
}


/* Function Definitions */

/**
 * @brief Prints an error message and stops the program with exit status 1.
 * @param fmt Format of the message, as in printf, followed by its values.
 */
void die(const char *fmt, ...)
{
    va_list args;                 /* the values that follow fmt */

    va_start(args, fmt);
    fprintf(stderr, "wlgen: ");
    vfprintf(stderr, fmt, args);
    fprintf(stderr, "\n");
    va_end(args);
    exit(EXIT_FAILURE);
}

/**
 * @brief Fills the options with their default values.
 * @param o Options to fill.
 */
static void set_defaults(options_t *o)
{
    o->procs        = DEF_PROCS;
    o->arrival_gap  = DEF_ARRIVAL_GAP;
    o->prio_max     = DEF_PRIO_MAX;
    o->bursts       = DEF_BURSTS;
    o->cpu_min      = DEF_CPU_MIN;
    o->cpu_max      = DEF_CPU_MAX;
    o->io_prob      = DEF_IO_PROB;
    o->disk_prob    = DEF_DISK_PROB;
    o->io_min       = DEF_IO_MIN;
    o->io_max       = DEF_IO_MAX;
    o->pages        = DEF_PAGES;
    o->locality     = DEF_LOCALITY;
    o->ws_size      = DEF_WS_SIZE;
    o->phase        = DEF_PHASE;
    o->cylinders    = DEF_CYLINDERS;
    o->disk_pattern = DEF_DISK_PATTERN;
    o->disk_spread  = DEF_DISK_SPREAD;
    o->lock_prob    = DEF_LOCK_PROB;
    o->seed         = DEF_SEED;
    o->output       = NULL;
}

/**
 * @brief Reads the command line into the options.
 * @details Every option is "--name value". The ranges keep each file inside
 *          the limits of ossim (sim.h). --help prints the help and exits.
 * @param argc Number of command-line arguments.
 * @param argv The command-line arguments.
 * @param o Options to update.
 */
static void parse_options(int argc, char **argv, options_t *o)
{
    for (int i = 1; i < argc; i++) {
        const char *a = argv[i];  /* the option being read */

        if (!strcmp(a, "--help") || !strcmp(a, "-h")) { print_usage(); exit(EXIT_SUCCESS); }
        else if (!strcmp(a, "--procs"))        o->procs        = parse_int(a, need_value(argc, argv, &i), 1, MAX_PROCS);
        else if (!strcmp(a, "--arrival-gap"))  o->arrival_gap  = parse_int(a, need_value(argc, argv, &i), 0, MAX_LENGTH);
        else if (!strcmp(a, "--prio-max"))     o->prio_max     = parse_int(a, need_value(argc, argv, &i), 1, MAX_PRIO);
        else if (!strcmp(a, "--bursts"))       o->bursts       = parse_int(a, need_value(argc, argv, &i), 1, MAX_BURSTS);
        else if (!strcmp(a, "--cpu-min"))      o->cpu_min      = parse_int(a, need_value(argc, argv, &i), 1, MAX_REFS);
        else if (!strcmp(a, "--cpu-max"))      o->cpu_max      = parse_int(a, need_value(argc, argv, &i), 1, MAX_REFS);
        else if (!strcmp(a, "--io-prob"))      o->io_prob      = parse_int(a, need_value(argc, argv, &i), 0, 100);
        else if (!strcmp(a, "--disk-prob"))    o->disk_prob    = parse_int(a, need_value(argc, argv, &i), 0, 100);
        else if (!strcmp(a, "--io-min"))       o->io_min       = parse_int(a, need_value(argc, argv, &i), 1, MAX_LENGTH);
        else if (!strcmp(a, "--io-max"))       o->io_max       = parse_int(a, need_value(argc, argv, &i), 1, MAX_LENGTH);
        else if (!strcmp(a, "--pages"))        o->pages        = parse_int(a, need_value(argc, argv, &i), 1, MAX_PAGES);
        else if (!strcmp(a, "--locality"))     o->locality     = parse_int(a, need_value(argc, argv, &i), 0, 100);
        else if (!strcmp(a, "--ws-size"))      o->ws_size      = parse_int(a, need_value(argc, argv, &i), 1, MAX_PAGES);
        else if (!strcmp(a, "--phase"))        o->phase        = parse_int(a, need_value(argc, argv, &i), 0, MAX_LENGTH);
        else if (!strcmp(a, "--cylinders"))    o->cylinders    = parse_int(a, need_value(argc, argv, &i), 1, MAX_CYLINDERS);
        else if (!strcmp(a, "--disk-pattern")) o->disk_pattern = parse_pattern(need_value(argc, argv, &i));
        else if (!strcmp(a, "--disk-spread"))  o->disk_spread  = parse_int(a, need_value(argc, argv, &i), 1, MAX_CYLINDERS);
        else if (!strcmp(a, "--lock-prob"))    o->lock_prob    = parse_int(a, need_value(argc, argv, &i), 0, 100);
        else if (!strcmp(a, "--seed"))         o->seed         = parse_seed(need_value(argc, argv, &i));
        else if (!strcmp(a, "--output") || !strcmp(a, "-o")) o->output = need_value(argc, argv, &i);
        else die("unknown option '%s' (try --help)", a);
    }
}

/**
 * @brief Returns the value that follows an option and moves past it.
 * @param argc Number of command-line arguments.
 * @param argv The command-line arguments.
 * @param i Index of the option; it is moved to the index of its value.
 * @return The text of the value.
 */
static const char *need_value(int argc, char **argv, int *i)
{
    if (*i + 1 >= argc) die("option '%s' needs a value (try --help)", argv[*i]);
    *i = *i + 1;
    return argv[*i];
}

/**
 * @brief Converts the value of an option to an integer and checks its range.
 * @param name Name of the option, for the error message.
 * @param text Value to convert; the whole text must be a number.
 * @param lo Smallest value accepted.
 * @param hi Largest value accepted.
 * @return The number.
 */
static int parse_int(const char *name, const char *text, int lo, int hi)
{
    char *end;                    /* first character after the number */
    long value;                   /* the number read */

    errno = 0;
    value = strtol(text, &end, 10);
    if (errno != 0 || end == text || *end != '\0' || value < lo || value > hi)
        die("%s needs a whole number in %d..%d, got '%s'", name, lo, hi, text);
    return (int)value;
}

/**
 * @brief Converts the value of --seed to an unsigned 64-bit number.
 * @param text Value to convert; only digits are accepted.
 * @return The seed.
 */
static unsigned long long parse_seed(const char *text)
{
    char *end;                    /* first character after the number */
    unsigned long long value;     /* the number read */

    /* strtoull() would also accept "-1" (as a huge number) and spaces. */
    if (text[0] < '0' || text[0] > '9')
        die("--seed needs a whole number in 0..%llu, got '%s'", ULLONG_MAX, text);
    errno = 0;
    value = strtoull(text, &end, 10);
    if (errno != 0 || *end != '\0')
        die("--seed needs a whole number in 0..%llu, got '%s'", ULLONG_MAX, text);
    return value;
}

/**
 * @brief Converts the value of --disk-pattern to a disk_pattern_t.
 * @param text "random", "local" or "sequential".
 * @return The pattern.
 */
static disk_pattern_t parse_pattern(const char *text)
{
    if (!strcmp(text, "random"))     return DISK_RANDOM;
    if (!strcmp(text, "local"))      return DISK_LOCAL;
    if (!strcmp(text, "sequential")) return DISK_SEQUENTIAL;
    die("--disk-pattern must be random, local or sequential, got '%s'", text);
    return DISK_RANDOM;           /* not reached: die() stops the program */
}

/**
 * @brief Checks the rules that involve more than one option.
 * @details A minimum larger than its maximum is an error. A working-set
 *          window larger than the address space, or a disk step larger than
 *          the disk, is reduced to the whole address space or the whole disk;
 *          the header of the file shows the value that was used.
 * @param o Options to check and adjust.
 */
static void check_options(options_t *o)
{
    if (o->cpu_min > o->cpu_max)
        die("--cpu-min (%d) is larger than --cpu-max (%d)", o->cpu_min, o->cpu_max);
    if (o->io_min > o->io_max)
        die("--io-min (%d) is larger than --io-max (%d)", o->io_min, o->io_max);
    if (o->ws_size > o->pages)
        o->ws_size = o->pages;
    if (o->disk_spread > o->cylinders)
        o->disk_spread = o->cylinders;
}

/**
 * @brief Prints the list of options with their defaults.
 */
static void print_usage(void)
{
    printf("usage: gen/wlgen [options]\n"
           "Writes a random ossim workload. The same options and --seed always give\n"
           "the same file. Run it from the ossim folder.\n"
           "\n"
           "Processes\n"
           "  --procs N         number of processes                       (default %d, max %d)\n"
           "  --arrival-gap N   mean ticks between two arrivals, 0 = all at tick 0 (default %d)\n"
           "  --prio-max N      priorities are drawn from 1..N, 1 = highest (default %d)\n"
           "CPU bursts\n"
           "  --bursts N        CPU bursts per process                    (default %d, max %d)\n"
           "  --cpu-min N       shortest CPU burst, in ticks              (default %d)\n"
           "  --cpu-max N       longest CPU burst, in ticks               (default %d, max %d)\n"
           "I/O between two CPU bursts\n"
           "  --io-prob P       %% of the gaps where the process blocks    (default %d)\n"
           "  --disk-prob P     %% of those blocks that are disk requests  (default %d)\n"
           "  --io-min N        shortest generic I/O, in ticks            (default %d)\n"
           "  --io-max N        longest generic I/O, in ticks             (default %d)\n"
           "Page references (one per CPU tick)\n"
           "  --pages N         virtual pages of each process             (default %d, max %d)\n"
           "  --locality P      %% of references inside the working set    (default %d)\n"
           "  --ws-size N       pages in the working-set window           (default %d)\n"
           "  --phase N         references before the window moves, 0 = never (default %d)\n"
           "Disk requests\n"
           "  --cylinders N     disk size, use the same value in ossim    (default %d)\n"
           "  --disk-pattern X  random | local | sequential               (default %s)\n"
           "  --disk-spread N   largest step of local/sequential requests (default %d)\n"
           "Critical sections\n"
           "  --lock-prob P     %% of CPU bursts inside a shared lock      (default %d)\n"
           "Output\n"
           "  --seed S          seed of the random generator              (default %d)\n"
           "  --output FILE     write to FILE instead of standard output (also -o)\n"
           "  --help            show this help (also -h)\n",
           DEF_PROCS, MAX_PROCS, DEF_ARRIVAL_GAP, DEF_PRIO_MAX,
           DEF_BURSTS, MAX_BURSTS, DEF_CPU_MIN, DEF_CPU_MAX, MAX_REFS,
           DEF_IO_PROB, DEF_DISK_PROB, DEF_IO_MIN, DEF_IO_MAX,
           DEF_PAGES, MAX_PAGES, DEF_LOCALITY, DEF_WS_SIZE, DEF_PHASE,
           DEF_CYLINDERS, pattern_name(DEF_DISK_PATTERN), DEF_DISK_SPREAD,
           DEF_LOCK_PROB, DEF_SEED);
}

/**
 * @brief Draws the next 64-bit number of a SplitMix64 generator.
 * @details SplitMix64 by Steele, Lea and Flood (OOPSLA 2014), as in the
 *          public-domain code of Sebastiano Vigna:
 *          https://prng.di.unimi.it/splitmix64.c
 *          The state moves forward by a fixed odd constant and the result is
 *          mixed with shifts and multiplications. Only 64-bit unsigned integer
 *          arithmetic is used, so every computer gives the same numbers.
 * @param r Generator to use.
 * @return A number in 0..2^64-1.
 */
static uint64_t rng_next(rng_t *r)
{
    uint64_t z;                   /* the number being mixed */

    r->state += 0x9E3779B97F4A7C15ULL;
    z = r->state;
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
    return z ^ (z >> 31);
}

/**
 * @brief Gives every random stream its own starting state.
 * @details A master generator, seeded with --seed, draws the starting state
 *          of each stream. The streams then start at unrelated points of the
 *          SplitMix64 sequence, so they do not repeat each other.
 * @param s Streams to initialize.
 * @param seed Value of --seed.
 */
static void rng_seed_all(streams_t *s, unsigned long long seed)
{
    rng_t master;                 /* gives the starting state of every stream */

    master.state = (uint64_t)seed;
    s->proc.state = rng_next(&master);
    s->io.state   = rng_next(&master);
    s->disk.state = rng_next(&master);
    s->mem.state  = rng_next(&master);
    s->lock.state = rng_next(&master);
}

/**
 * @brief Draws a whole number between lo and hi, both included.
 * @details Every value has the same chance. The remainder of a 64-bit number
 *          is used; for ranges this small the bias is below one in 10^12.
 * @param r Stream to draw from.
 * @param lo Smallest value.
 * @param hi Largest value, at least lo.
 * @return A number in lo..hi.
 */
static int rng_range(rng_t *r, int lo, int hi)
{
    uint64_t span = (uint64_t)((long long)hi - lo + 1);  /* how many values exist */

    return lo + (int)(rng_next(r) % span);
}

/**
 * @brief Returns true with the given probability.
 * @details 0 % and 100 % do not draw a number, so they never move the stream.
 * @param r Stream to draw from.
 * @param percent Probability in percent, 0..100.
 * @return true in about percent cases out of 100.
 */
static bool rng_chance(rng_t *r, int percent)
{
    if (percent <= 0)   return false;
    if (percent >= 100) return true;
    return rng_range(r, 1, 100) <= percent;
}

/**
 * @brief Writes the comment block at the top of the file, and the semaphore.
 * @details The comment shows the exact command that writes this file again,
 *          with every option in a fixed order. The --output path is left out,
 *          so the content of the file does not depend on where it is saved.
 * @param g Generator.
 */
static void write_header(generator_t *g)
{
    const options_t *o = &g->opt;  /* shorter name */

    fprintf(g->out, "# ossim workload written by wlgen %s (COMP2040 group project).\n", WLGEN_VERSION);
    fprintf(g->out, "# Write the same file again, from the ossim folder, with:\n");
    fprintf(g->out, "#   gen/wlgen --seed %llu --procs %d --arrival-gap %d --prio-max %d"
                    " --bursts %d --cpu-min %d --cpu-max %d --io-prob %d --disk-prob %d"
                    " --io-min %d --io-max %d --pages %d --locality %d --ws-size %d --phase %d"
                    " --cylinders %d --disk-pattern %s --disk-spread %d --lock-prob %d\n",
            o->seed, o->procs, o->arrival_gap, o->prio_max,
            o->bursts, o->cpu_min, o->cpu_max, o->io_prob, o->disk_prob,
            o->io_min, o->io_max, o->pages, o->locality, o->ws_size, o->phase,
            o->cylinders, pattern_name(o->disk_pattern), o->disk_spread, o->lock_prob);
    fprintf(g->out, "# Run it with the same disk size: ./ossim <file> --cylinders %d\n\n", o->cylinders);
    if (o->lock_prob > 0)
        fprintf(g->out, "semaphore %s 1\n\n", LOCK_NAME);
}

/**
 * @brief Writes one process block, from "process" to "end".
 * @details The process has --bursts CPU bursts and ends with a CPU burst.
 *          In each gap between two bursts it blocks with probability
 *          --io-prob; a block is a disk request with probability --disk-prob,
 *          otherwise a generic I/O. A gap that does not block gives two cpu
 *          operations in a row, which ossim runs one after the other.
 * @param g Generator.
 * @param number Process number: the name is P<number>, which is also its pid.
 * @param arrival Arrival tick.
 */
static void write_process(generator_t *g, int number, int arrival)
{
    const options_t *o = &g->opt;  /* shorter name */
    proc_state_t st;              /* locality and disk state of this process */
    int prio;                     /* priority of this process */

    prio = rng_range(&g->rng.proc, 1, o->prio_max);
    st.ws_base = rng_range(&g->rng.mem, 0, o->pages - o->ws_size);
    st.refs_in_phase = 0;
    st.anchor = -1;

    fprintf(g->out, "process P%d arrive=%d prio=%d pages=%d\n", number, arrival, prio, o->pages);
    for (int burst = 1; burst <= o->bursts; burst++) {
        int length = rng_range(&g->rng.proc, o->cpu_min, o->cpu_max);  /* ticks of this burst */
        bool locked = rng_chance(&g->rng.lock, o->lock_prob);           /* inside the lock? */

        if (locked) fprintf(g->out, "    wait %s\n", LOCK_NAME);
        write_cpu_burst(g, &st, length);
        if (locked) {
            fprintf(g->out, "    signal %s\n", LOCK_NAME);
            g->sum.critical_sections++;
        }

        if (burst == o->bursts) break;                     /* no gap after the last burst */
        if (!rng_chance(&g->rng.io, o->io_prob)) continue; /* this gap does not block */
        if (rng_chance(&g->rng.io, o->disk_prob)) {
            fprintf(g->out, "    disk %d\n", next_cylinder(g, &st));
            g->sum.disk_ops++;
        } else {
            fprintf(g->out, "    io %d\n", rng_range(&g->rng.io, o->io_min, o->io_max));
            g->sum.io_ops++;
        }
    }
    fprintf(g->out, "end\n\n");
}

/**
 * @brief Writes one "cpu" operation with one page reference per tick.
 * @param g Generator.
 * @param st State of the process, for the locality model.
 * @param length Ticks of the burst.
 */
static void write_cpu_burst(generator_t *g, proc_state_t *st, int length)
{
    fprintf(g->out, "    cpu %d refs=", length);
    for (int tick = 0; tick < length; tick++) {
        if (tick > 0) fputc(',', g->out);
        fprintf(g->out, "%d", next_page(g, st));
    }
    fputc('\n', g->out);
    g->sum.cpu_bursts++;
    g->sum.cpu_ticks += length;
}

/**
 * @brief Chooses the next page reference with the working-set model.
 * @details The process uses a window of --ws-size neighbouring pages, its
 *          working set. With probability --locality the reference is a page
 *          of the window, otherwise any page of the process. After every
 *          --phase references the window jumps to a new random place: the
 *          program moves to another part of its code (textbook Sec. 10.6.1).
 *          High locality and a small window give few page faults; low locality
 *          spreads the references over the whole address space.
 * @param g Generator.
 * @param st State of the process.
 * @return A page in 0..pages-1.
 */
static int next_page(generator_t *g, proc_state_t *st)
{
    const options_t *o = &g->opt;  /* shorter name */
    rng_t *r = &g->rng.mem;       /* stream of the page references */

    if (o->phase != PHASE_NEVER && st->refs_in_phase == o->phase) {
        st->ws_base = rng_range(r, 0, o->pages - o->ws_size);
        st->refs_in_phase = 0;
    }
    st->refs_in_phase++;

    if (rng_chance(r, o->locality))
        return st->ws_base + rng_range(r, 0, o->ws_size - 1);   /* inside the window */
    return rng_range(r, 0, o->pages - 1);                      /* anywhere */
}

/**
 * @brief Chooses the cylinder of the next disk request of a process.
 * @details random: any cylinder. local: the first request picks a home
 *          cylinder for the process, and every request falls within
 *          --disk-spread cylinders of it (like a process that works on one
 *          file). sequential: the first request is random, and each next one
 *          is 1..--disk-spread cylinders after the previous one, wrapping at
 *          the end of the disk (like a file read in order).
 * @param g Generator.
 * @param st State of the process.
 * @return A cylinder in 0..cylinders-1.
 */
static int next_cylinder(generator_t *g, proc_state_t *st)
{
    const options_t *o = &g->opt;  /* shorter name */
    rng_t *r = &g->rng.disk;      /* stream of the disk cylinders */
    int last = o->cylinders - 1;  /* highest cylinder */
    int cylinder;                 /* the result */

    switch (o->disk_pattern) {
    case DISK_LOCAL:
        if (st->anchor < 0) st->anchor = rng_range(r, 0, last);
        cylinder = clamp(st->anchor + rng_range(r, -o->disk_spread, o->disk_spread), 0, last);
        break;
    case DISK_SEQUENTIAL:
        if (st->anchor < 0) cylinder = rng_range(r, 0, last);
        else                cylinder = (st->anchor + rng_range(r, 1, o->disk_spread)) % o->cylinders;
        st->anchor = cylinder;
        break;
    case DISK_RANDOM:
    default:
        cylinder = rng_range(r, 0, last);
        break;
    }
    return cylinder;
}

/**
 * @brief Writes the last comment line, with the totals of the file.
 * @param g Generator.
 */
static void write_summary(generator_t *g)
{
    const summary_t *s = &g->sum;  /* shorter name */

    fprintf(g->out, "# Summary: %d processes, %d cpu bursts (%ld ticks), %d io,"
                    " %d disk requests, %d critical sections.\n",
            g->opt.procs, s->cpu_bursts, s->cpu_ticks, s->io_ops, s->disk_ops,
            s->critical_sections);
}

/**
 * @brief Returns the name of a disk pattern, as written on the command line.
 * @param p The pattern.
 * @return "random", "local" or "sequential".
 */
static const char *pattern_name(disk_pattern_t p)
{
    switch (p) {
    case DISK_LOCAL:      return "local";
    case DISK_SEQUENTIAL: return "sequential";
    case DISK_RANDOM:
    default:              return "random";
    }
}

/**
 * @brief Limits a value to the range lo..hi.
 * @param value Value to limit.
 * @param lo Smallest result.
 * @param hi Largest result.
 * @return lo if value < lo, hi if value > hi, otherwise value.
 */
static int clamp(int value, int lo, int hi)
{
    if (value < lo) return lo;
    if (value > hi) return hi;
    return value;
}
