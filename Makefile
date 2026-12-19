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

LIB  := src/bearoff.c src/state.c src/expand.c src/game.c src/net.c src/table.c src/judge.c src/encode.c src/log.c src/match.c src/gnubg.c src/puretd.c src/pubeval.c src/bench.c src/search.c src/sample.c src/rollout.c src/score.c src/noise.c src/lockstep.c src/lookahead.c src/config.c src/gui.c src/gpu.c

# The GPU, by CUDA: make CUDA=1 compiles src/gpu.cu with nvcc and links
# cuBLAS and the CUDA runtime. Without it src/gpu_none.c stands in, and
# gpu_new says the build has no CUDA. CUDA_HOME is the toolkit and
# CUDA_ARCH the devices to build for (sm_89 is the L4 and L40S, sm_86 the
# A10G, sm_90 the H100).
CUDA      ?=
CUDA_HOME ?= /usr/local/cuda
NVCC      ?= $(CUDA_HOME)/bin/nvcc
CUDA_ARCH ?= -gencode arch=compute_86,code=sm_86 \
             -gencode arch=compute_89,code=sm_89 \
             -gencode arch=compute_90,code=sm_90
ifneq ($(CUDA),)
GPU_OBJ   = build/$(1)/src/gpu.cu.o
GPU_LIBS := -L$(CUDA_HOME)/lib64 -lcublas -lcudart -lstdc++
else
GPU_OBJ   = build/$(1)/src/gpu_none.o
GPU_LIBS :=
endif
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

FERN_OBJ    := $(call objs,obj,src/main.c $(LIB)) $(call GPU_OBJ,obj)
TEST_OBJ    := $(call objs,obj,test/test.c $(REF) $(LIB)) $(call GPU_OBJ,obj)
SUCC_OBJ    := $(call objs,obj,test/successors.c $(LIB)) $(call GPU_OBJ,obj)
PROBE_OBJ   := $(call objs,obj,test/bearoff_probe.c $(LIB)) $(call GPU_OBJ,obj)
AGREE_OBJ   := $(call objs,obj,test/ply_agree.c $(LIB)) $(call GPU_OBJ,obj)
ASAN_OBJ    := $(call objs,asan,test/test.c $(REF) $(LIB)) $(call GPU_OBJ,asan)
TSAN_OBJ    := $(call objs,tsan,test/test.c $(REF) $(LIB)) $(call GPU_OBJ,tsan)
ASAN_FERN   := $(call objs,asan,src/main.c $(LIB)) $(call GPU_OBJ,asan)
TSAN_FERN   := $(call objs,tsan,src/main.c $(LIB)) $(call GPU_OBJ,tsan)

ASAN_FLAGS := -O1 -fsanitize=address,undefined -fno-sanitize-recover=all
TSAN_FLAGS := -O1 -fsanitize=thread

all: build/fern

build/fern: $(FERN_OBJ)
	$(CC) $(CFLAGS) -o $@ $^ $(FERN_LIBS) $(GPU_LIBS) $(LIBM)

build/test: $(TEST_OBJ)
	$(CC) $(CFLAGS) -o $@ $^ $(GPU_LIBS) $(LIBM)

build/test-successors: $(SUCC_OBJ)
	$(CC) $(CFLAGS) -o $@ $^ $(GPU_LIBS) $(LIBM)

# How a bearoff database behaves in use (test/bearoff_probe.c): a tool for
# measuring, not a test, so make test does not build it.
build/bearoff-probe: $(PROBE_OBJ)
	$(CC) $(CFLAGS) -o $@ $^ $(GPU_LIBS) $(LIBM)

# Where 2-ply play would differ from 0-ply in self-play and on a benchmark
# (test/ply_agree.c): a tool for measuring too.
build/ply-agree: $(AGREE_OBJ)
	$(CC) $(CFLAGS) -o $@ $^ $(GPU_LIBS) $(LIBM)

build/test-asan: $(ASAN_OBJ)
	$(CC) $(CFLAGS) $(ASAN_FLAGS) -o $@ $^ $(GPU_LIBS) $(LIBM)

build/test-tsan: $(TSAN_OBJ)
	$(CC) $(CFLAGS) $(TSAN_FLAGS) -o $@ $^ $(GPU_LIBS) $(LIBM)

build/test-session: test/session.c
	@mkdir -p build
	$(CC) -std=c11 -O2 -Wall -Wextra -Wpedantic $< -o $@

build/fern-asan: $(ASAN_FERN)
	$(CC) $(CFLAGS) $(ASAN_FLAGS) -o $@ $^ $(FERN_LIBS) $(GPU_LIBS) $(LIBM)

