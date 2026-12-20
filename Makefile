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
src/parse.o: src/softfp128.h

# Library of all modules except the driver, for unit tests.
libandoc.a: $(LIB_OBJS)
	rm -f $@ && $(AR) rcs $@ $^

# Soft-float runtime (binary128 helpers for aarch64 long double), compiled by
# andoc itself. One archive per arch under lib/, which the driver links.
RT_SRCS := $(wildcard runtime/*.c)

rt: andoc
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

.PHONY: test test-unit test-c test-rt test-win rt tools clean
