# Scripts

Through `cove run`, a first `#!` line skipped, no second executable name.

## Decisions

Scripts (user decisions, 2026-11-27): scripts work through `cove run`, with no second executable name (`cove-script` checked through `argv[0]`) and no detection of how cove was started (`AT_EXECFN`), either possible later.

Pruning (user decisions, 2026-12-26, plan run-cache-pruning): above the header cache's `CACHE_LIMIT` a `cove run` that compiled removes directories of `cove/run/` down to `CACHE_KEEP`, first those whose script is gone, then those run longest ago; one that another run is using is skipped; a run of an unchanged script costs nothing measurable extra.

## Plan choices

Plan choices, not the user's and open to change: the lexer skips a first `#!` line in every file; an entry file without `.cove` is the module `main`, for every single-file command; with a file, `cove run`'s options go before it and everything after it, `--` included, is the program's; the build is kept in `<cache home>/cove/run/<digest>/`, built by `compile_incrementally`, the executable in `bin/`, a temporary directory when no cache home is usable; a `flock` per script held only while building; cove replaces itself with the program by `fexecve`, with the descriptor closed at the exec, and again with it left open when the kernel refuses that to an interpreter (a `#!` line, `binfmt_misc`'s QEMU), so such a program inherits it; an `ENOENT` after that names the program's dynamic loader or interpreter, as does an `ENOENT` of `execvp` for a program that exists, in a project's run, `--watch` and `cove test` (constant-placement-and-simd-checks plan, 2026-12-05; extended by the coordinator that day); `cove build` refuses to overwrite the source; no profiles for scripts. Pruning: the file `size` holds the total, so that only a run that passes the limit measures every directory; a directory was last run at the newest modification time in it, which `script`, written at each run, sets, so directories from before it need no rule of their own; lock files stay, as removing one that a run waits for would let two runs hold the lock; no message, and no setting for the limit.

Plan choices, not the user's and open to change (plan `run-tsan-and-messages`, 2026-12-29; the user asked for the fix, wording and design are the plan's): where a flag of the link starts with `-fsanitize=`, whichever sanitizer it names, the descriptor stays open at the exec, since ThreadSanitizer's runtime starts the program again by the path the kernel gave it, `/dev/fd/<n>`. Any other program still inherits none. Running the executable by its path instead would let another run replace or remove it between the two starts, and a temporary directory would have to outlive the program.

From the vector-operand-errors plan (`plans/implemented/vector-operand-errors.md`, 2026-12-29; the user asked for the hint, wording and design are the plan's), open to change: `--release` on a single file names `--cflag -O2`, the release profile's default flag. Unlike a release build, it keeps the asserts, which `--cflag -DNDEBUG` removes; the message leaves that out.

## Known gaps

- `size` misses the empty directories that `cove check` makes for a file and what a killed `cove run` compiled, until a run measures all directories.
- `cove run` names its build directory by the source file's absolute path, but the key and the commands hold the source root as spelled (`-I p` or `-I .`), so running one file by two spellings compiles it again whenever the spelling changes (`gap:root-spelled-another-way`).
- Where `cove run` builds in a temporary directory, as without a cache home, ThreadSanitizer's reports show addresses without functions and lines, since the executable they would be read from is removed before the program starts.
