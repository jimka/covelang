# Export lines

A file's import lines say what it uses. Its export lines, after the imports, say what it passes on to the files that import it: a module whole, a C header, or names. A module's `import c` headers are its own until an export line passes them on. Rules: [spec 2.2](../spec/2-modules.md#22-visibility).

```cove
// streams.cove
import std::libc::io { FILE, stdout, EOF };

export { FILE, stdout, EOF };

int put(FILE *out, char c) {
    return fputc(c, out) == EOF ? -1 : 0;
}
```
```c
// generated C of a module that imports streams and calls streams::put(stdout, 'x'), abridged:
// its types header still includes stdio.h, through std::libc::io's
#include "streams.types.cove.h"
int streams__put(FILE *out, char c);
    return streams__put(stdout, 'x');
```

**Why.** One `export import` statement had two meanings. A reader could not tell from an import line whether the module used the names it listed or offered them. With export lines, the import section reads as the module's needs and the export lines as its offer. A wrapper module keeps its header's names to itself. So a module that wraps `stdio.h` behind a readable API, as `std::io` does, does not hand every `stdio.h` name to its users. A binding module says in one more line that it passes its header on. An export line names a module by its full path, so the same line means the same module in every file, whatever name its import binds.

**Cost.** None at run time: export lines change which names a module sees, not what the generated C does. Privacy concerns names only. So an importer's generated C still includes the header, and the header's macros and tags apply there. A wrapper may also return a header's type that it does not pass on, and an importer holds such a value with `auto`. A binding module is two lines, its `import c` line and its `export c` line. A module that imports something only to pass it on writes its path twice.

**Not chosen.**

- `export import` in one line: one statement with two meanings. That is the form export lines replace, and it is now an error that gives the lines to write.
- Export lines that import, as Rust's `pub use`: they would be a second source of the module graph and of `link`. It would also be an open question whether the exporting module sees what it exports.
- Exporting by the import's binding, as Haskell's `module N` export: the same line would name a different module in each file that binds `N` to another.
- Renaming on the export line: importers reach a name by its own name, as everywhere else.
- Hiding a private header from importers' generated C: they need its types and macros for the wrapper's types and inline functions.
