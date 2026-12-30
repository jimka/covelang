# Files, processes and networking

Each table shows how C works with files, processes, sockets, time and threads, beside the Cove form. The last column links to the reasons.

## Files and streams

| In C | In Cove | Why |
| --- | --- | --- |
| `fprintf(stdout, "%d\n", n)` | `stdout.printf("%d\n", n)` with `import std::io;` | [The standard library](../rationale/the-standard-library.md) |
| `fopen(path, "r")` and a `NULL` test | `io::File *f, io::Error e = io::open_file(path, io::READ);` and `e.failed()`, with `import std::io;`; `path` a `Str`, `p.to_str()` for a C string | [The standard library](../rationale/the-standard-library.md) |
| `fopen(path, "wx")`, or `open` with `O_CREAT \| O_EXCL` | `io::open_file(path, io::WRITE_NEW)`, `fs::open` for a descriptor, or `fs::write_file(path, bytes, io::WRITE_NEW)` for a whole file | [Files and paths](../rationale/files-and-paths.md) |
| `remove(path)` and a test of its result | `fs::Error e = fs::remove(path);` and `e.failed()`, with `import std::fs;` | [The standard library](../rationale/the-standard-library.md) |
| `rename(a, b)` and a test of its result | `fs::Error e = fs::rename(a, b);` and `e.failed()`, with `import std::fs;` | [The standard library](../rationale/the-standard-library.md) |
| `opendir`, a `readdir` loop and `closedir` | `fs::Dir entries, fs::Error e = fs::open_dir(path);`, then `while (entries.next(&entry))` and `entries.close()`, with `import std::fs;` | [The standard library](../rationale/the-standard-library.md) |
| `stat(path, &info)` for a file's size or kind | `fs::Metadata info, fs::Error e = fs::metadata(path);`, then `info.size` and `info.kind` | [The standard library](../rationale/the-standard-library.md) |
| `access(path, F_OK) == 0` | `fs::exists(path)`, with `import std::fs;` | [Files and paths](../rationale/files-and-paths.md) |
| `fstatat(dirfd(d), entry->d_name, &info, 0)` in a `readdir` loop | `fs::Metadata info, fs::Error found = entries.metadata(&entry);` | [Files and paths](../rationale/files-and-paths.md) |
| `errno == ENOENT` after a call that failed | `e.is_not_found()` | [Errors](../rationale/errors.md) |
| a loop of `mkdir` over each part of a path (`mkdir -p`) | `fs::Error e = fs::create_dir_all(path);` | [The standard library](../rationale/the-standard-library.md) |
| `realpath(path, buffer)` | `String real, fs::Error e = fs::canonical(path);`, which also takes a path that does not exist yet | [The standard library](../rationale/the-standard-library.md) |
| `fopen`, `fseek`, `ftell` and `fread` of a whole file into a `malloc`ed block | `String text, fs::Error e = fs::read_file(path);` | [The standard library](../rationale/the-standard-library.md) |
| `fputs(s, f)`, or `fwrite(s, 1, n, f)` | `f.write(s)` with a `Str`; a C string as `f.write(string::view(p))` | [The standard library](../rationale/the-standard-library.md) |
| `fwrite(a, sizeof a[0], n, f)` for an array `a` of any type | `f.write(bytes_of(a[:n]))`, with `import std::slice;` for the part and `import std::string { bytes_of };` | [The standard library](../rationale/the-standard-library.md) |
| `fread(a, sizeof a[0], n, f) == n` for an array `a` of any type | `io::Error e = f.read_exact(a[:n]);` and `!e.failed()`, with `import std::slice;` for the part | [The standard library](../rationale/the-standard-library.md) |
| `fread(buf, 1, sizeof buf, f)` | `size_t n, io::Error e = f.read_bytes(buf);` for a `char` array, `f.read_bytes(room_of(buf))` for one of another type, with `import std::string { room_of };` | [The standard library](../rationale/the-standard-library.md) |
| `fgets(buf, n, f)`, then `strlen(buf)` | `Str line, io::Error e = f.read_line(buf);` for an array, `f.read_line((Slice<char>){ buf, n })` for a pointer; empty at end of file | [The standard library](../rationale/the-standard-library.md) |
| A loop of `read` or `recv` that looks for the newline in a buffer | `io::LineReader lines = io::LineReader::over(s.fd, buf);`, then `Str line, io::Error e = lines.read_line();` per line; empty at the end | [Files and paths](../rationale/files-and-paths.md) |
| `setvbuf` and many small `fwrite`s | `io::FileWriter w = io::FileWriter::make(f, buf, sizeof buf);`, or `io::FileWriter::over(f, buf)`, `w.write(s)` per piece, then `w.flush()` once | [The standard library](../rationale/the-standard-library.md) |
| `ferror(f)`, then `fclose(f)`, to learn whether every write succeeded | `io::Error e = f.close();`, which tests both | [The standard library](../rationale/the-standard-library.md) |
| `rewind(f)`, which hides a failed write | `io::Error e = f.rewind();`, or `(void)f.rewind();` after only reading, with each read's `Error` tested; `f.clear_error()` where the stream cannot seek, such as a terminal | [The standard library](../rationale/the-standard-library.md) |

## Processes and scripts

