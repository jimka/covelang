# Checking and navigation

## Errors and warnings as you type

When you stop typing in a `.cove` file for 300 ms, and when you save one, the extension runs [`cove check`](../build/commands.md#checking) on the text in the editor, every unsaved `.cove` file included, and shows what it reports in the editor and in the Problems view. Which check runs depends on the file:

| Edited file | Runs, in |
|---|---|
| a file under `source/` of a project | `cove check --index`, in the project directory |
| a test file, `source/…/name_test.cove` | `cove check --tests --index`, in the project directory |
| a file under `source/` of a library, a project without `source/main.cove` | `cove check --tests --index`, in the project directory |
| any other `.cove` file | `cove check --index name.cove`, in the file's directory |

The extension adds `--index`, whose index it keeps for navigation (see below), and `--unsaved`, with the text of each unsaved file, `.cove` files and C headers among them, on stdin, and of each open `.cove` file you have not saved yet. A check that is still running when the next one of the same project starts is stopped.

Each check replaces what the last check of the same build reported: a project's program and its test build each keep their own diagnostics, and a file both builds hold shows both builds', each diagnostic once, so checking one does not clear the other's. A project with both checks both: when you open one of its files, the build that does not have an index yet, and after an edit, the other build too when it holds the edited file, one check after the other. Editing `main.cove` or a test file, which only one build holds, runs one check. Editing a C header, after the same pause, or saving it, checks each build whose last check read it, as its index's `header` lines say, whatever the header's name ends in, as `cfg.inc`. Cove reads the header's unsaved text, and a module or test file you have not saved yet is found; the C compiler, which Cove asks which lines an `#if` keeps and about names no header that Cove reads declares, reads only the saved header, which a warning at the header's first line says where those answers are taken ([checking](../build/commands.md#checking)). Closing a `.cove` file without saving it checks its builds again, from the saved file. A check that cannot run shows a message instead, once: later checks that fail the same way stay quiet. When `cove` rejects the command line, as one older than the extension does, the message says so and asks you to point `cove.path` at a `cove` built from the same checkout. So a library with neither `source/main.cove` nor a test file, where cove has nothing to check, shows cove's message at the first check and no diagnostics until it has one of them.

Checks run only in a workspace you trust, since `cove check` runs pkg-config and passes your project's C flags to libclang.

## Quick fixes

Where Cove knows the correction of an error or warning, Ctrl+. on it offers the correction as a quick fix, as the lightbulb and the Problems view do. `cove check` computes each fix with the diagnostic ([Fixes](../build/editor-index.md#fixes)), so it changes exactly what the message is about. These diagnostics have one:

| Diagnostic | Quick fix | What it writes |
|---|---|---|
| `unknown module 'io' in 'io::printf'` | `Import 'std::io'`, one for each module whose path ends as the written one does, none of them preferred | the import, and the module's name in place of a longer path, as `string::Str` for `std::string::Str` |
| the same, when the file imports the module already | `Write 'sio::'` | the name the file's import gives the module |
| `'open_file' is not declared`, `'Str' is not a declared type`, `unknown trait 'Add'` or `unknown module 'String' in 'String::from'`, when a module the file does not import declares the name | `Import 'open_file' from 'std::io'`, one for each such module | the import with the name in its list |
| the same, when a module the file imports declares it | `Add 'Str' to the import of 'std::string'` and `Write 'string::Str'`, for each such import | the entry in the import's list; the module's name before the use |
| `'[a:b]' needs 'import std::slice;'`, and the same for `[]`; the module of the type otherwise: `std::string` for a `Str`, `std::list` for a list, `std::deque` for a `Deque`, and for `[a:b]` on a container the module of its impl, then `std::slice` | `Import 'std::slice'`, `Import 'std::string'`, `Import 'std::list'` or `Import 'std::deque'`, or the module that the error names | the import |
| an error that `p[i]` causes with `p` a pointer to one of std's lists or deques, or `p[a:b]` with `p` a pointer to a container that gives a slice, where the element or the part was meant, as in `int x = p[0];` | `Write '(*p)[0]'`, where that solves the error | the `(*` and `)` around `p` |
| a method or static function `is defined in an impl in module 'm', which this file does not import`, or the same for a function of a trait | `Import 'm'`, one for each such module | the import |
| an unknown name with the note `did you mean 'count'?` | `Change to 'count'`, one for each name the note gives | that name in place of the misspelled one |
| a C name or tag that is not visible and that module `m` exposes | `Import 'm'`; before it, when a module the file imports declares a function of its own by that name, as `std::io` does for `printf`, `Add 'printf' to the import of 'std::io'` and `Write 'io::printf'` | the import; the entry in the import's list; the module's name before the use |
| an item of a brace list `needs braces of its own` | `Add the braces` | each brace, leaving comments and line breaks as they are |
| `result of 'f()' is unused` | `Cast to (void)`, when the call is the whole statement | `(void)` before the statement |
| `Cove does not check calls of 'warn' against 'format'` | `Write [[gnu::format(printf, 1, 2)]] before 'warn'` | the attribute, at the start of the function's declaration, or of the trait's for a function of its impl |
| `'find' has no doc comment` ([`warn_missing_docs`](../build/projects.md#coveproject)) | `Add a doc comment`, when every parameter has a name | the [layout of the comment](refactoring.md#adding-a-doc-comment), without its texts |
| `impl of trait 'Area' for 'P' is missing 'area'` | `Add the missing functions of 'Area'` | every missing function as the trait declares it, with the names and imports this file needs and `__builtin_trap();` as its body, which stops the program if it is called before you write it |
| `'struct P' does not satisfy the bound 'Show'` or `does not implement trait 'Show'`, when no impl exists | `Implement 'Show' for 'P'` | an impl with every function of the trait, written the same way |
| `'helper' is not declared` or `has no member named 'grow'`, at a call | `Create the function 'helper'` or `Create the method 'grow'`, the last fix of the list | a function that fits the call, with `__builtin_trap();` as its body |

An import goes above the file's last import. In a file without imports, it goes above the first declaration and the comment directly on it. If another import of the file has taken the module's name, the added one binds the last two segments of its path, as in `import std::libc::io as libc_io { fprintf };`; if that name is taken too, or the path has one segment, there is no fix. There is none either for functions whose trait uses a type the fix cannot write in your file, such as a pointer as the trait's type argument.

### Implementing a trait and creating a function

`Implement 'Show' for 'P'` writes the impl above the declaration that holds the error, and above its doc comment. It is offered for a struct where an impl may stand in your file: the struct or the trait is declared there, or the struct comes from a C header.

`Create the function 'helper'` writes the function above the one that calls it. For `helper(p, 1.5f)` in a function with a parameter `P *p`:

```cove
static void helper(P *p, float value) {
    __builtin_trap();
}
```

Each parameter has the type of its argument, and the name of the variable, field or method there, with a number after it if the file declares that name already. The return type is what the call's place needs: `void` for a whole statement, the variable's type in `int n = helper(p);`, `bool` in a condition, and the parameter's or the function's type in `f(helper(p))` and `return helper(p);`. The function is `static`, except where the caller is an exported generic or `inline` function, which other modules get a copy of. `Create the method 'grow'` writes a method at the end of the first impl of the struct in your file, or makes an impl for it.

The impl is not offered if a function of the trait has the name of a field of the struct, which no method may have.

The function is not offered where Cove cannot tell a type, as in `auto k = helper(1);`, `helper(1) + 2`, `helper(nullptr)`, `a, b = helper();` or in a generic function whose type parameter the call uses. Nor is it for `static bool on = helper(1);` or a `constexpr` variable, whose initializers can call nothing. There is no function for a name of the ISO C library, such as `strlen`, which needs an import, and no method for a struct that another module declares.

### Names that are not imported

Cove looks for a name that nothing declares in every module your file could import: those of the source root, of the `COVE_PATH` directories and of std. A note after the error names the modules that declare it, those with the fewest path segments first:

```text
main.cove:2:5: error: 'spawn' is not declared (spec 2.4)
main.cove:2:5: note: 'spawn' is declared in modules 'std::os', 'std::thread', which this file does not import (spec 2.5)
```

A module that only passes a name on beside declarations of its own is left out, as `std::list` is for `size_t`. So is `std::libc`, whose names come from its topics: for `fprintf`, the note names `std::libc::io`. A test file is named only in a test file, and for a file outside a project, only the modules directly in its directory are searched, not those in directories below it.

If no module declares the name, but the text of one that Cove cannot read may do so, a note says which one and why it cannot be read:

```text
main.cove:2:5: error: 'totl' is not declared (spec 2.4)
main.cove:2:5: note: 'totl' may be declared in module 'shapes', which Cove cannot read: shapes.cove:4:8: expected a type, found {
```

A method or static function that a type lacks is looked for in the same modules. The error itself names those with an impl that defines it for that type, or only the one that another file of the program imports already:

```text
main.cove:5:7: error: 'char *' has no method named 'to_str'; 'to_str' is defined in an impl in module 'std::string', which this file does not import (spec 3.5)
```

A function whose name starts with `_` is internal to its library, so its module is not named unless a file of the program imports it. Nor is a module that Cove cannot read, whose text does not tell for certain which type an impl is on.

[`cove check --names`](../build/editor-index.md#names) lists every module that cannot be read. It is the only place that shows a module that passes on a whole C header Cove cannot read, as `std::text::simdutf::raw` does without simdutf's package: Cove cannot tell the header's names, so no note mentions it.

The first such error after an update of cove takes a few seconds, because Cove reads every module. It keeps what it read beside the C headers' cache and reads again only when a file or a package changes, or when a new C header would be found first.

### Misspelled names

When a name does not exist, a note asks whether a similar name was meant:

```text
main.cove:3:9: error: module 'std::io' has no declaration named 'prinft'
main.cove:3:9: note: did you mean 'printf'?
```

A name is similar if it differs by one letter, added, missing or replaced, or by two neighbouring letters swapped. A different digit does not count, as `row2` is seldom a misspelled `row1`. The written name must have at least three letters. If more than three names are similar, the note is left out. A name that starts with `_` is internal to its library, so it is suggested only for a written name that starts with `_` too.

Cove suggests only a name that would be found in the same place:

- for a name on its own: a local in scope, or if none hides it a declaration of the file, a name that an import brings, a C name the file sees, or a keyword such as `nullptr` or `float`;
- for `m::name`: a declaration of the module of the kind the place needs, such as a type, a trait for a bound or a value, or another module's name for `m`;
- after `.`, `->` or `?.`: a field, or a method the file can call;
- for `T::name` and `Trait::name`: a static function of the type, or a method of the trait;
- in an impl: the trait, the struct, or a function of the trait that the impl does not define yet;
- for a named argument: a parameter of the function that has no argument yet.

In the calls `total(1)` and `p.area()`, only what can be called is suggested, such as a function, a method or a function pointer, not an `int` variable `totals` or field `areas`. A variable is not suggested in its own initializer.

A name from a module that the file does not import is not suggested, nor is one for a misspelled path in an import.

### When a fix is offered

A fix is offered while the file's text is what the check read. After an edit, the fixes return with the next check, once you stop typing.

## Navigation, hover and colours

The extension answers go to definition (F12, or Ctrl+click), hover, Find All References (Shift+F12), document highlights, Go to Implementation (Ctrl+F12), Go to Type Definition, the outline (the Outline view and Ctrl+Shift+O), Go to Symbol in Workspace (Ctrl+T), the call hierarchy (Shift+Alt+H) and semantic colours from the index of the last check ([the editor index](../build/editor-index.md#the-editor-index)). The first time you open a file of a project or a single file, the extension checks it, so these work before your first edit.

| Feature | What it gives |
|---|---|
| Go to definition | the declaration of a variable, parameter, field, function, method, type, trait or module, also one in std, and for a C name its declaration in the header, for a member of a struct that a macro call makes in the macro's `#define`; it also works on the names in a doc comment's example ([Examples in doc comments](#examples-in-doc-comments)) |
| Hover | the declaration's lines, from its first, a `static int` or attribute line above the name included, to its signature's last, as the index gives them, for a variable, parameter, field, enum constant or macro its type, as the index spells it, an instance's structs with their module where two of the program share a name ([Editor index](../build/editor-index.md#the-editor-index)), for a call of a macro, function-like or through an object-like macro's value, as `cb(1)` after `#define cb real`, the call's type, or why Cove cannot tell it, for a C function that a doc statement documents, in place of the header's lines, its declaration with the parameter names of that comment, as `void *memcpy(void *restrict dest, const void *restrict src, size_t n);`, where the comment has one item for each parameter ([Limits](limits.md)); for a typedef of a number type, or a C macro that names one, the type's size and limits, and its doc comment, as the index's `doc` line places it: the comment at the end of its signature's last line, which the declaration's lines leave out, else the comment directly above its first line, also a C header's, shown as plain text, unless a doc statement of a module the program loads documents the name, whose comment shows in its place, as Markdown, for a name with a paragraph of its own without those of the other names, then a link to the whole comment ([spec 2.8](../spec/2-modules.md#28-documenting-c-names)); for a function of a trait impl, after its own doc comment, if any, its trait function's; for a function's parameter, also where a call names it, as `.factor = 4`, its item under `Parameters:` in the function's doc comment; for a struct, union or enum, after its doc comment, the list of its members; for a typedef of a file's top level, after its doc comment, a vector's lanes, swizzles and operators or a matrix's columns and operators, then the impls in scope through it that apply to its type, each by its head as written, with its module and the calls the file can write of its functions: `.name` for a method and `T::name` for a static function, `T` the typedef as the file writes it before `::`, by its own name, the name an import gives it or `m::Name`; a trait's function that such a call does not reach there, because a swizzle or an inherent function of the name comes first, or because another trait's function of the name makes the call ambiguous, as `Tr::name(p)` or `T::Tr::name`, the trait written as the file writes it; a function the file can write no call of is left out; for a module's name, as in an import, `module <name>` and its module doc comment; for a keyword, an attribute's name, or `c`, `as`, `link` or `pkg` of an import or export line, the word, for a number type's keyword the size and limits of the whole type it is part of, and cove's explanation of it, with an example of its use but for `unsequenced`, `reproducible` and the prefixed attributes that share one text, ending with the sections of the specification and of C23 that state its rules, after the name's hover for `self` and `Self`, but none in a comment, a literal or a line the build skips; for a clang builtin, as `__builtin_expect`, its name and cove's explanation, with an example for each builtin that the standard library calls, which says that only the C compiler knows it and that Cove cannot tell a call's type; the names in a doc comment's example are links ([Examples in doc comments](#examples-in-doc-comments)) |
| Find All References | every use of the same declaration where its name is written, in the program and in the test build, and in other projects open beside it for a library module they share; for a trait's function also the functions of its impls and their uses, and the reverse; and the calls Cove makes where no name is written, as the call hierarchy gives them, at the token that stands for each, an operator, a subscript's `[` or a call's `(`, which rename and highlights leave alone |
| Document highlights | as the cursor moves, the name's occurrences in the file, as Find All References gives them: its declarations and the stores to it as writes, its reads and calls as reads, a taken address, a macro's argument and a type or module name as text; on a keyword, or a name the index does not know, the word's occurrences |
| Go to Implementation | for a trait, the head of each impl of it; for a struct, union or enum, or a typedef, also one of a built-in or vector type, the head of each impl on it, also on a pointer to it written through a typedef (`impl box_t *`); for a trait's function, the functions of its impls; for a function declared before its definition, the definition; for anything else, a call of an impl's function included, what go to definition gives |
| Go to Type Definition | from the editor's context menu, the declaration of a declaration's type, or of a macro's use's, through pointers, arrays and a function's result: a struct, union or enum, a typedef, a type parameter, or a C type in its header |
| Outline | the file's declarations at file scope and the functions of its impls, each with its impl |
| Go to Symbol in Workspace | the declarations at file scope, the functions of impls, traits' functions and fields of every file the extension has an index of, std's included, whose names hold the characters you type in order, each with its impl, trait or struct |
| Call hierarchy | the functions that call a function, each with its calls, also in a macro's expansion as libclang reads it and through an object-like macro whose value is the function, as `cb(1)` calls `real` after `#define cb real`, and the calls Cove makes where no name is written, an operator of `std::ops`, `s[i]` or `x[a:b]` on a type that has them ([spec 7.14](../spec/7-14-arrays-as-slices.md)) and a string type's view or a lookup's key form, each with the detail `calls where no name is written: an operator, a subscript or a conversion`, and expanding one its callers in turn; switched to outgoing calls, the functions it calls, also through such a macro. What it cannot follow is an item that says so: a caller that takes the function's address (`takes its address: calls through that pointer are not followed`), one that passes it to a macro whose use of it Cove cannot tell, a call through the trait from a generic function, which may call another impl, a use outside every function under its file (`file scope: …`), and among outgoing calls each call through a pointer, an object-like macro whose value is one, as glibc's `sa_handler`, included, and of a function-like macro, and each function or value that can be called whose address it takes, that it passes to such a macro or whose value it reads (`reads it: calls through the value read are not followed`) |
| Semantic colours | each name coloured by what it is, from the index; the grammar colours only keywords, literals, comments, tags after `struct`, `union` or `enum` and import paths |

Hover on a number type, by a keyword or a typedef such as `size_t`, says how large the type is and what it holds:

```text
unsigned long: 8 bytes, 0 to 18,446,744,073,709,551,615 on x86_64-pc-linux-gnu
double: 8 bytes, largest value 1.7976931348623157e+308, smallest normal value 2.2250738585072014e-308, 15 reliable decimal digits on x86_64-pc-linux-gnu
```

These are clang's numbers for the build that hover answers from, with its flags and its target, which the line names. For a program's files that is the debug profile, and for a file outside a project the machine cove runs on. For a floating type:

- *Smallest normal value* is the smallest positive value with full precision. Smaller ones exist, with fewer digits.
- *Reliable decimal digits* is C's `DBL_DIG`: a decimal number with that many digits is the same after it is stored and printed.

A `bitint(N)`, an enum, a complex type and a typedef of a vector show no such line.

A doc comment is any comment form, `/** … */`, `/* … */` or a run of `//` lines, which cove finds by one rule for Cove files and C headers alike and the index gives ([the editor index](../build/editor-index.md#the-editor-index)): the comment at the end of the signature's last line, with code before it and nothing after it, else the comment that ends directly above the declaration's first line and stands alone on its lines, with the `//` lines alone directly above a `//` one. A Cove file's is shown as Markdown, so text in backticks shows as code; a C header's as plain text, as headers are not written in Markdown, so `<stdio.h>` shows as written. A doc statement's comment replaces a C name's header comment, in hover and completion alike; it is looked up by the declaration's place and the name you hover or complete, so of the names one header line declares, only those the statement names show it. A comment that documents a group, as that of `errno`'s codes, shows a name what holds for the whole group and the name's own paragraph. Hover then ends the text with *The whole comment documents other names too*, whose link opens the comment in its file; completion shows the same text without that line. A name without a paragraph of its own shows the whole comment. A comment documents only the declaration that starts first of those it is found for, so a one-line enum's, struct's or typedef's comment is not its members'. A comment separated from the declaration by a blank line is not its doc comment, nor one with code before it on its line, as `int x; /* c */` above `int y;`, nor one after another on its line, as `/** b */` in `/** a */ /** b */`. A comment above a group of C declarations shows only for the first, any `//` comment directly above a declaration shows, a note to maintainers included, and doc tags such as `@param` show as written. A comment inside a declaration's lines, as between its parameters, is shown as written. A module's doc comment is the first `/** … */` comment alone on its lines before its file's first import, export line or declaration, unless it stands directly above that declaration, whose doc comment it then is; hover on the module's name and its completion item show it. A function of a trait impl shows its own doc comment, if it has one, then a line naming its trait's function, as ``From `Hash::hash`:``, and that function's doc comment, so an impl's doc comment says only what it changes or adds. A function's parameter shows its item, as written, from the list directly below the `Parameters:` line of the function's doc comment ([the layout](../conventions/doc-comments.md)); a comment laid out otherwise gives none, as when the list's next section follows without a blank line, an item's further lines are not indented by two spaces a blank line splits the list, or the comment's lines are indented without a leading `*`. A parameter of a trait impl's function shows its own item, if it has one, then the item of the trait function's parameter at the same position, whose name may differ, after the same `From` line. A type parameter shows its item, wherever it is used, from the list below the `Type parameters:` line of the doc comment of the function, struct, trait or impl that declares it. A type parameter of an impl also shows the item of the declaration it comes from, after a line that names it, as ``From `Pair`:``: the struct the impl is on, or the trait that it is a type argument of. One of a trait impl's function shows the trait function's item so. A Cove struct's, union's or enum's doc comment is followed by a list of its members, generated from the index rather than written by hand: `Fields:` and each field's declaration up to its `;`, or `Values:` and each enumerator with its value as the compiler computes it, or why Cove cannot tell it; each with its comment, and none whose name starts with `_`. Inside a fence, a line keeps its indentation, so an `Example:` block shows as written.

Each feature answers from an index that has read the text as it is: when you have typed since the last check, it first lets the pending check end, or starts one, and answers once it has, usually a fraction of a second later. After a check that failed without an error at a line of a file, as when cove was killed, the next request checks again. Find All References, the call hierarchy and Go to Symbol in Workspace wait for both builds' checks, and for every index a save left behind. Go to Symbol in Workspace first checks each project of the workspace that has no index yet, so a project none of whose files you opened is listed too. The semantic colours do not wait: the names on lines you changed are uncoloured until the check ends, rather than coloured by a guess.

The lines an `#if` makes the build skip show faded, with `Not compiled in this build: the preprocessor skips these lines` on hover, from the index of the file's own build; a run with a line you changed since the last check is not faded until the next.

A check goes on past the syntax errors that typing makes most, so the index follows a statement as you type it ([checking](../build/commands.md#checking)). While a function body has any other syntax error, the extension keeps the index of an earlier check, if that check did not leave the same body out, and says so: the status bar shows `$(history) Cove: earlier index`, whose tooltip names the body that does not parse, as `geo.cove:12: the body of 'area' does not parse, so the editor answers from an earlier check`, and a hover from that index ends with `From an earlier check: geo.cove:12 does not parse.` While an earlier index is kept, go to definition on a name whose declaration you have edited since goes to where the edited lines start. This holds for a declaration in a C header too. A check that stops before name resolution, as after a syntax error outside a function body, keeps the last index too, and the tooltip says the last check stopped before name resolution. When the kept index's own check left a body out, both name it too, as `, which left out the body of 'perimeter' in geo.cove`. With no such index to keep, as after a build's first check that stops or leaves a body out, the item reads `$(warning) Cove: incomplete index`, with the same reasons, and says that the editor knows none of that body's names yet, or has no index. A file under `source/` that no build loads, as no import reaches it or a target file of another architecture stands for it, shows `$(circle-slash) Cove: not in any build`, once each of its builds' last checks printed an index; while one keeps an earlier index, the item says that instead. Clicking either item opens the Problems view. The program's index and the test build's are kept apart; a test file uses the test build's, and references search both. Install the extension and `cove` from the same checkout: an older `cove` rejects `--unsaved`, `--index` or `check`, which the message after the first check reports.

### Examples in doc comments

Go to definition also works inside a comment, on the names in a `cove` code block. In this example, Ctrl+click on `twice` goes to the function below, and on `four` to the line that declares it:

```cove
/**
 * Twice `x`.
 *
 * Example:
 *
 * ```cove
 * import shapes;
 * import std::libc::assert;
 *
 * int four = shapes::twice(2);
 * assert(four == 4);
 * ```
 */
int twice(int x) {
    return 2 * x;
}
```

When you hover `twice`, the example shows with the same names as links, in code colours. A link's tooltip gives the file and the line it goes to, and a click opens them.

Cove checks the example's own text, so it must compile as it stands, with its own imports. It may be a whole file, or its imports, an empty line and then the statements of a function. The first empty line ends the imports.

- An example in a file under a project's `source/` is checked with the project's modules and flags. Any other, one of std's included, is checked with Cove's defaults, in the file's directory.
- If the example does not compile in either form, Cove checks it once more with `_GNU_SOURCE` defined, which some C functions need.
- A name that Cove cannot place goes nowhere and is no link. The same holds for every name of an example Cove cannot check, which hover shows as a plain code block. No message says so.

The check runs when you first hover the declaration or ask for a name of the example. A hover waits at most one second for it, as when Cove reads a C header for the first time. After that it shows the plain code block, and the next hover has the links. Its answer is kept until you edit, save or close a file, a file it points to changes, or you change a setting. Like the other checks, it needs a workspace you trust and the setting `cove.checkOnSave`.

## Formatting

Format Document (Shift+Alt+F) runs [`cove fmt`](../build/commands.md#formatting) on the text in the editor, unsaved changes included, and replaces only the part of the text that changed, so the cursor stays where it was when the text around it did not change. To format a file each time you save it, turn on VS Code's `editor.formatOnSave`, for every language or for Cove alone:

```json
{
    "[cove]": {
        "editor.formatOnSave": true
    }
}
```

The extension runs `cove fmt --print FILE --unsaved` in the directory a check of the file runs in (see the table above), with the text of every unsaved file on stdin, so the file on disk changes only when you save. A file under `source/` is formatted as part of its project, and any other file alone, with its name added to the command line. Formatting runs only in a workspace you trust, as checks do.

When the program does not parse, nothing is formatted: an error message shows cove's first error, and the text stays as it is. A body with an `#if` line inside it gets no braces, and the extension shows the warning `cove fmt` gives for it.
