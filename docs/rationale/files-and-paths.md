# Files and paths

**Why.** `std::io` gives `stdio.h` readable names and methods, such as `file.write_line(s)` and `io::open_file(path, io::READ)`. It returns errors as values: an `Error` after the results, made from `errno` only when the C call failed. End of file stays C's `EOF`, `NULL` or short count.

The text of `std::io` is a `Str`, written by `fwrite` with its length, as `std::string` takes text everywhere. A literal's length is counted at compile time, and a `String`'s length is known. Only a C string pays the `strlen` that `fputs` paid inside. Every `fwrite` still costs a call and stdio's checks, about 6 ns. glibc's lock does not explain that, since glibc skips the lock in a process of one thread. Only a buffer of std's own removes them. `io::FileWriter` keeps one in the caller's array, as Zig's `File.Writer` does, so it allocates nothing, and a write is a compare and a `memcpy` into it.

| Work | std | Other | Measured in |
| --- | --- | --- | --- |
| eight writes a line | `fwrite`: 46.28 ns | `fputs`: 48.98 | plan `std-io-str`'s measurements, 2026-12-06, Ryzen 9 7900 |
| a diagnostic line as eight pieces, through a `FileWriter` over 64 KiB | 11.40 ns | Rust's `BufWriter::write_all`: 11.23 | [How std compares](../performance/results.md), default flags, each pair together |
| the same | 11.36 ns | an `fwrite` per piece: 42.09 | the same |
| a line and its newline | 3.53 ns | `BufWriter`: 3.27 | the same |
| the same | 3.46 ns | `fputs` and `fputc`: 10.07 | the same |
| `File::write_line` | 8.93 ns | `fputs` and `fputc`: 10.41 | the same |
| a line formatted through `Builder::printf`, then `write` | 31.26 ns | `fprintf`: 66.49 | the same |
| the same | 31.29 ns | `write!` on a `BufWriter`: 40.49 | the same |
| the same | 31.61 ns | Zig's `print`, whose format is parsed at compile time: 19.77 | the same |

A path is a `Str` too, as Zig's and Go's are. A function that takes one copies it with a null byte into a 4,096-byte `io::PathBuffer` on its own stack. That is Linux's own limit, so every path the system takes fits and nothing allocates. The function refuses a path that holds a null byte, which C would read cut short as another file's name. The copy took 5.6 to 6.4 ns on paths of 15 to 235 bytes, where a `stat` of a missing file took 1,068 ns, in plan `std-path-conventions`'s measurements (2026-12-06, Ryzen 9 7900, WSL2).

`io::LineReader` reads lines from a descriptor, such as a connection's, where a stream does not fit: `fdopen` allocates one with its buffer, and one stream for both reading and writing needs a call between the two. The reader keeps its bytes in the caller's array. It searches each byte once with `memchr`. Before a read, it moves the start of an unfinished line to the front of the array, so that every system call has the most room. A line moves at most once, which costs far less than a call that reads only a few bytes. Reading a file of 1,000,000 lines, 41 MB, through a 64 KiB array took 10 to 12 ms, where `File::read_line` took 24 to 27 (2026-12-29, Ryzen 9 7900, WSL2, `--release`). It also keeps null bytes, which `fgets` does not report.

`io::File` stays C's stream, shared with C code in the same process. Whole files are for descriptors, which read them 19 to 26% faster than stdio in the same measurements. `open_file` opens its streams close-on-exec, as Rust, Go and Zig open their files, so a program the process starts does not inherit them. A `WRITE_NEW` mode makes the file or fails, in one system call, so a program cannot overwrite a file that another made after it looked. `remove` and `rename`, which name files by path and touch no stream, are `std::fs`'s.

