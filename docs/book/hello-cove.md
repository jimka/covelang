# Hello, Cove

A Cove program is a text file. The smallest useful one prints a line. Save this as `hello.cove`:

```cove
// hello.cove
import std::io;

int main() {
    io::write_line("Hello, Cove");

    return 0;
}
```

Open a terminal in the directory where you saved it, and run it:

```console
$ cove run hello.cove
Hello, Cove
```

`cove run` translates the program to machine code, the instructions that the processor understands, and then starts it. If Cove finds a mistake that it can't get past, it tells you, and nothing starts.

## Line by line

- **`// hello.cove`** is a comment. Cove skips everything from `//` to the end of the line. In this book, the first line of a program names the file to save it in.
- **`import std::io;`** brings in a part of the **standard library**, the code that comes with Cove. `std` is the library, and `io` is its part for input and output: reading and printing.
- **`int main()`** begins a **function**, a piece of code with a name. Every program starts in the function called `main`. The `int` says that it hands back a whole number when it ends.
- **`{`** and **`}`** mark where the function's code begins and ends. The code runs from top to bottom.
- **`io::write_line("Hello, Cove");`** prints a text and ends the line. `write_line` is a function too, and `io::` says where it comes from. Text goes between double quotes; single quotes mean something else.
- **`return 0;`** ends the program. The 0 tells the system that all went well.

Each instruction ends with a semicolon. The indentation is for people: Cove goes by the braces and the semicolons.

## Shorter names

You don't have to write `io::` every time. List the names you want in braces after the import, and use them as they are:

```cove
import std::io { write_line };

int main() {
    write_line("Hello, Cove");

    return 0;
}
```

To list several names, put commas between them. Names that you don't list still work with `io::` in front.

This book mostly keeps `io::`, so that you can see where each function comes from. In your own programs, use the form you find easier to read.

## Exercises

1. Print a second line with your name.
2. Change the program to the shorter form, and run it again.

[std::io](../std/io.md) lists what else can be printed and read, and [The command line](../build/commands.md) describes `cove run`. Both are for looking things up, and assume more than you know so far.

Next: [A first project](a-first-project.md)
