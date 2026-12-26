# Scripts

A file whose first line is `#!/usr/bin/env -S cove run` runs as `./tool`, and `cove` keeps its build, so a second run starts no C compiler. Rules: [spec 2.1](../spec/2-modules.md#21-placement-rule) and [Scripts](../build/commands.md#scripts).

```cove
#!/usr/bin/env -S cove run
import std::io;

int main(int argc, char **argv) {
    io::printf("%d arguments, first %s\n", argc - 1, argc > 1 ? argv[1] : "none");

    return 0;
}
```
```console
$ chmod +x count
$ ./count a -v
2 arguments, first a
```

**Why.** A small tool should not need a project or a build line. It should still get the optimizing C compiler, which an interpreter for C would give up. Cove keeps the build and reuses it as it does a project's. So a second run of a hello world with `std::io` takes about 20 ms instead of about 90 ms, in plan `shebang-scripts`'s measurements (2026-11-27, a release build). `cove` replaces itself with the program, so a shell, `make` or `systemd` sees the program's exit status and signals. It does not see those of a `cove` process waiting beside it.

**Cost.** Nothing in the language or in the generated C: Cove skips the interpreter line like a comment, and C rejects `#!` anyway. The first run compiles everything. Each later run still parses, checks and writes the C. Each script keeps a directory under `$XDG_CACHE_HOME/cove/run/`, which `cove run` prunes above 1 GiB ([Scripts](../build/commands.md#scripts)).

**Not chosen.**

- A cache that skips the Cove frontend for an unchanged script: it would save under 10 ms of a run's 20 ms in the same measurements, with a second rule for staleness beside the incremental build's.
- Keeping `cove`'s options after the file: `cove` would take a script's own `--release` or `-j`.
- Dropping a `--` right after the file: `./tool -- -file` would reach the program as `-file`, which its option parser reads as an option.
- A second executable name, `cove-script`, chosen through `argv[0]`: deferred until the argument rule proves awkward.
