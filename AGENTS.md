# LumiComp

A C compiler written in C: lex, preprocess, parse, semantic analysis, lower to
textual IR, then x86-64 assembly. It is a subset compiler, not an ISO C
implementation.

## Commands

```sh
make test     # the gate: every suite, in parallel
make verify   # test, refusal rows, static analyzer
make docs     # regenerate docs/invariants.md and docs/surface.md
make fuzz     # portable ASan/UBSan harness, then: ./build/bin/fuzz-standalone examples/*.c
```

The build is `-Werror`, so a new warning fails it.

## Where the rules live

Anything a machine can check is a check, not a sentence here.

- A diagnostic without a file, line, and column fails `tests/diagnostic_location.sh`,
  and `tests/diagnostics_located.sh` covers the programs that are refused at the
  backend rather than at `check`.
- A gap the compiler advertises needs a program in `tests/surface/`, or a reason
  in `tests/surface/unreachable.tsv`, or `tests/lint_surface_claims.sh` fails.
- An invariant needs a case in `tests/invariants/manifest.tsv` and a statement in
  `tests/invariants/statements.tsv`; both feed the generated page.
- `make docs-check` fails when a generated page and its table disagree, and CI
  runs it in its own job.

## What no check can settle

- If a function returns a pointer, say who owns it at the declaration. There are
  no ownership types here, so the convention stays prose.
- A new syntax feature needs a case that exercises it and a case that refuses its
  bad form. No manifest maps a feature to its pair, so this stays a review rule.
- A golden diff is a claim about code generation. Read it before running
  `UPDATE_GOLDEN=1 sh tests/golden_smoke.sh`: the suite proves the files match,
  not that they are right.
- For a parser or semantic change, run the fuzzer for a short window and confirm
  no crash.
- When a check fails, fix the cause it names. Suppressing a diagnostic, updating
  a golden file, or editing a manifest row moves the bug into the diff.
