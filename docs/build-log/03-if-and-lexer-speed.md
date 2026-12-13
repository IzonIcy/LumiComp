# A real #if, and a lexer that skips what cannot match

Two commits from the same week, both about not doing work on a guess.

## The lexer

Commit `72589ab` is titled "make the compiler twice as fast", and it is eight lines. The Makefile had no optimisation flag, so `CFLAGS` gains `-O2`. In `lexer.c`, `cc_lookup_keyword` and `cc_match_punctuator` now compare the first byte before they call `memcmp`. The keyword table has 44 entries and the punctuator table has 54, and most candidates cannot match at the current byte. One comparison removes them before the longer one runs.

Neither change alters what the lexer accepts. The fast path is a filter, and the existing suites keep the token stream fixed.

## The preprocessor

Commit `7c0313b` fixed a worse kind of skipping. `cc_simple_if_condition` in `preprocessor.c` used to answer false for every condition it did not recognise. It read a leading 0 as false, a leading 1 as true, `defined`, or a bare identifier, and returned false otherwise. So all of these dropped their block without a word:

```c
#if 2 > 1
#if !defined(A)
#if -1 < 0
#if +1
#if ~0
```

The guarded code never reached the front end, so nothing later could report it. A program that used to build failed with "use of undeclared identifier" for a function the preprocessor had deleted.

The replacement is a precedence-climbing evaluator over integer literals, `defined`, and object-like macros. It covers unary, arithmetic, shift, relational, equality, bitwise, logical, and conditional operators, and it follows C11 6.10.1p4 where an undefined identifier evaluates to 0. A condition it cannot decide is a located diagnostic instead of a false branch. That covers division by zero, a shift count outside [0, 63], a function-like macro, a macro that expands to nothing, and trailing tokens.

`tests/preprocessor_if_smoke.sh` pins 36 conditions that must keep their block and 5 that must be refused, and compares the kept cases with `clang -E -P`. Run against the binary from the previous commit, it fails 26 of its 41 checks. A generator that compares random `#if` nests with clang diverged on 12 of 400 programs before the change and 0 of 700 after.

The two commits share a rule. Skip work when the input proves it cannot matter. Do not skip a block when the condition is merely inconvenient.
