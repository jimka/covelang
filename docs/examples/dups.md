# dups: find copies of files

`dups` prints the files under one or more directories that have the same contents. Use it to find what you could delete.

```cove
// dups.cove
import std::cli { Arg, Args };
import std::error { Error };
import std::fs;
import std::hash;
import std::io;
import std::list { List };
import std::mem::arena { Arena };
import std::ops;
import std::path;
import std::set { Set };
import std::slice { Slice };
import std::sort;
import std::string { Str, String };
import std::types { size_t, uint64_t };

// Address space for the paths. Only what they fill takes memory.
static constexpr size_t PATHS_SIZE = (size_t)1 << 32;

// A file that the walk found.
struct File {
    Str path;    // in the search's arena
    uint64_t size;
    uint64_t hash;    // of its bytes, once another file has its size
}

// What the program has found so far.
struct Search {
    Arena paths;
    List<File> files;
    Set<uint128_t> seen;    // the device and inode of each file
    bool failed;            // whether something could not be read
}

// The largest files first, and those with the same hash side by side.
static int by_size_and_hash(const File *a, const File *b) {
    if (a.size != b.size) {
        return ops::compare(b.size, a.size);
    }

    if (a.hash != b.hash) {
        return ops::compare(a.hash, b.hash);
    }

    return ops::compare(a.path, b.path);
}

impl Search {
    // Says what went wrong with a path. The search goes on without it.
    void report(Str path, Error e) {
        stderr.printf("dups: %.*s: %s\n",
                      (int)path.len, path.data, e.message());
        self.failed = true;
    }

    // Adds a file, unless it is there already by another name.
    Error add(Str path) {
        fs::Metadata info, Error e = fs::metadata(path);

        if (e.failed()) {
            return e;
        }

        bool found = false;
        found, e = self.seen.insert((uint128_t)info.device << 64 | info.inode);

        if (e.failed() || found) {
            return e;
        }

        Str kept = self.paths.copy_str(path);

        return self.files.push((File){ .path = kept, .size = info.size });
    }

    // Adds the files under a directory, but follows no links.
    // Each name is joined onto the path, and taken off again after it.
    Error walk(String *path) {
        fs::Dir entries, Error e = fs::open_dir(path.as_str());

        if (e.failed()) {
            return e;
        }

        size_t len = path.len();
        fs::Entry entry = {};

        while (entries.next(&entry)) {
            e = path::join(path, entry.name);

            if (!e.failed() && entry.kind == fs::DIRECTORY) {
                e = self.walk(path);
            } else if (!e.failed() && entry.kind == fs::REGULAR) {
                e = self.add(path.as_str());
            }

            if (e.failed()) {
                self.report(path.as_str(), e);
            }

            path.set_len(len);
        }

        return entries.close();
    }

    // Reads a file, or reports why it can't.
    (String, bool) read(Str path) {
        String bytes, Error e = fs::read_file(path);

        if (e.failed()) {
            self.report(path, e);
        }

        return bytes, !e.failed();
    }

    // Whether two files with the same hash have the same bytes too.
    bool same_bytes(Str a, Str b) {
        String left, bool left_read = self.read(a);
        defer left.free();
        String right, bool right_read = self.read(b);
        defer right.free();

        return left_read && right_read && left == right;
    }

    // Prints the copies among some files of one size.
    void print_copies(Slice<File> files) {
        size_t count = 0;    // the files read so far, kept at the front

        for (size_t i = 0; files.len > 1 && i < files.len; i++) {
            File file = files[i];
            String bytes, bool read = self.read(file.path);

            if (read) {
                file.hash = hash::rapidhash(bytes, 0);
                files[count] = file;
                count++;
            }

            bytes.free();
        }

        sort::sort_with(files[:count], by_size_and_hash);
        bool in_group = false;

        for (size_t i = 1; i < count; i++) {
            File last = files[i - 1];
            File file = files[i];
            bool same = last.hash == file.hash
                        && self.same_bytes(last.path, file.path);

            if (same && !in_group) {
                io::printf("%llu bytes each:\n", (unsigned long long)file.size);
                io::printf("  %.*s\n", (int)last.path.len, last.path.data);
            }

            if (same) {
                io::printf("  %.*s\n", (int)file.path.len, file.path.data);
            }

            in_group = same;
        }
    }
}

int main(int argc, char **argv) {
    if (argc < 2) {
        stderr.write_line("usage: dups directory...");

        return 2;
    }

    Search search = {};
    Error e = {};
    search.paths, e = Arena::reserve(PATHS_SIZE);

    if (e.failed()) {
        stderr.printf("dups: %s\n", e.message());

        return 1;
    }

    defer search.paths.release();
    defer search.files.free();
    defer search.seen.free();

    Args args = Args::make(argc, argv);
    Arg arg = {};
    String path = {};
    defer path.free();

    while (args.next(&arg)) {
        path.clear();
        e = path.append(arg.text);

        if (!e.failed()) {
            e = search.walk(&path);
        }

        if (e.failed()) {
            search.report(arg.text, e);
        }
    }

    Slice<File> files = search.files[:];
    sort::sort_with(files, by_size_and_hash);
    size_t start = 0;

    for (size_t i = 1; i <= files.len; i++) {
        if (i == files.len || files[i].size != files[start].size) {
            search.print_copies(files[start:i]);
            start = i;
        }
    }

    // Some of the output may still wait to be written, or be lost.
    Error printed = stdout.flush();

    if (printed.failed()) {
        stderr.printf("dups: standard output: %s\n", printed.message());

        return 1;
    }

    return search.failed ? 1 : 0;
}
```

