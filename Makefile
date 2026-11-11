CC     ?= cc
CFLAGS ?= -std=c11 -O2 -g -march=native -pthread -Wall -Wextra -Wpedantic

LIB  := src/state.c src/expand.c src/game.c src/net.c src/tui.c src/tpd.c src/log.c
REF  := test/reference.c
HDRS := $(wildcard src/*.h)

# Line editing and history at the prompt, by libedit, when it is installed:
# macOS has it, and Linux has it as libedit-dev. Build with LIBEDIT= to go
# without.
LIBEDIT ?= $(shell printf '\043include <stdio.h>\n\043include <histedit.h>\nint main(void) { return history_init() == 0; }\n' | \
    $(CC) -x c - -ledit -o /dev/null 2>/dev/null && echo -ledit)
FERN_LIBS := $(LIBEDIT)
FERN_DEFS := $(if $(LIBEDIT),-DFERN_LIBEDIT)

all: build/fern

build/fern: src/main.c $(LIB) $(HDRS) | build
	$(CC) $(CFLAGS) $(FERN_DEFS) -o $@ src/main.c $(LIB) $(FERN_LIBS)

build/test: test/test.c $(REF) $(LIB) $(HDRS) | build
	$(CC) $(CFLAGS) -Isrc -Itest -o $@ test/test.c $(REF) $(LIB)

build/test-successors: test/successors.c $(LIB) $(HDRS) | build
	$(CC) $(CFLAGS) -Isrc -o $@ test/successors.c $(LIB)

build/test-asan: test/test.c $(REF) $(LIB) $(HDRS) | build
	$(CC) $(CFLAGS) -O1 -fsanitize=address,undefined -fno-sanitize-recover=all \
	    -Isrc -Itest -o $@ test/test.c $(REF) $(LIB)

build/test-tsan: test/test.c $(REF) $(LIB) $(HDRS) | build
	$(CC) $(CFLAGS) -O1 -fsanitize=thread -Isrc -Itest -o $@ test/test.c $(REF) $(LIB)

GOLDEN := test/data/successors-golden.10-games.jsonl.gz

test: build/test build/test-successors build/fern
	./build/test
	gzip -dc $(GOLDEN) | ./build/test-successors
	sh test/smoke.sh

asan: build/test-asan
	./build/test-asan

tsan: build/test-tsan
	./build/test-tsan

build:
	mkdir -p build

clean:
	rm -rf build

.PHONY: all test asan tsan clean
