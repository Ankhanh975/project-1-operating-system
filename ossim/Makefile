# COMP2040 ossim. Builds with gcc or clang on Linux, macOS and WSL.
CC      ?= cc
CFLAGS  ?= -std=c99 -Wall -Wextra -Werror -O2 -g -Iinclude
SRC      = $(wildcard src/*.c)
OBJ      = $(SRC:src/%.c=build/%.o)
BIN      = ossim
# Workload generator: a separate program, one source file (gen/wlgen.c).
GEN      = gen/wlgen

all: $(BIN) $(GEN)

$(BIN): $(OBJ)
	$(CC) $(CFLAGS) -o $@ $^

build/%.o: src/%.c include/*.h | build
	$(CC) $(CFLAGS) -c -o $@ $<

build:
	mkdir -p build

# wlgen reads the limits of ossim (MAX_PROCS, MAX_OPS, ...) from include/sim.h.
$(GEN): gen/wlgen.c include/sim.h
	$(CC) $(CFLAGS) -o $@ gen/wlgen.c

test: $(BIN) $(GEN)
	sh tests/run.sh

bench: bench_mem.c
	$(CC) $(CFLAGS) -D_POSIX_C_SOURCE=200809L -o bench_mem bench_mem.c
	./bench_mem

clean:
	rm -rf build $(BIN) $(GEN)

.PHONY: all test clean
