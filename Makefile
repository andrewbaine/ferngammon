CC     ?= cc
CFLAGS ?= -std=c11 -O2 -g -march=native -pthread -Wall -Wextra -Wpedantic

LIB  := src/state.c src/expand.c src/game.c src/net.c
REF  := test/reference.c
HDRS := $(wildcard src/*.h)

all: build/fern

build/fern: src/main.c $(LIB) $(HDRS) | build
	$(CC) $(CFLAGS) -o $@ src/main.c $(LIB)

build/test: test/test.c $(REF) $(LIB) $(HDRS) | build
	$(CC) $(CFLAGS) -Isrc -Itest -o $@ test/test.c $(REF) $(LIB)

build/test-asan: test/test.c $(REF) $(LIB) $(HDRS) | build
	$(CC) $(CFLAGS) -O1 -fsanitize=address,undefined -fno-sanitize-recover=all \
	    -Isrc -Itest -o $@ test/test.c $(REF) $(LIB)

build/test-tsan: test/test.c $(REF) $(LIB) $(HDRS) | build
	$(CC) $(CFLAGS) -O1 -fsanitize=thread -Isrc -Itest -o $@ test/test.c $(REF) $(LIB)

test: build/test build/fern
	./build/test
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
