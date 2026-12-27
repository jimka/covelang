# Examples and Markdown

- **An example** has one of four forms. A reader copies it as it is, imports included. Its own declarations need no
  doc comments.

    | Form | Used for | What it holds |
    | --- | --- | --- |
    | Statements | the default | one paragraph of `import` lines, a blank line, then statements |
    | Program | an example that must declare something, such as a comparison function | imports, declarations and `int main() {`, on a line of its own; its `main` has no `return` |
    | Whole file | a module's or a trait's example | imports, then declarations, with any statements inside a function; no `main` |
    | Test file | an example of `[[test]]` or `[[bench]]`, which stand only there | imports, then declarations and tests |

- **`Example:`** labels an example that runs. **`Example (not run):`** labels one that would end or replace the
  process, wait for something outside the program, or need a network, a terminal or a privilege. It is
  compiled only.
- An example names what it documents, and states each result with `assert`. A release build drops an `assert`, so make
  the call in a statement of its own and test its result. Aim for at most 12 lines after the imports.
- An example holds wherever the library runs: in a container as well as on a desktop, on any processor. It asserts what
  the doc comment or a standard promises, never one machine's value. It asserts no error text, no refused permission and
  no file that a minimal container lacks. It removes the files it makes.
- An example is safe to copy into a directory that holds the reader's own files. It never empties, overwrites or removes
  a file or directory that it did not make. It takes a new name from `mkstemp`, `mkdtemp` or `fs::make_temp_file`, or
  makes the name with a call that refuses one already there, as `mkdir`, `O_EXCL`, `fopen`'s `"wx"` and
  `io::WRITE_NEW` do.
- An `assert` is no guard where going on would do harm, as a release build drops it. Test such a result with an `if`:
  that of `mkdir` before the directory's files are removed, and that of `fork` before `kill`, to which -1 means every
  process.
- A comment in an example says one of three things, and nothing else:
    - what an `assert` of the example tests;
    - what the doc comment, the spec, C23, POSIX or the Linux manual page of its `See:` promises;
    - what a value or a piece of the example's own code stands for in its situation, as
      `// a slope of 10 at 30 degrees` or `// other work goes here, while the child runs`.
- Functions that are nearly alike each show what sets them apart: for `List::remove`, that the order is kept, and for
  `List::swap_remove`, that the last element fills the gap.
- Doc comments are Markdown. Put code in backticks: names, types, expressions and literals. Always do so when the code
  holds `<`, `>` or `*`, which Markdown would otherwise read as markup.
- Any other declaration's doc comment, such as a field's, an enumerator's or a constant's, is prose: what it is, then
  its contract.
- A public declaration's doc comment names no internal name, one that is `static` or starts with `_`. Describe the
  step in words instead: "grows through an out-of-line path". The reader of a public page cannot look the name up.
- Cite the spec by section number: "spec 7.5".
- Write the prose by the six rules of [WRITING.md](https://github.com/jimka/covelang/blob/main/WRITING.md).
