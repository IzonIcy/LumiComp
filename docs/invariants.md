# Invariants LumiComp assumed and never enforced

The backend assumed a handful of properties of the programs it compiled and
enforced none of them. Seven were false and miscompiled the program: pointer
arithmetic, argument staging, constant folding, unordered comparisons, `_Bool`
stores, block-scope typedefs, and the integer-argument limit. Two more made the
compiler emit code it could not assemble. All of them are fixed, and the
programs under `tests/invariants/` are the regressions that pin the fixes.

Two of the nine are not fixed by making them agree with clang. The backend
passes arguments in registers only, so a definition with seven integer
parameters and a call with nine arguments are refused with a located
diagnostic. clang accepts both because it has stack arguments. Those cases run
under their own target and assert both sides.

Two further defects surfaced while fixing these and were not written down in
the first pass: a store to a global landed in a stack slot and wrote past the
frame, and pointer arithmetic on an incomplete type added bytes instead of
stopping. Both are recorded below and both are fixed.

Two invariants held before this work and still hold. Their evidence is the code
plus an exhaustive check over the array-size arithmetic.

A later sweep of the same kind found one more, this one a legality bug rather
than a miscompile: the semantic check rejected a legal repeat of a file-scope
declaration, so `int x; int x;` and `extern int x; int x = 5;` both failed. It
is section 12, and it is fixed.

Reproduce everything in this document with:

```sh
make
make test
make invariants-refuse
sh tests/invariants/cbmc/extract_type_slice.sh
cc -std=c11 -Itests/invariants/cbmc tests/invariants/cbmc/array_size_exhaustive.c -o /tmp/array_size_exhaustive
/tmp/array_size_exhaustive
```

## How the cases are declared

`tests/invariants/manifest.tsv` is the only place a case is declared: one row
per program, giving the invariant it demonstrates, the exit status and stdout
LumiComp must produce for it, the same two for clang, and its severity.
`tests/invariants_diff.sh` reads the rows and asserts both compilers' exit
status and stdout byte for byte. A case prints one line per failed check,
naming the check and the value it observed, and returns the number of failures,
so a row pins an exact number rather than "differs from clang".

A LumiComp stdout cell that begins with `REFUSE:` declares a case the backend
must reject. The text after the prefix is a substring its diagnostic must
contain, and clang must still accept and run the program.

- `sh tests/invariants_diff.sh agree` is on the `make test` line and runs the
  rows where the two compilers must agree.
- `sh tests/invariants_diff.sh refuse` is `make invariants-refuse` and runs the
  rows where LumiComp must refuse and clang must accept.
- A row that is neither an agreement nor a `REFUSE:` case fails in either mode.
  That is how a stale expectation is caught.
- The harness also fails if a program in `tests/invariants/` has no row, or a
  row has no program.

In a row, an empty stdout cell means the compiler and the program print
nothing, and `\n` is the only escape. The commands under **Evidence** below are
the commands those rows run.

## 1. Pointer arithmetic scales by the target type

**Statement.** For a pointer `p` of type `T *`, `p + n` advances
`n * sizeof(T)` bytes, and `*(p + n)` is `p[n]`. Fixed.

**Sites.** `cc_asm_emit_binary` emitted `addq %rcx, %rax` for every `+`
whatever the operand types, and sema returned the pointer type for
`pointer + integer` in `cc_analyze_binary_expression`, so nothing multiplied.
The fix routes pointer arithmetic through `cc_asm_emit_pointer_offset`, which
scales the offset by `cc_asm_type_stride`, multiplying a constant while it is
still a literal and a runtime offset with `imulq`. The dereference loads
through `cc_asm_load_place`, which picks the width from the pointee, so
`*(p + n)` reads the right number of bytes from the right address. The subscript
path in `cc_asm_place_address` already scaled correctly.

**Blast radius.** Every pointer walk in a compiled program was off by
`n * (sizeof(T) - 1)` bytes, so reads and writes landed in the wrong element
and on neighbouring objects. `p[n]` was correct and `*(p + n)` was not, so the
defect depended on how the source was written.