`std::path` works on a path's text alone, with no system call. Its splitting functions return views into the path, and `join` and `normalize` write a `String` from the caller's allocator, so a program that builds paths in an arena passes the arena. `std::fs` holds every operation by path. `fs::read_file` reads a whole file with one allocation of its exact size, as Rust's `std::fs::read` does, since a compiler reads every source, cache and record that way. `fs::Dir` walks one directory level, and a program recurses itself, so each of its own rules, such as which links to follow, is an `if` in its own loop. Every POSIX name `std::fs` uses comes from the system's headers, which Cove reads with `_DEFAULT_SOURCE`, so each system's values hold.

`fs::exists` returns a `bool` and no `Error`. Its caller wants a yes or a no, and one that needs the reason calls `fs::metadata`. It asks as the effective user, as opening a file does. C's `access` asks as the real user, and in a set-user-ID program the two differ.

**Cost.** A path costs a `memchr` and a `memcpy` of its bytes, about 6 ns, and 4 KiB of stack in the frame of the function that takes it. That function is not `inline`, so that its callers' frames stay small. A write tests the text's length, which the C compiler drops for a literal, and `read_line` adds a `strlen`.

A `FileWriter` is 40 bytes on 64-bit targets, with the caller's buffer beside it. Its write is a compare and a `memcpy`, and its byte a compare and a store, with a call of an out-of-line function when the buffer must drain. A drain is one `write(2)` per buffer, after an `fflush` and a lock of the stream, which cost no system call when nothing else wrote to it. `std::io` reads `unistd.h` for it: about 30 to 40 ms of a cold build's first header read, and nothing once the header cache holds it (plan `std-filewriter-drain`'s measurements).

`fs::read_file` costs `open`, `fstat`, two `read`s and `close` for a regular file, with one allocation of the size `fstat` reports; the second `read`, of up to 32 bytes into a stack array, tells that the file ended. A file whose size the system does not report, such as a pipe, grows its `String` by doubling. A `Dir` entry costs one `readdir`, which reads many entries per system call, and its kind comes from the listing with no `stat`. Its metadata cost one `fstatat` and no path. `fs::remove_all` costs, per directory, an `openat`, the C library's `fdopendir` with its `fstat` and two `fcntl` calls, and an `unlinkat`, and per other entry an `unlinkat`. It builds no path, so depth has no path-length limit, only the process's limit of open descriptors.

`fs::exists` costs the path's copy and one `faccessat`. That call is faster than the `fstatat` of `fs::metadata` where the file exists, and as fast where it does not (2026-12-29, Ryzen 9 7900, WSL2, the best of 15 runs of 100,000 calls):

| Path | `faccessat` | `fstatat` |
| --- | --- | --- |
| `/etc/passwd` | 899 ns | 1,103 ns |
| `/usr/share/doc` | 939 ns | 1,126 ns |
| `/no-such-file` | 673 ns | 661 ns |

**Not chosen.**

- `const char *` text in `std::io`'s writes, its first form, or a second write for C strings beside the `Str` one: Cove has no overloading, so every write would have two names. `string::view(p)` costs what `fputs` paid.
- A path type, always null-terminated as `String` is: the C call would be free, but every path built from a `Str`, such as a slice of another path or a join, would pay the same copy to become one. Every API would convert between the two.
- `const char *` paths, or a second function for them: Cove has no overloading, so each operation would have two names. The copy is under 1% of the cheapest system call that takes a path.
- A small stack buffer with a copy on the heap above it, as Rust's 384 bytes: in C, a 4 KiB buffer cost what a 384-byte one did, since clang adds no stack probes. `malloc`, a copy and `free` took 10.8 ns where the stack copy took 5.6.
- A `File` over descriptors in place of C's stream, as Rust's and Zig's are: `stdout.printf` and C code's `printf` would write through stdio's buffer while std's writes went straight to the descriptor. Mixed output would come out of order, and every C library that takes a `FILE *` would need a second type.
- A `read_line` on `net::TcpStream`: a stream is a copyable descriptor of 4 bytes, with no place for the bytes past the line. A reader over any `io::Fd` serves pipes too.
- Aliases in `std::io` for `remove` and `rename`, which moved to `std::fs`: one operation would have two names in two modules, and code would have a name to change later.
- A buffer in `File`'s own writes: they keep stdio's order with every other stdio call on the stream, which a second buffer would break.
- A `FileWriter` that flushes by itself, on every newline or when it goes out of scope as Rust's `BufWriter` does on `Drop`: Cove has no destructors. A flush per newline costs a system call a line, which is what makes Rust's `writeln!` to standard output slow. As with Zig's `File.Writer`, the program calls `flush()`.
- Draining a `FileWriter` with `fwrite`, its first form: glibc's `fwrite` through a buffered stream fills the stream's buffer first. A drain of 64 KiB through the default 4 KiB buffer was two `write` calls and a 4 KiB copy. Writing a line and its newline took, in plan `std-filewriter-drain`'s measurements (2026-12-09, Ryzen 9 7900, WSL2):

    | Drain | A line and its newline |
    | --- | --- |
    | `fwrite` | 4.06 to 4.19 ns |
    | one `write` | 3.51 to 3.56 ns |
    | Rust's `BufWriter` | 3.65 to 3.94 ns |

- Telling programs to give a `FileWriter` an unbuffered stream with `setvbuf`: as fast, but every program would need the step, and `stdout`'s buffer is shared with the rest of the program.
- Writing into the C library's `FILE` buffer through its fields, as {fmt} 11 and later do: the fields are glibc's private ones, musl's differ, and std's target files are chosen by architecture, not by C library.
- `io::printf` and `File::printf` formatting through `std::fmt`'s `Builder::printf` over a stack array: a diagnostic line took 37.67 ns against `vfprintf`'s 73.54 in plan `std-io-str`'s measurements (2026-12-06, Ryzen 9 7900). But every program that imports `std::io` would compile `std::fmt`, which added 0.11 s to a cold build of a one-line program. `Builder::printf` with a `FileWriter` is faster still for code that formats a lot.
- Re-exporting all of `stdio.h` from `std::io`: `std::io` is an API of its own, so it passes on only the six names that its functions and methods need with no other import (`FILE`, `stdout`, `EOF`, `size_t`, …).
- A path type for `std::path`, or its functions as `Str` methods: a path is one use of a `Str`, and `parent` and `extension` would appear on every string in completion wherever `std::path` is imported. The module prefix carries the meaning: `path::parent(p)`.
- A recursive walk in `std::fs`, as C++'s `recursive_directory_iterator`: a compiler's walks differ in following links, skipping unreadable directories, pruning names and detecting loops, so std would need an option for each. With one level in std, each rule is an `if` in the caller's recursion.
- A function of its own for new files, or a call of `fs::exists` before making one: the function would need a twin for `io::File` and another for reading and writing, where a mode serves `io::open_file`, `fs::open` and `fs::write_file`. Between an `exists` and the creation, another program can make the file. `fs::exists` is for asking, not for guarding a creation.
- A modification time in `fs::Metadata`: nothing in the compiler compares times, only content digests, and std has no wall-clock type yet to give one a meaning. A later change can add the field.
- Metadata of a link itself from `Dir::metadata`, as Rust's `DirEntry::metadata` gives: `fs::metadata` follows links, and one name would mean two things. `entry.kind` already says `SYMLINK`, and the link's size is only the length of the path it holds. What the link leads to would again need a path built by hand.
- `remove_all` by path, building each child's path and calling `unlink` and `rmdir` on it: a link that replaces a directory between the check of its kind and the removal of its contents is followed, and files outside the tree are removed, as in Rust's CVE-2022-21658. Removing through each directory's descriptor, with `O_NOFOLLOW`, never enters a link.
- `mkstemp` followed by `fcntl(F_SETFD)` for `make_temp_file`: a thread that starts a program between the two calls passes it the open file. `std::io` declares glibc's and musl's `mkostemp`, which opens the file close-on-exec in the same call, since `_DEFAULT_SOURCE` leaves it hidden.
- End of file as an error for every read: every loop would handle an error at the end of every file. Only `read_exact`, which asks for a fixed number of bytes, treats an early end as one, as Rust's `read_exact` does.
