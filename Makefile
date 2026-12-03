CC=gcc
COMPFLAGS=-lm -Wall -Wpedantic -Winline -Wextra -Wno-long-long
DISTDIR=dist
SRCDIR=src
TESTDIR=tests
UNKNOWN_PRAGMAS=-Wno-unknown-pragmas

all: bloom
	$(CC) ./$(DISTDIR)/bloom.o ./$(TESTDIR)/bloom_test.c $(CCFLAGS) $(COMPFLAGS) $(UNKNOWN_PRAGMAS) -o ./$(DISTDIR)/blm

# add openmp and keep unknown pragmas
omp: COMPFLAGS += -fopenmp
omp: UNKNOWN_PRAGMAS=
omp: all
	$(CC) ./$(DISTDIR)/bloom.o ./$(TESTDIR)/bloom_multi_thread.c $(CCFLAGS) $(COMPFLAGS) $(UNKNOWN_PRAGMAS) -o ./$(DISTDIR)/blmmt

debug: COMPFLAGS += -g
debug: all

release: COMPFLAGS += -O3
release: all

# build the tests with AddressSanitizer + UndefinedBehaviorSanitizer; any
# sanitizer report makes the test binary exit non-zero (use `make runtests`)
sanitize: COMPFLAGS += -g -fno-omit-frame-pointer -fsanitize=address,undefined -fno-sanitize-recover=undefined
sanitize: test

test: COMPFLAGS += -coverage
test: bloom
	$(CC) ./$(DISTDIR)/bloom.o ./$(TESTDIR)/testsuite.c $(CCFLAGS) $(COMPFLAGS) $(UNKNOWN_PRAGMAS) -o ./$(DISTDIR)/test -g -lcrypto

# Allocation-failure tests: the library is compiled with tests/alloc_override.h
# force-included, so its malloc/calloc/realloc calls can be made to fail on
# demand, then tests/alloc_bloom_test.c sweeps its operations under
# ASan/UBSan (LeakSanitizer on Linux). The harness (tests/alloc_fail.*,
# tests/alloc_override.h) is shared with barrust/c-utils.
ALLOCFLAGS=-g -fno-omit-frame-pointer -fsanitize=address,undefined -fno-sanitize-recover=undefined
test-alloc:
	$(CC) $(ALLOCFLAGS) $(filter-out -lm,$(COMPFLAGS)) $(UNKNOWN_PRAGMAS) $(CCFLAGS) -include $(TESTDIR)/alloc_override.h -c $(SRCDIR)/bloom.c -o $(DISTDIR)/alloc-bloom.o
	$(CC) $(ALLOCFLAGS) $(DISTDIR)/alloc-bloom.o $(TESTDIR)/alloc_fail.c $(TESTDIR)/alloc_bloom_test.c $(COMPFLAGS) $(UNKNOWN_PRAGMAS) $(CCFLAGS) -lm -o $(DISTDIR)/alloc_test
	./$(DISTDIR)/alloc_test

# The public header must compile on its own (include what it uses)
check-headers:
	$(CC) $(filter-out -lm,$(COMPFLAGS)) $(CCFLAGS) -Wno-unused-function -fsyntax-only -x c $(SRCDIR)/bloom.h
	@ echo "header compiles on its own"

# OpenMP under ThreadSanitizer: needs clang and the LLVM OpenMP runtime
# (libomp-dev), whose archer tool lets TSan understand OpenMP. Many threads
# add to and check one filter; any data race or wrong count fails the run.
TSANFLAGS=-g -O1 -fsanitize=thread -fopenmp
test-tsan:
	$(CC) $(TSANFLAGS) $(TESTDIR)/bloom_omp_test.c $(SRCDIR)/bloom.c $(COMPFLAGS) $(CCFLAGS) -o $(DISTDIR)/omp_test
	for t in 2 4 8; do \
		OMP_NUM_THREADS=$$t OMP_TOOL_LIBRARIES=$$($(CC) -print-file-name=libarcher.so) \
		TSAN_OPTIONS="halt_on_error=1 ignore_noninstrumented_modules=1 suppressions=$(TESTDIR)/tsan.supp" ./$(DISTDIR)/omp_test || exit 1; \
	done

# Build (with optimizations) and run the benchmarks in ./benchmarks
BENCHFLAGS=-O2
bench:
	$(CC) $(BENCHFLAGS) benchmarks/bloom_bench.c $(SRCDIR)/bloom.c $(COMPFLAGS) $(UNKNOWN_PRAGMAS) $(CCFLAGS) -o $(DISTDIR)/bench
	./$(DISTDIR)/bench

runtests:
	@ if [ -f "./$(DISTDIR)/test" ]; then ./$(DISTDIR)/test; fi

clean:
	# library
	if [ -f "./$(DISTDIR)/bloom.o" ]; then rm -r ./$(DISTDIR)/bloom.o; fi
	# executables
	if [ -f "./$(DISTDIR)/blmmt" ]; then rm -r ./$(DISTDIR)/blmmt; fi
	if [ -f "./$(DISTDIR)/blm" ]; then rm -r ./$(DISTDIR)/blm; fi
	# test file
	if [ -f "./$(DISTDIR)/test_bloom.blm" ]; then rm -r ./$(DISTDIR)/test_bloom.blm; fi
	# remove coverage items
	if [ -f "./$(DISTDIR)/test" ]; then rm -rf ./$(DISTDIR)/*.gcno; fi
	if [ -f "./$(DISTDIR)/test" ]; then rm -rf ./$(DISTDIR)/*.gcda; fi
	if [ -f "./$(DISTDIR)/test" ]; then rm -r ./$(DISTDIR)/test; fi
	rm -f ./$(DISTDIR)/bench ./$(DISTDIR)/omp_test
	rm -f ./$(DISTDIR)/alloc-bloom.o ./$(DISTDIR)/alloc_test ./$(DISTDIR)/alloc_test_bloom.blm
	rm -f ./*.gcno
	rm -f ./*.gcda
	rm -f ./*.gcov

bloom:
	$(CC) -c ./$(SRCDIR)/bloom.c -o ./$(DISTDIR)/bloom.o $(CCFLAGS) $(filter-out -lm,$(COMPFLAGS)) $(UNKNOWN_PRAGMAS)
