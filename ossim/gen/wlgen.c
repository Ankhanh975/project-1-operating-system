/**
 * @file wlgen.c
 * @author Daniela Mendez Ramirez
 * @date 2026-12-18
 * @version 0.1
 * @brief Random workload generator for the ossim kernel simulator.
 * @details wlgen writes a workload file in the format that ossim reads (see
 *          include/workload.h). In this first version every process is a list
 *          of CPU bursts. The options control the number of processes, their
 *          arrivals and priorities, and the number and length of the bursts.
 *          "gen/wlgen --help" lists every option with its default.
 *
 *          Same seed, same file: wlgen has its own random number generator
 *          (SplitMix64) that uses only 64-bit integer arithmetic, so the same
 *          options and the same --seed give exactly the same file on every
 *          computer. The first lines of the file show the command that writes
 *          it again.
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

/* Every command-line option, after parsing and checking. */
typedef struct options {
    int procs;                    /* number of processes */
    int arrival_gap;              /* mean number of ticks between two arrivals */
    int prio_max;                 /* priorities are drawn from 1..prio_max */
    int bursts;                   /* CPU bursts per process */
    int cpu_min;                  /* shortest CPU burst, in ticks */
    int cpu_max;                  /* longest CPU burst, in ticks */
    int pages;                    /* virtual pages of every process */
    unsigned long long seed;      /* seed of the random generator */
    const char *output;           /* file to write, NULL = standard output */
} options_t;

/* State of one SplitMix64 random number generator. */
typedef struct rng {
    uint64_t state;               /* moves forward every time a number is drawn */
} rng_t;

/* The random streams of the generator. */
typedef struct streams {
    rng_t proc;                   /* arrivals, priorities and CPU burst lengths */
} streams_t;

/* Everything the generator needs while it writes one file. */
typedef struct generator {
    options_t opt;                /* the checked options */
    streams_t rng;                /* the random streams */
    FILE     *out;                /* where the workload is written */
} generator_t;


/* Constants */
#define WLGEN_VERSION  "0.1"      /* printed in the first line of every file */

/* Default value of every option, also shown by --help. */
#define DEF_PROCS         8
#define DEF_ARRIVAL_GAP   3
#define DEF_PRIO_MAX      5
#define DEF_BURSTS        4
#define DEF_CPU_MIN       2
#define DEF_CPU_MAX       10
#define DEF_PAGES         8
#define DEF_SEED          1

/* Largest values accepted, so that every file fits the limits of ossim. */
#define MAX_BURSTS     (MAX_OPS / 2)  /* room for a burst and the I/O after it */
#define MAX_PRIO       99             /* largest priority number */
#define MAX_LENGTH     10000          /* longest arrival gap, in ticks */


/* Prototype Functions */
void die(const char *fmt, ...);       /* also declared in sim.h */
static void set_defaults(options_t *o);
static void parse_options(int argc, char **argv, options_t *o);
static const char *need_value(int argc, char **argv, int *i);
static int  parse_int(const char *name, const char *text, int lo, int hi);
static unsigned long long parse_seed(const char *text);
static void check_options(options_t *o);
static void print_usage(void);
static uint64_t rng_next(rng_t *r);
static void rng_seed_all(streams_t *s, unsigned long long seed);
static int  rng_range(rng_t *r, int lo, int hi);
static void write_header(generator_t *g);
static void write_process(generator_t *g, int number, int arrival);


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
    o->pages        = DEF_PAGES;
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
        else if (!strcmp(a, "--pages"))        o->pages        = parse_int(a, need_value(argc, argv, &i), 1, MAX_PAGES);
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
 * @brief Checks the rules that involve more than one option.
 * @param o Options to check.
 */
static void check_options(options_t *o)
{
    if (o->cpu_min > o->cpu_max)
        die("--cpu-min (%d) is larger than --cpu-max (%d)", o->cpu_min, o->cpu_max);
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
           "  --pages N         virtual pages of each process             (default %d, max %d)\n"
           "CPU bursts\n"
           "  --bursts N        CPU bursts per process                    (default %d, max %d)\n"
           "  --cpu-min N       shortest CPU burst, in ticks              (default %d)\n"
           "  --cpu-max N       longest CPU burst, in ticks               (default %d, max %d)\n"
           "Output\n"
           "  --seed S          seed of the random generator              (default %d)\n"
           "  --output FILE     write to FILE instead of standard output (also -o)\n"
           "  --help            show this help (also -h)\n",
           DEF_PROCS, MAX_PROCS, DEF_ARRIVAL_GAP, DEF_PRIO_MAX, DEF_PAGES, MAX_PAGES,
           DEF_BURSTS, MAX_BURSTS, DEF_CPU_MIN, DEF_CPU_MAX, MAX_REFS, DEF_SEED);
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
 *          of each stream, so the streams start at unrelated points of the
 *          SplitMix64 sequence.
 * @param s Streams to initialize.
 * @param seed Value of --seed.
 */
static void rng_seed_all(streams_t *s, unsigned long long seed)
{
    rng_t master;                 /* gives the starting state of every stream */

    master.state = (uint64_t)seed;
    s->proc.state = rng_next(&master);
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
 * @brief Writes the comment block at the top of the file.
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
                    " --bursts %d --cpu-min %d --cpu-max %d --pages %d\n\n",
            o->seed, o->procs, o->arrival_gap, o->prio_max,
            o->bursts, o->cpu_min, o->cpu_max, o->pages);
}

/**
 * @brief Writes one process block, from "process" to "end".
 * @details The process has --bursts CPU bursts. A "cpu" operation without
 *          refs= makes ossim reference the pages 0, 1, ..., pages-1 in a loop.
 * @param g Generator.
 * @param number Process number: the name is P<number>, which is also its pid.
 * @param arrival Arrival tick.
 */
static void write_process(generator_t *g, int number, int arrival)
{
    const options_t *o = &g->opt;  /* shorter name */
    int prio;                     /* priority of this process */

    prio = rng_range(&g->rng.proc, 1, o->prio_max);
    fprintf(g->out, "process P%d arrive=%d prio=%d pages=%d\n", number, arrival, prio, o->pages);
    for (int burst = 1; burst <= o->bursts; burst++) {
        int length = rng_range(&g->rng.proc, o->cpu_min, o->cpu_max);  /* ticks of this burst */

        fprintf(g->out, "    cpu %d\n", length);
    }
    fprintf(g->out, "end\n\n");
}
