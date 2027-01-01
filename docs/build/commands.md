# The command line

## Commands

| Command | In a project | With a file |
|---|---|---|
| `cove` | `cove build` | |
| `cove init [DIR]` | create a project | |
| `cove deps` | print the module graph and build order | same |
| `cove emit` | write the C to `build/<profile>/c` | write the C to `cove-out` or `-d DIR` |
| `cove check` | report what `cove emit` would, writing no C ([Checking](#checking)) | same |
| `cove build` | build `build/<profile>/<name>` | build the file's name without `.cove`, or `-o FILE` |
| `cove run [-- args]` | build, then run the program with `args` | |
| `cove run FILE [args]` | | build in the file's cache directory, compiling only what changed, then run the program with `args` in cove's place (see [Scripts](#scripts)) |
| `cove clean` | remove `build/` | |
| `cove test` | build and run the tests of `source/` | error |
| `cove test --bench` | build the tests of `source/` in release and run their benchmarks | error |
| `cove fmt` | rewrite every `.cove` file of `source/` in Cove's layout ([Formatting](#formatting)) | the file only |
| `cove query KIND SUBJECT` | answer a question about the program's names from its index ([Queries](queries.md)) | same, the file after the subject |

Without a file argument, a command works on the project found in the current directory or the nearest parent that has a `cove.project`, so it can run from any subdirectory. Naming a file always selects single-file mode, even inside a project. `cove run` runs the program in the directory `cove` was started from.

Options:

| Option | Meaning |
|---|---|
| `--release` | project only: use the release profile instead of debug |
| `--no-debug-info` | leave out debug information, whatever the profile's `debug_info` says |
| `--cflag FLAG` | an extra flag for the C compiler, given to each compile and to the link; repeatable; the C compiler's target with these flags picks target files (see Finding modules) |
| `--c-visibility V` | `strict` (the default) or `transitive`, overriding the project's `c_visibility`; for a single file, the only way to set it (spec 2.4) |
| `--warn-c-names` | warn at each use of a C name, as `warn_c_names = true` does; for a single file, the only way to turn the warnings on |
| `--warn-unused-imports` | warn about each unused import, list entry or `{ * }`, as `warn_unused_imports = true` does; for a single file, the only way to turn the warnings on |
| `--no-warn-missing-docs` | `cove check` only: no warnings at functions without a doc comment, as `warn_missing_docs = false` does; for a single file, the only way to turn the warnings off |
| `-j N` | `build`, `run` and `test`: compile `N` C files at once (default: one per core) |
| `-Werror` | make cove's warnings errors (for the C compiler's, use `--cflag -Werror`) |
| `--filter TEXT` | `cove test` only: the tests whose `module::name` contains `TEXT`, or just the one named exactly `TEXT` |
| `--timeout N` | `cove test` only: seconds each test may run (default: 10) |
| `--bench` | `cove test` only: run the `[[bench]]` functions instead of the tests, with the release profile, one at a time, with no timeout unless `--timeout` gives one, and print what each prints |
| `--tests` | `cove check` only, in a project: check the test build instead of the program ([Checking](#checking)) |
| `--index` | `cove check` only: also print the editor index on stdout ([The editor index](editor-index.md#the-editor-index)), and after each diagnostic on stderr the fixes Cove knows for it ([Fixes](editor-index.md#fixes)) |
| `--extract K:B:E:FILE` | `cove check` only: print the edits that extract bytes B to E of FILE as K, `variable` or `function`, or with K `inline` those that inline the variable named at byte B, or, as `parameters:<list>`, the parts of each parameter of a list, instead of the index ([The extract query](editor-index.md#the-extract-query)) |
| `--indent N` | `cove check --extract` only: indent the body of a new function by N spaces, or by a `tab` (default: 4) |
| `--entry FILE` | `cove check --index` only: check FILE in place of the program's entry file, and print the index of FILE's own names alone ([One file's index](editor-index.md#one-files-index)) |
| `--names FILE` | `cove check` only: print what each module that an import could name declares, and how FILE comes to write its names, instead of the index ([Names](editor-index.md#names)) |
| `--unsaved` | `cove check`, `cove query` and `cove fmt` only: read unsaved files from stdin and check them instead of the saved ones ([Checking](#checking)); `cove fmt` takes it only with `--print` |
| `--check` | `cove fmt` only: print the files it would change, and write none ([Formatting](#formatting)) |
| `--print FILE` | `cove fmt` only: print `FILE`'s formatted text, and write no file ([Formatting](#formatting)) |
| `--sort-imports` | `cove fmt` only: also sort each file's imports ([Sorting imports](#sorting-imports)) |
| `--only-imports` | `cove fmt` only: sort each file's imports and change nothing else, also where the code below them does not parse ([Sorting imports](#sorting-imports)) |
| `--libraries` | `cove fmt` only: also format the modules read from `COVE_PATH` and the system directory ([Formatting](#formatting)) |
| `--watch` | `build`, `run`, `test` and `check` in a project: run again whenever a watched file changes, until Ctrl+C ([Watching](#watching)) |
| `--root DIR` | single file only: the source root (default: the file's directory) |
| `-d DIR` | single file only: the directory for generated C |
| `-o FILE` | single file only: the executable to write (default: the file's name without `.cove`, in the current directory; a directory of that name, or the source file itself, is an error) |

An option that does nothing for the command is an error, with exit status 2, that names the commands it belongs to, `'-o' belongs to 'cove build'`, or the mode it needs, `'--release' needs a project; a single file has no profiles; '--cflag -O2' builds one optimized`; `cove init` and `cove clean` take none. `--` belongs to `cove run` in a project.

With a file, `cove run` takes its own options before the file, and everything after the file is the program's, `--` included: `cove run --cflag -O2 tool.cove -v` gives the program `-v`.

The C compiler is the `clang` of the LLVM installation that the libclang `cove` was built with comes from, `<llvm bindir>/clang` (`/usr/lib/llvm-20/bin/clang` on Ubuntu), so libclang, which answers Cove's questions about C, and the compiler are one implementation ([rationale](../rationale.md)). `$CC` is not read. A `cc` key in `cove.project` is an error, and so is `--cc`, each saying why. `$PKG_CONFIG` is split into words as a POSIX shell splits them, without expansions.

## Scripts

A file whose first line is an interpreter line runs as a script ([spec 2.1](../spec/2-modules.md#21-placement-rule)):

```sh
#!/usr/bin/env -S cove run
```

`env -S` splits the rest of the line into words, so the line may add options of `cove run`, such as `#!/usr/bin/env -S cove run --cflag -O2`. With a path to `cove` itself, `#!/usr/local/bin/cove run`, Linux passes the rest of the line as one argument, so that line takes no further option. Make the file executable and run it:

```console
$ chmod +x tool
$ ./tool a -v
```

The kernel runs it as `cove run ./tool a -v`, so the program gets `./tool a -v` as its `argv`: `argv[0]` is the path as `cove` received it, the full path when the shell found the script through `PATH`. A file named without `.cove`, such as `tool`, `my-tool` or `backup.sh`, is the module `main` ([spec 2](../spec/2-modules.md)), and its directory is the source root, so `import helper;` finds `helper.cove` beside the script. `cove deps tool` and `cove emit tool` work on it as on any file; `cove build tool` would write the executable over the script, so it needs `-o`.

`cove run` on a file keeps its build in a directory of its own, `$XDG_CACHE_HOME/cove/run/`, or `$HOME/.cache/cove/run/` when `XDG_CACHE_HOME` is unset or not absolute, named by a digest of the file's absolute path:

```text
~/.cache/cove/run/
  size              the bytes of all the directories, and size.lock beside it
  3f9c…e1.lock      the lock two runs of the same file take turns on
  3f9c…e1/
    c/              generated C and cove-generated
    obj/            objects, .d and .sum files, command and objects, as in a project
    bin/tool        the executable, named like the file without .cove
    script          the file's absolute path, written at each run
```

It is built as a project is ([Incremental builds](compiling.md#incremental-builds)), so a second run of an unchanged script runs the Cove frontend but no C compiler: about 35 ms instead of about 170 ms for a hello world with `std::io` (2026-12-26). Two runs of one script wait for each other only while building, never while the programs run. Then `cove` replaces itself with the program, so its exit status, a signal that kills it, its standard input and its process ID are what the caller sees. A program that the kernel starts through an interpreter, as QEMU's user mode runs one built for another architecture, also keeps open the descriptor `cove` read it through, which the interpreter reads it from. So does a program built with a `-fsanitize=` flag, as `cove run --cflag -fsanitize=thread file.cove` builds one, because ThreadSanitizer may start the program again through that descriptor. When the program's dynamic loader or interpreter does not exist, `cove run` says so: `cannot run '<executable>': its dynamic loader or interpreter does not exist`; `cove run` in a project, `--watch` and `cove test` say so too. When neither variable is an absolute path, or the directory cannot be created, as with a `HOME` of `/dev/null`, is on a file system mounted `noexec`, or cannot be locked, on a file system without `flock`, `cove run` builds in a new temporary directory, compiles everything, and removes the directory before the program starts. A report of ThreadSanitizer then shows addresses without functions and lines.

A script is compiled without optimization unless its first line adds `--cflag -O2`: a single file has no profiles.

The directories are pruned as the [C header cache](compiling.md#the-c-header-cache) is: once they hold more than 1 GiB, a `cove run` that compiled something removes directories until they hold at most 768 MiB, before it starts the program. First go those whose script no longer exists, then those of the scripts run longest ago. Removing one only means that its script compiles again. So it does no harm that a script on a file system that is not mounted looks gone, or that a clock set back changes the order.

- A directory that another `cove run` is building in stays. The empty `.lock` files always stay, since a run may be waiting for one.
- A program that is already running goes on when its directory is removed. A debugger or profiler that reads its executable, its C files or its Cove names afterwards no longer finds them; run the script again under it.
- Each run that compiles adds what its directory grew by to `size`. Only when `size` passes 1 GiB, or is missing, does a run measure all the directories, which took 0.17 s for 0.8 GB in 1,840 directories (2026-12-26). A run that compiles nothing neither counts nor prunes.

Deleting `cove/run` is always safe while no `cove run` is building.

Limits: running one script by two spellings of its path (`./tool`, `~/bin/tool`) shares its directory, but the `-I` flag and the `#line` paths follow the spelling, so a change of spelling compiles everything again; a script reached through a symbolic link has the link's directory as its source root.

## Watching

`--watch` keeps `cove build`, `cove run`, `cove test` or `cove check` running on a project: the command runs once, then again each time a watched file changes, until Ctrl+C.

```console
$ cove run --watch -- input.txt
```

| Command line | Each run |
|---|---|
| `cove build --watch --release` | `cove build --release` |
| `cove run --watch -- input.txt` | `cove build`, then the program with `input.txt` |
| `cove test --watch --filter list` | `cove test --filter list` |
| `cove check --watch --tests` | `cove check --tests` |

Only the `--watch` that `cove` reads as the option is left out: one that is an option's value, as in `--cflag --watch`, or a program argument after `--` reaches each run. Any other command with `--watch` is an error, and so are a single file, since `--watch` needs a project, and `--unsaved`, since each run reads the saved files.

The watched files are `cove.project`, every `.cove` and `.h` file under `source/` at any depth, a file or directory whose name starts with `.` skipped with what such a directory holds, and the files the last run read or looked for, which each run writes to `build/watch-files`: every module's file, from `source/`, a `COVE_PATH` entry or the system directory, each path where the import pre-pass looked for a module, found or not, each file a C header's parse read, those of the parse that checks a C library function's header note ([Checking](#checking)) among them, and each file the C compiler included while it decided the `#if` lines, system headers among them. So `source/ffi/glue.h`, the std modules the program imports, a header found through an `-I` flag and a module created where a failed import looked for it are watched, while `source/notes.txt`, an editor's `source/main.cove~` or `source/.#main.cove`, and a module of a `COVE_PATH` entry that nothing imports are not. A run that writes no list, as one that crashes, leaves the last list in force.

A change is a change of a file's contents, a new file or a removed one: `cove` reads the watched files every 250 ms and starts a run once they differ from what the last run started with and two looks in a row agree, so a run starts 250 to 500 ms after the last save, and a save-all of several files gives one run. Touching a file without changing it starts nothing. Each run is the command alone, in a new `cove` with the same options minus `--watch`, started in the same directory, so the incremental build ([Incremental builds](compiling.md#incremental-builds)) and the C header cache keep a run after one edit to the Cove frontend and one C compile. Runs never overlap: a change made during a build or a test run to a file the run before it read starts the next run once that one has ended.

`cove run --watch` builds, then runs the program in the directory `cove` was started from, with the arguments after `--`. On a change it stops the program before building again, with `SIGTERM`, then `SIGKILL` if it has not exited 1 s later, and starts the new build of it once that succeeds. The program shares the terminal with `cove`, so it reads standard input as under `cove run`.

After each run, or in `cove run --watch` after a failed build or once the program has exited, `cove` prints `waiting for changes (exit status N)` on stderr, `N` being the run's exit status or the program's (128 plus the signal number for a program a signal ended). `cove` reads the watched files before it prints that line or starts the program, so every change from then on starts a run. Before each run but the first it prints `changed: ` and the files whose change started it, sorted and separated by `, `, named as in diagnostics: relative to the project directory, or absolute outside it, as `changed: source/main.cove`. On a terminal it clears the screen before each run but the first, keeping the scrollback. Ctrl+C ends `cove`, a run in progress and the program together.

Limits: a header that no run read, outside `source/`, such as one added to an `-I` directory, is not seen until a run reads it, and a file a run read for the first time and that was edited during it, before its `waiting for changes` line, is seen only at its next change. A new file in a directory reached through a symbolic link under `source/` is not seen either, as the walk of `source/` does not follow links. A process the program starts is not stopped with it; a program that catches `SIGINT` outlives Ctrl+C; and a `SIGTERM` sent to `cove` alone, rather than to the terminal's process group, leaves the program running. Watching needs Linux, as `cove` starts each run through `/proc/self/exe`.

## Checking

`cove check` reports what `cove emit` would, without writing any C or compiling it, so an editor can run it as you type and on every save. It alone also warns at each function without a doc comment ([`warn_missing_docs`](projects.md#coveproject)). Before anything else, libclang gives the target with the build's flags (see Finding modules). When a file's preprocessor lines hold a conditional or an `#error`, libclang decides, once the headers are read, which lines they keep, with the build's flags after the module's headers; the answers are kept in the answers cache too, but for a file that tests for another with `__has_include` or `__has_embed`, or reads `__LINE__` there, which is asked in every run. Flags libclang cannot parse stop the check ([spec 2.4](../spec/2-modules.md#24-c-headers-and-the-preprocessor)). What a function-like macro's call is, and how it uses each argument, libclang answers in the module's C file, and its answers are kept in the answers cache, a file per module C file ([The C header cache](compiling.md#the-c-header-cache)), while the module's C file and every file it reads are the same. Among what it reports are a name nothing declares and a call with the wrong number of arguments ([spec 2.4](../spec/2-modules.md#24-c-headers-and-the-preprocessor), [3.4](../spec/3-impl-blocks-and-traits.md#34-calls)). A name no header that Cove reads declares is asked of libclang, after the module's C file, and so is the underlying type of a Cove enum without a fixed one, by its definition, when its type is first needed (a header enum's is read with the header, [spec 7.4](../spec/7-4-lowering.md)); the answers are kept in the answers cache too. When clang records the header of a C library function for such a name used as a value, libclang is asked again, with that header after the module's C file, at each check that reports the name, whether the note then names the header or not; that answer is not kept. When libclang cannot read the module's C file, each such name gets a warning that Cove cannot tell whether it is declared, and only what depends on such an enum's type says it cannot tell. It runs the whole frontend: the import pre-pass, the C headers, both parse passes, declaration collection, name resolution, type checking and, when those find no error, the printing of the C, which finds a few errors of its own, such as two structs that contain each other by value. Its diagnostics are those of the other commands, on stderr in the same format, `path:line:col: severity: message` followed by the source line and a caret; in a project, paths are relative to the project directory. It exits with 0 when there was no error (warnings do not count, unless `-Werror` makes them errors), with 1 when there was one, and with 2 for a command line it rejects.

Where a build stops a module at its first syntax error inside a function body, `cove check` parses every function body, then resolves and type-checks the program without the bodies that failed, so a mistake in one function does not hide the errors of the others. These syntax errors, which typing a statement makes, stop no function body, in a check or a build:

- a member name missing after `.`, `->` or `?.`
- a name missing after `::`
- a `;` missing before a token on a later line, as in `total = f(x)` followed by a line `return total;`
- a named argument's name or `=` missing before `)` or `,`, as in `frame(1, .)`
- in a call's arguments, an operand missing before `)`, `,`, `]` or `;`, as in `add(1 + )`
- a call's `)` missing before `;`, as in `add(1;`

Each is reported as an error, and parsing goes on as if the missing token were there, so the rest of the body keeps its names in the index. A missing name at the end of a line also ends its statement there, unless a bracket the statement opened is still open, so a next line starting with `(`, `*` or `++` is a statement of its own. A `;` missing between two statements on one line, as in `x = 1 y = 2;`, still stops the body. A syntax error outside a function body, such as in a declaration or a struct, a brace without its partner, or a lexical error such as a string without its closing quote, still ends the check once every module's declarations are parsed, as it ends a build. A function whose body failed counts as having none, so an `[[inline]]` call of it also reports that Cove sees no body for it.

`cove check` works on a project or on a single file, like the other commands. In a project it checks the program that `source/main.cove` starts. `cove check --tests` checks the test build instead, as `cove test` would compile it: every `*_test.cove` file and what they import, with the rules of a test build ([spec 7.8](../spec/7-8-tests.md)). A test build does not read `source/main.cove`, so run both to check every file of a project.

The only files `cove check` writes are the files of the C header cache, which every build and check shares, so that a check and a build each reuse what the other read ([The C header cache](compiling.md#the-c-header-cache)). While it asks libclang a question, an empty `cove-c-headers.c` also stands in the build's generated C directory, removed again after the question ([The C header cache](compiling.md#the-c-header-cache)); that directory, in a project the build's own and for a single file the one in `$XDG_CACHE_HOME/cove/run/` that `cove run` would use, may stay behind, empty, with another named `names` in it for the modules it looks for an undeclared name in ([Names](editor-index.md#names)). It writes no generated C, no list of generated files, no object and no lock, so it can run while `cove build` or `cove test` runs in the same project. It reads the files as saved, unless `--unsaved` gives their text.

`cove check --unsaved` reads stdin before it loads anything, for an editor that checks the text it shows. Stdin holds any number of files, each a line `<bytes> <path>` followed by exactly that many bytes of text, at most 64 MiB, with nothing between files; the byte count lets a text hold any byte without escaping, and the path, last on its line, may hold spaces. A module whose file has the same path, symbolic links resolved, is read from that text instead of the disk, and the file on disk is left as it is:

```text
28 /home/u/geo/source/extra.cove
int f() {
    return g();
}
41 /home/u/geo/source/main.cove
...
```

A path is absolute, or relative to the project directory in a project and to the current directory for a single file. A file the check does not load is ignored, and empty stdin checks the saved files. Input that does not follow the format, such as a count larger than the text that follows or than 64 MiB, is an error, and the check stops before it loads anything.

A text may be a C header's too, which libclang then reads in place of the saved header, and the C header cache is read only while each header has the text it recorded. Module search and test discovery find a file that has a text but is not on disk, so a module or test file the editor has not saved yet is checked. Cove's questions about `#if` lines, enum types and names no header declares are libclang's too, so they read the unsaved text.

## Formatting

`cove fmt` lays out Cove code by the Formatting rules of the [code conventions](../conventions/formatting-and-comments.md#formatting). It changes the whitespace between tokens:

- the spaces inside a line, the indentation and the gap before an end-of-line comment;
- line breaks: each statement, declaration, field, enumerator and label starts a line of its own, and every block opens over lines, except an empty one, `{}`. A `{`, and an `else` after a `}`, join the line before them;
- blank lines: it adds one above and below a statement or declaration over several lines, above a `return`, and between the imports and the export lines. It removes all but one of several in a row, any directly after a block's `{` or before its `}`, and any at the start of the file.

It also adds the braces that a one-statement body of `if`, `else`, `for`, `while` or `do` lacks, the one change that adds tokens:

```cove
int sum(Point *ps,size_t n) {
  int total=0;   // running total


  for(size_t i=0;i<n;i++)
      total+=ps[i].x*ps[i].y; // area
  if (total<0) return 0;
  return total;
}
```

becomes

```cove
int sum(Point *ps, size_t n) {
    int total = 0;    // running total

    for (size_t i = 0; i < n; i++) {
        total += ps[i].x * ps[i].y;    // area
    }

    if (total < 0) {
        return 0;
    }

    return total;
}
```

What it leaves alone:

- The order of the imports, unless you ask for it ([Sorting imports](#sorting-imports)).
- The line breaks inside a statement. So a line over 120 characters stays long, and a list you broke over several lines stays that way. A continuation line keeps lining up with the token it lined up with before.
- The blank lines between the groups of a body, which only you can judge.
- The lines that `#if` skips in this build, a `#!` first line and the text of each preprocessor line, which moves to column 1.
- The text of comments. A comment that spans lines moves as a whole, by blanks at the start of its lines only.
- The arguments of an attribute, and the tokens a macro call hands to the preprocessor as they are, such as an argument a macro stringizes.

A comment keeps what it documents. When a line is split, the comment at its end goes to the first declaration that the line declares: `int one() { return 1; } // one` becomes `int one() {    // one`, over three lines. In `enum { LOW = 1, HIGH = 2 }; // the lowest`, the comment goes after `LOW = 1,`. Without a declaration on its line, the comment follows the code it stood after. When a `{` or `{}` joins the line before, a comment after it goes on the next line, with a blank line below it, so that it does not document the function.

A comment with code after it moves with that code. A blank line added above a statement goes above the comment lines directly over it. `{` and `else` do not join the line before when a comment line or a preprocessor line stands between.

A few comments can still lose what they document, or come to document something else:

- one above an unnamed `enum`, `struct` or `union`, or an `impl`, written on one line: it documents the first member only until the block is split, so write it on the member's line or above it;
- one above a line that starts with a `}` or another declaration, when it documents a later declaration on that line;
- one after `[[doc(abs)]]; int z = 0;`: it stays with the doc statement, and `z` loses it;
- one after `int _, int _ = pair(); int kept = 0;`: it goes to the discards, and `kept` loses it;
- one between a `}` and the name after it, as in `} // a` and then `Key; // b`: `// a` comes to document `Key`.

No blank line is added:

- above the first statement of a block or the first after a label;
- above a `case` or `default` label;
- around an import or export line over several lines, except between the last import and the first export line;
- next to a preprocessor line, or to a line that `#if` skips.

A `*` in `a * b` is a multiplication when `a` is a variable and a pointer declaration when `a` is a type, and only the parser can tell which. So `cove fmt` runs the front end that `cove check` runs, through both parse passes and the collection of declarations, and formats only a program that gets there without an error. Otherwise it reports the errors as `cove check` does, writes nothing, and adds `cove: note: nothing is formatted: cove fmt needs a program that parses`.

In a project, `cove fmt` formats every `.cove` file of `source/`, test files included, each read as its own build reads it. Of a module with [target files](projects.md#finding-modules), it formats the file the build's target reads, and after formatting it names in a note, with the reason, each file of `source/` that no module of the run is in, such as another target's file or one whose name cannot be a module's; `--cflag --target=<triple>` formats another target's. With a file, it formats that file only, not the modules it imports. `--libraries` also formats the modules the run reads from `COVE_PATH` and the system directory.

| Command | Writes | Prints | Exit status |
|---|---|---|---|
| `cove fmt` | each file whose text changes | the path of each, sorted, one per line | 0 |
| `cove fmt --check` | nothing | the path of each file that would change | 1 if any would, else 0 |
| `cove fmt --print FILE` | nothing | `FILE`'s formatted text | 0 |
| any of them, after an error | nothing | the errors and the note | 1 |

`--check` and `--print` exclude each other. `--print` takes a file the run formats; any other is an error. `--unsaved` reads the files' text from stdin as for [`cove check`](#checking), and needs `--print`, so `cove fmt` never writes text an editor has not saved. VS Code's Format Document runs it that way ([Formatting in VS Code](../editors/checking-and-navigation.md#formatting)).

Before it writes or prints a file, `cove fmt` lexes its own output and compares it with the input: the same tokens, with the added braces, and the same comments. A difference would be a bug in `cove fmt`, which it reports, `cove fmt cannot format '<path>': its formatted text reads differently at line <n>, ...`, leaving that file as it was.

A file that cannot be written whole, as on a full disk, is the error `cannot write '<path>': <reason>` and keeps its old text. `cove fmt` writes the new text to a file beside it first, so it cannot format a file in a directory where you may not create one.

A body that has a conditional preprocessor line such as `#if` inside it gets no braces, since braces around the branch this build reads would close inside one branch of the `#if`. `cove fmt` warns at the body's head instead: `cove fmt adds no braces around this body, as preprocessor lines stand inside it; add them in every branch by hand`.

A macro argument that the macro both uses as a value and stringizes, as `assert` does with its condition, is formatted like other code. The text the macro makes of it then shows the formatted spacing, so `assert(a==b)` reports `a == b` once formatted.

### Sorting imports

`cove fmt --sort-imports` formats each file and sorts its import section. `cove fmt --only-imports` sorts and lays out the import section, and changes nothing below it but the blank lines directly above the code, of which it leaves one. Plain `cove fmt` never moves an import or a name.

```cove
import util;
import c "b.h";
/* The application */
// for its tables
import app { two, one, Two };
import std::io { printf, File, open_file as open };
import ext::glfw;
import std::error;    // Error
import c "a.h";

export { util::util_v, app::two };
export std::io;
```

becomes

```cove
import std::error;    // Error
import std::io { File, open_file as open, printf };

import ext::glfw;

/* The application */
// for its tables
import app { Two, one, two };
import util;

import c "b.h";
import c "a.h";

export std::io;
export { app::two, util::util_v };
```

The sorted section has five parts, with one blank line between them and none inside them:

1. The modules of `std`.
2. The modules of `ext`, also those of a directory `ext/` of your own.
3. The other modules.
4. The `import c` lines. They keep the order you wrote, since a header can change what a later one means. Sorting the other lines never changes a program ([spec 2.4](../spec/2-modules.md#24-c-headers-and-the-preprocessor)).
5. The export lines: first those that pass on a module, then `export c`, then the lists.

Lines and the names inside `{ }` are in alphanumerical order: digits, uppercase letters, `_`, lowercase letters. A number compares by its value, so `int8_t` comes before `int16_t`. A name with `as` is sorted by the name before it. The commas and line breaks of a list stay where they are. A list with a comment inside keeps its order, because Cove cannot tell whether the comment is about one name or about several.

#### Comments among the imports

Each comment either belongs to a line and moves with it, or is a heading. A heading goes to the top of the part that holds the line below it.

| Comment | Is |
|---|---|
| `//` lines directly above an import or export line | that line's |
| a comment after the `;`, on the same line, with no code after it | that line's |
| `/* … */` before an import, on the same line | that import's |
| `/* … */` on lines of its own | a heading |
| `//` lines with a blank line or a heading below them | a heading |
| a comment below the last line of the section | not moved |

Comments above the first import may be about the whole file, and Cove cannot tell those from a comment about the first import. So these stay at the top of the file, with anything above them:

- a `#!` line;
- the comment that starts the file, such as the license, unless the first import is on its last line;
- every `/** … */` comment, which may be the module doc comment;
- every `//` comment.

If another import becomes the first one, `cove fmt` puts a blank line below the comments that stay. A `/** … */` comment that moves to the top of a file without a module doc comment becomes the module doc comment.

#### Sorting in scripts and editors

| Command | Needs | Changes |
|---|---|---|
| `cove fmt --sort-imports` | a program that parses, as `cove fmt` does | the imports and the layout |
| `cove fmt --only-imports` | that every import can be read and its module is found | the import section only |
| either with `--check` | the same | nothing; it lists the files that would change, with status 1 |
| either with `--print FILE` | the same | nothing; it prints `FILE`'s text |

Of the two options, the last one you give wins. When `--only-imports` cannot run, it reports the errors and adds `cove: note: no imports are sorted: cove fmt --only-imports needs every import read and its module found`. In VS Code, Organize Imports and Sort Imports run `--only-imports` ([Sort Imports](../editors/imports-and-completion.md#sort-imports)).

Before `cove fmt` writes a sorted file, it compares the words and comments of the import section with those it read. A difference would be a bug in `cove fmt`, which it reports, and it leaves the file as it was.
