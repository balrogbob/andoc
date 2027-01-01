CC ?= cc
AR ?= ar
CFLAGS ?= -std=c11 -g -O1 -Wall -Wno-switch -fno-common
CFLAGS += -Isrc

SRCS := $(wildcard src/*.c)
OBJS := $(SRCS:.c=.o)
LIB_OBJS := $(filter-out src/main.o,$(OBJS))

andoc: $(OBJS)
	$(CC) $(CFLAGS) -o $@ $^ $(LDFLAGS)
	ln -sf andoc andoc++

$(OBJS): src/andoc.h src/ir.h src/asm.h src/asm_stmt.h src/insn.h
src/link.o src/link_eh.o src/link_str.o src/link_icf.o src/pe_write.o: src/link_priv.h
src/asm.o src/asm_cfi.o src/asm_x86_64.o src/asm_arm64.o src/main.o src/parse.o: src/asm.h
src/parse.o: src/softfp128.h
src/parse.o $(patsubst %.c,%.o,$(wildcard src/cxx_*.c)): src/parse.h
$(patsubst %.c,%.o,$(wildcard src/cxx_*.c)): src/cxx.h src/cxx_parse.h
src/bitint.o: src/bitint_limbs.h
src/asm_arm64.o: src/asm.h src/asm_arm64_insns.h src/asm_arm64_sys.h

# Library of all modules except the driver, for unit tests.
libandoc.a: $(LIB_OBJS)
	rm -f $@ && $(AR) rcs $@ $^

# Soft-float runtime (binary128 helpers for aarch64 long double), compiled by
# andoc itself. One archive per arch under lib/, which the driver links.
# $(sort) puts names in byte order; a shell's *.o depends on the locale.
RT_SRCS := $(sort $(wildcard runtime/*.c))
# The C++ runtime (libandocxx.a), written in C.
CXX_RT_SRCS := $(sort $(wildcard runtime/cxx/*.c))
CXX_RT_FLAGS := -O2 -fPIC -fvisibility=hidden -fandoc-eh
# C23 library functions, for the C libraries without them (libandoc_c23.a for
# Android, libandoc_c23_gnu.a for Linux with glibc; part of the runtime
# archives for Windows).
C23_SRCS := $(sort $(wildcard runtime/c23/*.c))

# Windows runtime (x86_64-windows): the runtime sources that make sense there
# plus runtime/windows/*.c (the C library pieces) archived into libandoc_rt.a,
# (startup functions included, one member each), and the import lists (.def) of the system DLLs.
# While runtime/windows/crt0.c does not exist only the .def files are copied.
WIN_RT_COMMON := runtime/int128.c runtime/bitint.c runtime/bitint_fp.c runtime/complex.c runtime/cpu.c runtime/emutls.c runtime/half.c
WIN_C23_SRCS := $(filter-out %/fenv.c %/bionic.c %/complex_x87.c,$(C23_SRCS))
WIN_RT_SRCS := $(wildcard runtime/windows/*.c)
WIN_RT_DIR := lib/x86_64-windows

rt-windows: andoc
	mkdir -p $(WIN_RT_DIR)
	cp runtime/windows/lib/*.def $(WIN_RT_DIR)/
	if [ -f runtime/windows/crt0.c ]; then \
	  mkdir -p $(WIN_RT_DIR)/rt-obj && \
	  rm -f $(WIN_RT_DIR)/rt-obj/*.o $(WIN_RT_DIR)/libandoc_rt.a || exit 1; \
	  for f in $(WIN_RT_COMMON) $(WIN_RT_SRCS); do \
	    ANDOC_RESOURCE_DIR=$(CURDIR) ./andoc --target=x86_64-windows -O2 -c $$f \
	      -o $(WIN_RT_DIR)/rt-obj/$$(basename $$f .c).o || exit 1; \
	  done; \
	  for f in $(WIN_C23_SRCS); do \
	    ANDOC_RESOURCE_DIR=$(CURDIR) ./andoc --target=x86_64-windows -O2 -c $$f \
	      -o $(WIN_RT_DIR)/rt-obj/c23_$$(basename $$f .c).o || exit 1; \
	  done; \
	  objs=$$(LC_ALL=C; export LC_ALL; for o in $(WIN_RT_DIR)/rt-obj/*.o; do echo $$o; done | LC_ALL=C sort); \
	  $(AR) rcs $(WIN_RT_DIR)/libandoc_rt.a $$objs || exit 1; \
	fi

# POSIX layer (x86_64-windows-posix): runtime/posix/*.c plus the shared
# runtime pieces, archived (C-locale member order) into libandoc_posix.a. The
# sources may include <windows.h> from include/windows (searched last; the
# driver searches include/ then include/posix for this target). The
# .def import lists are found in lib/x86_64-windows by the driver.
# POSIX_RT_FLAGS adds compiler options (e.g. extra -idirafter for testing).
POSIX_RT_COMMON := runtime/int128.c runtime/bitint.c runtime/bitint_fp.c runtime/complex.c runtime/cpu.c runtime/emutls.c runtime/half.c \
  runtime/windows/setjmp.c runtime/windows/fenv.c
POSIX_C23_SRCS := $(filter-out %/bionic.c %/fenv.c %/fmt.c %/wfmt.c %/strndup.c \
  %/memccpy.c %/call_once.c %/complex_x87.c,$(C23_SRCS))
POSIX_RT_SRCS := $(wildcard runtime/posix/*.c)
POSIX_RT_DIR := lib/x86_64-windows-posix
POSIX_RT_FLAGS ?=

rt-posix: andoc rt-windows
	@if [ ! -f include/posix/stdlib.h ] && [ -z "$(POSIX_RT_FLAGS)" ]; then \
	  echo "rt-posix: skipped (include/posix has no C library headers yet)"; exit 0; fi; \
	$(MAKE) --no-print-directory rt-posix-build

rt-posix-build:
	mkdir -p $(POSIX_RT_DIR)/rt-obj
	rm -f $(POSIX_RT_DIR)/rt-obj/*.o $(POSIX_RT_DIR)/libandoc_posix.a
	for f in $(POSIX_RT_COMMON) $(POSIX_RT_SRCS); do \
	  ANDOC_RESOURCE_DIR=$(CURDIR) ./andoc --target=x86_64-windows-posix -O2 \
	    $(POSIX_RT_FLAGS) -idirafter include/windows -c $$f \
	    -o $(POSIX_RT_DIR)/rt-obj/$$(basename $$f .c).o || exit 1; \
	done
	for f in $(POSIX_C23_SRCS); do \
	  ANDOC_RESOURCE_DIR=$(CURDIR) ./andoc --target=x86_64-windows-posix -O2 -c $$f \
	    -o $(POSIX_RT_DIR)/rt-obj/c23_$$(basename $$f .c).o || exit 1; \
	done
	objs=$$(LC_ALL=C; export LC_ALL; for o in $(POSIX_RT_DIR)/rt-obj/*.o; do echo $$o; done | LC_ALL=C sort); \
	$(AR) rcs $(POSIX_RT_DIR)/libandoc_posix.a $$objs

rt: andoc rt-windows rt-posix rt-cxx-windows
	for pair in aarch64:aarch64-linux-android24 x86_64:x86_64-linux-android24; do \
	  arch=$${pair%%:*}; triple=$${pair#*:}; \
	  mkdir -p lib/$$arch/rt-obj && \
	  rm -f lib/$$arch/rt-obj/*.o lib/$$arch/libandoc_rt.a || exit 1; \
	  for f in $(RT_SRCS); do \
	    ANDOC_RESOURCE_DIR=$(CURDIR) ./andoc --target=$$triple -O1 -fPIC -c $$f \
	      -o lib/$$arch/rt-obj/$$(basename $$f .c).o || exit 1; \
	  done; \
	  $(AR) rcs lib/$$arch/libandoc_rt.a $(patsubst runtime/%.c,lib/$$arch/rt-obj/%.o,$(RT_SRCS)) || exit 1; \
	  $(MAKE) --no-print-directory rt-cxx CXX_TRIPLE=$$triple CXX_DIR=lib/$$arch || exit 1; \
	  $(MAKE) --no-print-directory rt-c23 C23_TRIPLE=$$triple C23_LIB=lib/$$arch/libandoc_c23.a \
	    C23_OBJ=lib/$$arch/c23-obj || exit 1; \
	  $(MAKE) --no-print-directory rt-c23 C23_TRIPLE=$$arch-linux-gnu \
	    C23_LIB=lib/$$arch/libandoc_c23_gnu.a C23_OBJ=lib/$$arch/c23-gnu-obj || exit 1; \
	done

# One C23 archive, for the target C23_TRIPLE. Only andoc's own headers are
# used: a host may lack the C library's for the other architecture. No fused
# multiply-add: some functions depend on how each operation rounds.
rt-c23: andoc
	mkdir -p $(C23_OBJ)
	for f in $(C23_SRCS); do \
	  ANDOC_RESOURCE_DIR=$(CURDIR) ./andoc --target=$(C23_TRIPLE) -nostdinc -Iinclude -O2 -ffp-contract=off -fPIC -c $$f \
	    -o $(C23_OBJ)/$$(basename $$f .c).o || exit 1; \
	done
	$(AR) rcs $(C23_LIB) $(patsubst runtime/c23/%.c,$(C23_OBJ)/%.o,$(C23_SRCS))

# The C++ runtime for the target CXX_TRIPLE, in the directory CXX_DIR. The
# library's compiled part is for the target CXX_STD_TRIPLE: glibc instead of
# Android, for which build_lib.sh tells more.
CXX_STD_TRIPLE = $(firstword $(subst -, ,$(CXX_TRIPLE)))-linux-gnu
CXX_STD = libandocstd_gnu
rt-cxx: andoc
	mkdir -p $(CXX_DIR)/cxx-obj
	for f in $(CXX_RT_SRCS); do \
	  ANDOC_RESOURCE_DIR=$(CURDIR) ./andoc --target=$(CXX_TRIPLE) $(CXX_RT_FLAGS) -c $$f \
	    -o $(CXX_DIR)/cxx-obj/$$(basename $$f .c).o || exit 1; \
	done
	$(AR) rcs $(CXX_DIR)/libandocxx.a $(patsubst runtime/cxx/%.c,$(CXX_DIR)/cxx-obj/%.o,$(CXX_RT_SRCS))
	ANDOC_RESOURCE_DIR=$(CURDIR) sh runtime/cxx/build_lib.sh $(CXX_STD_TRIPLE) \
	  $(CXX_DIR)/$(CXX_STD).a $(CXX_DIR)/std-obj "$(AR)"

# The same for both Windows targets.
rt-cxx-windows: andoc rt-posix
	for triple in x86_64-windows x86_64-windows-posix; do \
	  $(MAKE) --no-print-directory rt-cxx CXX_TRIPLE=$$triple CXX_STD_TRIPLE=$$triple \
	    CXX_DIR=lib/$$triple CXX_STD=libandocstd || exit 1; \
	done

test-rt: rt
	./tests/rt/run.sh

test-unit:
	./tests/unit/run.sh

test-c: andoc
	./tests/run_c_tests.sh

test: test-unit test-c

# Host tools (built with the host compiler, not andoc).
tools: tools/dllexports

tools/dllexports: tools/dllexports.c
	$(CC) -O1 -Wall -o $@ $<

test-win: andoc rt
	./tests/win/link_check.sh
	./tests/win/cxx.sh
	./tests/posix/self_check.sh

clean:
	rm -f andoc andoc++ libandoc.a src/*.o tools/dllexports
	rm -rf tests/out

.PHONY: test test-unit test-c test-rt test-win rt rt-c23 rt-cxx rt-cxx-windows rt-windows rt-posix rt-posix-build tools clean
