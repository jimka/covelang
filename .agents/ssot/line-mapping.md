# Line mapping

`#line` directives map the generated C back to Cove lines, also backwards inside a statement, except in a macro call; known gaps only.

## Known gaps

- Inside a macro call, a call whose callee as the C prints it (a method or a module's function by its C name) is or ends in a name some C file of the program defines as a macro (a C struct's member may) or is a name only the C compiler knows, the mapping moves forwards only, since C leaves a `#line` in a macro's arguments undefined: where the C prints a later line's code first (a method chain over several lines in a macro's argument, whose calls all map to its last line) or takes more lines than written (a struct body), the rest of the call maps late, in the debugger and in the C compiler's errors, with nothing to say so (`gap:method-chain-in-a-macro-argument`).
- That rule is wider than the preprocessor at each call, so some calls that are no macro's invocation keep the late mapping too: a macro of another C file of the program, which the call's translation unit does not see or `guarded` undefines; an object-like macro whose expansion is no function-like macro's name; and a compiler builtin, which resolution binds to nothing, as the names probe records a macro and a builtin as one known answer. The exact rule needs the probe's macro answer kept apart and the macros each call's translation unit sees at its place (`replacing_macro`, `ModuleTypeOracle::function_macro`), about 15 to 25 lines (line-mapping-backwards' follow-up; left by the 2026-12-03 stopping rule).
- A line with no code of its own (a constant argument, a designator with a constant value) takes no breakpoint (`gap:line-of-a-constant-argument`), which slides to the next line with code, possibly after the statement.
- `#` in a macro sees a space at each line break of an argument written over several lines, as C does for the same layout, so a multi-line `assert`'s message changes (`gap:stringized-argument-over-several-lines`).
- Generated code after the last mapped item (mock adapters after the copy prototypes, a module header's declarations after its instance definitions) maps to the Cove line before it.
