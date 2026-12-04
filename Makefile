CC ?= cc
CFLAGS ?= -std=c11 -Wall -Wextra -Wpedantic -O2 -g
CPPFLAGS ?= -Iinclude
ANALYZER ?= clang
FUZZ_CC ?= clang

TARGET := build/bin/C-Compiler
SOURCES := $(wildcard src/ccompiler/*.c)
OBJECTS := $(patsubst src/%.c,build/obj/%.o,$(SOURCES))
FUZZ_TARGET := build/bin/fuzz-standalone
FUZZ_LIBFUZZER_TARGET := build/bin/fuzz-pipeline
FUZZ_PARSE_TARGET := build/bin/fuzz-parse
FUZZ_PARSE_LIBFUZZER_TARGET := build/bin/fuzz-parse-libfuzzer
# main.c provides the driver's main(); the fuzz builds bring their own.
FUZZ_SOURCES := $(filter-out src/ccompiler/main.c,$(SOURCES))

.PHONY: all clean test test-extended invariants-refuse analyze verify sanitizers werror docs docs-check fuzz fuzz-libfuzzer fuzz-parse fuzz-parse-libfuzzer

all: $(TARGET)

$(TARGET): $(OBJECTS)
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $(OBJECTS) -o $@

build/obj/%.o: src/%.c
	@mkdir -p $(dir $@)
	$(CC) $(CPPFLAGS) $(CFLAGS) -c $< -o $@

# Portable fuzz harness (ASan/UBSan, works with any compiler).
$(FUZZ_TARGET): $(FUZZ_SOURCES) fuzz/pipeline_fuzz.c fuzz/standalone_main.c
	@mkdir -p $(dir $@)
	$(CC) $(CPPFLAGS) -std=c11 -g -fsanitize=address,undefined -fno-omit-frame-pointer \
		$(FUZZ_SOURCES) fuzz/pipeline_fuzz.c fuzz/standalone_main.c -o $@

# Real libFuzzer build; requires clang with the fuzzer runtime (Linux CI has it).
$(FUZZ_LIBFUZZER_TARGET): $(FUZZ_SOURCES) fuzz/pipeline_fuzz.c
	@mkdir -p $(dir $@)
	$(FUZZ_CC) $(CPPFLAGS) -std=c11 -g -fsanitize=fuzzer,address,undefined -fno-omit-frame-pointer \
		$(FUZZ_SOURCES) fuzz/pipeline_fuzz.c -o $@

# Parser-only harnesses: same rules as the pipeline targets, but the input is
# always parsed (diagnostics included) to exercise error recovery.
$(FUZZ_PARSE_TARGET): $(FUZZ_SOURCES) fuzz/parser_fuzz.c fuzz/standalone_main.c
	@mkdir -p $(dir $@)
	$(CC) $(CPPFLAGS) -std=c11 -g -fsanitize=address,undefined -fno-omit-frame-pointer \
		$(FUZZ_SOURCES) fuzz/parser_fuzz.c fuzz/standalone_main.c -o $@

$(FUZZ_PARSE_LIBFUZZER_TARGET): $(FUZZ_SOURCES) fuzz/parser_fuzz.c
	@mkdir -p $(dir $@)
	$(FUZZ_CC) $(CPPFLAGS) -std=c11 -g -fsanitize=fuzzer,address,undefined -fno-omit-frame-pointer \
		$(FUZZ_SOURCES) fuzz/parser_fuzz.c -o $@

test: $(TARGET)
	sh tests/string_index_smoke.sh
	sh tests/data_driven_smoke.sh
	sh tests/lexer_smoke.sh
	sh tests/parser_smoke.sh
	sh tests/preprocessor_smoke.sh
	sh tests/sema_smoke.sh
	sh tests/codegen_smoke.sh
	sh tests/golden_smoke.sh
	sh tests/assembly_e2e.sh
	sh tests/array_diff.sh
	sh tests/float_diff.sh
	sh tests/regression_diff.sh
	sh tests/clang_diff.sh
	sh tests/const_fold_limits.sh quick
	sh tests/nesting_limits.sh quick
	sh tests/array_shape_limits.sh quick
	sh tests/program_diff_gen.sh tests/gen/float_programs.awk 3
	sh tests/program_diff_gen.sh tests/gen/wide_programs.awk 2
	sh tests/program_diff_gen.sh tests/gen/pointer_programs.awk 2
	sh tests/invariants_diff.sh agree
	sh tests/surface_diff.sh
	sh tests/lint_surface_claims.sh
	sh tests/diagnostics_located.sh

# The full sweeps and generator batches. `make test` covers the boundary of each
# sweep on every commit; this walks each range and is what CI runs.
test-extended: $(TARGET)
	sh tests/const_fold_limits.sh full
	sh tests/nesting_limits.sh full
	sh tests/array_shape_limits.sh full
	sh tests/program_diff_gen.sh tests/gen/float_programs.awk 10
	sh tests/program_diff_gen.sh tests/gen/wide_programs.awk 8
	sh tests/program_diff_gen.sh tests/gen/pointer_programs.awk 8

invariants-refuse: $(TARGET)
	sh tests/invariants_diff.sh refuse

analyze:
	$(ANALYZER) --analyze $(CPPFLAGS) $(CFLAGS) src/ccompiler/*.c

fuzz: $(FUZZ_TARGET)

fuzz-libfuzzer: $(FUZZ_LIBFUZZER_TARGET)

fuzz-parse: $(FUZZ_PARSE_TARGET)

fuzz-parse-libfuzzer: $(FUZZ_PARSE_LIBFUZZER_TARGET)

# A new warning is a bug, so the build that has to stay green treats one as an
# error. CI runs this target instead of repeating the flags.
werror: CFLAGS := -std=c11 -Wall -Wextra -Wpedantic -O2 -Werror
werror: clean test

docs:
	sh tests/invariants/gen_doc.sh > docs/invariants.md
	sh tests/surface/gen_doc.sh > docs/surface.md

docs-check:
	sh tests/invariants/gen_doc.sh --check
	sh tests/surface/gen_doc.sh --check

verify: test invariants-refuse analyze docs-check

sanitizers:
	$(MAKE) clean
	$(MAKE) test CFLAGS="$(CFLAGS) -fsanitize=address,undefined -fno-omit-frame-pointer"

clean:
	rm -rf build
