# A first project

One file is enough for a small program. A larger program is easier to keep in a **project**, a directory that `cove` knows how to build. `cove init` makes one:

```console
$ cove init hello
created project 'hello'
$ cd hello
```

Two files in the new directory matter now:

- `cove.project` holds the project's settings.
- `source/main.cove` holds the program. Every project starts there.

`source/main.cove` already has a small program in it, which prints with a function from C, another language. Replace all of it with this:

```cove
// main.cove
import std::io;

int main() {
    io::write_line("Hello from a project");
    io::write_line("It lives in source/main.cove");

    return 0;
}
```

The first line says `main.cove`, not `source/main.cove`, because a project's files are named from `source/`. The rest of the book does the same.

## Settings

Open `cove.project` and add the last two lines shown here:

```toml
[project]
name = "hello"

[build]
cflags = ["-Wall"]
```

`cflags` holds options for the build, and the option `-Wall` asks for more warnings. A **warning** points at something that is allowed but is probably a mistake. The program still runs. An **error** is something that Cove can't build, so nothing runs until you fix it.

## Running it

In a project, `cove run` needs no file name. It works from any directory inside the project:

```console
$ cove run
Hello from a project
It lives in source/main.cove
$ cove run --release
Hello from a project
It lives in source/main.cove
```

The two runs print the same, but they build the program in different ways:

- `cove run` makes the **debug build**. It is quick to make. It also has extra checks in the standard library, which can stop the program when you use a function wrongly. Use it while you write.
- `cove run --release` makes the **release build**. It takes longer to make, and the program runs faster.

## Reading an error

Everyone forgets a semicolon now and then. Remove the one after `"Hello from a project")` and run the program again:

```text
source/main.cove:6:5: error: expected ';' after expression, found 'io'
    6 |     io::write_line("It lives in source/main.cove");
      |     ^
```

The message starts with the place: the file, line 6, character 5. Then it says what is wrong, and shows the line with a `^` under the character.

Line 6 looks fine, and it is. The semicolon is missing from line 5, but Cove noticed only when it met `io` where a semicolon should be. When the marked line looks right, look at the line before it.

## Keeping the code tidy

`cove fmt` tidies the spaces and the indentation in your files, and prints the names of the files it changed. The program still does the same.

## Exercises

1. Remove a double quote, then a closing brace, then the `import` line. Put each back before you remove the next. Read each message: where does it point, and what does it say?

[Projects and packages](../build/projects.md) lists every setting, and [The command line](../build/commands.md) every command.

Next: [Variables and numbers](variables-and-numbers.md)
