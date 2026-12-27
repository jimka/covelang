# Libraries and documents

## Libraries shipped with Cove

This section is for contributors to `std`, and to the `ext` libraries that
[ROADMAP.md](https://github.com/jimka/covelang/blob/main/ROADMAP.md#principles) plans.

- Every std module follows [the rules for every module](../std/README.md#rules-for-every-module), and so will every
  `ext` module: zero cost, errors, walks, accessors, paths, internal names and SIMD.
- The roadmap's principles apply to both: performance first, build or bind, a facade with readable names over every
  binding, C libraries only, allocation from the caller, and one error convention. A binding's raw C names stay
  reachable through a module that only imports the header, as `std::libc::io` does for `stdio.h`.
- A new module starts from the fastest known strategy. It is measured against the common C, C++, Rust and Zig
  implementations ([How std compares](../performance.md)).
- Each module is a file under `lib/<root>/`, where the root is `std` or `ext`. Code for one architecture is a small
  leaf module with target files and a `portable` submodule.
- Every source file starts with the license header that `LICENSE` goes with.
- Every declaration has a doc comment, as [Doc comments](doc-comments.md) says, except a function of a trait impl that
  adds nothing to its trait's.
- Every module has a module doc comment, every trait a doc comment with an `Example:`, and every struct, union and
  enum a structured doc comment.
- Every function's doc comment has the sectioned layout, with its `Cost:` section: public or internal, method, static
  function or trait function alike.
- Every public function, struct, union, enum and variable has an `Example:`, and so has each doc statement of a C
  function, function-like macro, struct or union. A function of a trait impl and a typedef may have
  one, and [C names](c-names.md) says which other doc statements do. A `static` or `_` name, a field and an enumerator
  need none, nor does a target file.
- When the compiler or a C library stands in the way, fix it there or record the limit as a known gap. Do not work
  around it inside the library.

In Cove's repository, `make test` checks the layout of every function, type, trait and module doc comment in `lib/`,
from the compiler's index. It checks each example with `cove fmt --check`, compiles it as a module of a project, and
runs it under AddressSanitizer and UBSan, in an empty directory that it must leave empty. A module's or a trait's
example and one labelled `Example (not run):` are compiled only. The examples that hover shows for keywords,
attributes and builtins (`src/lex/words.h`) have the same forms and get the same checks. Where node is installed, it
also checks that every declaration of `lib/std` but a function of a trait impl has a doc comment. The API
reference's generator accepts the sections' items and fenced `Example:` blocks. It stops at any fault of the layouts,
at the comment of a doc statement that has a paragraph for some of its names and none for others, and at a doc comment that holds a heading, a list item outside a `Parameters:` or `Returns:` section, a fence with no
language or one that does not close, or a `<`, `>` or `*` outside a code span and a fence. It also names each code
span of a public doc comment that names an internal declaration of std, a `static` one or a `_` name.

The check finds a missing example, one in the wrong place or form, and one that never names what it documents. It
cannot tell:

- whether an example shows the usual way to use the name;
- whether a typedef of Cove, an `errno` code or a C typedef of a number type, as `sig_atomic_t`, should have an example
  and has none;
- whether the example needs each of its imports;
- a leak of a block that the program can still reach, or of a `String` short enough to need no block;
- whether a comment in an example is true. The author and the reviewer read each one against the
  [three things it may say](examples-and-markdown.md).

`make test` builds the examples of the C names that only `-D_GNU_SOURCE` declares with that flag, apart from the
others. `NO_EXAMPLE` in `tools/docs/gen_api.py` lists the names that can or should have no example, each with the reason.

`python3 tools/docs/gen_api.py --doc-format build/release/cove [MODULE ...]` checks the doc-comment layouts of a few
modules alone: a module's functions, its module doc comment, its traits, structs, unions, enums and variables, their
examples, and the internal names of its public doc comments. It says where it
cannot tell a function's parameters or results. Every std module follows the layouts. The check reads the target files
of the host's architecture, and knows only the internal names of those, so `make test` on x86-64 and on AArch64
together check every target file.

## Documents

- Write the prose of pages and doc comments by the six rules of
  [WRITING.md](https://github.com/jimka/covelang/blob/main/WRITING.md).
- Every code fence names its language.
- Examples follow this guide, the doc-comment layout and the block rule included.
- A whole-file example starts with a `// <path>.cove` line and compiles without warnings. In Cove's own documents,
  `make test` compiles it.
- A module's page leads with a working example, then its names.
- A page about a public API names no internal name, as for [doc comments](examples-and-markdown.md).
- A new page gets a line in its index page and an entry in the site's navigation.
