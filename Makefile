CC ?= cc
CFLAGS ?= -O2 -std=c11 -Wall -Wextra -Wpedantic
JSON_C_CFLAGS := $(shell pkg-config --cflags json-c)
JSON_C_LIBS := $(shell pkg-config --libs json-c)
VIENNA_SRC ?= /home/samuelm/build-viennarna/ViennaRNA/src
VIENNA_LIB = $(VIENNA_SRC)/ViennaRNA/.libs/libRNA.a
VIENNA_LIBS = $(VIENNA_LIB) -fopenmp -pthread -lmpfr -lgmp -lm

.PHONY: all clean test test-vrna benchmark
CORE = src/common.c src/structure.c src/puzzle.c src/constraints.c src/library.c src/components.c src/local_construct.c src/compatibility.c src/connections.c src/assembler.c src/conflict_graph.c src/thermodynamics.c src/repair.c src/research.c src/research_state.c src/research_ops.c src/systematic.c src/evidence.c src/reverse.c src/finish.c
all: build/eterna-validate build/eterna-solve build/galantic-library build/galantic-solve build/galantic-local-exhaustive

build/galantic-library: src/library_main.c src/library.c src/common.c src/galantic.h
	@mkdir -p build
	$(CC) $(CFLAGS) $(JSON_C_CFLAGS) src/library_main.c src/library.c src/common.c -o $@ $(JSON_C_LIBS)

data/galantic.glb: build/galantic-library
	@mkdir -p data
	./build/galantic-library build --max-size 16MiB --output $@

build/galantic-solve: src/solve_main.c $(CORE) src/galantic.h src/research.h src/systematic.h
	@mkdir -p build
	$(CC) $(CFLAGS) $(JSON_C_CFLAGS) src/solve_main.c $(CORE) -o $@ $(JSON_C_LIBS)

build/galantic-solve-vrna: src/solve_main.c src/vienna_search.c src/vienna_search.h $(CORE) src/galantic.h src/research.h src/systematic.h $(VIENNA_LIB)
	@mkdir -p build
	$(CC) $(CFLAGS) $(JSON_C_CFLAGS) -DGL_USE_VRNA_SEARCH -isystem "$(VIENNA_SRC)" src/solve_main.c src/vienna_search.c $(CORE) -o $@ $(JSON_C_LIBS) $(VIENNA_LIBS)

build/galantic-local-exhaustive: src/local_exhaustive.c $(CORE) src/galantic.h src/research.h src/systematic.h
	@mkdir -p build
	$(CC) $(CFLAGS) $(JSON_C_CFLAGS) src/local_exhaustive.c $(CORE) -o $@ $(JSON_C_LIBS) -pthread

build/galantic-local-exhaustive-vrna: src/local_exhaustive.c $(CORE) src/galantic.h src/research.h src/systematic.h $(VIENNA_LIB)
	@mkdir -p build
	$(CC) $(CFLAGS) $(JSON_C_CFLAGS) -DLOCAL_USE_VRNA_API -I$(VIENNA_SRC) src/local_exhaustive.c $(CORE) -o $@ $(JSON_C_LIBS) $(VIENNA_LIBS)

build/test-core: tests/test_core.c $(CORE) src/galantic.h src/research.h src/systematic.h
	@mkdir -p build
	$(CC) $(CFLAGS) $(JSON_C_CFLAGS) -Isrc tests/test_core.c $(CORE) -o $@ $(JSON_C_LIBS)

build/test-pairs: tests/test_pairs.c $(CORE) src/galantic.h src/research.h src/systematic.h
	@mkdir -p build
	$(CC) $(CFLAGS) $(JSON_C_CFLAGS) -Isrc tests/test_pairs.c $(CORE) -o $@ $(JSON_C_LIBS)

build/test-conflict-graph: tests/test_conflict_graph.c $(CORE) src/galantic.h src/research.h src/systematic.h
	@mkdir -p build
	$(CC) $(CFLAGS) $(JSON_C_CFLAGS) -Isrc tests/test_conflict_graph.c $(CORE) -o $@ $(JSON_C_LIBS)

build/test-connections: tests/test_connections.c $(CORE) src/galantic.h src/research.h src/systematic.h
	@mkdir -p build
	$(CC) $(CFLAGS) $(JSON_C_CFLAGS) -Isrc tests/test_connections.c $(CORE) -o $@ $(JSON_C_LIBS)

build/test-local: tests/test_local.c $(CORE) src/galantic.h src/research.h src/systematic.h
	@mkdir -p build
	$(CC) $(CFLAGS) $(JSON_C_CFLAGS) -Isrc tests/test_local.c $(CORE) -o $@ $(JSON_C_LIBS)

build/test-research: tests/test_research.c $(CORE) src/galantic.h src/research.h src/systematic.h
	@mkdir -p build
	$(CC) $(CFLAGS) $(JSON_C_CFLAGS) -Isrc tests/test_research.c $(CORE) -o $@ $(JSON_C_LIBS)

build/test-systematic: tests/test_systematic.c $(CORE) src/galantic.h src/research.h src/systematic.h
	@mkdir -p build
	$(CC) $(CFLAGS) $(JSON_C_CFLAGS) -Isrc tests/test_systematic.c $(CORE) -o $@ $(JSON_C_LIBS)

test: all data/galantic.glb build/test-systematic build/test-research build/test-local build/test-core build/test-pairs build/test-conflict-graph build/test-connections
	./build/test-core
	./build/test-pairs
	./build/test-conflict-graph
	./build/test-connections
	./build/test-local
	./build/test-research
	./build/test-systematic
	python3 tests/test_preflight.py
	python3 tests/integration.py
	python3 tests/integration_research.py
	python3 tests/integration_systematic.py

test-vrna: build/galantic-solve-vrna
	python3 tests/integration_vienna_search.py

benchmark: all
	python3 tests/benchmark.py

build/eterna-validate: src/eterna_validate.c
	@mkdir -p build
	$(CC) $(CFLAGS) $(JSON_C_CFLAGS) $< -o $@ $(JSON_C_LIBS)

build/eterna-solve: src/eterna_solve.c
	@mkdir -p build
	$(CC) $(CFLAGS) $(JSON_C_CFLAGS) $< -o $@ $(JSON_C_LIBS)

clean:
	rm -f build/test-systematic build/test-research build/test-local build/eterna-validate build/eterna-solve build/galantic-library build/galantic-solve build/galantic-local-exhaustive build/galantic-local-exhaustive-vrna build/test-core build/test-pairs build/test-conflict-graph build/test-connections
	rm -f build/galantic-solve-vrna