**Evidence.**

```sh
$ ./build/bin/C-Compiler build tests/invariants/pointer_arith_scaling.c /tmp/pa && /tmp/pa; echo "exit=$?"
exit=0
```

The case writes 7 through `q = p + 3` and checks `arr[3]` and `arr[0]`. Before
the fix it printed:

```
arr[3] after *(p + 3) = 7: observed 4, expected 7
arr[0] after *(p + 3) = 7: observed 1.17441e+08, expected 1
exit=2
```

The old assembly scaled the subscript and not the `p + 3`:

```
  movabsq $3, %r11
  imulq $4, %r11, %r11      <- arr[3] is scaled by the element size
  addq %r11, %r10
  movl %eax, (%r10)

  movabsq $3, %rcx
  addq %rcx, %rax           <- p + 3 added three bytes
```

`tests/invariants/pointer_subscript_scaling.c` is the half that already
worked. Its row runs under `make test`, so the two forms of the same address
computation stay pinned side by side.

## 2. Every call argument reaches the callee, and staging one never clobbers another

**Statement.** Two properties of argument staging: a call passes all of its
arguments, and while the loop loads arguments into registers it does not
overwrite a register that already holds one. One root cause with two sites.

**Sites.**

- The ninth argument. `cc_asm_emit_call` staged the argument list into
  `CC_ASM_MAX_CALL_REGISTERS` entries, and `cc_asm_split_list` stopped there,
  so a ninth argument was gone before the old guard could see it and the callee
  read a register the caller never loaded. The backend passes arguments in
  registers only now, and sema counts them before codegen:
  `cc_analyze_call_expression` runs `cc_count_argument_registers` and reports
  more than `CC_MAX_INTEGER_ARGUMENTS` or `CC_MAX_FLOAT_ARGUMENTS` with a
  located diagnostic. `cc_visit_function_definition` reports the same limit on
  a definition.
- The clobbered register. `cc_asm_load_double_value` converted an unsigned
  64-bit operand through a halve-and-double form that ended in
  `movq %rax, %rcx` and `andl $1, %ecx`. `%rcx` is the fourth integer argument
  register, and the loop loads arguments left to right, so any `double`
  argument after the fourth integer one destroyed it. The conversion uses
  `%r11` as scratch now.

**Blast radius.** Silent wrong answers for any call with more than eight
arguments, and one wrong argument in any mixed call that converted an
`unsigned long long` to a floating parameter. The ninth argument read whatever
the caller left in `%xmm8`, so its damage varied with the previous call. The
count is refused at compile time now and the clobber is gone.

**Evidence, refusal.** The callee's parameters and the call both trip the
limit, and the diagnostic names the number of registers:

```sh
$ ./build/bin/C-Compiler build tests/invariants/argument_count_truncation.c /tmp/ac; echo "exit=$?"
tests/invariants/argument_count_truncation.c:45:8: error: function 'sum9' has 9 floating point parameters; the x86-64 backend passes at most 8 in registers
tests/invariants/argument_count_truncation.c:52:13: error: call to 'sum9' passes 9 floating point arguments; the x86-64 backend passes at most 8 in registers
exit=1
```

clang builds and runs the same program with exit 0. The manifest row pins both
sides.

**Evidence, clobber.**

```sh
$ ./build/bin/C-Compiler build tests/invariants/argument_register_clobber.c /tmp/ar && /tmp/ar; echo "exit=$?"
exit=0
```

Before the fix the callee received 0 where 7 was staged, so `mix(1, 2, 3, 7, 16)`
returned 16 for `0 + 16` instead of 23.

## 3. The prologue reads only the six integer argument registers

**Statement.** A function definition has at most six integer parameters, which
is the number of integer argument registers. This is a backend limit, not a C
limit, so clang accepts more and LumiComp refuses.

