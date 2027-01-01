# Formatting and comments

## Formatting

`cove fmt` applies the rules below ([Formatting](../build/commands.md#formatting)), except for three things that stay
the writer's: line breaks inside a statement, the length of a line, and the blank lines between the groups of a body. In
Cove's repository, `make test` checks `lib/` with `tools/style_check.py` against nine of the layout rules below, those
that need no judgment.

- Indent by four spaces per level, never tabs. The first line of each statement or declaration has four spaces for
  each block it is in.
- A continuation line is the second or a later line of one statement or declaration. It lines up with what it
  continues: an opening parenthesis, the first operand, or four spaces more. The rows of a brace list do the same.
- `case` and `default` labels sit at their `switch`'s indentation, and the statements under them one level in. A
  `goto` label sits at the indentation of the statements around it. Each label stands on its own line.
- Preprocessor lines, such as `#pragma clang loop unroll(full)`, start in column 1.
- Lines end in LF; Cove rejects a carriage return ([spec 7.1](../spec/7-1-supported-c.md)). A line has at most 120
  characters.
- A block's `{` ends its line, after one space: `) {`, `else {`. Its `}` starts a line, and `else` follows it:
  `} else {`.
- Every block holds its statements, fields or enumerators on lines of their own, even a single one. A block is the
  body of a function, of `if`, `else`, `for`, `while`, `do` and `switch`, and of a `struct`, `union`, `enum`, `impl` or
  `trait`. Only an empty body, `{}`, stays on one line.
- A brace list is not a block: `(Error){ error::OUT_OF_MEMORY, error::STD }` and `= { 1, 2 }` stay on one line when
  they fit. A compound literal's `{` follows its type's `)` with no space.
- Every body of `if`, `else`, `for`, `while` and `do` has braces, even for one statement.
- One statement per line.
- The `*` of a pointer goes with the name: `char *p`, `const T *at(size_t i) const`.

How the block rule applies:

| Code | Rule |
| --- | --- |
| `size_t len() const { return self._len; }` | three lines: the signature and `{`, then `return self._len;`, then `}` |
| `impl Hash for bool { inline uint64_t hash(uint64_t seed) const { … } }` | five lines; the function has a doc comment only where it differs from the trait's |
| `struct Cap4 { char n[4]; }` | three lines |
| `case _FOLD_512: return fold_512(crc, data, size);` | the label on its line, the statement on the next |
| `(Error){ error::OUT_OF_MEMORY, error::STD }`, `= { 1, 2 }`, `import m { a, b };` | allowed: a brace list, not a block |
| `[[maybe_unused]] size_t align) {}` | allowed: an empty body |

Blank lines separate the steps of a body, and the declarations of a file or a type:

- between the logical groups of a body;
- before and after a statement or declaration that spans several lines, such as an `if` with its block or an
  initializer broken over lines, except before the first of a scope and after the last. This holds in every block and
  at file scope, but not for an import or export line over several lines;
- before every `return`, unless it is the only statement of its scope;
- after a call that changes state and ends a logical step;
- between the last import and the first export line.

Next to a preprocessor line, such as `#endif`, `cove fmt` adds no blank line. In `lib/`, `tools/style_check.py` still
asks for one between a statement over several lines and a preprocessor line below it.

Inside a `case`, its statements up to `break` count as a scope's statements. So a statement over several lines before
`break;` gets a blank line before `break;`.

Before:

```cove
String path = {};
defer path.free();
Error e = path.append(name);
if (e.failed()) {
    return e;
}
return path.append(".txt");
```

After:

```cove
String path = {};
defer path.free();
Error e = path.append(name);

if (e.failed()) {
    return e;
}

return path.append(".txt");
```

## Comments and numbers

- A comment says why; the code says what. Notes for maintainers are `//` comments in the body.
- A comment at the end of a line starts four spaces after the code. The end-of-line comments of consecutive lines line
  up, but not those of the last import or export line with those of the code below it.
- A comment that heads a group of declarations is a `//` comment followed by a blank line, so that it is not the first
  declaration's doc comment.
- Every number other than 0, 1 and 2 has a name, or a comment that says what it is and why it has that value. The
  comment may be on the number's line. It may also head its block or function and cover every number in it.
- Four kinds of number need neither, as the code around them says what they are:
    - an index into an array of fixed length: `lanes[3]`;
    - the width in bytes or bits of a type that the expression reads or shifts, or a multiple of the width a loop
      steps by: `_read64(p + len - 8)`, or `p + 32` in a loop of 16-byte loads;
    - an argument of an attribute that numbers parameters: `gnu::format(printf, 2, 3)`;
    - a constant of a function ported from a source that its doc comment names, with the source's value.
- A public constant is an enumerator, as in `enum : size_t { BUFFER_SIZE = 32, }` written over lines. An enumerator
  gives other modules a constant, while a `constexpr` object stays in its module
  ([spec 2.2](../spec/2-modules.md#22-visibility)). An internal constant is a `static constexpr` object.
- Code ported from another project names its source. The project, the commit and the license notice go at the top of
  the file. Each ported function's doc comment names its source function in a `See:` note: "See: ported from
  fast_float's `parse_eight_digits_unrolled`."
