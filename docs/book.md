# The Book of Cove

This book teaches Cove from the beginning. You should have written small programs in some language before, in Python or JavaScript for example. You don't need to know C, or anything about memory or pointers. The book explains those when you meet them.

Each chapter has one idea, a small program and what it prints. Type the programs in and change them, as that is how the ideas stick. Most chapters end with an exercise or two.

If you already write C, [A Tour of Cove](tour.md) is the quicker way in.

## Before you start

You need a Linux machine, a terminal and a text editor. On Ubuntu 24.04 or later, these commands install Cove:

```sh
sudo apt update
sudo apt install git make clang-20 libclang-20-dev llvm-20-dev
git clone https://github.com/jimka/covelang.git
cd covelang
make PROFILE=release
sudo make PROFILE=release install
```

Then check that your terminal finds it. `cove help` lists its commands. The [README](../README.md#install) says more about what Cove needs.

[Editors and debugging](editors.md) shows how to set up VS Code, which then marks mistakes as you type.

## The chapters

The book has six parts. Each leads up to a larger program that uses what you have learned.

### Part 1: First steps

1. [Hello, Cove](book/hello-cove.md)
2. [A first project](book/a-first-project.md)
3. [Variables and numbers](book/variables-and-numbers.md)
4. [Functions](book/functions.md)
5. [Making choices](book/making-choices.md)
6. [Repeating](book/repeating.md)
7. [Arrays and slices](book/arrays-and-slices.md)
8. [Text](book/text.md)
9. [Reading input](book/reading-input.md)
10. [A guessing game](book/a-guessing-game.md)

### Part 2: Data and memory

1. [Structs](book/structs.md)
2. [Methods](book/methods.md)
3. [Pointers](book/pointers.md)
4. [Null pointers](book/null-pointers.md)
5. [Memory](book/memory.md)
6. [Cleaning up with defer](book/cleaning-up.md)
7. [Text that grows](book/text-that-grows.md)
8. [Lists](book/lists.md)
9. [Freeing it all at once](book/freeing-all-at-once.md)
10. [Finding memory mistakes](book/finding-memory-mistakes.md)
11. [A to-do list](book/a-to-do-list.md)

### Part 3: Larger programs

1. [Modules](book/modules.md)
2. [Errors](book/errors.md)
3. [The command line](book/the-command-line.md)
4. [Writing files](book/writing-files.md)
5. [Reading line by line](book/reading-line-by-line.md)
6. [Reading a whole file](book/reading-a-whole-file.md)
7. [Directories](book/directories.md)
8. [Tests and benchmarks](book/tests-and-benchmarks.md)
9. [A small grep](book/a-small-grep.md)

### Part 4: Abstractions

1. [Comparing your own types](book/comparing-your-own-types.md)
2. [Generic functions](book/generic-functions.md)
3. [Traits of your own](book/traits-of-your-own.md)
4. [Composition](book/composition.md)
5. [Generic structs](book/generic-structs.md)
6. [Maps](book/maps.md)
7. [Sorting by a rule](book/sorting-by-a-rule.md)
8. [Sets](book/sets.md)
9. [Ordered maps](book/ordered-maps.md)
10. [Choosing a container](book/choosing-a-container.md)
11. [A log analyser](book/a-log-analyser.md)

### Part 5: Systems

1. [Dates and times](book/dates-and-times.md)
2. [Measuring time](book/measuring-time.md)
3. [Running other programs](book/running-other-programs.md)
4. [Threads](book/threads.md)
5. [Sharing between threads](book/sharing-between-threads.md)
6. [Waiting for another thread](book/waiting-for-another-thread.md)
7. [A server and a client](book/a-server-and-a-client.md)
8. [A key-value server](book/a-key-value-server.md)

### Part 6: Going further

1. [Calling C](book/calling-c.md)
2. [A C library](book/a-c-library.md)
3. [Vectors](book/vectors.md)
4. [Many numbers at once](book/many-numbers-at-once.md)
5. [Matrices](book/matrices.md)
6. [The release build](book/the-release-build.md)
7. [Finding the slow part](book/finding-the-slow-part.md)
8. [A faster log analyser](book/a-faster-log-analyser.md)
9. [Where to go next](book/where-to-go-next.md)

Next: [Hello, Cove](book/hello-cove.md)