**Sites.** `cc_asm_int_argument_sized` indexed a
`static const char *const names[6][4]` table by the running parameter index
without checking the bound, and `cc_asm_emit_function` incremented the index
once per non-float parameter with no limit, so a seventh parameter read past the
table. The function now returns false past `CC_ASM_MAX_INT_ARGUMENTS`,
`cc_asm_emit_parameter` reports the limit, and sema refuses the definition in
`cc_visit_function_definition` before codegen sees it. The call site has its own
check in `cc_analyze_call_expression`.

**Blast radius.** Every definition with seven or more integer parameters was
accepted by sema and codegen and could not be assembled. In the default build
the out-of-bounds entry happened to name `%rcx`, so the prologue emitted
`movl %rcx, -56(%rbp)` and the assembler rejected it; with ASan the compiler
reported the overrun itself. It is a located diagnostic at the definition now.

**Evidence.**

```sh
$ ./build/bin/C-Compiler build tests/invariants/integer_parameter_limit.c /tmp/ip7; echo "exit=$?"
tests/invariants/integer_parameter_limit.c:9:5: error: function 'seven' has 7 integer parameters; the x86-64 backend passes at most 6 in registers
exit=1
```

`main` never calls `seven`, so the refusal is the definition's alone. The case
runs under `make invariants-refuse` and clang builds it unchanged.

## 4. A folded expression keeps its operands' type and its casts

**Statement.** A folded expression has the value the expression has at run
time, which depends on the types of its operands and of the casts inside it,
not only on their bit patterns. Fixed at both sites.

**Sites.**

- `cc_parse_integer_literal` stripped the `u` suffix and parsed decimal and
  hexadecimal literals through `strtoll`, which clamps at `LLONG_MAX`, so
  `0xffffffffffffffffu` arrived as 9223372036854775807. It parses through
  `strtoull` now and returns an `is_unsigned` flag set by the suffix or by a
  magnitude above `LLONG_MAX`. `cc_try_fold_binary_constant` computes in
  unsigned when either operand is unsigned, and it bails out on signed overflow
  instead of tripping UBSan or wrapping silently.
- `cc_eval_const_integer_expr` returned a cast's operand unchanged, so a
  narrowing cast was lost on the folded path. It reads the cast through
  `cc_integer_cast_shape` and truncates with `cc_truncate_to_width`, and a
  `_Bool` cast becomes a truth test. `cc_asm_emit_cast` already truncated and
  extended a non-constant operand correctly, which is why the folded and
  unfolded paths disagreed.

**Blast radius.** Any constant expression that relied on unsigned 64-bit
semantics or on a narrowing cast folded to a different value with no diagnostic.
That covered flag masks, character arithmetic, and byte extraction. Comparisons
and division were affected; addition and multiplication usually survived by
bit-pattern accident.

**Evidence, signedness.**

```sh
$ ./build/bin/C-Compiler build tests/invariants/const_fold_unsigned.c /tmp/cfu && /tmp/cfu; echo "exit=$?"
exit=0
```

Before the fix all three unsigned facts were wrong, and the IR had each
condition folded to the literal 0, including `0xffffffffffffffffu / 2` as
`LLONG_MAX / 2`.

**Evidence, casts.**

```sh
$ ./build/bin/C-Compiler build tests/invariants/const_fold_narrowing.c /tmp/cfn && /tmp/cfn; echo "exit=$?"
exit=0
```

Before the fix the case reported `(char)300 + 1` as 301, `(short)70000` as
70000, and `(unsigned char)-1 > 0` as false.

## 5. A relational comparison is false when unordered

**Statement.** In C, `<`, `<=`, `>`, `>=` are false when either operand is NaN;
`==` is false and `!=` is true. `ucomisd` reports unordered by setting CF, ZF,
and PF together, so each operator needs the flags that make that answer false.

**Sites.** `cc_asm_emit_binary` handled NaN for `eq` and `ne` with `setnp` and
`setp`, then used bare `setb`/`setbe`/`seta`/`setae` for the relational
operators. Only `setb` and `setbe` were wrong: they read CF, which unordered
sets, so `<` and `<=` reported true. The fix masks the carry result with the
parity flag, `setnp %cl` and then `andb`, so both are false on unordered. `seta`
and `setae` read ZF and CF, which unordered sets both of, so `>` and `>=` were
already correct. A float used as a truth value takes
`cc_asm_emit_conditional_jump`, which tests it with `ucomisd` and jumps on `jp`
as well, so a NaN tests true, which is what C requires.

