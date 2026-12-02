CC     ?= cc
CFLAGS ?= -std=c11 -O2 -g -march=native -pthread -Wall -Wextra -Wpedantic

# Every source compiles to its own object, so a change rebuilds only what it
# touches, and each object goes through ccache when it is installed: worktrees
# then share one cache, and a fresh worktree builds from it in a moment.
# Build with CCACHE= to go without.
#
# Debug info would record each worktree's own path and so make every
# worktree miss the cache. -fdebug-prefix-map writes the source directory as
# ".", which makes the objects the same wherever the worktree is. The
# directory is mapped as make sees it and as the shell does, since the two
# differ under a symlink (/tmp is /private/tmp on macOS), and the compiler
# and ccache go by the shell's. Both are always given, even when they are
# the same, because ccache hashes each map's replacement: a worktree with one
# map would never share the cache with one that has two.
CCACHE  ?= $(shell command -v ccache 2>/dev/null)

# A multiply and an add make one fused multiply-add, as clang does by
# default and gcc does not under -std=c11: the net's inner loops run on
# them, and run half as fast without. It is kept out of CFLAGS so that a
# build that sets its own CFLAGS still has it. Fused sums round
# differently, so rollouts record it in their build (src/rollout.c).
FPFLAGS ?= -ffp-contract=fast -DFERN_FP_CONTRACT_FAST
TOPS    := $(CURDIR) $(shell pwd -L)
COMPILE  = $(CCACHE) $(CC) $(CPPFLAGS) $(CFLAGS) $(FPFLAGS) $(TOPS:%=-fdebug-prefix-map=%=.) -MMD -MP

LIB  := src/bearoff.c src/state.c src/expand.c src/game.c src/net.c src/table.c src/encode.c src/log.c src/match.c src/bench.c src/search.c src/sample.c src/rollout.c src/score.c src/noise.c src/lockstep.c src/config.c src/gui.c
REF  := test/reference.c

# Line editing and history at the prompt, by libedit, when it is installed:
# macOS has it, and Linux has it as libedit-dev. Build with LIBEDIT= to go
# without.
LIBEDIT ?= $(shell printf '\043include <stdio.h>\n\043include <histedit.h>\nint main(void) { return history_init() == 0; }\n' | \
    $(CC) -x c - -ledit -o /dev/null 2>/dev/null && echo -ledit)
FERN_LIBS := $(LIBEDIT)

# libm is part of libc on macOS but a library of its own on Linux.
LIBM := -lm
FERN_DEFS := $(if $(LIBEDIT),-DFERN_LIBEDIT)

# The objects of a flavour live in their own tree, so its flags never mix
# with another's: build/obj for the release build, build/asan and build/tsan
# for the sanitizers.
objs = $(patsubst %.c,build/$(1)/%.o,$(2))

FERN_OBJ    := $(call objs,obj,src/main.c $(LIB))
TEST_OBJ    := $(call objs,obj,test/test.c $(REF) $(LIB))
SUCC_OBJ    := $(call objs,obj,test/successors.c $(LIB))
PROBE_OBJ   := $(call objs,obj,test/bearoff_probe.c $(LIB))
ASAN_OBJ    := $(call objs,asan,test/test.c $(REF) $(LIB))
TSAN_OBJ    := $(call objs,tsan,test/test.c $(REF) $(LIB))
ASAN_FERN   := $(call objs,asan,src/main.c $(LIB))
TSAN_FERN   := $(call objs,tsan,src/main.c $(LIB))

ASAN_FLAGS := -O1 -fsanitize=address,undefined -fno-sanitize-recover=all
TSAN_FLAGS := -O1 -fsanitize=thread

all: build/fern

build/fern: $(FERN_OBJ)
	$(CC) $(CFLAGS) -o $@ $^ $(FERN_LIBS) $(LIBM)

build/test: $(TEST_OBJ)
	$(CC) $(CFLAGS) -o $@ $^ $(LIBM)

build/test-successors: $(SUCC_OBJ)
	$(CC) $(CFLAGS) -o $@ $^ $(LIBM)

# How a bearoff database behaves in use (test/bearoff_probe.c): a tool for
# measuring, not a test, so make test does not build it.
build/bearoff-probe: $(PROBE_OBJ)
	$(CC) $(CFLAGS) -o $@ $^ $(LIBM)

build/test-asan: $(ASAN_OBJ)
	$(CC) $(CFLAGS) $(ASAN_FLAGS) -o $@ $^ $(LIBM)

build/test-tsan: $(TSAN_OBJ)
	$(CC) $(CFLAGS) $(TSAN_FLAGS) -o $@ $^ $(LIBM)

build/test-session: test/session.c
	@mkdir -p build
	$(CC) -std=c11 -O2 -Wall -Wextra -Wpedantic $< -o $@

