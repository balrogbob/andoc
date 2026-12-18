CC ?= cc
CFLAGS ?= -std=c11 -g -O1 -Wall -Wno-switch -fno-common
CFLAGS += -Isrc

SRCS := $(wildcard src/*.c)
OBJS := $(SRCS:.c=.o)
LIB_OBJS := $(filter-out src/main.o,$(OBJS))

andoc: $(OBJS)
	$(CC) $(CFLAGS) -o $@ $^ $(LDFLAGS)

$(OBJS): src/andoc.h

# Library of all modules except the driver, for unit tests.
libandoc.a: $(LIB_OBJS)
	rm -f $@ && ar rcs $@ $^

UNIT_SRCS := $(wildcard tests/unit/*.c)
UNIT_BINS := $(UNIT_SRCS:.c=)

tests/unit/%: tests/unit/%.c libandoc.a
	$(CC) $(CFLAGS) -o $@ $< libandoc.a

test-unit: $(UNIT_BINS)
	@set -e; for t in $(UNIT_BINS); do echo "== $$t"; ./$$t; done

test-c: andoc
	./tests/run_c_tests.sh

test: test-unit test-c

clean:
	rm -f andoc libandoc.a src/*.o $(UNIT_BINS)
	rm -rf tests/out

.PHONY: test test-unit test-c clean