**Blast radius.** Every upper-bound guard written as `if (x <= limit)` accepted
NaN, and every `x < lo` lower-bound guard rejected it. Comparisons that return
a value instead of a branch were affected the same way. Higher-or-equal guards
were not affected, which is the kind of half-correct boundary that hides in
review.

**Evidence.**

```sh
$ ./build/bin/C-Compiler build tests/invariants/nan_comparison.c /tmp/nan && /tmp/nan; echo "exit=$?"
exit=0
```

Before the fix it printed `nan < 1.0: observed 0` and `nan <= 1.0: observed 0`
and exited 2. The case holds six checks, one per relational and equality
operator, so a fix that breaks `>`, `>=`, `==`, or `!=` fails the row too.

## 6. A `_Bool` object holds 0 or 1

**Statement.** Assigning a nonzero value to a `_Bool` stores 1.

**Sites.** `cc_asm_store_place` and `cc_asm_store_integer` wrote the low byte
of `%rax` into a one-byte object with no normalisation. `cc_asm_store_integer`
calls `cc_asm_normalize_bool` now, which tests `%rax` and leaves 1 or 0, and
the cast path in `cc_asm_emit_cast` does the same for `(_Bool)x`.

**Blast radius.** A `_Bool` read back as an integer or added to another value
carried the original magnitude, so any flag used arithmetically was wrong.

**Evidence.**

```sh
$ ./build/bin/C-Compiler build tests/invariants/bool_store_canonicalizes.c /tmp/bsc && /tmp/bsc; echo "exit=$?"
exit=0
```

Before the fix `_Bool flag = 2;` stored the byte 2, and `flag + zero * 10`
returned 2 instead of 1.

## 7. Every type name in the IR names a type the backend knows

**Statement.** A type that codegen writes into the IR (`var x : real`) is a
type the backend can resolve, so the local has the width and floatness sema
gave it. Fixed.

**Sites.** `cc_asm_collect_typedefs` walked only translation-unit
declarations, so a typedef declared inside a function body never registered.
`cc_asm_type_from_identifier` then treated the unknown name as `int` without a
diagnostic, and the IR carried the block-scope name verbatim. Codegen resolves
typedef names at the declaration now: `cc_register_typedefs` binds each name to
its spelled type through `cc_bind_typedef_name`, and
`cc_resolve_typedef_names` expands those names when a declaration is rendered,
so `cc_render_base_type` hands the backend a spelled type. The IR no longer
carries a block-scope typedef name.

**Blast radius.** A function-local `typedef` of a `double` became an `int`: the
initializer was converted and arithmetic ran in integer. A local `typedef char`
became a four-byte object, so a store through it wrote three bytes of a
neighbour. The fallback also turned any name that did not resolve into `int`,
which hid every other failure of this kind.

**Evidence.**

```sh
$ ./build/bin/C-Compiler build tests/invariants/block_scope_typedef.c /tmp/bst && /tmp/bst; echo "exit=$?"
exit=0
```

Before the fix `x == 1.5` and `x + y == 3.5` were both false: the IR kept
`var x : real`, the assembly converted the doubles to int, and `x + y` was the
integer 3. The two checks are separate consequences of the same fallback, the
truncated store and the integer addition, so a fix that landed one and not the
other changed which lines the case printed.

## 8. An array size product does not wrap (holds)

**Statement.** For an object type with at most four dimensions, each at least
1, whose element type has a nonzero size, if `cc_asm_type_size_overflowed`
returns false then `cc_asm_type_size` returns the exact byte count without
wrapping, and if it returns true then the exact byte count does not fit in
`size_t`.

