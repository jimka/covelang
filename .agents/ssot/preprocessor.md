# Preprocessor

Preprocessor lines pass through uninterpreted; a file's file-scope lines move to the top of its `.c`.

## Plan choices

Not the user's; open to change (module-c-visibility, 2026-11-30).

- A file's preprocessor lines at file scope move, in source order, to the top of its `.c`, after its includes and the instances it spells and before its static declarations: each `#define`, `#undef`, `#include`, `#error` and `#warning` outside a conditional, and each conditional block of preprocessor lines only. They stop at the first conditional block that holds Cove code, and at the first line inside a function, struct, impl or trait body, which the plan did not list: moving a line past it would change what that line sees, so every preprocessor line keeps its order. `#pragma` and `#line` stay in place without stopping them.
- A name of a file's own line is an error where Cove prints C that the module's importers read (a type definition, an exported declaration, an impl's signature, an exported `inline` or generic body; a trait's declarations print no C), and in a `static` declaration's type when its line stays in place, rather than a C error in a generated header.
- Each macro of a file has one meaning in its `.c`: a `#define` or `#undef` that moves to the top, of a name an earlier moved `#define` defines, on a line the preprocessor does not skip, is an error. One that stays in place keeps C's order, so it is allowed; the plan made every such line an error. A moved `#undef` of a header's macro is allowed and undefines it in the whole `.c`, also above its line.
- A local, a parameter or a member name spelled like a macro of the file's own `#define` is an error where that macro replaces it: anywhere for a moved `#define`, after its line for one in place; for a function-like macro, only a call of such a name that prints as written (a method prints mangled).

## Known gaps

- Preprocessor lines are passed through to the module's `.c` and read by libclang with the module's C file, but the frontend does not apply them to Cove code: Cove declarations inside lines an `#if` skips still count, as do the diagnostics of their bodies, such as must-use; the names on skipped lines are asked of the C compiler at their place, which skips them too, and the calls there are not checked (spec 2.4, until unseen-c-types).
