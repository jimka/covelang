# Finding memory mistakes

Cove doesn't notice when you use memory after freeing it. A tool called **AddressSanitizer** does. This program has such a mistake:

```cove
// broken.cove
import std::error { Error };
import std::io;
import std::string { Str, String };

int main() {
    String text, Error e = String::from("Remember to water the plants.");

    if (e.failed()) {
        return 1;
    }

    Str view = text.as_str();
    text.free();
    io::write_line(view);

    return 0;
}
```

It prints `view` after freeing the text that `view` looks at. Cove builds it without a warning. The line it prints is different each time: it may begin with nonsense, or look right.

## Asking for a report

An option builds the program with extra checks. Put it before the file's name:

```text
$ cove run --cflag -fsanitize=address broken.cove
ERROR: AddressSanitizer: heap-use-after-free on address 0x742e567e0040 …
READ of size 29 …
    #3 … in main broken.cove:15
freed by thread T0 here:
    #4 … in main broken.cove:14
previously allocated by thread T0 here:
    #6 … in main broken.cove:7
```

The real report is much longer. This one keeps only the lines that matter, and shortens them. Read a report in two steps:

1. The first line names the mistake: `heap-use-after-free`.
2. Then look for the name of your own file. Here the text was used on line 15, freed on line 14, and made on line 7. **Allocated** means that the program got the memory there. The long numbers are addresses, and you can skip them.

To repair the program, remove `text.free();`, and write `defer text.free();` right after the line that makes the text.

## What it finds

| Mistake | The debug build | With the option |
| --- | --- | --- |
| Using a text after freeing it | nonsense, or looks right | stops, names the lines |
| Freeing one text through two variables | stops, names no line | stops, names both lines |
| Using a pointer into a list that has grown | often looks right | stops, names the line |
| Returning a view of a function's own buffer | nonsense, or looks right | stops, names the line |
| Following a null pointer | `Segmentation fault` | stops, names the line |
| A position in square brackets past the end of a slice, a `Str` or a list | stops, names the line | the same |
| Forgetting `free()` | nothing | often missed; the setting below helps |

In a project, use the same option without a file name: `cove run --cflag -fsanitize=address`. Use it with the debug build. The program runs more slowly with it, and in the release build it finds less.

If the build can't find `libclang_rt.asan`, install it on Ubuntu with `sudo apt install libclang-rt-20-dev`.

## Finding a leak

The option also reports memory that you never freed, but alone it misses many cases. A setting makes it look more closely. Type it once in your terminal, and then run the program as before:

```text
export LSAN_OPTIONS=use_stacks=0:use_registers=0
cove run --cflag -fsanitize=address greeting.cove
```

The setting holds until you close the terminal. With it, the tool found every leak that we put into the programs of this book. [Optimized code, debug builds and sanitizers](../profiling.md#optimized-code-debug-builds-and-sanitizers) explains what it does.

To try it, remove `name.free();` from `greeting.cove`, and type a name of more than 22 letters. The report begins with `ERROR: LeakSanitizer: detected memory leaks`. It names the line that got the memory, as nobody can point at the line you forgot.

## What it can't see

- It checks only what the program does in that run. So try the unusual cases too.
- It misses the use of a freed text of up to 22 bytes, since that lies inside its `String`.

So no report doesn't mean that there is no mistake.

## Exercises

1. Repair `broken.cove`, and run it with the option again.
2. In `contacts.cove`, remove the test for null and search for someone who isn't there. Which line does the report name?

[Testing](../build/testing.md) shows how to give such an option to your tests.

Next: [A to-do list](a-to-do-list.md)
