# Diagnostics and the checks that keep them honest

A diagnostic in this compiler is not a string. `CCDiagnostic` in `include/ccompiler/diagnostic.h` holds a span, a path, and a message. `diagnostic.c` turns the span into a line and column against the source buffer and prints the line with a caret under it. That structure is why the compiler can say `file.c:6:9: error: ...` without every call site building that text by hand.

## Make the rule a check

Commit `c5e74d5` made two rules from `AGENTS.md` executable. `-Werror` became the default, so a new warning fails the build instead of relying on a reader to notice it. `tests/diagnostic_location.sh` runs `check` over every program in `tests/` and `examples/` and fails when a refusal prints an error without a file, line, and column. At that commit it covered 38 programs, 19 of which were refused with located errors.

Commit `5af93cf` went further and turned the rest of the prose rules into tables plus checks:

- `tests/surface/manifest.tsv` pins every advertised gap to a program and a message, and `tests/surface/gen_doc.sh` writes `docs/surface.md` from it.
- `tests/invariants/statements.tsv` and `tests/invariants/manifest.tsv` pair every invariant with a case and its expected output.
- `make docs-check` fails when either generated page disagrees with its table. Commit `e66ddbb` runs that check in its own CI job.
- `tests/lint_surface_claims.sh` fails when a "not supported yet" string in `src/` has no row or no entry in `tests/surface/unreachable.tsv`.

The test runner changed too. Commit `f4e8d72` moved the suites into `tests/run_suites.sh`, which runs 25 of them in parallel, each in its own temporary directory. Commit `3eac203` removed a separate `werror` target that raced `clean` against `test`.

## What this does not prove

The check system proves that every advertised gap has a program and every invariant has a case. It does not prove the compiler is correct. `docs/invariants-notes.md` lists what no executing test covers, including struct field offsets that `sema.c` computes and the backend never reads, because member access is rejected first. That page is part of the point. A check that cannot be written should be named, not implied by a green suite.