| In C | In Cove | Why |
| --- | --- | --- |
| `fork`, `execvp` and `waitpid` to run a program | `os::Child c, os::Error e = os::spawn(args);`, then `c.wait()`, with `import std::os;` | [Processes](../rationale/processes.md) |
| `popen(command, "r")`, a loop that reads to the end, and `pclose` | `String text, os::Status status, os::Error e = os::output(args);`, with no shell between | [Processes](../rationale/processes.md) |
| `waitpid(-1, &status, 0)` and `WIFEXITED`, `WEXITSTATUS` | `os::Child c, os::Status status, os::Error e = os::wait_any();`, then `status.code()` | [Processes](../rationale/processes.md) |
| `getenv(name)` and a `NULL` test | `Str value, bool set = os::env(name);` | [Processes](../rationale/processes.md) |
| A `getopt_long` loop over an option table, reading `optarg` | `Args args = Args::make(argc, argv);` and `while (args.next(&arg))`, testing `arg.text == "-j"` and taking `Str v, bool given = args.value();`, with `import std::cli { Args, Arg };`; or an array of items, such as `Item::option("-j", &jobs)`, that a `Parser` reads, with `import std::cli::parser { Item, Parser };` | [The standard library](../rationale/the-standard-library.md) |
| A C file run with `tcc -run`, or a shell script that compiles and runs one | `#!/usr/bin/env -S cove run` as its first line, and `chmod +x` | [Scripts](../rationale/scripts.md) |

## Networking

| In C | In Cove | Why |
| --- | --- | --- |
| `getaddrinfo`, a loop over its list and `freeaddrinfo` | `size_t n, net::Error e = net::resolve(host, port, found);` over an array `net::Address found[8];`, with `import std::net;` | [Networking](../rationale/networking.md) |
| `socket`, `bind`, `listen` and `accept` | `net::TcpListener l, net::Error e = net::TcpListener::bind(address);`, then `l.accept()` | [Networking](../rationale/networking.md) |
| `socket` and `connect` | `net::TcpStream s, net::Error e = net::TcpStream::connect(address);` | [Networking](../rationale/networking.md) |
| `poll` over an array of `struct pollfd` | `size_t n, io::Error e = io::poll(entries, timeout);` over `io::PollEntry entries[n];`, with `import std::io;` | [Networking](../rationale/networking.md) |
| `fcntl` with `F_GETFL`, then `F_SETFL` with `O_NONBLOCK` | `fd.set_nonblocking(true)` | [Networking](../rationale/networking.md) |
| A non-blocking `connect`, `EINPROGRESS`, `poll` for `POLLOUT` and `getsockopt(SO_ERROR)` | `net::TcpStream::connect(address, .nonblocking = true)`, `io::poll` for `io::WRITABLE`, then `s.finish_connect()` | [Networking](../rationale/networking.md) |
| `inet_pton` and `htons` into a `struct sockaddr_in` | `net::Address a, net::Error e = net::Address::parse("127.0.0.1:8080");` | [Networking](../rationale/networking.md) |

## Time, threads and random numbers

| In C | In Cove | Why |
| --- | --- | --- |
| `clock_gettime(CLOCK_MONOTONIC, &t)` before and after, and a subtraction of the two `timespec`s | `time::Instant start = time::Instant::now();`, then `start.elapsed()`, a `time::Duration` in nanoseconds, with `import std::time;` | [The standard library](../rationale/the-standard-library.md) |
| `nanosleep` in a loop that sleeps again for the time left after `EINTR` | `time::sleep(250, time::MILLISECOND)`, with `import std::time;` | [The standard library](../rationale/the-standard-library.md) |
| `clock_gettime(CLOCK_REALTIME, &t)` | `time::Time::now()`, Unix time in nanoseconds, with `import std::time;` | [The standard library](../rationale/the-standard-library.md) |
| `gmtime_r` and `strftime`, or `snprintf` for the fraction | `Str stamp = time::DateTime::from(t).format(text);`, RFC 3339 into a `char text[time::BUFFER_SIZE]` | [The standard library](../rationale/the-standard-library.md) |
| `strptime` or `sscanf`, then `timegm` | `time::DateTime::parse(text)`, then `time::Time::from(d)`, each with an `Error` | [The standard library](../rationale/the-standard-library.md) |
| `pthread_create` or `thrd_create` with a `void *` argument | `thread::Thread t, thread::Error e = thread::spawn(&task);` with `impl thread::Task for Job`, then `t.join()`, with `import std::thread;` | [Threads](../rationale/threads.md) |
| `atomic_load_explicit(&n, memory_order_acquire)` | `thread::load(&n, thread::ACQUIRE)`, with `import std::thread;` | [Threads](../rationale/threads.md) |
| `srand(time(NULL))`, then `rand() % n` | `random::Rng rng, random::Error e = random::Rng::from_entropy();`, then `rng.below(n)`, with no modulo bias, with `import std::random;` | [The standard library](../rationale/the-standard-library.md) |
| `rand() / (RAND_MAX + 1.0)` | `rng.fraction()`, a `double` in [0, 1) | [The standard library](../rationale/the-standard-library.md) |
| reading `/dev/urandom`, or a `getrandom` loop | `random::Error e = random::fill_entropy(buf);` | [The standard library](../rationale/the-standard-library.md) |