**Sites.** `cc_asm_type_size_overflowed` checks each prefix against
`SIZE_MAX / dim` before multiplying. `cc_asm_type_size` multiplies unchecked but
is only reached with a type that passed the check: `cc_asm_type_from_text`
calls the check on every array type it builds and raises a diagnostic, and
`cc_asm_add_local` compares the resulting size against the frame limit before
using it.

Two preconditions are enforced elsewhere rather than here: `array_dim_count <=
CC_ASM_MAX_ARRAY_DIMS` by construction in `cc_asm_type_from_text`, and each
dimension nonzero there. Without those, `SIZE_MAX / dim` would divide by zero
and the dimension arrays would be overflowed.

**Evidence.** `tests/invariants/cbmc/array_size_exhaustive.c` includes
`x86_type_slice.h`, which `extract_type_slice.sh` cuts out of `x86.c` by
symbol, so the check runs `cc_asm_type_size`, `cc_asm_type_size_overflowed`, and
`cc_asm_scalar_size` themselves rather than copies. The extraction fails if any
of those symbols, or the types they need, is no longer where it is expected, so
an edit above them cannot quietly redefine what the check runs against. It
walks every scalar with a nonzero size and every tuple of four dimensions from 1
to 64, keeps the tuples the overflow check accepts, and compares the 64-bit
result with the exact 128-bit product.

```sh
$ sh tests/invariants/cbmc/extract_type_slice.sh
$ cc -std=c11 -Itests/invariants/cbmc tests/invariants/cbmc/array_size_exhaustive.c -o /tmp/ase
$ /tmp/ase
array size arithmetic agrees with the exact product in 184549376 cases
boundary sweep accepts 582853 cases and rejects 850678 without a false verdict
```

The second sweep draws each dimension from a set that includes 1, powers of two,
and values at and near `SIZE_MAX`, so the overflow check decides both ways. It
checks both directions: an accepted type returns the exact product, and a
rejected one has an exact product that does not fit in `size_t`. The first
sweep never reaches the boundary, because `64^4` is far below `SIZE_MAX`.

**No unbounded proof.** `tests/invariants/cbmc/array_size_bounds.c` is the
CBMC harness for the same property over arbitrary 64-bit dimensions, with the
nondeterministic values declared through `nondet_uint`:

```sh
$ cbmc --function main tests/invariants/cbmc/array_size_bounds.c
```

It type-checks and enters the solver, and then did not produce a verdict within
seven minutes on this machine, so **this proof is unestablished**. Getting one
would need either a tighter encoding of the multiplication chain (the division
inside `cc_asm_type_size_overflowed` is what the solver struggles with, and the
current harness already avoids the loop) or an inductive argument written out by
hand. What the target machine produced is recorded here rather than a verdict.

The exhaustive check covers a bounded domain, not all of `size_t`, so it shows
the arithmetic is sound and complete for the shapes exercised and leaves the
arbitrary-width case to the argument above. The boundary sweep reaches the
values where the check flips, but it is still a finite set of dimensions rather
than every `size_t`. It says nothing about whether the front end can
build a type that breaks the preconditions. The front-end dimension arithmetic
(`cc_collect_declarator_shape` in `codegen.c`) walks digits into a `size_t`
without a check of its own; `tests/array_size_overflow.c` and the check in
`cc_asm_type_from_text` cover the case where it wraps.

## 9. Every live value sits in its stack slot at a call, and the stack is aligned (holds)

**Statement.** At every `call`, no value lives only in a register, and `%rsp` is
a multiple of 16, as the System V ABI requires.

**Sites.** The backend has no register allocator: every local, parameter, and
temporary is a stack slot (`cc_asm_add_local`) and each expression stores its
result before the next one loads an operand (`cc_asm_emit_binary` stores into
`destination`). The one place registers hold live values is the argument staging
loop in `cc_asm_emit_call`, which is where invariant 2 lived.

For alignment, the prologue in `cc_asm_emit_function` pushes `%rbp` once and
subtracts `frame_size`, which is rounded up to a multiple of 16. Entry `%rsp` is
16-aligned before the `call` that reaches the callee pushes the return address,
so after `pushq %rbp` it is 16-aligned again, and the frame subtraction keeps it
there.

