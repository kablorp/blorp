BLORP_CC ?= clang
.DEFAULT_GOAL := compiler
# compiler and test-compiler both link the test compiler, and every test target
# runs compiled programs. Serialize this small Makefile so that `make -j` can
# neither race two links of one file nor run two test targets at once.
.NOTPARALLEL:
# A generator that fails halfway must not leave a module that looks up to date.
.DELETE_ON_ERROR:
# Recipes run in blorp/ against blorp/blorp.toml. The BLORP_COMPILER* override
# variables stay repo-root-relative for callers such as scripts/blorp-fixpoint
# and scripts/blorp-seed-qualify, and RESOLVE_BLORP_PATHS maps them to blorp/.
# BLORP_COMPILER_C is linked at two paths, so that neither link replaces the
# other: BLORP_COMPILER, the blorp command, without memory diagnostics, and
# BLORP_TEST_COMPILER with them. Every test target runs BLORP_TEST_COMPILER,
# because e2e checks the strict allocation report only a diagnostic link prints.
# scripts/blorp-fixpoint sets BLORP_COMPILER_C and BLORP_TEST_COMPILER per
# stage and links at -O0. A command-line VAR=value overrides these; the
# environment does not (hence := and not ?=).
BLORP_COMPILER := blorp/build/blorp
BLORP_TEST_COMPILER := blorp/build/blorp-test
BLORP_COMPILER_C := blorp/build/blorp.c
# Both links are optimized, because the test compiler compiles every e2e
# fixture and component program, at -O0 4.5 to 5.8 times as slowly
# (TEST_SPEED_PLAN.md, T1). The e2e instruction ceilings are measured at -O2.
# Debug with TEST_COMPILER_FLAGS=-O0.
TEST_COMPILER_FLAGS := -O2
# Link-time optimization for the test compiler's link, read from the
# environment. GCC's -flto=auto optimizes the compiler's one C file on every
# core, 28 s instead of 76 to 80 s on six, and the compiler runs as fast
# (TEST_SPEED_PLAN.md, T6 and D10); scripts/ci sets it for its GCC jobs.
# Clang has no such option for a single file.
TEST_COMPILER_LTO_FLAGS ?=
TEST_COMPILER_LIBRARIES := -lm -lpthread
# The compiler itself links macOS Security and CoreFoundation because
# `blorp dep install` imports `network/http_client` for native HTTPS fetching.
# TEST_COMPILER_LIBRARIES stays minimal for the generator, driver, and tests.
COMPILER_LINK_LIBRARIES := $(TEST_COMPILER_LIBRARIES) $(if $(filter Darwin,$(shell uname -s)),-framework Security -framework CoreFoundation,)
# A folder of test compilers and drivers already built: the test compiler's
# and the driver's C builds reuse one when the same command meets the same C
# (scripts/cached-link; TEST_SPEED_PLAN.md, T7). Empty, the default, builds
# every time. A cache also needs BLORP_LINK_TOOLCHAIN, which names the C
# toolchain; scripts/ci passes its job image's ID. Unlike the paths above,
# both are read from the environment.
BLORP_LINK_CACHE ?=
BLORP_LINK_TOOLCHAIN ?=
CACHED_LINK = ../scripts/cached-link "$(BLORP_LINK_CACHE)" "$(BLORP_LINK_TOOLCHAIN)"
# Stack probing, for every C build of a program that may run fibers or threads:
# a frame larger than a page touches each page as it grows, so a frame larger
# than the guard below a fiber's or pool thread's stack faults in the guard
# instead of stepping over it (CONCURRENCY_PLAN.md, "Stack overflow"). GCC and
# Clang on Linux spell it -fstack-clash-protection. Apple's clang spells it
# -fstack-check, on by default except under AddressSanitizer, and under -Werror
# refuses the Linux spelling as unused. Only the compiler's own links leave it
# out: the compiler starts no fiber or thread. The spelling follows
# the host, which is the target of every build here, since each is run here.
# On macOS it assumes Apple's clang: Homebrew's LLVM clang accepts -fstack-check
# and ignores it, which the fiber suite's large-frame case reports. Set
# STACK_PROBE_FLAG on the command line for another compiler.
STACK_PROBE_FLAG := $(if $(filter Darwin,$(shell uname -s)),-fstack-check,-fstack-clash-protection)
# The component and e2e tests run with the 8 MiB stack a user's program gets by
# default. Apple's make raises the soft stack limit to the hard one, 64 MiB, for
# its recipes, which hides on macOS a stack overflow that Linux and a user's
# shell hit.
DEFAULT_STACK_KIB := 8192
# The component tests are the component targets of blorp.toml. Setting this to
# source paths runs exactly those instead, for the narrow loop.
TARGET_COMPONENT_SOURCES :=
# The e2e suites that test-target-e2e runs: a suite of test/test_compile by name,
# as in TARGET_E2E_SUITES="wav toml", or any suite of the e2e targets by its path.
TARGET_E2E_SUITES :=
# The ThreadSanitizer suites that test-runtime-tsan runs, by path; empty runs all.
TARGET_TSAN_SOURCES :=
# Beside the component programs, which are built below targets/
# (COMPONENT_BUILD_ROOT in test/driver/selection.brp), so none overwrites driver/.
TEST_DRIVER_DIRECTORY := build/self-hosted-tests/driver
TEST_DRIVER := $(TEST_DRIVER_DIRECTORY)/driver
# How many drivers share a test group's cases at once (TEST_SPEED_PLAN.md,
# T4a). Four ran clean on macOS, whose first-run check of new binaries has hung
# when ten or more start together. TEST_SHARDS=1 runs one driver, as before.
TEST_SHARDS := 4
# Where the shards after the first write their output.
TEST_SHARD_LOGS := build/test-shards

