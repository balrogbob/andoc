CC ?= cc
AR ?= ar
CFLAGS ?= -std=c11 -g -O1 -Wall -Wno-switch -fno-common
CFLAGS += -Isrc

SRCS := $(wildcard src/*.c)
OBJS := $(SRCS:.c=.o)
LIB_OBJS := $(filter-out src/main.o,$(OBJS))

andoc: $(OBJS)
	$(CC) $(CFLAGS) -o $@ $^ $(LDFLAGS)

$(OBJS): src/andoc.h src/ir.h
src/link.o src/pe_write.o: src/link_priv.h
src/parse.o: src/softfp128.h
src/bitint.o: src/bitint_limbs.h

# Library of all modules except the driver, for unit tests.
libandoc.a: $(LIB_OBJS)
	rm -f $@ && $(AR) rcs $@ $^

# Soft-float runtime (binary128 helpers for aarch64 long double), compiled by
# andoc itself. One archive per arch under lib/, which the driver links.
RT_SRCS := $(wildcard runtime/*.c)

# Windows runtime (x86_64-windows): the runtime sources that make sense there
# plus runtime/windows/*.c (the C library pieces) archived into libandoc_rt.a,
# (startup functions included, one member each), and the import lists (.def) of the system DLLs.
# While runtime/windows/crt0.c does not exist only the .def files are copied.
WIN_RT_COMMON := runtime/int128.c runtime/bitint.c runtime/bitint_fp.c runtime/emutls.c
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
	  objs=$$(LC_ALL=C; export LC_ALL; for o in $(WIN_RT_DIR)/rt-obj/*.o; do echo $$o; done | LC_ALL=C sort); \
	  $(AR) rcs $(WIN_RT_DIR)/libandoc_rt.a $$objs || exit 1; \
	fi

# POSIX layer (x86_64-windows-posix): runtime/posix/*.c plus the shared
# runtime pieces, archived (C-locale member order) into libandoc_posix.a. The
# sources may include <windows.h> from include/windows (searched last; the
# driver searches include/ then include/posix for this target). The
# .def import lists are found in lib/x86_64-windows by the driver.
# POSIX_RT_FLAGS adds compiler options (e.g. extra -idirafter for testing).
POSIX_RT_COMMON := runtime/int128.c runtime/bitint.c runtime/bitint_fp.c runtime/emutls.c runtime/windows/setjmp.c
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
	objs=$$(LC_ALL=C; export LC_ALL; for o in $(POSIX_RT_DIR)/rt-obj/*.o; do echo $$o; done | LC_ALL=C sort); \
	$(AR) rcs $(POSIX_RT_DIR)/libandoc_posix.a $$objs

rt: andoc rt-windows rt-posix
	for pair in aarch64:aarch64-linux-android24 x86_64:x86_64-linux-android24; do \
	  arch=$${pair%%:*}; triple=$${pair#*:}; \
	  mkdir -p lib/$$arch/rt-obj && \
	  rm -f lib/$$arch/rt-obj/*.o lib/$$arch/libandoc_rt.a || exit 1; \
	  for f in $(RT_SRCS); do \
	    ANDOC_RESOURCE_DIR=$(CURDIR) ./andoc --target=$$triple -O1 -fPIC -c $$f \
	      -o lib/$$arch/rt-obj/$$(basename $$f .c).o || exit 1; \
	  done; \
	  $(AR) rcs lib/$$arch/libandoc_rt.a lib/$$arch/rt-obj/*.o || exit 1; \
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

clean:
	rm -f andoc libandoc.a src/*.o tools/dllexports
	rm -rf tests/out

.PHONY: test test-unit test-c test-rt test-win rt rt-windows rt-posix rt-posix-build tools clean