**Evidence.** `tests/invariants/stack_alignment.c` is a variadic libc call,
which forces the alignment to be exercised, because the callee spills argument
registers with aligned SSE stores. Its row must agree with clang, so it runs
under `make test`:

```sh
$ ./build/bin/C-Compiler build tests/invariants/stack_alignment.c /tmp/align && /tmp/align; echo "exit=$?"
value=1.500000
exit=0
```

This is evidence, not a proof: it shows alignment holds for one call shape. A
proof would need a model of every path from the prologue to a `call`, which the
code supports by construction since `frame_size` is the only thing that moves
`%rsp` and it is a multiple of 16.

## 10. A pointer to an incomplete type cannot be offset (fixed)

**Statement.** `p + n` needs `sizeof(*p)`, and an incomplete type has no size,
so the expression is invalid and must be diagnosed rather than compiled as byte
arithmetic.

**Sites.** `cc_asm_emit_pointer_offset` asks `cc_asm_type_stride` for the
stride. An incomplete pointee yields 0, and the function raises
`x86-64 backend cannot offset a pointer to an incomplete type` instead of
adding the raw offset. There is no version of this that agrees with clang:
clang rejects the same expression, so this case is evidence in this document
and not a manifest row, because the harness requires clang to build every case
it checks.

**Blast radius.** Before the fix the program compiled and the offset was added
as bytes, so an invalid expression produced a pointer into nothing with no
diagnostic. It is refused now.

**Evidence.**

```sh
$ cat >/tmp/incomplete.c <<'EOF'
struct opaque;

int main(void) {
    struct opaque *p;
    struct opaque *q;
    q = p + 1;
    return q == p;
}
EOF
$ ./build/bin/C-Compiler build /tmp/incomplete.c /tmp/incomplete; echo "exit=$?"
/tmp/incomplete.c:3:1: error: x86-64 backend cannot offset a pointer to an incomplete type
exit=1
```

## 11. A store to a global stays out of the frame (fixed)

**Statement.** A store to a global writes the global object. It does not take a
stack slot, so it cannot extend the frame or write outside it.

**Sites.** `cc_asm_require_symbol` looked only at the local table and gave a
name that was not a local a private slot in the current frame. When the body
assigned to a global, the store and the read both used that slot and the global
was never touched. The function now searches `context->globals` before it
creates a local, and `cc_asm_store_integer` writes through
`cc_asm_symbol_memory`, which addresses a global as `%rip`-relative. The frame
is unchanged by a global store.

**Blast radius.** The value lived in a slot instead of the global. With an
empty frame the slot sat below `%rsp`, so the write went outside the frame and
the next call overwrote it; the program read back whatever the call left
behind. With a nonempty frame the call could still overwrite a slot the
allocator had placed outside the frame's live range.

**Evidence.** `tests/invariants/global_store_frame.c` stores 42, calls a
function that fills eight stack slots, and returns 0 only when the global still
reads 42.

```sh
$ ./build/bin/C-Compiler build tests/invariants/global_store_frame.c /tmp/gsf && /tmp/gsf; echo "exit=$?"
exit=0
```

Before the fix the compiled `main` stored 42 at a slot below `%rsp` and the
call overwrote it, so the program returned 1. clang returns 0, so the row runs
under `make test`.

## 12. A repeated file-scope declaration is one object (fixed)

**Statement.** A declaration of an object at file scope that repeats a name
already declared there, with the same type, names the same object. A
declaration without an initializer is tentative, and `extern int x;` followed by
`int x = 5;` is one definition. Two definitions of one name are an error, and
inside a block every repeat is an error.

**Sites.** Two changes, because the check and the emitter each assumed the name
appears once. `cc_add_symbol_to_current_scope` in `sema.c` reported every
repeat of an object as a redeclaration. It now merges a repeat at file scope
when `cc_type_equal` holds for the type, keeps the defining span, and refuses
only the second definition. `cc_codegen_declaration` in `codegen.c` emitted a
`global` line per declaration, so it now records the names it has declared in
`context.declared_globals` and emits storage for the first declaration only.