# Official packages under ../packages/, each tested from its own directory
# against its own blorp.toml (never bundled into the blorp binary).
OFFICIAL_PACKAGES := postgres routing yaml

# Package cache for Blorp's own test runs (such as test-packages against
# packages/*/blorp.toml, without writing to $HOME or failing in sandboxes).
export BLORP_PACKAGE_CACHE ?= $(CURDIR)/build/package-cache

# The standard library embedded in the compiler: a generator the pinned seed
# builds, and the module it writes, which src/common/analysis/load/load.brp imports.
# Both are file targets, so they are rebuilt only when the library or the
# generator changes. Paths are relative to blorp/, where Make and its recipes run.
EMBED_LIBRARY := build/generated/embed_library
EMBEDDED_LIBRARY := build/generated/embedded_library.brp

# What `blorp version` adds to the version: src/main.brp imports this module.
# BUILD_STAMP is a release's commit date and hash, as 20261229-2d426fb0, which
# only scripts/blorp-seed-build passes, on make's command line: `:=` keeps a
# variable of that name in the environment out. Every other build has none, so
# that a commit that leaves the compiler's source alone leaves its C alone too,
# which the test compiler's link cache relies on.
BUILD_STAMP :=
BUILD_STAMP_MODULE := build/generated/build_stamp.brp
BUILD_STAMP_VALUE := $(if $(BUILD_STAMP),Some("$(BUILD_STAMP)"),None)

.PHONY: FORCE compiler generate-compiler link-compiler example stack-probe-flag test format-check test-target-components test-packages test-compiler link-test-compiler test-e2e test-e2e-platform test-e2e-language test-target-e2e test-runtime-tsan build-test-driver

