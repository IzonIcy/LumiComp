# LumiComp build log

Five posts about how this compiler works, each tied to commits in this
history. They are written for someone who wants to read a compiler in C and
would rather see a real trade and a real bug than a tour of the feature list.

1. [The pipeline](01-pipeline.md): six files carry a source file to x86-64
   assembly, and the boundary between codegen and the backend is printed text.
   Three lost types in that text produced wrong assembly until `9a01789`.
2. [Arrays](02-arrays.md): keeping dimensions on the type fixed a crash at
   address zero, and made the size product worth checking before the type is
   accepted. The proof at the overflow boundary is bounded, not complete.
3. [The evaluator and the lexer](03-if-and-lexer-speed.md): an eight-line
   lexer change and an `-O2` flag cut the compiler's running time, and a real
   `#if` evaluator replaced one that answered false to every condition it did
   not understand.
4. [Diagnostics and checks](04-diagnostics-and-checks.md): a diagnostic is a
   span, not a string, and every rule the repository states in prose now has a
   table, a test, or a generated page behind it.
5. [What the subset refuses](05-what-the-subset-refuses.md): the 16 programs
   in `tests/surface/`, the three diagnostics no program can reach, and why a
   located refusal is better than a guessed binary.

Read them in order if you want the pipeline, or jump to the part you are
writing yourself.
