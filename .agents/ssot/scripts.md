# Scripts

Through `cove run`, a first `#!` line skipped, no second executable name.

## Decisions

Scripts (user decisions, 2026-11-27): scripts work through `cove run`, with no second executable name (`cove-script` checked through `argv[0]`) and no detection of how cove was started (`AT_EXECFN`), either possible later.

## Plan choices

Plan choices, not the user's and open to change: the lexer skips a first `#!` line in every file; an entry file without `.cove` is the module `main`, for every single-file command; with a file, `cove run`'s options go before it and everything after it, `--` included, is the program's; the build is kept in `<cache home>/cove/run/<digest>/`, built by `compile_incrementally`, the executable in `bin/`, a temporary directory when no cache home is usable; a `flock` per script held only while building; cove replaces itself with the program by `fexecve`; `cove build` refuses to overwrite the source; no eviction of old directories and no profiles for scripts.

## Known gaps

- `cove run` names its build directory by the source file's absolute path, but the key and the commands hold the source root as spelled (`-I p` or `-I .`), so running one file by two spellings compiles it again whenever the spelling changes.
