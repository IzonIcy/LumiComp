# LumiComp

A C compiler written in C: lex, preprocess, parse, semantic analysis, lower to
textual IR, then x86-64 assembly. It is a subset compiler, not an ISO C
implementation.

## Commands

```sh
make test     # the gate: smoke suites, golden IR, differential checks, manifests
make verify   # test, refusal rows, static analyzer
make werror   # the same build with -Werror
make docs     # regenerate docs/invariants.md and docs/surface.md
make fuzz     # portable ASan/UBSan harness, then: ./build/bin/fuzz-standalone examples/*.c
```

## Where the rules live

Anything a machine can check is a check, not a sentence here.

- A new warning fails `make werror`.
- A diagnostic without a file, line, and column fails `tests/diagnostics_located.sh`.
- A gap the compiler advertises needs a program in `tests/surface/`, or a reason
  in `tests/surface/unreachable.tsv`, or `tests/lint_surface_claims.sh` fails.
- An invariant needs a case in `tests/invariants/manifest.tsv`, a statement in
  `tests/invariants/statements.tsv`, and both feed the generated docs.
- `make docs-check` fails when a generated page and its table disagree, and
  CI runs it in its own job.

## What no check can settle

- If a function returns a pointer, say who owns it at the declaration. There are
  no ownership types here, so the convention stays prose.
- A golden diff is a claim about code generation. Read it before running
  `UPDATE_GOLDEN=1 sh tests/golden_smoke.sh`: the suite proves the files match,
  not that they are right.
- When a check fails, fix the cause it names. Suppressing a diagnostic, updating
  a golden file, or editing a manifest row moves the bug into the diff.
