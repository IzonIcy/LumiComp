# Arrays became a type, not a pointer

Before commit `e4de515`, the IR printed `int g[5]` as `int *`. That one substitution caused a crash at address zero. The backend saw a pointer and loaded `_g` where it needed the address of `_g`. A two-dimensional array was worse: `int a[3][4]` loaded a pointer out of the first row.

The fix was to keep the dimensions on the type. `CCAsmType` in `x86.c` now carries `array_dims[]` and `array_dim_count`, and codegen prints `int[4][5]` instead of stars. Three rules follow from the type:

- `cc_asm_type_stride` computes a subscript's step from the remaining dimensions, so `a[i][j]` moves the right number of bytes at each level.
- An array used as a value decays to a pointer to its first element. `int[3][4]` decays to a pointer to `int[4]`.
- A local array gets frame space for the whole object, not one slot.

The same commit rejected the shapes that the backend cannot express. A local object over the 2,048 byte frame limit used to overflow the slot arithmetic, emit a broken frame, and crash. A typedef of an array type resolved to a pointer, so every use of `typedef int row[4]` indexed the wrong object. More than four dimensions reported the wrong reason for the rejection. Each refusal now has a program under `tests/`, and `tests/array_diff.sh` builds five array programs with both LumiComp and clang, runs them, and compares stdout and exit status.

## The overflow

`int cube[2000000000][2000000000][2000000000]` is the case that made the size check matter. The product wrapped `size_t` back to something small, passed every check, and reserved far too little space for the object. The type parser now checks the product before it accepts the type. `tests/array_size_overflow.c` pins the refusal.

Invariant 8 in `docs/invariants.md` states the general claim: an accepted array's byte count is the exact product of its dimensions, and a rejected one does not fit. Commit `dad79b9` added the boundary sweep, because the exhaustive sweep only walked dimensions 1 to 64, where the product never approaches `SIZE_MAX`. The sweep now checks both directions at values near the boundary.

The proof is not complete. `docs/invariants-notes.md` records that the CBMC harness in `tests/invariants/cbmc/array_size_bounds.c` type-checks and enters the solver but produced no verdict within seven minutes. The bounded sweep is what runs.
