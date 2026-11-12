# Building Cove Programs

`cove` builds either a project or a single file. A project is a directory with a `cove.project` file and its sources in `source/`; a single file is a `.cove` file named on the command line, together with the modules it imports.

## Creating a project

```
$ cove init hello
created project 'hello'
$ cd hello
$ cove run
hello cove
```

`cove init [DIR]` creates a project in `DIR`, or in the current directory without one. The project's name is the directory's name. It writes `cove.project` and `source/main.cove`, adds `/build/` to `.gitignore`, and runs `git init` unless the directory is already inside a git repository or git is not installed. It never overwrites an existing `cove.project` or `source/main.cove`.

A project name uses letters, digits, `_` and `-`, and is not `c` or `obj`.

## Layout

```
hello/
  cove.project           settings
  source/main.cove       the entry module, main
  source/net/greet.cove  module net::greet
  build/debug/           output of the debug profile
    c/                   generated C
    hello                the executable
  build/release/         output of the release profile
```

Module names are paths relative to `source/`. The entry is always `source/main.cove`.

## cove.project

```
[project]
name = "hello"

[build]
cc = "clang"                  # the C compiler
cflags = ["-Wall"]            # compile flags for every profile
ldflags = []                  # link flags for every profile
libs = ["pthread"]            # linked as -lpthread

[profile.release]
cflags = ["-O2", "-DNDEBUG"]
```

The file is a small subset of TOML, read line by line. A line is blank, a `# comment`, a `[section]` header, or `key = value`, and a comment may follow a header or a value. A value is a `"string"`, in which `\"` and `\\` are the only escapes, or a list of strings on one line, which may end with a comma. Unknown sections and keys are errors, so that a misspelled key does not silently do nothing. A repeated key replaces the earlier value.

| Section | Key | Value | Default |
|---|---|---|---|
| `[project]` | `name` | string, required | |
| `[build]` | `cc` | string | `$CC`, else `cc` |
| `[build]` | `cflags`, `ldflags` | list | `[]` |
| `[build]` | `libs` | list of library names | `[]` |
| `[profile.debug]` | `cflags`, `ldflags` | list | `["-g", "-O0"]`, `[]` |
| `[profile.release]` | `cflags`, `ldflags` | list | `["-O2"]`, `[]` |

A profile key replaces that profile's default rather than adding to it.

## Commands

| Command | In a project | With a file |
|---|---|---|
| `cove` | `cove build` | |
| `cove init [DIR]` | create a project | |
| `cove deps` | print the module graph and build order | same |
| `cove emit` | write the C to `build/<profile>/c` | write the C to `cove-out` or `-d DIR` |
| `cove build` | build `build/<profile>/<name>` | build the file's name without `.cove`, or `-o FILE` |
| `cove run [-- args]` | build, then run the program with `args` | build in a temporary directory and run |
| `cove clean` | remove `build/` | |

Without a file argument, a command works on the project found in the current directory or the nearest parent that has a `cove.project`, so it can run from any subdirectory. Naming a file always selects single-file mode, even inside a project. `cove run` runs the program in the directory `cove` was started from.

Options:

| Option | Meaning |
|---|---|
| `--release` | project only: use the release profile instead of debug |
| `--cc CMD` | the C compiler, which may have several words, such as `"ccache cc"` |
| `--cflag FLAG` | an extra compile flag; repeatable |
| `-Werror` | make cove's warnings errors (for the C compiler's, use `--cflag -Werror`) |
| `--root DIR` | single file only: the source root (default: the file's directory) |
| `-d DIR` | single file only: the directory for generated C |
| `-o FILE` | single file only: the executable to write |

The C compiler is `--cc`, else `[build] cc`, else `$CC`, else `cc`.

## The compile command

All generated C files are compiled and linked in one compiler call, run from the project directory:

```
cc -std=c2x -I build/debug/c -I source <cflags> build/debug/c/*.c -o build/debug/hello <ldflags> -lm
```

`<cflags>` are `[build] cflags`, then the profile's `cflags`, then each `--cflag`. `<ldflags>` are `[build] ldflags`, then the profile's `ldflags`, then `-l<name>` for each of `libs`. In single-file mode the command is the same with the single file's directories and only the `--cflag`s.
