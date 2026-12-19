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

test-unit:
	./tests/unit/run.sh

test-c: andoc
	./tests/run_c_tests.sh

test: test-unit test-c

.PHONY: test test-unit test-c clean

clean:
	rm -f andoc libandoc.a src/*.o
	rm -rf tests/out

.PHONY: test test-unit test-c clean