build/fern-tsan: $(TSAN_FERN)
	$(CC) $(CFLAGS) $(TSAN_FLAGS) -o $@ $^ $(FERN_LIBS) $(GPU_LIBS) $(LIBM)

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

# The sanitizers do not see into the device, so every flavour's gpu.cu.o is
# built the same; its host code is plain C++.
build/%/src/gpu.cu.o: src/gpu.cu src/gpu_dev.h src/state.h
	@mkdir -p $(dir $@)
	$(NVCC) -O2 -std=c++17 $(CUDA_ARCH) -Isrc -Xcompiler -Wall,-Wextra \
	    -c $< -o $@

# make test, make asan and make tsan run each unit test in a process of
# its own (test/unit.sh), beside the scripts, so that make -j runs them
# all at once: one at a time most cores sit idle, and under ASan and TSan
# the tests take many minutes. Plain make runs the same parts one after
# another. The names come from the table at the foot of test/test.c. The
# longest go first, since under -j the last to start sets the end. They
# are in their order under TSan, the slowest flavour, on a 32-core VM
# (2026-12-19): lockstep_ply_resume took 304 s, near smoke.sh's 279 s;
# under ASan it was the longest too, at 87 s.
UNITS      := $(shell sed -n 's/^    {"\([a-z0-9_]*\)", test_.*/\1/p' test/test.c)
SLOW_UNITS := lockstep_ply_resume bearoff_bellman random_games lookahead \
              net_threads match rollout_file lockstep trainer_cube \
              rollout_invariants backups bearoff_prefix sample
UNITS_RUN  := $(SLOW_UNITS) $(filter-out $(SLOW_UNITS),$(UNITS))

# The parts that every flavour runs: $(1) names the flavour's targets,
# $(2) is its fern and $(3) its build/test. $(1)-units fails if the sed
# above misses a test that build/test --list names, which would otherwise
# go unrun.
define parts
$(1)-units: $(3)
	@test "$$$$(./$(3) --list | xargs)" = "$(strip $(UNITS))" || \
	    { echo "$(3) --list names tests the Makefile does not run"; exit 1; }
$(1)-smoke: $(2)
	FERN=./$(2) sh test/smoke.sh
$(1)-signals: $(2)
	FERN=./$(2) sh test/signals.sh
$(1)-unit-%: $(3)
	@sh test/unit.sh ./$(3) $$*
endef
$(eval $(call parts,test,build/fern,build/test))
$(eval $(call parts,asan,build/fern-asan,build/test-asan))
$(eval $(call parts,tsan,build/fern-tsan,build/test-tsan))

# The scripts that only the release build runs, longest first. Each makes
# its own directory by mktemp and stands in its own sky, aws or docker, so
# that they run side by side.
SCRIPTS := rollout-launch analysis launch names gnubg-ports pbt-signals \
           sky-api fingerprint agents-size

test: test-unit-$(firstword $(UNITS_RUN)) test-smoke $(SCRIPTS:%=test-%) \
      test-goldens test-signals test-units \
      $(patsubst %,test-unit-%,$(wordlist 2,$(words $(UNITS_RUN)),$(UNITS_RUN)))
asan: asan-smoke asan-signals asan-units $(UNITS_RUN:%=asan-unit-%)
tsan: tsan-smoke tsan-signals tsan-units $(UNITS_RUN:%=tsan-unit-%)

GOLDEN := test/data/successors-golden.10-games.jsonl.gz
test-goldens: build/test-successors
	gzip -dc $(GOLDEN) | ./build/test-successors
test-gnubg-ports: build/fern
	CC="$(CC)" sh test/gnubg-ports.sh
test-pbt-signals: build/test-session
	sh test/pbt-signals.sh
test-fingerprint: build/fingerprint
	sh test/fingerprint.sh
test-analysis: build/fern
	sh test/analysis.sh
test-rollout-launch test-launch test-names test-sky-api test-agents-size:
	sh test/$(@:test-%=%).sh

# The tree under gcc 13 on Linux, in docker, or else the local GNU gcc,
# warnings as errors (tools/gcc.sh): what clang on the Mac does not see.
gcc:
	sh tools/gcc.sh

clean:
	rm -rf build

FORCE:
.PHONY: all test asan tsan gcc clean FORCE test-goldens \
        $(foreach f,test asan tsan,$(f)-smoke $(f)-signals $(f)-units) \
        $(SCRIPTS:%=test-%)

# The header dependencies that -MMD wrote.
-include $(shell find build -name '*.d' 2>/dev/null)
