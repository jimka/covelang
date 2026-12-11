# Editors and Debugging

Cove comes with a VS Code extension, in `editors/vscode/` of the repository. It colours `.cove` files and `cove` blocks in Markdown, checks `.cove` files with `cove check` as you type and when you save, unsaved text included, and shows their errors and warnings, takes you to definitions, implementations and type definitions, finds references, highlights a name's occurrences, shows types and doc comments on hover, lists a file's declarations in the outline and the program's in Go to Symbol in Workspace, shows callers and callees, renames a declaration and its uses across the project, turns a selected expression into a variable and selected statements into a function, changes a function's parameters with its calls, renames and moves modules with their imports, colours names by what they are, shows the imports a file does not use and removes them, completes members after `.`, a module's names after `::` and import paths and lists after `import`, lets you set breakpoints in `.cove` files, and makes gdb and LLDB show std's types readably and Cove names in the call stack. It has no dependencies and needs no network. Debugging uses the debuggers you already have: the generated C carries `#line` directives, and every build includes debug information ([building programs](build/projects.md#coveproject)), so gdb and LLDB stop on Cove lines.

## Installing the extension

Build the package in the repository, then install it:

```sh
make vscode                                # writes build/cove.vsix; needs only python3
code --install-extension build/cove.vsix
```

The extension runs where your files and `cove` are. If VS Code runs on Windows with your code in WSL, run both commands in the terminal of a VS Code window connected to WSL, so that the extension is installed in WSL; the Extensions view then lists Cove under "WSL". "Install from VSIX…" in the Extensions view's menu of that window does the same. To update, build and install again; to remove the extension, run `code --uninstall-extension covelang.cove`.

Debugging also needs Microsoft's C/C++ extension (`ms-vscode.cpptools`) with gdb, or CodeLLDB (`vadimcn.vscode-lldb`), installed in the same place.

## Settings

| Setting | Default | Meaning |
|---|---|---|
| `cove.path` | `cove` | The `cove` that checks `.cove` files: a name on `PATH` or an absolute path |
| `cove.checkOnSave` | `true` | Check the text of the open `.cove` files 300 ms after an edit and when one is saved, and a file of a project or single file with no index yet when it opens; when off, no check runs and navigation and completion have no index |

Point `cove.path` at a release build (`make PROFILE=release`, then `build/release/cove`, or an installed `cove`): the default `build/debug_checked/cove` checks with sanitizers and is about twenty times slower.

## Errors and warnings as you type

When you stop typing in a `.cove` file for 300 ms, and when you save one, the extension runs [`cove check`](build/commands.md#checking) on the text in the editor, every unsaved `.cove` file included, and shows what it reports in the editor and in the Problems view. Which check runs depends on the file:

| Edited file | Runs, in |
|---|---|
| a file under `source/` of a project | `cove check --index`, in the project directory |
| a test file, `source/…/name_test.cove` | `cove check --tests --index`, in the project directory |
| a file under `source/` of a library, a project without `source/main.cove` | `cove check --tests --index`, in the project directory |
| any other `.cove` file | `cove check --index name.cove`, in the file's directory |

The extension adds `--index`, whose index it keeps for navigation (see below), and `--unsaved`, with the text of each unsaved file, `.cove` files and C headers among them, on stdin, and of each open `.cove` file you have not saved yet. A check that is still running when the next one of the same project starts is stopped.

Each check replaces what the last check of the same build reported: a project's program and its test build each keep their own diagnostics, and a file both builds hold shows both builds', each diagnostic once, so checking one does not clear the other's. A project with both checks both: when you open one of its files, the build that does not have an index yet, and after an edit, the other build too when it holds the edited file, one check after the other. Editing `main.cove` or a test file, which only one build holds, runs one check. Editing a C header, after the same pause, or saving it, checks each build whose last check read it, as its index's `header` lines say, whatever the header's name ends in, as `cfg.inc`. Cove reads the header's unsaved text, and a module or test file you have not saved yet is found; the C compiler, which Cove asks which lines an `#if` keeps and about names no header that Cove reads declares, reads only the saved header, which a warning at the header's first line says where those answers are taken ([checking](build/commands.md#checking)). Closing a `.cove` file without saving it checks its builds again, from the saved file. A check that cannot run shows a message instead, once: later checks that fail the same way stay quiet. When `cove` rejects the command line, as one older than the extension does, the message says so and asks you to point `cove.path` at a `cove` built from the same checkout. So a library with neither `source/main.cove` nor a test file, where cove has nothing to check, shows cove's message at the first check and no diagnostics until it has one of them.

Checks run only in a workspace you trust, since `cove check` runs pkg-config and passes your project's C flags to libclang.

## Navigation, hover and colours

The extension answers go to definition (F12, or Ctrl+click), hover, Find All References (Shift+F12), document highlights, Go to Implementation (Ctrl+F12), Go to Type Definition, the outline (the Outline view and Ctrl+Shift+O), Go to Symbol in Workspace (Ctrl+T), the call hierarchy (Shift+Alt+H) and semantic colours from the index of the last check ([the editor index](build/editor-index.md#the-editor-index)). The first time you open a file of a project or a single file, the extension checks it, so these work before your first edit.

| Feature | What it gives |
|---|---|
| Go to definition | the declaration of a variable, parameter, field, function, method, type, trait or module, also one in std, and for a C name its declaration in the header |
| Hover | the declaration's lines, from its first, a `static int` or attribute line above the name included, to its signature's last, as the index gives them, for a variable, parameter, field, enum constant or macro its type, as cove's messages spell it, for a call of a function-like macro the call's type, or why Cove cannot tell it, and its doc comment, as the index's `doc` line places it: the comment at the end of its signature's last line, which the declaration's lines leave out, else the comment directly above its first line, also a C header's, shown as plain text |
| Find All References | every use of the same declaration in the program and in the test build, and in other projects open beside it for a library module they share; for a trait's function also the functions of its impls and their uses, and the reverse |
| Document highlights | as the cursor moves, the name's occurrences in the file, as Find All References gives them: its declarations and the stores to it as writes, its reads and calls as reads, a taken address, a macro's argument and a type or module name as text; on a keyword, or a name the index does not know, the word's occurrences |
| Go to Implementation | for a trait, the head of each impl of it; for a struct, union or enum, or a typedef of one, the head of each impl on it, also on a pointer to it written through a typedef (`impl box_t *`); for a trait's function, the functions of its impls; for a function declared before its definition, the definition; for anything else, a call of an impl's function included, what go to definition gives |
| Go to Type Definition | from the editor's context menu, the declaration of a declaration's type, or of a macro's use's, through pointers, arrays and a function's result: a struct, union or enum, a typedef, a type parameter, or a C type in its header |
| Outline | the file's declarations at file scope and the functions of its impls, each with its impl |
| Go to Symbol in Workspace | the declarations at file scope, the functions of impls, traits' functions and fields of every file the extension has an index of, std's included, whose names hold the characters you type in order, each with its impl, trait or struct |
| Call hierarchy | the functions that call a function, each with its calls, also in a macro's expansion as libclang reads it, and expanding one its callers in turn; switched to outgoing calls, the functions it calls. What it cannot follow is an item that says so: a caller that takes the function's address (`takes its address: calls through that pointer are not followed`), one that passes it to a macro whose use of it Cove cannot tell, a call through the trait from a generic function, which may call another impl, a use outside every function under its file (`file scope: …`), and among outgoing calls each call through a pointer and of a function-like macro, and each function or value that can be called whose address it takes, that it passes to such a macro or whose value it reads (`reads it: calls through the value read are not followed`) |
| Semantic colours | each name coloured by what it is, from the index; the grammar colours only keywords, literals, comments, tags after `struct`, `union` or `enum` and import paths |

A doc comment is any comment form, `/** … */`, `/* … */` or a run of `//` lines, which cove finds by one rule for Cove files and C headers alike and the index gives ([the editor index](build/editor-index.md#the-editor-index)): the comment at the end of the signature's last line, with code before it and nothing after it, else the comment that ends directly above the declaration's first line and stands alone on its lines, with the `//` lines alone directly above a `//` one. A Cove file's is shown as Markdown, so text in backticks shows as code; a C header's as plain text, as headers are not written in Markdown, so `<stdio.h>` shows as written. A comment separated from the declaration by a blank line is not its doc comment, nor one with code before it on its line, as `int x; /* c */` above `int y;`, nor one after another on its line, as `/** b */` in `/** a */ /** b */`. A comment above a group of C declarations shows only for the first, any `//` comment directly above a declaration shows, a note to maintainers included, and doc tags such as `@param` show as written. A comment inside a declaration's lines, as between its parameters, is shown as written.

Each feature answers from an index that has read the text as it is: when you have typed since the last check, it first lets the pending check end, or starts one, and answers once it has, usually a fraction of a second later. Find All References, the call hierarchy and Go to Symbol in Workspace wait for both builds' checks, and for every index a save left behind. Go to Symbol in Workspace first checks each project of the workspace that has no index yet, so a project none of whose files you opened is listed too. The semantic colours do not wait: the names on lines you changed are uncoloured until the check ends, rather than coloured by a guess.

The lines an `#if` makes the build skip show faded, with `Not compiled in this build: the preprocessor skips these lines` on hover, from the index of the file's own build; a run with a line you changed since the last check is not faded until the next.

A check goes on past the three syntax errors that typing makes most, a member name missing after `.`, a name missing after `::` and a `;` missing at the end of a line, so the index follows a statement as you type it ([checking](build/commands.md#checking)). While a function body has any other syntax error, the extension keeps the index of an earlier check, if that check did not leave the same body out, and says so: the status bar shows `$(history) Cove: earlier index`, whose tooltip names the body that does not parse, as `geo.cove:12: the body of 'area' does not parse, so the editor answers from an earlier check`, and a hover from that index ends with `From an earlier check: geo.cove:12 does not parse.` A check that stops before name resolution, as after a syntax error outside a function body, keeps the last index too, and the tooltip says the last check stopped before name resolution. When the kept index's own check left a body out, both name it too, as `, which left out the body of 'perimeter' in geo.cove`. With no such index to keep, as after a build's first check that stops or leaves a body out, the item reads `$(warning) Cove: incomplete index`, with the same reasons, and says that the editor knows none of that body's names yet, or has no index. A file under `source/` that no build loads, as no import reaches it or a target file of another architecture stands for it, shows `$(circle-slash) Cove: not in any build`, once each of its builds' last checks printed an index; while one keeps an earlier index, the item says that instead. Clicking either item opens the Problems view. The program's index and the test build's are kept apart; a test file uses the test build's, and references search both. Install the extension and `cove` from the same checkout: an older `cove` rejects `--unsaved`, `--index` or `check`, which the message after the first check reports.

## Renaming

Rename Symbol (F2) on a name in a `.cove` file renames the declaration it names and every use of it, in the program and in the test build: a local, parameter, field, function, method, type, typedef, enum constant, trait, trait function, type parameter or label. Renaming a trait's function renames the functions of its impls too, and the reverse. A use is renamed where it spells the declaration's name: `n` in `import geo { n as z };`, `geo::n()` and `n()` brought by `import geo { * };`, but not `z`, and not `Self` when you rename a struct. Renaming a struct leaves a typedef of the same name, as in `typedef struct Point Point;`, as it is: they are two declarations, each renamed on its own.

F2 on an import alias renames the alias in its own file only: renaming `z` of `import geo { n as z };` to `w` gives `{ n as w }` and changes each `z` of that file, and nothing in `geo.cove`, since an alias binds only in its file ([spec 2.5](spec/2-modules.md#25-qualified-names)).

Before it edits anything, the extension checks the text the rename would give, in each build, with `cove check --unsaved`, saving nothing, and refuses the rename with a message when that check finds a problem. The edit then waits for those checks, about twice the time of one.

| Renaming, in a function with a block inside | Refused because |
|---|---|
| a block's local `inner` to `total`, the name of the function's local it reads | `source/main.cove:10:21: 'total' would name the renamed declaration.`: `int total = total;` would read the inner local |
| the function's `total` to `inner` | `source/main.cove:10:21: 'inner' would name another declaration.` |
| `twice` to `thrice`, a function of the same module | `source/geo.cove:20: redefinition of 'thrice'` |
| a field `x` to `area`, a method of its struct | `source/geo.cove:11: method 'area' has the same name as a field of 'struct Point' (spec 3.4)` |
| a local `p` to `total`, the name of another local of its block | `source/main.cove:8: 'total' is already declared in this block, on line 7 (C23 6.7)` |

F2 also refuses what it cannot rename, saying why: `self` and `Self`, a declaration outside the project, as std's, a module's from `COVE_PATH` or a C header's (`'printf' is declared outside this project, in /usr/include/stdio.h.`), and the program's `main`; and a new name that is not an identifier, is a keyword or holds `__` ([spec 3.6](spec/3-impl-blocks-and-traits.md#36-symbol-names)). Only files of the project are edited: under `source/` for a project, under the file's directory for a single file. A `.cove` file there that no build loads is not searched, which a message after the edit names: `Not searched, as no build loads them: source/old.cove`. A directory that cannot be read, or a link that leads nowhere, is named in a second message, `Not searched, as they cannot be read: …`. A link to a directory outside `source/` is searched through, one inside it is not, since its files are searched under their own path. A renamed function or type gets a new generated C name, so C code that calls `geo__twice` needs changing; a declaration with `[[export("c_name")]]` keeps its C name.

Cove does not read the words of a preprocessor line, nor the lines an `#if` makes the build skip ([spec 2.4](spec/2-modules.md#24-c-headers-and-the-preprocessor)), so it cannot tell whether `area` on such a line, as in `area(p);` under `#ifdef SLOW`, is the method you rename. Each whole word of the old name in a preprocessor line of a file the rename edits, or of the declaration's file, and on a line an `#if` makes the build skip, is an edit you confirm: VS Code opens its refactor preview, with those edits ticked under `In a preprocessor line, which cove does not read`, and you untick the ones that are not the declaration. When no such line has the word, the rename applies at once. When `cove` cannot check the text, as one older than the extension, every edit opens in the preview, labelled `Not checked by cove`, for you to decide. A member name in a macro's argument, as `b` in `offsetof(struct Pair, b)`, is not renamed yet.

The rename works on unsaved text and leaves the files it edits unsaved; Ctrl+Z undoes it. It needs indexes that have read the project's files as they are: when you have typed since the last check, F2 first checks both builds, which takes a moment. While a function body has a syntax error that the check does not go past, the index stays behind the text, and F2 says `The index does not match the text yet: fix the syntax errors, or try again.` Like the checks, renaming runs `cove` only in a workspace you trust, and refuses in any other.

## Extracting a variable

Select an expression in a function body and choose **Extract variable** from the light bulb, Ctrl+. or Refactor… (Ctrl+Shift+R). The extension declares a variable holding the expression just before its statement, puts the variable where the expression was, then opens the rename box on it: type the name you want and press Enter. Until then it is named `value`, or `value2`, `value3` and so on when the file already holds that word, so that it names nothing the file names.

```cove
for (int i = 0; i < 3; i++) {
    total += p.x * i;
}
```

With `p.x * i` selected, this becomes:

```cove
for (int i = 0; i < 3; i++) {
    auto value = p.x * i;
    total += value;
}
```

The variable is declared with `auto`, C23's inference, so it has the expression's own type, a typedef such as `size_t` included, and the value goes through no conversion. Only the selection is replaced, not other occurrences of the same text. Blanks around the selection do not count, but it must be one whole expression: `b * c` of `a + b * c` is one, `a + b` is not. An expression of a `for`'s first clause goes before the `for`, and one after a label, `case` or `default` stays after it, on a line of its own after the declaration.

The extension refuses, with a message saying why:

- part of an expression, or an expression inside a type or a designator: `Select a whole expression of a statement.`;
- an expression with no value, a call that returns several values, an array, a function that is not called, and a string literal that becomes a `Str` where it is written ([spec 7.7](spec/7-7-string-literals-as-str.md)), each of which would change in a variable;
- an expression that runs only in some cases or after another part of its statement, the right of `&&`, `||`, `??` or `,`, a branch of `?:` or a part of a `?.` chain, and one in `sizeof` or `alignof`, which does not run at all;
- an argument of a C macro, as in `assert(f(n) > 1)`, which the macro may evaluate once, several times or not at all, and of any other name Cove leaves to the C compiler undeclared;
- an expression assigned to, incremented, whose address is taken or whose struct a `.` reads in place, also through parentheses, a subscript of an array or vector, and as a target of a destructuring (`a, b = f();`), since the variable would hold a copy;
- a loop's condition or a `for`'s third clause, which run on every iteration, a `case` value and the initializer of a `static`, `thread_local` or `constexpr` object, which must stay constant, and an expression in a `defer` statement, which runs later;
- an expression of a statement marked `[[inline]]` ([spec 7.5](spec/7-5-inlining.md)), where extracting could change which calls are inlined;
- an expression naming the variable its own declaration declares, as `f(n)` in `int n = f(n);`, where before the declaration `n` would name an outer variable or none: `The expression names 'n', which its own declaration declares: before the declaration, the name would mean another.`;
- a statement that is the body of an `if`, `else`, loop or `switch` without braces: `Put the statement in braces first.`

The extension asks `cove check --extract` ([the extract query](build/editor-index.md#the-extract-query)) where the statement starts and whether the selection may move, then checks the edited text in each build, as for renaming, and refuses with cove's first new error, as a rename does. Extracting works on unsaved text and leaves the file unsaved; Ctrl+Z undoes the rename, then the extraction. It edits only files of the project, and runs `cove` only in a workspace you trust.

## Extracting a function

Select whole statements of one block in a function body and choose **Extract function** from the light bulb, Ctrl+. or Refactor… (Ctrl+Shift+R). The extension moves them into a new function after the enclosing one, puts a call where they were, then opens the rename box on the call. Until you type a name the function is named `helper`, or `helper2`, `helper3` and so on when the file already holds that word.

```cove
int main() {
    Point p = { 2, 3 };
    int total = 0;
    for (int i = 0; i < 3; i++) {
        total += p.x * i;
        if (total > 4) {
            break;
        }
    }
    p.grow(1);
    return total;
}
```

With the `for` loop selected, this becomes:

```cove
int main() {
    Point p = { 2, 3 };
    int total = 0;
    helper(&p, &total);
    p.grow(1);
    return total;
}

static void helper(Point *p, int *total) {
    for (int i = 0; i < 3; i++) {
        (*total) += (*p).x * i;
        if ((*total) > 4) {
            break;
        }
    }
}
```

The new function is `static void`, so only its file sees it. It goes after the line of the enclosing function's `}` and a blank line, at that function's indentation, its statements one step of the editor's indentation further in. Every variable and parameter of the enclosing function that the statements name and do not declare becomes a parameter of the same name, in the order of their declarations, declared as it is written, typedef names, qualifiers and function pointer declarators kept, without `static`, `register` or another storage class. Only a number or a pointer can go by value, and only when it is an ordinary local or parameter that the statements do not assign, increment or decrement, whose address the enclosing function never takes, also by calling a method on it, which receives its address as `self` ([spec 3.4](spec/3-impl-blocks-and-traits.md#34-calls)), and that it never passes to a C macro, which may do either. Every other one goes by pointer: a struct, union, enum, array or vector, a `static`, `extern`, `thread_local` or `volatile` variable, whose copy could miss a change made through a member, an alias or another call, and the numbers and pointers that fail the rule. An array goes by a pointer to the array, as `char (*buf)[16]`, so that `sizeof buf` keeps giving its size. A parameter declared as an array is a pointer already, to its first element, so it goes by a pointer to that pointer: `int m[][2]` becomes `int (**m)[2]`. The call passes `&name` for these and each of their uses becomes `(*name)`. In the example `total` is assigned and `p` is a struct, so both go by pointer.

Blanks and comments around the selection do not count, but it must start at a statement and end with one, all in one block. The extension refuses, with a message saying why:

- part of a statement, or statements of different blocks: `Select whole statements of one block.`;
- statements in a function of an impl, since Cove has no private impl members yet ([spec 9](spec/9-open-questions.md)) and the new function would become a public method of the type;
- statements in a generic function;
- a `return`, a `goto` or a label, and a `break`, `continue`, `case` or `default` whose loop or `switch` is around the selection;
- a `defer` that is one of the selected statements, which would run at the end of the new function instead of its block ([spec 7.12](spec/7-12-deferred-statements.md)); a `defer` of a block around them is fine;
- a preprocessor line;
- a name of a macro of the project, one that a C header under the project's `source/` (a single file's directory for a file on its own) defines, as `CHECK(a > 0);` with `#define CHECK(x) if (!(x)) return -1`, since its body may hold a `return`, a jump or a store into a variable that the extension does not look into;
- a name of an enum constant declared in the function, of a variable declared with `auto` and no type or with an array size its initializer gives (`char s[] = "hi";`), and of the named variadic parameter ([spec 7.6](spec/7-6-named-variadic-parameters.md)), which cannot be passed: write the type or the size first;
- a variable or enum constant the statements declare that code after them uses: declare it before them;

As for a variable, the extension asks `cove check --extract` what the statements need, then checks the edited text in each build and refuses with cove's first new error, such as `'inline' function 'twice' is copied into the modules that call it, but it uses 'helper', which is static in its module (spec 7.5)` when the enclosing function is an exported `inline` one. It works on unsaved text and leaves the file unsaved; Ctrl+Z undoes the rename, then the extraction. It edits only files of the project, and runs `cove` only in a workspace you trust.

## Changing a signature

Change Signature reorders, removes, adds or retypes a function's or method's parameters and updates its calls. Start it with Ctrl+. on the function's name, at its declaration or at a call, and choose **Change signature of 'mix'…**, from Refactor… (Ctrl+Shift+R), or with **Cove: Change Signature…** in the command palette, which takes the name at the cursor. An input box shows the parameter list as the declaration writes it, without `self`: edit it and press Enter, or Escape to change nothing.

| Box shows | You type | Result |
|---|---|---|
| `int a, int b, int c` | `int c, int a, int b` | each call's arguments are reordered: `mix(1, 2, 3)` becomes `mix(3, 1, 2)` |
| `int a, int b, int c` | `int a, int c` | `b` and each call's second argument are removed |
| `int a, int b, int c` | `int a, int b, int c, int d = 0` | `int d` is added, and each call passes `0` |
| `int a, int b, int c` | `long a, int b, int c` | `a` becomes a `long`; the calls stay |

The box matches parameters by name, so a parameter you keep keeps its arguments wherever you move it, and one whose text you change gets a new type. A new parameter needs `= value`, the expression every call passes for it, inserted as you write it. A renamed parameter would look like a removed one and a new one, so the box refuses it and points you to Rename Symbol (F2). Variable arguments (`...args`, `...`) stay last: you can add parameters before them, not add, remove or move them. The box says what is wrong as you type, such as `'a' appears twice.` or `'int x' is not a parameter of 'mix': a new one needs the value calls pass, as 'int x = 0'; to rename one, use Rename Symbol (F2).`

What changes:

- every declaration of the function, its prototype too; for a trait's function, the trait's and every impl's in the project, each keeping its own parameter names, so `int area(int factor) const` of an impl becomes `int area(long factor) const` when you retype the trait's `scale` as `long scale`;
- every call that the checks of the program and the test build record, in each form: `mix(1, 2, 3)`, `geo::mix(…)`, through an alias as `dbl(1)`, `p.area(2)`, `Point::unit(5)`, `Area::area(&p, 3)`, whose first argument is `self`, `pick<int>(1, 2)` and a call on a type parameter in a generic body;
- a call inside another's arguments, as in `mix(1, mix(2, 3, 4), next(&n))`, which becomes `mix(next(&n), 1, mix(4, 2, 3))`.

The lists, their arguments and parameters, which argument of `Area::area(&p, 3)` is `self` and what each argument may do come from the check, as the index's `list` and `item` lines give them ([the editor index](build/editor-index.md#the-editor-index)), so a list after a name in brackets, as `int (wrapped)(int v)`, changes too. A changed list is written on one line, its arguments joined by `, `, so a list you wrapped over several lines becomes one line; a block comment in it stays. A list holding a `//` comment would comment out the rest of the line when joined, so the change is refused with the list's place for you to change by hand.

Some places cannot be updated, and some deserve a look. When there is any, a dialog lists them, one per line, before anything changes, and the change goes ahead only with its **Change Signature** button:

| Place | Line in the dialog |
|---|---|
| the function's name in a preprocessor line, or on a line an `#if` makes the build skip, which cove does not read | `source/main.cove:4:17: a preprocessor line, which cove does not read` |
| a use that is not a call, such as `int (*fp)(int) = dbl;` or a mock | `source/main.cove:13:22: a use that is not a call, such as a function pointer or a mock` |
| a removed argument that may have side effects: a call, `++`, `--`, an assignment such as `n <<= 1`, or a read of a `volatile` object, also in a macro's expansion as libclang reads it; not `sizeof(n)`, `(int)n`, `NULL` or `#define SEVEN 7` | `source/main.cove:14:74: removes the argument 'next(&n)', which may have side effects` |
| a removed argument that holds a macro whose expansion C cannot read where cove asks, as `BAD(n)` with `#define BAD(x) (x)->nope` | `source/main.cove:13:99: removes the argument 'BAD(n)', which holds a macro whose effects cove cannot tell, so it may have side effects` |
| a declaration with `[[export]]`, in any attribute list, as `[[nodiscard, export("area")]]`, whose C callers keep the old parameters | `source/geo.cove:22:5: exported to C with [[export]], so C callers keep the old parameters` |

Before it edits anything, the extension checks the changed text with `cove check --unsaved` in each build, as for renaming, and refuses the change with cove's first new error, such as a syntax error in a new parameter's value at the calls it was inserted in, or an impl that no longer matches its trait. When `cove` cannot check the text, every edit opens in the refactor preview, labelled `Not checked by cove`. It also refuses, saying why:

| Refused | Message |
|---|---|
| a removed parameter its body still uses | `'b' is still used at source/geo.cove:23:22; remove that use first.` |
| a call with fewer arguments than the parameters, or more without variable arguments | `The call at source/main.cove:14:13 passes 2 arguments, where 'twice' takes 1.` |
| a name that is not a function or method | `'p' is not a function or method.` |
| a function outside the project, as std's or a C header's | `'printf' is declared outside this project, in /usr/include/stdio.h.` |
| the program's `main` | `'main' is the program's entry point.` |
| a parameter without a name, as in a prototype `int f(int);` | `Parameter 1 of 'f' has no name; name it first.` |

A call that the checks do not record, in a macro or in C code, keeps its old arguments and fails at the next build; the files no build loads are named after the change, as for renaming. Like renaming, the change works on unsaved text, leaves the files it edits unsaved, runs `cove` only in a workspace you trust, and one Ctrl+Z undoes it.

## Renaming and moving modules

A module is a file ([spec 2](spec/2-modules.md)), so renaming one moves its files. F2 on a module's name, in an import path or before `::`, renames or moves the module in a project: a plain name renames it, a path with `::` moves it.

| F2 on | New name | Files renamed | Imports and uses |
|---|---|---|---|
| `geo` in `geo::twice(1)` | `geometry` | `geo.cove`, its target files such as `geo.x86_64.cove` and its test file `geo_test.cove` become `geometry.cove`, `geometry.x86_64.cove` and `geometry_test.cove` | `import geo;` becomes `import geometry;`, and `geo::twice(1)` becomes `geometry::twice(1)` |
| `text` in `import util::text as words;` | `fmt::text` | `util/text.cove` becomes `fmt/text.cove` | `import fmt::text as words;`; `words::size()` stays, since the alias does |
| `geo` in `import geo;` | `shapes::geo` | the files go to `shapes/` | `import shapes::geo;`; `geo::` stays, since the name it binds does not change |

Renaming or moving `.cove` files, or a folder, under `source/` in the Explorer does the same for the modules they hold: renaming the folder `source/util` to `source/tools` changes `import util::text;` to `import tools::text;`. The Explorer moves what you chose, so a module's target files and test file move only when you move them too. Its imports are updated only when every file of the module moves to the same new module; moving `geo.cove` alone while `geo.x86_64.cove` stays moves the file, leaves the imports and warns `Imports were not updated: source/geo.x86_64.cove still holds module 'geo'.`

F2 on an import alias, `words` of `import util::text as words;`, renames the alias in its file, as for any alias ([Renaming](#renaming)), and moves no file.

A move is refused, with a message, when it would change what a name means:

| Refused | Message |
|---|---|
| a segment of the new path that is not an identifier, is a keyword or holds `__` | `'my-util' is not an identifier.` |
| a new path in `std` | `'std' is reserved for the standard library (spec 2.6).` |
| a new file, or a file of the new module, that exists already (F2 only: the Explorer asks before it replaces a file) | `source/util.cove exists already.` |
| a new path that a file imports while it names another module, as one from `COVE_PATH` | `source/a.cove:1: 'extra' already names a module, which the move would replace.` |
| a new name that a file importing the module binds to another module already | `source/main.cove: 'io' names another module there already.` |
| a new name that such a file uses for a type before `::`, where the module name would win ([spec 2.5](spec/2-modules.md#25-qualified-names)) | `source/main.cove:17:70: 'calc' would name the module there.` |
| the module `main`, or a move to it | `'main' is the program's entry, source/main.cove.` |
| a change of whether the name ends in `_test` | `A test file's name ends in '_test', and no other module's does (spec 7.8).` |
| a module of a single file outside a project | `Renaming a module needs a project: a directory with cove.project and source/.` |

F2's own refusals apply first, such as a module outside the project (`'io' is declared outside this project, in …`). The Explorer cannot refuse: when a check fails, it moves the files, leaves the imports and shows the reason in a warning, and the next check reports the imports that broke.

The edited files are left unsaved, and one Ctrl+Z undoes the move and the edits together. A moved module's generated C names change, `geo__twice` becoming `geometry__twice`, so C code that calls them needs changing, unless `[[export("c_name")]]` names them; the next build removes the old C files ([incremental builds](build/compiling.md#incremental-builds)). The import updates run in VS Code's file-rename participants, which wait up to the setting `files.participants.timeout`; setting it to `0` turns them off, and then F2 and the Explorer move files without updating imports, which a warning after the move says: `Imports were not updated: files.participants.timeout is 0, so VS Code did not ask the Cove extension`. As for renaming, the `.cove` files under `source/` that no build loads are named after the edit.

## Unused imports

A C name that the module's C file does not make visible, or does not declare, has a warning that names the module that exposes it, as `'low_value' is not visible here; module 'low' exposes it: import it`, or the lines to write for a name of another module's own header that the module does not pass on; Ctrl+. on it offers `Import 'low'`, which adds `import low;` on the line after the `;` of the file's last import statement, as the index places it, or as its first line when it has none.

The imports a file does not use show faded: an import nothing in the file uses, else each entry of its list that is never used, and its `{ * }` when no name it brings is used. Hovering one shows why, such as `'math' is imported but never used`. They are hints, so the Problems view does not list them. Ctrl+. on one offers its fix, `Remove unused import 'math'`, `Remove 'two' from the import` or `Remove '{ * }'`, and Organize Imports (Shift+Alt+O), or "Remove all unused imports" under Source Action…, removes every one in the file.

| Before | After the fix |
|---|---|
| `import std::libc::math;` on its own line | the line is gone |
| `import util { one, two };` | `import util { one };` |
| `import text { * };` | `import text;` |
| `import shapes {` / `    Area, // the area` / `    Point` / `};`, `Area` unused | `import shapes {` / `    Point` / `};` |

They come from the index of the last check, which finds them as [`warn_unused_imports`](build/projects.md#coveproject) does, whatever `cove.project` says: only imports of modules, not `import c`, an import an export line names counting as used, in the files under `source/`, test files included. An import that brings in a trait impl for a built-in, pointer or C struct type from outside the trait's module shows no unused import, since a bound may need it, nor, in a file with an `import c` line, one that brings in a C header, which that file's header may rely on ([`warn_unused_imports`](build/projects.md#coveproject) says more). A name used only in your macros or in an attribute's arguments counts by its spelling. An import that another import makes redundant, giving the same names, is not shown.

While the program has an error, no import is judged, and no hints show, in any of its files: the status bar says `Unused imports paused: 2 errors`, and clicking it opens the Problems view. While the extension keeps an earlier index, as after a syntax error it does not go past, the item that says so shows instead ([navigation](#navigation-hover-and-colours)). Once a check finds no error, the hints come back and the item goes. A line you changed since the last check loses its hints until the next check ends. Removing an import does not sort the others or remove a blank line it leaves. The fixes are made from the places of the statements and their entries that the index gives ([the editor index](build/editor-index.md#the-editor-index)), so a name that is not ASCII, a second import on a line and a comment inside a list, which goes with the entry it follows, are removed as written. With `warn_unused_imports = true` in `cove.project`, each finding also shows as the check's warning, in the Problems view.

## Completion

After `.`, `->` or `?.`, the extension offers the fields and methods of the value before it, through pointers at any depth and through composed structs; a field shows its type and a method its declaration. The check gives the value's type at the operator, so any expression works: a cast, `(p).`, a call of a method, a function pointer or a function-like macro whose type libclang gives, a subscript, a type parameter `T` with its bounds' methods, and a generic struct's method with its instance's types, as in `v.at(0).`. After `struct `, `union ` or `enum `, it offers the tags of that keyword the file can name, its own, its imports' and the C tags its C file makes visible. After `m::`, it offers every name `m::name` reaches: m's declarations, what it passes on with its export lines, and the C names and macros it passes on, statics too in a test file; after `T::`, where `T` names a type, not a module, the static functions of its impls. All come from the index ([the editor index](build/editor-index.md#the-editor-index)). In the lines the build skips, nothing is offered.

After `import `, the extension offers the next segment of every module the file can import, as module search finds them ([finding modules](build/projects.md#finding-modules)): a module comes as named, with its file beside it, and a folder of modules comes with `::`, the list opening again for it, so `import std::` offers `io`, `libc` twice (the module and the folder of `std::libc::…`), `posix` and the others. The file's own module and the modules its other import statements name are not offered, nor the test files of a project's source root, except in a test file, which may import one as a helper ([spec 7.8](spec/7-8-tests.md)). The list is that of the last index: while the import you are typing names no module yet, the check stops at it and the status bar shows `Cove: earlier index`, so a module file added since that index is missing until the import is complete. Inside an import's `{ }`, it offers the names the list can name: what `m::name` reaches for the module, its C names and macros among them, but not a name with `__`, a static outside a test file or a name the list holds already, and `*` while the list is empty. Each is inserted bare. For a module the build does not load yet, the first Ctrl+Space in its list runs one more check of your text with that list taken out, of each build of the project in turn until one loads your file, so it takes a moment. When Cove cannot tell a list's names, the list holds one item, `Cove cannot list the names of '<module>'`, with why beside it, and choosing it inserts nothing. The reason is the error that stopped that extra check, as cove names it, as `main.cove:3: expected an expression, found ';'` for an error elsewhere in your text, or `cannot find module` for a module that module search does not find; or that no build loads the file, that the check of your file does not load the module (as for a list inside a comment), that cove cannot start, that `cove.checkOnSave` is off, or that the workspace is not trusted. The headers of `import c` are not completed. After `export `, it offers the next segment of the module paths of the file's own import statements, and inside `export { }` the module names the file binds, inserted with `::`, the names its import lists bind by their own names, and the C names of its own headers that it does not pass on yet, without the entries the line lists; after `m::` there, what `m::name` reaches, each inserted bare ([spec 2.2](spec/2-modules.md#22-visibility)). The header of `export c` is not completed.

Completion waits for the check of the text you typed, as the other features do. Where that check gives no type at the operator, as when the line does not parse or the operand's type is not known, nothing is offered, and the check's diagnostic there says why. Methods and static functions are offered only when the file can call them: their impl is in the file's own module, in a module it imports, or in one that an imported module passes on with an export line ([spec 3.5](spec/3-impl-blocks-and-traits.md#35-impls-across-modules)); this holds for promoted methods too, while a bound's methods are always offered. Names that start with `_`, private by convention, are offered only in the file that declares them, as members and after `m::`; a C name after `m::` is offered as cove resolves it, so `__foo` appears when an `import c` lists it.

Anywhere else, as you type a name or press Ctrl+Space, the extension offers the names you can use there, as cove would resolve them: the locals and parameters of the blocks around the cursor that are declared above it, the innermost first, a generic struct's or impl's type parameters inside it, but not the parameters of a function pointer, with `self` and `Self` in a method; the file's own declarations; the names its imports bind, listed, renamed with `as` or brought by `*`, but not a name two `*` imports give, which is an error to use ([spec 2.5](spec/2-modules.md#25-qualified-names)); the C names and macros it sees ([spec 2.2](spec/2-modules.md#22-visibility)), also those that an imported module declares in Cove too; the module names it can put before `::`; and the keywords, `export` at file scope among them. A local shows its type, any other name its declaration. Names that start with `_` are offered only in the file that declares them. Directly after `:` and inside a number it offers nothing.

When VS Code shows an item's details (Ctrl+Space again, or the arrow beside the item), they hold its declaration's doc comment, found as hover finds it, for a member, a name after `m::`, and a local, declaration, imported name or C name in scope; `self`, `Self`, a module name and a keyword have none.

The closest names come first. Ctrl+Space lists the innermost block's locals, then each enclosing block's, the function's parameters among its outermost block's, then the file's own names, the imported ones, the C names, the module names and the keywords. After `m::` come the module's own names, then those it passes on, the nearest module first, then its C names, and after `p.` the members of p's own type before those promoted through `compose`, shallowest first. Within each of these, functions and methods come first, then the other names, each alphabetical. Once you have typed part of a name, VS Code puts the best matches first and keeps this order among equally good ones. The extension turns VS Code's word suggestions off in Cove files (`editor.wordBasedSuggestions`), so a position where nothing fits shows no suggestions rather than every word in your files; set it in your own settings for `[cove]` to have them back.

Choosing an item inserts more than its name where the next thing is certain. A module name comes with `::`, and the list opens again for that module. A function or method comes with its brackets, the cursor inside when it takes arguments and after them when it takes none (a method's `self` does not count). A type, a typedef, a type parameter or a type keyword such as `int` comes with a space after it. A generic struct comes with `<>` holding one stop per type parameter, each showing the parameter's name selected, so you type over it: `Pair<K, V>` with `K` selected, then Tab to `V`, then Tab to after `> `. A generic function works the same way, and after its last type parameter Tab moves into its brackets. `return` comes with a space, unless the function you are in returns `void`, also through a typedef such as `typedef void Nothing;`. Another keyword that is always followed by more, such as `struct`, `if` or `typedef`, comes with a space after it, while one that may stand alone, such as `break` or `true`, comes bare. Variables and fields come as named. The space after a type, a keyword or a generic's `>` goes in only when nothing follows the name on the line, so `int` chosen inside `Stack<…>`, in a cast before its `)` or before a space already there comes without one. No character accepts an item as you type it, so `.` or `(` after a name you typed never picks a suggestion you did not choose.

The names in scope follow the text as you type it.

## Building from VS Code

The extension defines the problem matcher `$cove`, which reads cove's errors and those of the C compiler, so a task's errors appear in the Problems view. A build task in `.vscode/tasks.json`:

```json
{
  "version": "2.0.0",
  "tasks": [
    {
      "label": "cove build",
      "type": "shell",
      "command": "cove build",
      "problemMatcher": "$cove",
      "group": { "kind": "build", "isDefault": true }
    }
  ]
}
```

The matcher reads paths relative to the workspace folder, which is where they are when the project is the folder you opened. A C compiler's error carries the column of the generated C, not of your line.

## Debugging in VS Code

Click in the gutter of a `.cove` file to set a breakpoint, as in C. A launch configuration in `.vscode/launch.json` starts the program that `cove build` writes, `build/debug/<name>`, `<name>` being the project's name in `cove.project`. One configuration for the C/C++ extension with gdb, and one for CodeLLDB:

```json
{
  "version": "0.2.0",
  "configurations": [
    {
      "name": "Debug with gdb",
      "type": "cppdbg",
      "request": "launch",
      "program": "${workspaceFolder}/build/debug/hello",
      "cwd": "${workspaceFolder}",
      "MIMode": "gdb",
      "preLaunchTask": "cove build"
    },
    {
      "name": "Debug with CodeLLDB",
      "type": "lldb",
      "request": "launch",
      "program": "${workspaceFolder}/build/debug/hello",
      "cwd": "${workspaceFolder}",
      "preLaunchTask": "cove build"
    }
  ]
}
```

The extension adds the commands that load its debugger scripts to every such configuration, so you write nothing else. The scripts need a gdb or LLDB with Python 3.9 or later. A gdb that cannot load its script, one built without Python for instance, stops the launch with gdb's own message. In conditions and the Watch view, `.` works as in Cove: `self.x == 3`, `shape.size` through a pointer.

## What the debugger shows

std's types show their contents instead of their fields:

| Value | Shown as |
|---|---|
| `Str` | `"hello" (len 5)` |
| `String`, short enough to stay inline | `"short" (len 5, inline)` |
| `String` on the heap | `"a longer text…" (len 40, cap 55)` |
| `List<T>`, `SmallList<T, C>` on the heap | `len 6, cap 8`, and the elements, which you can open |
| `SmallList<T, C>` with its elements inline | `len 1, cap 4, inline`, and the elements |
| `Error` | `success`, or `code 2, domain ERRNO` |

A string shows at most 200 bytes and a container its first 1,000 elements. A `Pool<T>` shows its slots through the `List` it holds.

The scripts learn Cove's names from the file every build writes beside the executable, `<executable>.cove-names` ([`debug_info`](build/projects.md#coveproject)): the Cove name of each C function the program defines, each copy listed under its own C name, and of each instance's struct. A container is found by it, so a `List` of a struct named `ret` shows its elements and the results struct of `List<int>::pop` its fields. With gdb, the call stack shows the Cove names: `geo::Shape::area` for the C function `geo__Shape__area`, `std::string::String::append` for its inline copy, and a copy of a generic function with its type arguments, `std::list::List<int>::push`. gdb looks a frame up in the names file beside the object that holds its code, the executable or a shared library, so a build without debug information shows them too, and a compiler's clone such as `geo__sum.constprop.0` shows as its function, `geo::sum`. A function the file does not list keeps its C name, which is its true symbol: a C program's `a__b` shows as `a__b`, and so does every frame of a binary whose names file was deleted or not copied with it. CodeLLDB shows the C names in the call stack, as LLDB has no hook that renames a frame.

## gdb and LLDB on the command line

Load the scripts yourself, from the repository or from the installed extension (in WSL, `~/.vscode-server/extensions/covelang.cove-0.1.0/debugger/`):

```sh
gdb -ex 'source editors/vscode/debugger/cove_gdb.py' build/debug/hello
lldb -o 'command script import editors/vscode/debugger/cove_lldb.py' build/debug/hello
```

A `source` line with the script's absolute path in `~/.gdbinit` loads it in every gdb session. In gdb, `bt` then shows Cove names and `print` std's values; in LLDB, `frame variable` shows std's values.

## Limits

- A method call is not debugger syntax: `v.sum()` does not evaluate, while the C function does, `geo__Vec2__sum(&v)`.
- A promoted member needs the composed field's path: `circle.base.id`, not `circle.id`.
- `??` and `?.` are not debugger syntax, and the temporaries they and multiple return values use show among the locals as `cove_…__`.
- C macros cannot be evaluated.
- Only the types in the table above have printers; others show their fields.
- Names are coloured once a check has indexed the file; until then, and on lines changed since, they have no colour, which the grammar cannot give without resolving them.
- Navigation misses what the index leaves out ([the editor index](build/editor-index.md#the-editor-index)): attributes, the type of an impl on a built-in type and the lines an `#if` makes the build skip, which Find All References and the outline miss too. A file under `source/` that neither the program nor a test file imports has no index, which the status bar says.
- Go to Symbol in Workspace lists no C declarations or locals. The call hierarchy does not follow calls through function pointers, a trait or function-like macros, which its items say, and answers for a function body with a syntax error from the earlier index the status bar names. There is no type hierarchy.
- Renaming edits only the files that the checks of the file's build hold, both builds for a project, so a file under `source/` that nothing imports keeps the old name, which the message after the edit names, as does, for a single file, another file beside it that imports it, and it does not edit comments, doc comments, strings or attribute arguments.
- Changing a signature updates only the calls the checks record, not those in macros, files no build loads or C code, nor function pointer types, mocks' fakes or doc comments that name a parameter. It takes argument and parameter lists and a removed argument's side effects from the check, joins a changed list on one line, refusing one that holds a `//` comment, and does not change return types, type parameters or parameter names. A new parameter's value is inserted as written at every call, where its names may mean something else; an unknown name in it, or a call that then has the wrong number of arguments, is reported by the check that refuses the change.
- Extracting a variable refuses some whole expressions it cannot match to the selection: `sizeof(T)`, `alignof(T)`, a string literal of several pieces, a generic function's name with type arguments and no call, and an expression in a type or a designator. A bit-field read into `auto` gets the type the C compiler gives it. The extract query checks one build, the edit both.
- Extracting a function refuses inside impls until Cove has private impl members. A variable whose declared type names another local the statements do not pass, as a variable-length array's size or `typeof(x)`, and a type declared in the enclosing function and named by the moved statements, or declared by them and named after them, are unknown where they are named, which the check reports as not declared, or, when a type of the same name is declared at file scope, names that one instead, silently. A statement that starts with an attribute and is not a declaration, as `[[inline]] x = f(1);`, cannot be the first or the one after the last selected. An address of a variable declared in the selection that outlives it, as `q = &tmp;` with `int tmp` declared in the selection and `*q` read after it, points into the new function's ended frame, which neither the query nor the check notices. The bodies of macros from C headers outside the project, system headers, std's and those of `COVE_PATH`, such as `assert` or `EOF`, are not looked into either, so such a macro that returns, jumps or stores into its argument's variable is not noticed, though a variable passed whole as an argument of a function-like one goes by pointer.
- Moving a module edits no file that neither build loads, which the message after the move names, and leaves comments, strings and documents that name the module as they are; a folder the move empties stays. A clash of generated C names after a move is reported by the next check.

## Other editors

The VS Code extension is the only one so far. `cove check` works from any editor that can run a command on save and read `path:line:column: severity: message` lines, and the grammar in `editors/vscode/syntaxes/cove.tmLanguage.json` is a TextMate grammar, which several editors read. `cove check --index` prints the same index for any tool ([the editor index](build/editor-index.md#the-editor-index)), and `--unsaved` takes any editor's unsaved text ([checking](build/commands.md#checking)); a thin language server around it is the planned route for other editors.