# Resolve repo-root-relative (or absolute) override paths for recipes running in blorp/.
define RESOLVE_BLORP_PATHS
compiler_c="$(BLORP_COMPILER_C)"; \
	case "$$compiler_c" in /*) ;; blorp/*) compiler_c="$${compiler_c#blorp/}" ;; *) compiler_c="../$$compiler_c" ;; esac; \
	compiler_bin="$(BLORP_COMPILER)"; \
	case "$$compiler_bin" in /*) ;; blorp/*) compiler_bin="$${compiler_bin#blorp/}" ;; *) compiler_bin="../$$compiler_bin" ;; esac; \
	test_compiler_bin="$(BLORP_TEST_COMPILER)"; \
	case "$$test_compiler_bin" in /*) ;; blorp/*) test_compiler_bin="$${test_compiler_bin#blorp/}" ;; *) test_compiler_bin="../$$test_compiler_bin" ;; esac
endef

# Links the test compiler too, so that a test target run after `make compiler`
# tests this C, not whatever test compiler an earlier build left.
compiler: generate-compiler
	@$(MAKE) --no-print-directory link-compiler link-test-compiler

# A pinned-seed change (bootstrap.env) rebuilds the generator too. -O1: the
# generator loops over every library byte, which -O0 makes needlessly slow.
$(EMBED_LIBRARY): scripts/embed_library.brp bootstrap.env
	@echo 'Build blorp/$(EMBED_LIBRARY)'
	@mkdir -p "$$(dirname "$(EMBED_LIBRARY)")" \
		&& ../scripts/blorp-compiler-bootstrap compile --program embed_library \
			--library-root standard_library -o "$(EMBED_LIBRARY).c" \
		&& "$(BLORP_CC)" -O1 "$(EMBED_LIBRARY).c" -o "$(EMBED_LIBRARY)" $(TEST_COMPILER_LIBRARIES)

# Every folder under the library is a prerequisite so that a deleted or renamed
# library file, which no match can name, regenerates the module; the files are
# found at any depth so that an edit inside a subfolder does too. Sibling
# `*.test.brp` files are excluded so in-place test edits never trigger a library
# rebuild.
$(EMBEDDED_LIBRARY): $(EMBED_LIBRARY) $(shell find standard_library \( -type d -o \( -name '*.brp' ! -name '*.test.brp' \) \))
	@echo 'Generate blorp/$(EMBEDDED_LIBRARY)'
	@"./$(EMBED_LIBRARY)" standard_library "$(EMBEDDED_LIBRARY)"

# The recipe runs every time, because BUILD_STAMP is not a file, and writes
# the module only when its text changes.
$(BUILD_STAMP_MODULE): FORCE
	@mkdir -p "$(dir $@)" \
		&& printf '%s\n' '-- Generated by blorp/Makefile from BUILD_STAMP.' \
			'BUILD_STAMP: Option[String] = $(BUILD_STAMP_VALUE)' > "$@.new" \
		&& if cmp -s "$@.new" "$@"; then rm "$@.new"; \
			else echo 'Generate blorp/$(BUILD_STAMP_MODULE)'; mv "$@.new" "$@"; fi

FORCE:

generate-compiler: $(EMBEDDED_LIBRARY) $(BUILD_STAMP_MODULE)
	@echo 'Generate $(BLORP_COMPILER_C)'
	@set -eu; $(RESOLVE_BLORP_PATHS); \
		mkdir -p "$$(dirname "$$compiler_c")"; \
		../scripts/blorp-compiler-bootstrap compile --program blorp \
			--library-root standard_library -o "$$compiler_c"

link-compiler:
	@echo 'Link $(BLORP_COMPILER)'
	@set -eu; $(RESOLVE_BLORP_PATHS); \
		mkdir -p "$$(dirname "$$compiler_bin")"; \
		"$(BLORP_CC)" $(TEST_COMPILER_FLAGS) -DBLORP_MEMORY_DIAGNOSTICS=0 \
			"$$compiler_c" -o "$$compiler_bin" $(COMPILER_LINK_LIBRARIES)

example: compiler
	@mkdir -p build
	@set -eu; $(RESOLVE_BLORP_PATHS); \
		case "$$compiler_bin" in /*|./*|../*) ;; *) compiler_bin="./$$compiler_bin" ;; esac; \
		"$$compiler_bin" compile test/test_compile/fixtures/return/zero.brp \
			--library-root standard_library -o build/return_zero.c
	@"$(BLORP_CC)" -std=c11 -Wall -Wextra -Werror -pedantic -O0 $(STACK_PROBE_FLAG) \
		build/return_zero.c -o build/return_zero
	@build/return_zero

# Prints STACK_PROBE_FLAG, for the builds CI runs outside Make.
stack-probe-flag:
	@echo '$(STACK_PROBE_FLAG)'

# Straight-line shell that gives the test recipes absolute tool paths while
# keeping the working directory in blorp/ (where blorp/blorp.toml lives).
define RESOLVE_TEST_TOOLS
repo_root=$$(cd .. && pwd -P); \
	compiler_path="$(BLORP_TEST_COMPILER)"; \
	case "$$compiler_path" in /*) ;; *) compiler_path="$$repo_root/$$compiler_path";; esac; \
	if [ ! -x "$$compiler_path" ]; then \
		printf '%s\n' 'missing Blorp test compiler; run make -C blorp test-compiler first' >&2; exit 1; \
	fi; \
	cc_path=$$(command -v "$(BLORP_CC)") || { printf '%s\n' 'C compiler executable not found' >&2; exit 1; }; \
	case "$$cc_path" in /*) ;; *) cc_path="$$PWD/$$cc_path";; esac; \
	if [ ! -x "$$cc_path" ]; then printf '%s\n' 'C compiler must resolve to an executable file' >&2; exit 1; fi
endef

# One make invocation builds the driver once: test-target-components and the e2e groups
# name it as a prerequisite, so they share one build when given together.
test:
	@$(MAKE) --no-print-directory test-compiler
	@$(MAKE) --no-print-directory format-check test-target-components test-packages test-e2e

# The formatting gate. The roots are named so the walk never reaches build
# output. FORMAT_EXCLUDED holds the sources that are unformatted on purpose:
# the formatter's own layout inputs, must-fail fixtures that the parser
# rejects (so the formatter cannot read them), whose rejections the e2e driver
# checks, and the raw block fixture, which writes `raw` after `=` where the
# formatter writes it alone on its line until a pinned seed lexes that form.
# It uses the test compiler already built; `make test` builds it first, and
# run alone it needs `make -C blorp test-compiler` (or `compiler`) beforehand.
FORMAT_ROOTS := blorp/scripts blorp/src blorp/standard_library blorp/test packages
FORMAT_EXCLUDED := \
	blorp/test/test_format/fixtures \
	blorp/test/test_compile/fixtures/templates/raw_block.brp \
	blorp/test/test_compile/fixtures/unsupported/propagation_if.brp \
	blorp/test/test_compile/fixtures/unsupported/propagation_match.brp \
	blorp/test/test_compile/fixtures/variants/alias_union_variant.brp \
	blorp/test/test_compile/trait_inputs/operators/reject_chain.brp

format-check:
	@$(RESOLVE_TEST_TOOLS); \
	cd .. && "$$compiler_path" format --check \
		$(addprefix --exclude ,$(FORMAT_EXCLUDED)) $(FORMAT_ROOTS)

# Test each standalone official package under ../packages/ against its own
# blorp.toml and strict leak checking.
test-packages:
	@set -eu; ulimit -S -s $(DEFAULT_STACK_KIB); $(RESOLVE_TEST_TOOLS); \
		library_root="$$PWD/standard_library"; \
		for pkg in $(OFFICIAL_PACKAGES); do \
			echo "== package $$pkg"; \
			(cd "../packages/$$pkg" && BLORP_LEAK_CHECK=strict "$$compiler_path" test \
				--no-cache --cc "$$cc_path" --library-root "$$library_root"); \
		done

# The driver is an ordinary Blorp main(args) orchestrating the test programs of
# blorp.toml's targets; fixtures retain their own real mains. It receives all
# configuration explicitly from Make, and is built by the compiler under test, so a
# compiler defect cannot hide behind a driver built by another one. It reads
# blorp.toml with the compiler's module loader, which imports the embedded library.
# It is built without AddressSanitizer, on every platform, for now; a follow-up
# will try starting children with posix_spawn, which may let ASan return.
# Observed on macOS: in any long e2e run with an ASan driver, one forked child
# was killed by SIGKILL before exec ("child terminated by signal") at an
# arbitrary case; `log show` named it "[driver: killed] exiting with signal 9"
# (system log, not retained).
# The same runs pass without ASan. UBSan and the strict leak check still apply.
build-test-driver: $(EMBEDDED_LIBRARY)
	@set -eu; $(RESOLVE_TEST_TOOLS); \
		mkdir -p "$(TEST_DRIVER_DIRECTORY)"; rm -f "$(TEST_DRIVER)"; \
		BLORP_LEAK_CHECK=strict "$$compiler_path" compile --program driver \
			--library-root standard_library -o "$(TEST_DRIVER).c"; \
		$(CACHED_LINK) "$(TEST_DRIVER).c" "$(TEST_DRIVER)" -- \
			"$$cc_path" -std=c11 -Wall -Wextra -Werror -pedantic -O0 \
			$(STACK_PROBE_FLAG) -fsanitize=undefined -fno-sanitize-recover=all \
			-DBLORP_MEMORY_DIAGNOSTICS=1 "$(TEST_DRIVER).c" -o "$(TEST_DRIVER)" $(TEST_COMPILER_LIBRARIES)

# One program per component target of blorp.toml and source directory, built and
# run under strict leak checking in build/self-hosted-tests/targets/, where a
# failure can be inspected. With no TARGET_COMPONENT_SOURCES the driver runs them
# all, and first fails on any *.test.brp that is not in exactly one target.
test-target-components: build-test-driver
	@set -eu; $(RESOLVE_TEST_TOOLS); \
		ulimit -S -s $(DEFAULT_STACK_KIB); \
		set -- "$$compiler_path" "$$cc_path" "$(STACK_PROBE_FLAG)" $(TEST_COMPILER_LIBRARIES) \
			-- $(TARGET_COMPONENT_SOURCES); \
		$(call RUN_SHARDS,components)

# Each e2e run builds once and passes its binary to its fixture groups.
test-compiler: generate-compiler
	@$(MAKE) --no-print-directory link-test-compiler

link-test-compiler:
	@echo 'Link $(BLORP_TEST_COMPILER)'
	@set -eu; $(RESOLVE_BLORP_PATHS); \
		mkdir -p "$$(dirname "$$test_compiler_bin")"; \
		$(CACHED_LINK) "$$compiler_c" "$$test_compiler_bin" -- \
			"$(BLORP_CC)" $(TEST_COMPILER_FLAGS) $(TEST_COMPILER_LTO_FLAGS) -DBLORP_MEMORY_DIAGNOSTICS=1 \
			"$$compiler_c" -o "$$test_compiler_bin" $(COMPILER_LINK_LIBRARIES)

# Runs TEST_SHARDS drivers in the mode $(1), each with its shard and then the
# shell's positional arguments. Shard 0 runs in the foreground, so its output
# streams; the others write their logs, printed in shard order once shard 0
# ends, so a slow or stuck later shard shows only in
# $(TEST_SHARD_LOGS)/<mode>/<index>.log until then. Any failing shard fails the
# recipe. The shell starts background jobs ignoring interrupts, so an interrupt
# ends them through the exit trap.
define RUN_SHARDS
logs="$(TEST_SHARD_LOGS)/$(1)"; rm -rf "$$logs"; mkdir -p "$$logs"; \
	pids=""; trap 'kill $$pids 2> /dev/null || true' EXIT; trap 'exit 130' INT TERM; \
	index=1; \
	while [ $$index -lt $(TEST_SHARDS) ]; do \
		BLORP_LEAK_CHECK=strict "$(TEST_DRIVER)" $(1) "$$index/$(TEST_SHARDS)" "$$@" \
			> "$$logs/$$index.log" 2>&1 & \
		pids="$$pids $$!"; index=$$((index + 1)); \
	done; \
	status=0; \
	BLORP_LEAK_CHECK=strict "$(TEST_DRIVER)" $(1) "0/$(TEST_SHARDS)" "$$@" || status=1; \
	index=1; \
	for pid in $$pids; do \
		wait "$$pid" || status=1; \
		printf '\n== shard %s/%s, %s\n' "$$index" "$(TEST_SHARDS)" "$$logs/$$index.log"; \
		cat "$$logs/$$index.log"; index=$$((index + 1)); \
	done; \
	pids=""; exit "$$status"
endef

# Runs the e2e group the driver's mode $(1) names, at a user's default stack,
# after preparing the binary cache and pre-building the `.test.brp` binaries
# that the group's shards share. Both groups use that one cache, and .NOTPARALLEL
# keeps them from running at once. $(2) adds to the mode's arguments.
define RUN_E2E_GROUP
set -eu; $(RESOLVE_TEST_TOOLS); \
	temporary_parent=$$(cd "$${TMPDIR:-/tmp}" && pwd -P); \
	ulimit -S -s $(DEFAULT_STACK_KIB); \
	BLORP_LEAK_CHECK=strict "$(TEST_DRIVER)" prepare-e2e $(1) "$$compiler_path" \
		"$$cc_path" "$(STACK_PROBE_FLAG)" $(TEST_COMPILER_LIBRARIES) -- $(2); \
	set -- "$$compiler_path" "$$cc_path" "$(STACK_PROBE_FLAG)" "$$temporary_parent" $(2); \
	$(call RUN_SHARDS,$(1))
endef

# The e2e suites whose results can differ by platform or C compiler: the
# runtime's C, the natives that call the OS and the programs that use them.
# CI runs them before landing (CI_PLAN.md, C3).
test-e2e-platform: build-test-driver
	@$(call RUN_E2E_GROUP,e2e-platform)

# The language fixtures: the C the compiler emits, which is the same on every
# platform. CI runs them after landing.
test-e2e-language: build-test-driver
	@$(call RUN_E2E_GROUP,e2e-language)

# Both groups, in that order: what `make test` runs.
test-e2e: test-e2e-platform test-e2e-language

# Only the suites TARGET_E2E_SUITES names, for the narrow loop.
test-target-e2e: build-test-driver
	@$(call RUN_E2E_GROUP,e2e-selected,$(TARGET_E2E_SUITES))

# The runtime suites whose probes start threads or fibers, with their racing
# cases built under ThreadSanitizer instead of AddressSanitizer. CI runs it on
# native Linux x64 with Clang: GCC refuses the pool's atomic_thread_fence under
# -Werror=tsan. Not part of `test`; it needs the test compiler built.
test-runtime-tsan: build-test-driver
	@set -eu; $(RESOLVE_TEST_TOOLS); \
		temporary_parent=$$(cd "$${TMPDIR:-/tmp}" && pwd -P); \
		BLORP_LEAK_CHECK=strict "$(TEST_DRIVER)" runtime-tsan "$$compiler_path" "$$cc_path" \
			"$(STACK_PROBE_FLAG)" "$$temporary_parent" $(TEST_COMPILER_LIBRARIES) \
			-- $(TARGET_TSAN_SOURCES)