build/fern-asan: $(ASAN_FERN)
	$(CC) $(CFLAGS) $(ASAN_FLAGS) -o $@ $^ $(FERN_LIBS) $(LIBM)

build/fern-tsan: $(TSAN_FERN)
	$(CC) $(CFLAGS) $(TSAN_FLAGS) -o $@ $^ $(FERN_LIBS) $(LIBM)

# Record the actual flags and target macros. Changing flags must rebuild
# objects too, not just claim a new identity for stale objects. cmp keeps a
# no-change build incremental. Only rollout.c includes the source identity.
quote = '$(subst ','"'"',$(1))'
build/asan/flags: FLAVOR_FLAGS = $(ASAN_FLAGS)
build/tsan/flags: FLAVOR_FLAGS = $(TSAN_FLAGS)
build/obj/flags build/asan/flags build/tsan/flags: FORCE
	@mkdir -p $(dir $@)
	@set -e; printf '%s\n' $(call quote,$(CC)) $(call quote,$(CPPFLAGS)) \
	    $(call quote,$(CFLAGS)) $(call quote,$(FPFLAGS)) \
	    $(call quote,$(FLAVOR_FLAGS)) \
	    $(call quote,$(FERN_DEFS)) > $@.tmp; \
	    $(CC) $(CPPFLAGS) $(CFLAGS) $(FPFLAGS) $(FLAVOR_FLAGS) -dM -E -x c /dev/null >> $@.tmp; \
	    cmp -s $@.tmp $@ || mv $@.tmp $@; rm -f $@.tmp

BUILD_SOURCES := $(wildcard src/*.[ch]) Makefile tools/fingerprint.c
build/fingerprint: tools/fingerprint.c src/hash.h
	@mkdir -p build
	$(CC) -std=c11 -O2 -Wall -Wextra -Wpedantic -Isrc $< -o $@

build/obj/build-id.h: build/obj/flags
build/asan/build-id.h: build/asan/flags
build/tsan/build-id.h: build/tsan/flags
build/obj/build-id.h build/asan/build-id.h build/tsan/build-id.h: build/fingerprint $(BUILD_SOURCES)
	@set -e; ./build/fingerprint $(BUILD_SOURCES) < $(dir $@)flags > $@.tmp; \
	    cmp -s $@.tmp $@ || mv $@.tmp $@; rm -f $@.tmp

# The page the gui serves, carried in the binary as an array.
build/embed: tools/embed.c
	@mkdir -p build
	$(CC) -std=c11 -O2 -Wall -Wextra -Wpedantic $< -o $@

build/gui-html.h: src/gui.html build/embed
	./build/embed GUI_HTML < $< > $@.tmp && mv $@.tmp $@

build/obj/src/gui.o build/asan/src/gui.o build/tsan/src/gui.o: build/gui-html.h

build/obj/src/rollout.o: build/obj/build-id.h
build/asan/src/rollout.o: build/asan/build-id.h
build/tsan/src/rollout.o: build/tsan/build-id.h

build/obj/%.o: %.c build/obj/flags
	@mkdir -p $(dir $@)
	$(COMPILE) $(if $(filter src/main.c,$<),$(FERN_DEFS)) -Ibuild/obj -Ibuild -Isrc -Itest -c $< -o $@

build/asan/%.o: %.c build/asan/flags
	@mkdir -p $(dir $@)
	$(COMPILE) $(ASAN_FLAGS) $(if $(filter src/main.c,$<),$(FERN_DEFS)) -Ibuild/asan -Ibuild -Isrc -Itest -c $< -o $@

build/tsan/%.o: %.c build/tsan/flags
	@mkdir -p $(dir $@)
	$(COMPILE) $(TSAN_FLAGS) $(if $(filter src/main.c,$<),$(FERN_DEFS)) -Ibuild/tsan -Ibuild -Isrc -Itest -c $< -o $@

GOLDEN := test/data/successors-golden.10-games.jsonl.gz

test: build/test build/test-successors build/fern build/test-session
	./build/test
	gzip -dc $(GOLDEN) | ./build/test-successors
	sh test/smoke.sh
	sh test/signals.sh
	sh test/pbt-signals.sh
	sh test/fingerprint.sh

asan: build/test-asan build/fern-asan
	./build/test-asan
	FERN=./build/fern-asan sh test/smoke.sh
	FERN=./build/fern-asan sh test/signals.sh

tsan: build/test-tsan build/fern-tsan
	./build/test-tsan
	FERN=./build/fern-tsan sh test/smoke.sh
	FERN=./build/fern-tsan sh test/signals.sh

clean:
	rm -rf build

FORCE:
.PHONY: all test asan tsan clean FORCE

# The header dependencies that -MMD wrote.
-include $(shell find build -name '*.d' 2>/dev/null)
