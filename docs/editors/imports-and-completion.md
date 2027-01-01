# Unused imports and completion

## Unused imports

A C name that the module's C file does not make visible, or does not declare, has a warning that names the module that exposes it, as `'low_value' is not visible here; module 'low' exposes it: import it`, or the lines to write for a name of another module's own header that the module does not pass on. Ctrl+. on it offers `Import 'low'` ([Quick fixes](checking-and-navigation.md#quick-fixes)).

The imports a file does not use show faded: an import nothing in the file uses, else each entry of its list that is never used, and its `{ * }` when no name it brings is used. Hovering one shows why, such as `'math' is imported but never used`. They are hints, so the Problems view does not list them. Ctrl+. on one offers its fix, `Remove unused import 'math'`, `Remove 'two' from the import` or `Remove '{ * }'`, and Organize Imports (Shift+Alt+O, or Organize imports under Source Action…) removes every one in the file and sorts the others.

| Before | After the quick fix |
|---|---|
| `import std::libc::math;` on its own line | the line is gone |
| `import util { one, two };` | `import util { one };` |
| `import text { * };` | `import text;` |
| `import shapes {` / `    Area, // the area` / `    Point` / `};`, `Area` unused | `import shapes {` / `    Point` / `};` |
| `// for tables` / `import map;` | both lines are gone |

Removing a whole import also removes the comments that are about it: the `//` lines directly above it, a `/* … */` before it on its line, and a comment after its `;` with no code after it. These stay:

- a `/* … */` comment on lines of its own, and a `//` comment with a blank line below it, which head a group of imports;
- every comment above the file's first import, which may be about the file. If the first import goes and the next one has a `//` comment above it, that comment then stands above the first import, and Organize Imports keeps it at the top;
- the comments of an import that only loses its list or a name of it.

They come from the index of the last check, which finds them as [`warn_unused_imports`](../build/projects.md#coveproject) does, whatever `cove.project` says: only imports of modules, not `import c`, an import an export line names counting as used, in the files under `source/`, test files included. An import that brings in a trait impl for a built-in, pointer or C struct type from outside the trait's module shows no unused import, since a bound may need it, nor, in a file with an `import c` line, one that brings in a C header, which that file's header may rely on ([`warn_unused_imports`](../build/projects.md#coveproject) says more). A name used only in your macros or in an attribute's arguments counts by its spelling. An import that another import makes redundant, giving the same names, is not shown.

While the program has an error, no import is judged, and no hints show, in any of its files: the status bar says `Unused imports paused: 2 errors`, and clicking it opens the Problems view. While the extension keeps an earlier index, as after a syntax error it does not go past, the item that says so shows instead ([navigation](checking-and-navigation.md#navigation-hover-and-colours)). Once a check finds no error, the hints come back and the item goes. A line you changed since the last check loses its hints until the next check ends. A quick fix does not sort the other imports or remove a blank line it leaves. The index gives the exact range that each fix removes ([the editor index](../build/editor-index.md#the-editor-index)), so a name that is not ASCII, a second import on a line and a comment inside a list, which goes with the entry it follows, are removed as written. With `warn_unused_imports = true` in `cove.project`, each finding also shows as the check's warning, in the Problems view.

## Sort Imports

Two commands put a file's imports in order: `std`'s modules, `ext`'s, the others, the `import c` lines as you wrote them, and the export lines, each part with a blank line above it. The names inside `{ }` are sorted too. [Sorting imports](../build/commands.md#sorting-imports) gives the order and says where comments go.

| Command | How to run it | Does |
|---|---|---|
| Organize Imports | Shift+Alt+O, or Source Action… | removes the unused imports and sorts the others |
| Sort Imports | Cove: Sort Imports in the command palette, or Source Action… | sorts, and removes nothing |

Both work on the text in the editor, saved or not, and make one edit, so one undo takes it back. Format Document never sorts.

While the program has an error, Cove cannot tell which imports are unused, so Organize Imports only sorts. An import whose module is not found stops both, as Cove cannot read the file's imports then: nothing changes, and VS Code shows cove's first error. Neither runs in a workspace that is not trusted.

To sort on save, list one of them in `settings.json`. `editor.formatOnSave` works beside it:

```json
"[cove]": {
    "editor.codeActionsOnSave": { "source.sortImports": "explicit" },
    "editor.formatOnSave": true
}
```

`source.organizeImports` in its place also removes the unused imports, and listing both does nothing more.

## Completion

After `.`, `->` or `?.`, the extension offers the fields and methods of the value before it, through pointers at any depth and through composed structs; a field shows its type and a method its declaration. The check gives the value's type at the operator, so any expression works: a cast, `(p).`, a call of a method, a function pointer or a function-like macro whose type libclang gives, a subscript, a type parameter `T` with its bounds' methods, and a generic struct's method with its instance's types, as in `v.at(0).`. A generic impl's methods, and its static functions after `T::`, are offered only for an instance whose type arguments satisfy the impl's bounds, a type parameter by its own bounds, as the call would be checked ([spec 8.7](../spec/8-generics.md#87-bounds)). Of the methods or static functions of one name, it offers the one the call reaches in the file, an inherent one in its scope before a trait's ([spec 3.4](../spec/3-impl-blocks-and-traits.md#34-calls)), and none when that call would report the impl's bounds; where the call is ambiguous, between two traits' functions, members of composed structs at one depth or two bounds' functions, one item says so and names them: by the paths through the composed fields where they differ, as `bd.value, bi.value`, else by their impls or bounds, as `Point::Area, Point::Size`, in the index's order rather than that of cove's error. After `.` at the start of a call's argument, it offers the parameters a named argument can name there ([spec 7.16](../spec/7-16-named-arguments.md)): those after the arguments before it, up to the first without a default, which it cannot leave out, and before the next named one, in their order, each with its type and, in its details, its documentation, also after a name that is an error; a call through a pointer or of a C function gets none, as it takes no names. After `struct `, `union ` or `enum `, it offers the tags of that keyword the file can name, its own, its imports' and the C tags its C file makes visible. After `m::`, it offers every name `m::name` reaches: m's declarations, what it passes on with its export lines, and the C names and macros it passes on, statics too in a test file; after `T::`, where `T` names a type, not a module, the static functions `T::f` reaches there: for an instance, as `Box<long>::`, a typedef of one or `Self::` in an impl on one, its own and those of its generic's impls that its own do not hide. All come from the index ([the editor index](../build/editor-index.md#the-editor-index)). In the lines the build skips, nothing is offered.

After `import `, the extension offers the next segment of every module the file can import, as module search finds them ([finding modules](../build/projects.md#finding-modules)): a module comes as named, with its file beside it, and a folder of modules comes with `::`, the list opening again for it, so `import std::` offers `io`, `libc` twice (the module and the folder of `std::libc::…`), `posix` and the others. The file's own module and the modules its other import statements name are not offered, nor the test files of a project's source root, except in a test file, which may import one as a helper ([spec 7.8](../spec/7-8-tests.md)). The list is that of the last index: while the import you are typing names no module yet, the check stops at it and the status bar shows `Cove: earlier index`, so a module file added since that index is missing until the import is complete. Inside an import's `{ }`, it offers the names the list can name: what `m::name` reaches for the module, its C names and macros among them, but not a name with `__`, a static outside a test file or a name the list holds already, and `*` while the list is empty. Each is inserted bare. For a module the build does not load yet, the first Ctrl+Space in its list runs one more check of your text with that list taken out, of each build of the project in turn until one loads your file, so it takes a moment. When Cove cannot tell a list's names, the list holds one item, `Cove cannot list the names of '<module>'`, with why beside it, and choosing it inserts nothing. The reason is the error that stopped that extra check, as cove names it, as `main.cove:3: expected an expression, found ';'` for an error elsewhere in your text, or `cannot find module` for a module that module search does not find; or that no build loads the file, that the check of your file does not load the module (as for a list inside a comment), that cove cannot start, that `cove.checkOnSave` is off, or that the workspace is not trusted. The headers of `import c` are not completed. After `export `, it offers the next segment of the module paths of the file's own import statements, and inside `export { }` the module names the file binds, inserted with `::`, the names its import lists bind by their own names, and the C names of its own headers that it does not pass on yet, without the entries the line lists; after `m::` there, what `m::name` reaches, each inserted bare ([spec 2.2](../spec/2-modules.md#22-visibility)). The header of `export c` is not completed.

Completion waits for the check of the text you typed, as the other features do. Where that check gives no type at the operator, as when the line does not parse or the operand's type is not known, nothing is offered, and the check's diagnostic there says why. Methods and static functions are offered only when the file can call them: their impl is in the file's own module, in a module it imports, or in one that an imported module passes on with an export line ([spec 3.5](../spec/3-impl-blocks-and-traits.md#35-impls-across-modules)); this holds for promoted methods too, while a bound's methods are always offered. Names that start with `_`, private by convention, are offered only in the file that declares them, as members and after `m::`; a C name after `m::` is offered as cove resolves it, so `__foo` appears when an `import c` lists it.

Anywhere else, as you type a name or press Ctrl+Space, the extension offers the names you can use there, as cove would resolve them: the locals and parameters of the blocks around the cursor that are declared above it, the innermost first, a generic struct's or impl's type parameters inside it, but not the parameters of a function pointer, with `self` and `Self` in a method; the file's own declarations; the names its imports bind, listed, renamed with `as` or brought by `*`, but not a name two `*` imports give, which is an error to use ([spec 2.5](../spec/2-modules.md#25-qualified-names)); the C names and macros it sees ([spec 2.2](../spec/2-modules.md#22-visibility)), also those that an imported module declares in Cove too; the module names it can put before `::`; and the keywords, `export` at file scope among them. A local shows its type, any other name its declaration. Names that start with `_` are offered only in the file that declares them. Directly after `:` and inside a number it offers nothing.

### Names that are not imported

Where the names in scope are offered, the extension also offers those that the file does not import, from every module it could import. Each shows its module beside the name, and a name that several modules declare is offered once for each. The C library's names come from the topics of `std::libc`, as `fprintf` from `std::libc::io`, not from `std::libc` itself. Choosing one adds its import in the same edit:

| The file has | Choosing `printf` of `std::io` writes | and changes the import to |
|---|---|---|
| no import of `std::io` | `printf()` | `import std::io { printf };`, added |
| `import std::io { File };` | `printf()` | `import std::io { File, printf };` |
| `import std::io;` | `io::printf()` | the same |

The first letter or two bring the names that start with them, and from the third letter on, every name that contains the text is offered, whatever its case. After `print`, the list starts with `printf`, followed by names such as `fprintf` and `snprintf`. VS Code puts the best matches first, and among equally good ones the names in scope come first, then the shorter names.

VS Code hides a match inside a word by default, as `fprintf` is for `print`. The extension turns that off in Cove files (`editor.suggest.matchOnWordStartOnly`), which also applies to the names in scope and to members; set it to `true` in your own settings for `[cove]` to hide them again.

The extension waits half a second at most for these names. The first time after an update of cove, reading all modules takes a few seconds, and the list lacks them until then. The names of a module that Cove cannot read are missing too; [`cove check --names`](../build/editor-index.md#names) lists such modules with the reasons. As with the other checks, none are offered in a workspace that is not trusted or with `cove.checkOnSave` off.

### Details, order and what is inserted

When VS Code shows an item's details (Ctrl+Space again, or the arrow beside the item), they hold a number type's size and limits, as hover shows them, and its declaration's doc comment, found as hover finds it, with the lists hover adds after it, or a parameter's or type parameter's item from its declaration's doc comment, for a member, a name after `m::`, and a local, declaration, imported name or C name in scope, and a module's doc comment for a module name, after `import` too; a keyword, `self` and `Self` show their explanation, as hover does.

The closest names come first. Ctrl+Space lists the innermost block's locals, then each enclosing block's, the function's parameters among its outermost block's, then the file's own names, the imported ones, the C names, the module names and the keywords. After `m::` come the module's own names, then those it passes on, the nearest module first, then its C names, and after `p.` the members of p's own type before those promoted through `compose`, shallowest first. Within each of these, functions and methods come first, then the other names, each alphabetical. Once you have typed part of a name, VS Code puts the best matches first and keeps this order among equally good ones. The extension turns VS Code's word suggestions off in Cove files (`editor.wordBasedSuggestions`), so a position where nothing fits shows no suggestions rather than every word in your files; set it in your own settings for `[cove]` to have them back.

Choosing an item inserts more than its name where the next thing is certain. A module name comes with `::`, and the list opens again for that module. A function or method comes with its brackets, the cursor inside when it takes arguments and after them when it takes none (a method's `self` does not count). Where it goes inside, the [parameter hints](#parameter-hints) open, except for a generic function, whose type parameters come first. A type, a typedef, a type parameter or a type keyword such as `int` comes with a space after it. A generic struct comes with `<>` holding one stop per type parameter, each showing the parameter's name selected, so you type over it: `Pair<K, V>` with `K` selected, then Tab to `V`, then Tab to after `> `. A generic function works the same way, and after its last type parameter Tab moves into its brackets. `return` comes with a space, unless the function you are in returns `void`, also through a typedef such as `typedef void Nothing;`. Another keyword that is always followed by more, such as `struct`, `if` or `typedef`, comes with a space after it, while one that may stand alone, such as `break` or `true`, comes bare. Variables and fields come as named. The space after a type, a keyword or a generic's `>` goes in only when nothing follows the name on the line, so `int` chosen inside `Stack<…>`, in a cast before its `)` or before a space already there comes without one. No character accepts an item as you type it, so `.` or `(` after a name you typed never picks a suggestion you did not choose.

The names in scope follow the text as you type it.

## Parameter hints

While you type a call, a popup shows the signature of the called function with the current parameter highlighted. Below it stands what the function's doc comment says about that parameter:

```text
int apply(int factor, int offset = 0)
          ^^^^^^^^^^
`factor`: how much to scale by
```

The popup opens when you type `(` or `,`, when you choose a function in completion, and with "Trigger Parameter Hints" (Ctrl+Shift+Space). It follows the cursor from argument to argument and closes after the call's `)`. The highlight goes by the argument, not by counting commas: `.offset = ` highlights `offset`, and each argument of `...args` highlights `...args`. An argument that gives no parameter, as one too many, highlights nothing.

| Callee | Signature | Text |
|---|---|---|
| a function or method that Cove declares, std's too | as declared | the parameter's, as hover shows it |
| a generic function, or a method of a type parameter's bound | as declared, with its type parameters | the same |
| a C function that std documents | its declaration, with the names of its doc comment, as `void *memcpy(void *restrict dest, const void *restrict src, size_t n)` | the parameter's, found by its position, as C headers use names of their own |
| any other C function, or a function pointer | from its type, as `int own(int, char *)` | none |

The popup waits for a check of the text as it is. After `(` and `,` that check starts at once, and after another key once you pause. VS Code's setting `editor.parameterHints.enabled` turns the popup off; "Trigger Parameter Hints" still opens it.
