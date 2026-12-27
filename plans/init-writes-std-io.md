---
depends-on: [book-of-cove-pilot]
---

# `cove init` Writes a Program That Uses std::io — Implementation Plan

## Overview

`cove init` writes a `source/main.cove` that imports C's `stdio.h` and calls `printf`. After this change it writes the first program of The Book of Cove, which imports `std::io` and calls `io::write_line`. The user asked for this on 2026-12-27, before Part 2 of the book is written.

The change is the text of `MAIN_TEMPLATE` in [src/project/init.cpp:21](src/project/init.cpp#L21), its test, one page of the build reference, and the book's chapter [A first project](docs/book/a-first-project.md). That chapter tells the reader to replace the generated program today. Afterwards it uses the program as it is.

**Budget, net growth at most:** `src/` 1 line (the blank line in the template), tests 4 lines, `docs/` 0 lines (the chapter gets shorter), `.agents/ssot/` 2 lines.

---

## Architecture Decisions

### The template is the book's first program

The generated file is the program of [docs/book/hello-cove.md](docs/book/hello-cove.md) without its `// hello.cove` comment, so a reader who comes from that chapter knows every line of it:

```cove
import std::io;

int main() {
    io::write_line("Hello, Cove");

    return 0;
}
```

It keeps `io::write_line` rather than importing `write_line` by name, as the book does.[^long-form] The output changes from `hello cove` to `Hello, Cove`.

The precedent is `MAIN_TEMPLATE` itself: one string constant that `init_project` writes ([src/project/init.cpp:91](src/project/init.cpp#L91)). Only its text changes.[^why-c]

### `cove init` does not look for the standard library

A `cove` whose standard library is missing still creates the project. The first `cove run` then says exactly what is missing and where it looked:

```text
source/main.cove:1:1: error: cannot find module 'std::io' (looked for '/opt/lib/cove/std/io.cove')
```

The old template built without the library, so this case is new. The message is exact, so `init` gets no check of its own.[^no-std]

### The chapter runs the generated program

[A first project](docs/book/a-first-project.md) no longer shows a program. Its `console` blocks run what `cove init` wrote, so `make test` checks the template against the page. `Running it` moves before `Settings`, so that the reader runs the project straight after making it.

---

## Ordered Implementation Steps

1. **Test first: [tests/project/test_init.sh:22](tests/project/test_init.sh#L22).** Replace the line `(cd demo && prints "hello cove" "$COVE" run)` with:

    ```sh
    # The program it writes is Cove's own: no warning, and in cove fmt's layout.
    (cd demo && prints "Hello, Cove" "$COVE" run && "$COVE" check -Werror && "$COVE" fmt --check)
    grep -qx 'import std::io;' demo/source/main.cove
    ```

    Run `make test ONLY='project/test_init'`. It must fail, with `expected … to print: Hello, Cove`, `got: hello cove`.

2. **The template: [src/project/init.cpp:21-27](src/project/init.cpp#L21).** Make it:

    ```cpp
    constexpr const char *MAIN_TEMPLATE = R"(import std::io;

    int main() {
        io::write_line("Hello, Cove");

        return 0;
    }
    )";
    ```

    In the file, the lines after the first start at column 1, as today. Run `make test ONLY='project/test_init project/test_lost_writes'`; both pass. `test_lost_writes` also runs `cove init`, but reads nothing of the program's text.

3. **Build reference: [docs/build/projects.md:10](docs/build/projects.md#L10).** Change the output `hello cove` to `Hello, Cove`.

4. **The chapter: [docs/book/a-first-project.md](docs/book/a-first-project.md).** Replace everything from the paragraph that starts ``` `source/main.cove` already has ``` (line 16) up to, not including, `## Keeping the code tidy` (line 78) with:

    ````markdown
    `source/main.cove` already has a program in it. It is the one from the last chapter, without the comment at the top.

    When this book shows a file of a project, the comment names the file from `source/`: `// main.cove` stands for `source/main.cove`.

    ## Running it

    In a project, `cove run` needs no file name. It works from any directory inside the project:

    ```console
    $ cove run
    Hello, Cove
    $ cove run --release
    Hello, Cove
    ```

    The two runs print the same, but they build the program in different ways:

    - `cove run` makes the **debug build**. It is quick to make. It also has extra checks in the standard library, which can stop the program when you use a function wrongly. Use it while you write.
    - `cove run --release` makes the **release build**. It takes longer to make, and the program runs faster.

    ## Settings

    Open `cove.project` and add the last two lines shown here:

    ```toml
    [project]
    name = "hello"

    [build]
    cflags = ["-Wall"]
    ```

    `cflags` holds options for the build, and the option `-Wall` asks for more warnings. A **warning** points at something that is allowed but is probably a mistake. The program still runs. An **error** is something that Cove can't build, so nothing runs until you fix it.

    ## Reading an error

    Everyone forgets a semicolon now and then. In `source/main.cove`, remove the one after `"Hello, Cove")` and run the program again:

    ```text
    source/main.cove:6:5: error: expected ';' after expression, found 'return'
        6 |     return 0;
          |     ^
    ```

    The message starts with the place: the file, line 6, character 5. Then it says what is wrong, and shows the line with a `^` under the character.

    Line 6 looks fine, and it is. The semicolon is missing from line 4, but Cove noticed only when it met `return` where a semicolon should be. When the marked line looks right, look at the code before it.

    ````

    Leave the start of the page, `Keeping the code tidy`, the exercise and the last lines as they are. Put the semicolon-less program through `build/release/cove run` in a fresh `cove init` project, and compare its message with the `text` block, which `make test` does not run.

    Then run `make test ONLY='docs/book/a-first-project.md*'`. The `:console` check must pass.

5. **Other places that show the program.** Run `grep -rniE 'hello cove|Hello from a project' README.md docs src tests editors tools Dockerfile .github`. Expect no match.[^places]

6. **Record the decision: [.agents/ssot/docs-writing.md:25](.agents/ssot/docs-writing.md#L25).** After the list of the book's six parts, before `## Plan choices`, add this paragraph with a blank line around it:

    ```markdown
    `cove init` writes a program that uses `std::io` instead of C's `printf` (user decision, 2026-12-27), so that a newcomer's first project is Cove. That it is the book's first program, which [A first project](../../docs/book/a-first-project.md) runs as written, is a plan choice of `plans/implemented/init-writes-std-io.md`.
    ```

    In the index, [.agents/ssot/README.md:115](.agents/ssot/README.md#L115), add ``, and `cove init` writes its first program`` after `its pilot Part 1 and the grep chapter`.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `tests/project/test_init.sh` |
| Modify | `src/project/init.cpp` |
| Modify | `docs/build/projects.md` |
| Modify | `docs/book/a-first-project.md` |
| Modify | `.agents/ssot/docs-writing.md` |
| Modify | `.agents/ssot/README.md` |

---

## Expected Behaviour

| Case | Result | Checked by |
|---|---|---|
| `cove init demo`, then `cove run` in it | prints `Hello, Cove` | `test_init.sh` |
| `cove check -Werror` and `cove fmt --check` in the new project | both succeed and print nothing | `test_init.sh` |
| `cove run --release` in the new project | prints `Hello, Cove` | the chapter's `:console` check |
| `cove init` where `source/main.cove` exists | the file is left as it is | unchanged code |
| `cove run` in the new project, standard library missing | `cannot find module 'std::io' (looked for '…')`, exit status 1 | by hand |

---

## Verification

- `make test ONLY='project/test_init project/test_lost_writes docs/build/projects.md docs/book/* site'`. The guessing game and the grep chapters also start with `cove init`, and replace the program as before.
- The missing library, by hand: copy `build/release/cove` alone to `<empty directory>/bin/cove`, and run `init` and `run` with it.
- The full `make test` runs once, at the end of the chain of plans, not here.

---

## Critical Files

- [src/project/init.cpp](src/project/init.cpp): the template and `init_project`.
- [docs/book/hello-cove.md](docs/book/hello-cove.md): the program the template copies.
- [tests/run.sh:758](tests/run.sh#L758): `check_transcript`, which runs a chapter's `console` blocks in one directory.
- [WRITING.md](WRITING.md): the rules for the chapter's text.

## Non-Goals

- **Options or other templates for `cove init`.** Nobody asked for them.
- **The guessing game and grep chapters.** They replace `source/main.cove` with their own programs, which stays right.
- **`plans/implemented/`.** Old plans show the old program, and stay as written.

## Notes

[^long-form]: The user asked for a hint at `import std::io { write_line };`, and the chapter before this one gives it.
    The book mostly keeps `io::`, so that a reader sees where each function comes from. The generated program follows it.

[^why-c]: No recorded decision chose C. `plans/implemented/project-mode.md` lists the template without a reason, and
    `.agents/ssot/` does not mention it. `cove init` was committed on 2026-11-11, and `std::io` first on 2026-11-18, so
    there was no `std::io` to use.

[^no-std]: Tried on 2026-12-27 with a copy of the release `cove` alone in a directory: the new program gives the
    message, the old one builds. `make install` and the container image put the library where `cove` looks, and a
    checkout's `make` links it there, so only a binary copied by itself meets this. Such a `cove` cannot build most Cove
    programs anyway. A check in `init` would repeat the module search's answer in a second place.
    The first build in a new project also takes longer, as it compiles the library's modules: 0.24 s against 0.08 s
    with the release `cove` and warm header caches. The `debug_checked` build that the README's quick start uses took
    3.4 s.

[^places]: Searched on 2026-12-27. `README.md`, `docs/tour.md` and `docs/from-c/adopting-cove.md` name `cove init`
    without showing the program or its output. `architecture/7-driver.md` and the comment in `src/project/init.h` name
    the files it writes, not their text. The Dockerfile only installs git for it, and no CI workflow runs it.
