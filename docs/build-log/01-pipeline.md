# The pipeline, from one file to an executable

`./build/bin/C-Compiler build examples/asm_hello.c hello` runs six stages and then hands the last one to the system linker. Each stage is a file, and each one has a subcommand, so you can stop after any of them and read what came out.

1. `preprocessor.c` reads the source and its includes, expands macros, and returns one text buffer.
2. `lexer.c` turns that buffer into `CCToken` values from `include/ccompiler/token.h`. A token is a kind and a span, not a string.
3. `parser.c` builds the AST, with `parser_ast.c` holding the node helpers.
4. `sema.c` resolves names and types. `sema_const.c` folds constant expressions.
5. `codegen.c` writes textual IR, one instruction per line, with type names such as `int[4][5]`.
6. `x86.c` reads that IR text and writes AT&T assembly. `build.c` writes the assembly to a temporary file and runs `cc` on it.

The line counts follow the same order: 866 for the lexer, 1,645 for the preprocessor, 1,820 for the parser, 2,630 for the checker, 1,597 for IR codegen, and 3,730 for the x86-64 backend. The tree is about 14,800 lines including headers.

## The decision

The boundary between codegen and the backend is text. `main.c` passes `codegen_result.text` to `cc_x86_translation_unit`, so `x86.c` parses the IR back instead of consuming a struct. Commit `8b1ab47` added the backend this way, 3,374 lines in one file.

That buys a readable artifact. `codegen` on a file is a listing you can diff, and `tests/golden_smoke.sh` compares it against checked-in files. An intentional lowering change is a readable diff. The cost is that type information crosses the boundary as printed text, and the backend has to recover it.

## The bug

Commit `9a01789` is that cost coming due. Three places in the backend lost a declared type:

- a function definition never published its signature, so a caller truncated the return value to 32 bits;
- a literal store overwrote the destination's declared type, which turned unsigned arithmetic signed;
- an operand's literal type was read after its buffer had been freed.

Each produced assembly that assembled cleanly and computed the wrong value. The fix kept the type beside the value until the store, and published the signature where callers look for it.

The backend still has no register allocator. Every value gets a stack slot, which is why a definition with more than six integer parameters is refused instead of quietly truncated. The next post is about the type change that made arrays fit that model.
