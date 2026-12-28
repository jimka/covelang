# Directories

A directory is a list of names that you can walk through. This program adds up the sizes of the files in one:

```cove
// total.cove
import std::cli { Arg, Args };
import std::error { Error };
import std::fs;
import std::io;
import std::string { Str };
import std::types { int64_t };

// Adds up the sizes of the files in a directory.
(int64_t, Error) total_size(Str dir) {
    fs::Dir entries, Error e = fs::open_dir(dir);

    if (e.failed()) {
        return 0, e;
    }

    fs::Entry entry = {};
    int64_t total = 0;

    while (entries.next(&entry)) {
        if (entry.kind != fs::REGULAR) {
            continue;
        }

        fs::Metadata found, Error found_error = entries.metadata(&entry);

        if (found_error.failed()) {
            (void)entries.close();

            return 0, found_error;
        }

        total += (int64_t)found.size;
    }

    return total, entries.close();
}

int main(int argc, char **argv) {
    Args args = Args::make(argc, argv);
    Arg arg = {};

    if (!args.next(&arg)) {
        stderr.write_line("usage: total directory");

        return 2;
    }

    int64_t total, Error e = total_size(arg.text);

    if (e.failed()) {
        stderr.printf("Cannot add up: %s\n", error::message(e));

        return 1;
    }

    io::printf("%lld bytes\n", (long long)total);

    return 0;
}
```

```console
$ mkdir recipes
$ echo 'Flour, water, salt' > recipes/bread.txt
$ echo 'Eggs, flour, milk' > recipes/pancakes.txt
$ cove run total.cove recipes
37 bytes
$ cove run total.cove cakes
Cannot add up: No such file or directory
```

`mkdir` makes a directory, and `echo` with `>` writes a line to a file.

## Walking through it

`fs::open_dir` opens a directory. Then `entries.next(&entry)` gives one entry at a time, as `args.next(&arg)` gives the words of the command line. The entries come in the system's order, which is not always by name.

An `fs::Entry` has two fields:

- `name` is the name as a `Str`, such as `bread.txt`.
- `kind` says what it is. `fs::REGULAR` is an ordinary file, and `fs::DIRECTORY` a directory.

`total_size` skips everything that isn't a file with `continue`.

`entries.metadata(&entry)` tells you about the file without opening it. **Metadata** is what the system knows about a file besides its contents, such as its size. A size is never negative and has a type of its own, so the cast makes it an `int64_t`.

`next` puts each entry in the same `entry`, and `name` is a view that is good only until then. If you want to keep a name, copy it with `String::from`.

## When the walk fails

A walk can fail halfway. Then `next` returns false, as at the end, and `close` says what went wrong. So the last line of `total_size` hands on that error. If all went well, it hands on success.

When `metadata` fails, the function closes the directory and returns that error. The first error is the one to return, so `(void)` drops the second.

## From a name to a path

`name` is only `bread.txt`. To open that file, you need its **path**, which says where it is: `recipes/bread.txt`. `path::join`, from `std::path`, puts the two together, with a `/` between them:

```cove
String path, Error path_error = String::from(dir);
defer path.free();

if (!path_error.failed()) {
    path_error = path::join(&path, entry.name);
}
```

If `path_error` is still a success after this, `path` holds the whole path.

## Exercises

1. Print the name of each file with its size.
2. Add up the files in the directories inside as well. For each directory, build its path, and let `total_size` call itself with it. Leave out names that begin with a dot, which mark hidden files.

[std::fs](../std/fs.md) and [std::path](../std/path.md) have more about files and paths.

Next: [Tests and benchmarks](tests-and-benchmarks.md)
