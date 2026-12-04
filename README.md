# Lumi-Compiler

[![CI](https://github.com/IzonIcy/LumiComp/actions/workflows/ci.yml/badge.svg)](https://github.com/IzonIcy/LumiComp/actions/workflows/ci.yml)

Lumi-Compiler is a C compiler written in C that carries a subset of the language from source to either readable textual IR or x86-64 assembly, built for people who want to read a complete compiler and watch each stage run on a file they can edit.

Build it and push one file through the pipeline:

```sh
make && ./build/bin/C-Compiler check examples/feature_showcase.c
```

![Ghostty terminal running Lumi-Compiler: diagnostics for examples/lexer_errors.c alongside the lowered IR for examples/feature_showcase.c](docs/images/demo.png)

A 37 second recording of that pipeline running end to end is in [docs/images/demo.mp4](docs/images/demo.mp4). `docs/demo.md` has the script it runs and how to shoot it again.

Or go all the way to a binary:

```sh
./build/bin/C-Compiler build examples/asm_hello.c hello && ./hello
```

## How it compares

chibicc is the other small C compiler people read to learn how one works, and it still goes further: more of the language, self-hosting, and a longer track record. LumiComp covers a narrower subset and writes x86-64 assembly with no register allocation at all, every value in a stack slot, which makes the output correct before it is fast. That trade is deliberate: the backend is about 3,400 lines you can read in an afternoon. clang is the compiler to reach for when you want to build and run real C. Nothing here replaces it.

## The pipeline

Roughly 14,000 lines across `src/` and `include/`, one concern per file. Each
stage has its own subcommand, so you can stop and read the output anywhere.

`lexer.c` turns bytes into tokens, `preprocessor.c` resolves includes and
macros, `parser.c` builds the AST, `sema.c` resolves scopes and types, and
`codegen.c` lowers to readable textual IR that `x86.c` turns into x86-64
assembly. `examples/feature_showcase.c` exercises one of each feature the front
end accepts, and the suites under `tests/` pin the rest.

Array declarations keep their dimensions in the IR (`int[4][5]`), so the backend
computes element strides from the type, and an array used as a value decays to
its address. The backend has no register allocator: every value lives in a stack
slot, which makes the output correct before it is fast. `C-Compiler build`
assembles and links the result with the system `cc`, and the assembly follows the
host object format, Mach-O on Darwin and ELF elsewhere.

## Build and run

Requirements: a C11 compiler such as clang or gcc, make, and clang if you want `make analyze`.

```sh
git clone https://github.com/IzonIcy/LumiComp.git
cd LumiComp
make
```

The binary lands at `build/bin/C-Compiler`. To put it on your PATH:

```sh
install -m 755 build/bin/C-Compiler /usr/local/bin/C-Compiler
```

That directory may need sudo.

Each stage is a subcommand:

```sh
./build/bin/C-Compiler lex examples/feature_showcase.c
./build/bin/C-Compiler preprocess examples/feature_showcase.c
./build/bin/C-Compiler parse examples/feature_showcase.c
./build/bin/C-Compiler check examples/feature_showcase.c
./build/bin/C-Compiler codegen examples/feature_showcase.c
```

A bare path with no subcommand runs the lexer:

```sh
./build/bin/C-Compiler examples/feature_showcase.c
```

Add `--dump-tokens` for the token stream and `--dump-ast-json` for the AST as JSON.

## Example output

`check` on `examples/feature_showcase.c`:

```text
semantic analysis succeeded
functions: 2
globals: 0
typedefs: 1
```

`codegen` on the same file ends with:

```text
func main(void) -> int
entry:
  t15 = call mix(7, 0.25)
  t16 = cast int, t15
  ret t16
endfunc
```

## Verification

`make test` runs the smoke suites, the golden IR diffs, the differential checks
against clang, and the surface and invariant manifests. `make verify` adds the
refusal rows, the static analyzer, and a check that the generated docs match
their tables. `make werror` builds the same thing with `-Werror`, `make
sanitizers` reruns the suites under ASan and UBSan, and `make fuzz` builds the
portable harness.

Golden files change only with an intentional codegen change:

```sh
UPDATE_GOLDEN=1 sh tests/golden_smoke.sh
```

`.github/workflows/ci.yml` runs all of it on every push and pull request.
