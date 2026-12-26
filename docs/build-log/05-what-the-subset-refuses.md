# What the subset refuses, and where the list lives

The compiler is not a C implementation, and the useful part of that sentence is the list. `docs/surface.md` is generated from `tests/surface/manifest.tsv`, and each row is a valid C program, the diagnostic LumiComp must print, and a note that clang accepts it. There are 19 rows.

Some are limits of the backend:

- A function definition has at most six integer parameters, the number of integer argument registers. Calls are capped at 14 arguments, six integer and eight float, because the backend stages every argument in a register and has no stack arguments.
- A local object over 2,048 bytes is refused, because the frame is one fixed size and the slot arithmetic has to stay exact (`tests/surface/frame_object.c`).
- Struct member access is refused even though `sema.c` computes field offsets. The backend never consumes them.
- A cast to single precision is refused, while `float` objects and literals are accepted.
- Arrays over four dimensions, arrays with a non-constant size, typedefs of array types, and declarators that mix pointers and arrays are refused.

Others are front-end limits: bit-fields, flexible array members, struct parameters by value, function pointer initializers, system include paths, and source files over 4 GiB all stop at an earlier stage. Token spans are 32-bit, so a larger file is refused when it is read.

## Why refuse

Commit `8831785` is the reason the list is explicit. An invariant hunt found that seven integer parameters and nine call arguments were being passed in registers that did not exist for them. The compiler emitted code instead of an error. After the fix those two shapes are refused with a located diagnostic. A build that stops with a line and a column is better than a binary that computes the wrong answer.

The same rule shaped the array work in `e4de515`. The commit added rejections for the array shapes the backend could not express, because a wrong frame or a bad stride is a crash at run time.

## Three that cannot be reached

`tests/surface/unreachable.tsv` lists three diagnostics that no program can reach. An earlier stage rejects every input that would need them, so the message is dead code. The file says to delete the branch when you touch it, not to invent a test for it.

The list stays honest by machine. `tests/lint_surface_claims.sh` fails when a "not supported yet" string in `src/` has neither a manifest row nor an unreachable entry. The next time a gap is added, the check asks for the program that proves it.