## Running it

```console
$ mkdir -p photos/old
$ echo 'a cat' > photos/cat.txt
$ echo 'a dog' > photos/dog.txt
$ cp photos/cat.txt photos/old/tom.txt
$ cove run dups.cove photos
6 bytes each:
  photos/cat.txt
  photos/old/tom.txt
$ cove run dups.cove photos photos missing; echo $?
dups: missing: No such file or directory
6 bytes each:
  photos/cat.txt
  photos/old/tom.txt
1
$ cove run dups.cove photos > /dev/full; echo $?
dups: standard output: No space left on device
1
```

The exit status is 1 when something could not be read or the output could not be written, and 2 when no directory is given. `/dev/full` acts like a full disk.

## Why it is built this way

- **Size first, then a hash, then the bytes.** A file whose size no other file has is never read. Files of one size are hashed, and sorting by hash puts likely copies side by side. Two different files can still have the same hash. You may delete files because of this output, so `dups` compares the bytes of every pair before it prints them. A shared hash can at worst hide a copy, never print a wrong one.
- **Each file is listed once.** A `Set` holds the device and inode numbers of the files seen, which together identify a file. So naming a directory twice does no harm, and a hard link does not count as a copy. Symbolic links inside the directories are passed over.
- **The paths live in one arena.** They all last until the program ends, so one call frees them together. The 4 GiB that `dups` reserves are address space, not memory. Only the paths that are stored take memory.
- **One `String` holds the path of the walk.** Each name is joined onto it, and `set_len` takes the name off again. So the walk makes no new `String` for each file.
- **Files are read whole.** That keeps the program short, but comparing two files takes memory for both. If yours are too large for that, `crc32::update` can hash a file block by block, and the comparison can read blocks too. A file that can't be read is reported and skipped.

## Main modules used

- [std::fs](../std/fs.md): directories, metadata and whole files.
- [std::path](../std/path.md): joining a name onto a path.
- [std::set](../std/set.md): the files already seen.
- [std::mem::arena](../std/mem.md#stdmemarena): memory for the paths.
- [std::hash](../std/hash.md): `rapidhash`, and `crc32::update` for blocks.
- [std::sort](../std/sort.md): sorting by a comparison of your own.
