# What the invariants do not establish

`invariants.md` is generated from the statements and the cases that pin them.
This page is the part no case can carry: what the evidence covers and what it
does not.

## The array-size proof is unestablished

`tests/invariants/cbmc/array_size_bounds.c` is a CBMC harness for invariant 8
over arbitrary 64-bit dimensions. It type-checks and enters the solver, and then
produced no verdict within seven minutes on the development machine. Getting one
would need a tighter encoding of the multiplication chain (the division inside
`cc_asm_type_size_overflowed` is what the solver struggles with) or an inductive
argument written by hand. Recorded rather than solved.

The exhaustive sweep that does run is bounded: every tuple of up to four
dimensions from 1 to 64, plus a boundary set drawn from 1, powers of two, and
values at and near `SIZE_MAX`. It shows the arithmetic is sound for the shapes
it walks and says nothing about the rest of `size_t`.

`array_size_exhaustive.c` includes `x86_type_slice.h`, cut out of `x86.c` by
symbol, so it calls the compiler's own functions rather than copies. The
extraction fails when a symbol moves, which is why an edit above them cannot
quietly change what is checked.

## Three diagnostics are unreachable

`tests/surface/unreachable.tsv` lists the advertised gaps no program can reach.
Each is dead code: an earlier stage rejects every program that would need it.

## Not covered by any executing test

- Struct field offsets and alignment, which sema computes in
  `cc_resolve_record_specifier` and the backend never consumes because member
  access is rejected first.
- The preprocessor's `#if` evaluator arithmetic, which was not audited.
- The interaction between the per-object frame check in `cc_asm_add_local` and
  the whole-frame check in `cc_asm_emit_function`, beyond the existing suites.
- Front-end dimension arithmetic (`cc_collect_declarator_shape`) walks digits
  into a `size_t` with no check of its own; `tests/array_size_overflow.c` covers
  the wrap case only.