**Blast radius.** Only legal programs were affected, and the compiler rejected
them, so no program was miscompiled. Fixing only the semantic check is worse
than the bug: both declarations reach the IR, the backend accepts both, and the
assembler rejects the output with `symbol '_x' is already defined`. The two
changes have to land together, which is why the case exercises both.

**Evidence.** `tests/invariants/tentative_definition.c` declares `int counter;`
twice, defines `int limit = 7;` after `extern int limit;`, and re-declares
`int shared = 3;` as extern. It exits 0 only when all three read back the
written value, and clang exits 0 for the same program, so the row runs under
`make test`.

```sh
$ ./build/bin/C-Compiler build tests/invariants/tentative_definition.c /tmp/tent && /tmp/tent; echo "exit=$?"
exit=0
```

The refusals are pinned in `tests/data/smoke_cases.txt`: a second definition,
a file-scope repeat with a different type, and a repeat inside a block each run
`check` and assert the exit status and the message.

## 13. A condition the preprocessor cannot decide is a diagnostic (fixed)

**Statement.** `#if` and `#elif` evaluate the integer constant expression they
are given, and a condition the evaluator cannot represent is a located
diagnostic. No condition is answered `0` because the evaluator did not
recognise it.

**Sites.** `cc_simple_if_condition` in `preprocessor.c` answered `false` for
every condition it did not recognise. It read a leading `0` as false, a leading
`1` as true, `defined` and a bare identifier, and returned false otherwise.
`#if 2 > 1`, `#if !defined(A)`, `#if -1 < 0`, `#if +1`, and `#if ~0` all dropped
their block silently. It is now a precedence-climbing evaluator over integer
literals (decimal, hex, octal, binary, with suffixes), `defined`, and object-like
macros, covering `! ~ + - * / % << >> < <= > >= == != & ^ | && || ?:`, with
`CC_MAX_IF_DEPTH` nesting for macros. Division by zero, a shift count outside
`[0, 63]`, a function-like macro, a macro that expands to nothing, trailing
tokens, and any other token are diagnosed where they appear. An identifier with
no definition still evaluates to 0, which is what C11 6.10.1p4 says.

**Blast radius.** Every guarded block whose condition needed arithmetic,
comparison, or negation was compiled out. That is a silent change to the
program: the front end never saw the code, so nothing downstream could notice.
It is the class of defect that shows up as a missing feature rather than a wrong
answer.

**Evidence.** `tests/preprocessor_if_smoke.sh` runs 41 checks: 36 conditions
whose kept lines are pinned and also compared with clang's preprocessor, and 5
conditions that must be refused with a located diagnostic. The suite is on the
`make test` line. Against the binary built from the commit before this fix, it
fails 26 of the 41.

```sh
$ sh tests/preprocessor_if_smoke.sh
if-expression tests passed (41 checks)
```

A generator that writes random nests of `#if`/`#ifdef`/`#elif`/`#else` with
`defined`, `!`, arithmetic, and `#undef` compared the preprocessor's output
with `clang -E -P` on 700 programs. The old evaluator diverged on 12 of 400;
the fix diverges on 0 of 700.

## What this work did not cover

- Struct layout: sema computes field offsets and alignment in
  `cc_resolve_record_specifier` that the backend never consumes, because member
  access is rejected in `cc_asm_parse_place`. The offsets are unchecked by any
  test that executes code.
- The preprocessor's `#if` evaluator was audited after this document was
  written; section 13 records what it found and how it is now covered. What it
  still does not do is expand a function-like macro in a condition, which is
  refused rather than evaluated.
- Local depth limits: frame overruns are diagnosed rather than scaled in
  `cc_asm_emit_function`, and the interaction between the per-object check in
  `cc_asm_add_local` and the whole-frame check was not exercised beyond
  `tests/invariants/` and the existing suites.
