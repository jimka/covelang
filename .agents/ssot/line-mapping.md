# Line mapping

`#line` directives map the generated C back to Cove lines, forwards only; known gaps only.

## Known gaps

- A statement over several lines maps line by line, forwards only: where the C prints a later line's code first (a method chain over several lines, whose calls C prints outermost first, so all of them map to its last line; a destructuring assignment's targets, printed after its call) or takes more lines than written (a struct body inside an expression), the rest maps late until the next statement.
- A line with no code of its own (a constant argument, a designator with a constant value, and with gcc an argument whose load it counts to the call's `(`) takes no breakpoint, which slides to the next line with code, possibly after the statement.
- `#` in a macro sees a space at each line break of an argument written over several lines, as C does for the same layout, so a multi-line `assert`'s message changes.
- A struct, union or enum body written on fewer lines than its members drifts forwards.
- Generated code after the last mapped item (mock adapters after the copy prototypes, a module header's declarations after its instance definitions) maps to the Cove line before it.
