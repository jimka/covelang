---
depends-on: [std-net, posix-net-headers]
---

# std::net's readiness polling — Implementation Plan

## Overview

This plan finishes the roadmap row of `std::net`: "TCP and UDP sockets, address resolution, then readiness polling". It adds three things:

- **Readiness polling.** `io::poll(entries, timeout)` calls POSIX `poll` over an array the caller owns. Each entry is an `io::PollEntry`: an `io::Fd`, the readiness asked and the readiness found. The timeout is a `time::Duration`. `poll` lives in `std::io`, beside `io::Fd`, since it serves any descriptor.
- **Non-blocking mode.** `io::Fd::set_nonblocking(bool)` makes a call that would wait fail with `EAGAIN`. `io::Fd::write_some` and `net::TcpStream::write_some` write what one call takes and return the count, which a non-blocking writer needs. `TcpStream::connect` and `TcpListener::accept` get a `nonblocking` argument, and `TcpStream::finish_connect()` gives a non-blocking connect's result. The blocking `connect` now finishes a handshake that a signal interrupted instead of abandoning it, which closes a known gap of `.agents/ssot/std-net.md:30`.
- **Raw names.** A new header-only module, `std::posix::poll`, passes on `poll.h` with Cove's text for each name, as the other `lib/std/posix/` modules do. `std::io` and `std::net` call `poll` through it.

`std::time` gains one constant, `time::FOREVER`. There is no compiler change.

**Budget: at most 130 lines of code in `lib/std/`** (lines that are neither blank nor only a comment, lines holding only a closing brace included), **and at most 560 added lines in all**, by the formulas in Verification. The estimate is about 112 code lines: `io.cove` 60 (`poll` 20, `PollEntry`, its layout checks and the event constants 17, `set_nonblocking` 9, `write_some` 11 less 2 saved in `write_bytes`, 5 imports), `net.cove` 35 (`connect` 13 more, `finish_connect` 12, `write_some` 11 less 2, `accept` 1, one import), `time.cove` 3 and `posix/poll.cove` 13. With the sectioned doc comments, `Cost:` sections and blank lines, the total is about 460: `io.cove` 200, `net.cove` 100, `time.cove` 5 and `posix/poll.cove` 150. Tests and documents are outside the budget; `tests/project/test_vscode.sh` gets at most 10 lines.

---

## Architecture Decisions

### The user's decisions

Binding, from the brief and the earlier plans (2026-12-23):

- The roadmap row: TCP and UDP, address resolution, then readiness polling; POSIX first, Linux-only facilities such as `epoll` later.
- Tier 2's conventions (`.agents/ssot/paths-and-files.md`): `io::Fd` is the descriptor type; every descriptor std opens is close-on-exec; text is `Str`.
- The roadmap's principles: performance first, memory second; each function's cost stated; nothing the caller did not ask for; no hidden allocation, so the poll array is the caller's; thin wrappers over POSIX with readable names, flag constants for events, values then an `Error`; raw C names reachable through a header-only module; POSIX only, 64-bit only.
- The simplest design under a hard size budget.

Everything below is a plan choice.

### Shape: the precedent is `std::net` and `io::Fd`

Each new function makes one system call, or one per retry, and returns its values, then an `Error`, as `std::net`'s functions do ([lib/std/net.cove:597](../lib/std/net.cove#L597)). `io::Fd::write_some` mirrors `io::Fd::read_some` ([lib/std/io.cove:520](../lib/std/io.cove#L520)), which rule 7 of `.agents/ssot/paths-and-files.md` names. The poll entry is laid out as C's `struct pollfd` and passed to `poll` by a pointer cast, as `net::Address` is laid out as C's socket address structures and passed as `(const struct sockaddr *)&address`.

### `poll` lives in `std::io`

`io::poll` and `io::PollEntry` sit in `lib/std/io.cove`, after `impl Fd`. `poll` works on pipes, terminals and files as well as sockets, and rule 10 of `.agents/ssot/paths-and-files.md` puts descriptors' operations in `std::io`. `std::net` does not pass `poll` on: a program writes `import std::io;` for it, since each operation has one name in one module.[^poll-in-io]

### A poll entry is an `io::Fd` laid out as `struct pollfd`

`io::PollEntry` has three public fields, `Fd fd`, `short asked` and `short found`: 8 bytes, the size and offsets of `struct pollfd`'s `fd`, `events` and `revents`. `static_assert`s pin the layout. An `Fd` holds the descriptor plus one, so `poll` converts each entry's `fd` to C's descriptor in place before the call, by subtracting 1, and back after it, on every path. `{}` thus becomes -1, which POSIX `poll` skips and reports with `found` 0. No copy and no allocation: the caller's array is the array the kernel reads.[^entry-layout]

### Events are flag constants of type `short`

`std::io` declares an anonymous `enum : short` with six constants, each the value of C's flag:

| Constant | C's flag | Asked | Found |
| --- | --- | --- | --- |
| `READABLE` | `POLLIN` | yes | data to read, a connection to accept, or the end of the stream |
| `WRITABLE` | `POLLOUT` | yes | a write would not wait; a non-blocking connect has finished |
| `PRIORITY` | `POLLPRI` | yes | urgent data, such as TCP's out-of-band byte |
| `ERROR` | `POLLERR` | no, always reported | an error is pending, such as a refused connection |
| `HANG_UP` | `POLLHUP` | no, always reported | the peer closed, or a pipe's writers are gone |
| `NOT_OPEN` | `POLLNVAL` | no, always reported | `fd` is not an open descriptor |

They join with `|`: `.asked = io::READABLE | io::WRITABLE`. A probe compiled such assignments to a `short` field without a warning.[^probes] The anonymous enum follows `std::time`'s units ([lib/std/time.cove:37](../lib/std/time.cove#L37)); the names are emitted as `std__io__ERROR` and so on, so no C macro can replace them.

### The timeout is a `Duration`, rounded up to whole milliseconds

`poll` turns the timeout into milliseconds, rounding up, so it never waits less than asked. Zero or less returns at once, as `thread::Condition::wait_for` and `time::sleep` treat it. POSIX `poll` takes at most `INT_MAX` milliseconds (24.8 days), so a longer timeout waits in pieces of `INT_MAX` until something is ready or the whole time has passed. `time::FOREVER`, the new name for `INT64_MAX` nanoseconds (292 years), is how a caller waits with no timeout.[^timeout]

| `timeout` | Milliseconds `poll` gets |
| --- | --- |
| `0`, `-5 * time::SECOND` | 0: returns at once |
| `1` (1 ns) | 1 |
| `1500000` (1.5 ms) | 2 |
| `20 * time::MILLISECOND` | 20 |
| 30 days | `INT_MAX` (24.8 days); if nothing was ready, then the remaining 5.2 days |
| `time::FOREVER` | `INT_MAX`, again and again until something is ready |

### `poll` returns `EINTR` and does not retry it

When a signal handler runs during the wait, `poll` returns 0 and `EINTR` in `error::ERRNO`, with every `found` 0. It does not wait again. A program that installed a handler learns of the signal this way, and only such a program sees `EINTR`: a signal without a handler ends the process, is ignored or stops it, and after a stop the kernel restarts `poll` by itself. Linux never restarts `poll` after a handler, `SA_RESTART` or not.[^eintr] This is a question for the user (report).

### `set_nonblocking` reads the flags and writes them only when they change

`fd.set_nonblocking(on)` calls `fcntl(F_GETFL)`, then `fcntl(F_SETFL)` with `O_NONBLOCK` set or cleared, skipping the second call when the flag is already as asked. It is POSIX and keeps the descriptor's other status flags, such as `O_APPEND`.[^set-nonblocking]

### `connect` and `accept` take `nonblocking`; the listener and UDP socket use `set_nonblocking`

`TcpStream::connect(address, bool nonblocking = false)` makes the socket with `SOCK_NONBLOCK`, so the handshake does not wait: `connect`'s `EINPROGRESS` becomes success, and the caller polls the stream for `WRITABLE`, then calls `finish_connect()`. `TcpListener::accept(bool nonblocking = false)` passes `SOCK_NONBLOCK` to `accept4`, so each connection is non-blocking with no `fcntl` calls. `TcpListener::bind` and `UdpSocket::bind` get no argument: a long-lived socket pays `set_nonblocking`'s two calls once.[^nonblocking-flags] Callers name the argument: `listener.accept(.nonblocking = true)` (spec 7.15, 7.16).

### `finish_connect` reads `SO_ERROR`, then asks for the peer

`stream.finish_connect()` reads `getsockopt(SO_ERROR)`. A nonzero value is the connection's failure, returned in `error::ERRNO`, such as `ECONNREFUSED`. A zero value means either "connected" or "not finished yet", so it then calls `getpeername`: success means connected, and `ENOTCONN` means the handshake has not finished, or the socket never connected. Each answer is the kernel's own, so a call made before the socket is writable reports `ENOTCONN` rather than a false success.[^finish-connect]

### The blocking `connect` finishes an interrupted handshake

When a signal handler interrupts the blocking `connect`, the handshake goes on in the kernel. `connect` now waits for it: `poll` for `POLLOUT` with no timeout, repeated after `EINTR`, then `finish_connect()`. Before, it closed the socket and returned `EINTR`, a choice std-net made because finishing needed polling.[^connect-eintr] Every blocking call of `std::net` now repeats or finishes after `EINTR`.

### `write_some` writes what one call takes, and `write_bytes` loops over it

On a non-blocking descriptor, a `write_bytes` that wrote part of its bytes and then met `EAGAIN` returns `EAGAIN` with no count, so the caller cannot know what was sent. `io::Fd::write_some(data, size)` and `net::TcpStream::write_some(data, size)` make one call, repeated only after `EINTR`, and return `(size_t, Error)`: the count of bytes taken, then the `Error`. They are must-use. Each type's `write_bytes` becomes a loop over its own `write_some`, so `MSG_NOSIGNAL` and the `EINTR` rule each live in one place per type.[^write-some] `write_bytes`'s doc comment says that on a non-blocking descriptor its `EAGAIN` hides how many bytes went, and names `write_some`.

### `std::posix::poll` is part of this plan

`poll.h` declares 13 names, one tag and three members under Cove's default flags, and four more names under `-D_GNU_SOURCE`, so its module is about 150 lines, which this plan carries. Plan std-path-and-fs made `std::posix::fcntl` and `std::posix::dirent` in the same change as the code that used them; this follows it. The module follows plans posix-hover-docs and posix-raw-hover-docs, as `lib/std/posix/wait.cove` implements them.[^posix-module]

`std::io` imports it as `import std::posix::poll as cpoll;`, since `io::poll` would collide with a module named `poll`, as `std::libc::string` is imported `as cstring` beside `std::string` ([lib/std/io.cove:38](../lib/std/io.cove#L38)). `std::net` declares no `poll`, so it imports it as `std::posix::poll` and calls `poll::poll`.

---

## Public API

### `std::io` (`lib/std/io.cove`)

```cove
import std::posix::fcntl;            // fcntl, F_GETFL, F_SETFL and O_NONBLOCK, for set_nonblocking
import std::posix::poll as cpoll;    // poll and struct pollfd; `as`, since io's poll would collide with the module
import std::libc::stdint { int64_t };
import std::libc::stddef { offsetof };    // for PollEntry's layout checks
import std::time;                    // Duration and MILLISECOND, for poll's timeout

impl Fd {
    // ... existing methods ...
    (size_t, Error) write_some(const void *data, size_t size) const;
    Error set_nonblocking(bool on) const;
}

/** ... */
struct PollEntry {
    Fd fd;          // the descriptor to watch, borrowed; `{}` for none, which poll skips with `found` 0
    short asked;    // the readiness to wait for: READABLE, WRITABLE and PRIORITY joined with `|`, or 0
    short found;    // written by poll: the readiness asked that holds, and ERROR, HANG_UP and NOT_OPEN
}

/** The readiness a `PollEntry` asks for and finds, with the values of C's `POLL` flags. */
enum : short {
    READABLE = POLLIN,     // ...
    WRITABLE = POLLOUT,    // ...
    PRIORITY = POLLPRI,    // ...
    ERROR = POLLERR,       // found only ...
    HANG_UP = POLLHUP,     // found only ...
    NOT_OPEN = POLLNVAL,   // found only ...
};

(size_t, Error) poll(Slice<PollEntry> entries, time::Duration timeout);
```

Doc comment facts, for the sectioned layout of `docs/conventions.md`:

- **`Fd::write_some`**: what one `write` takes, at most `size` bytes, fewer when a pipe, socket or terminal has room only for those; a call that `EINTR` interrupts is repeated. Returns the count (0 for `size` 0 and on failure) and errno's `Error`, such as `EAGAIN` on a non-blocking descriptor with no room. Cost: one `write` system call, again per `EINTR`; none for `size` 0.
- **`Fd::set_nonblocking`**: `on` true sets `O_NONBLOCK`, so a read, write, accept or connect that would wait fails with `EAGAIN` instead; false clears it. Other status flags are kept. Returns errno's `Error`, `EBADF` for `{}`. Cost: two `fcntl` system calls, `F_GETFL` and `F_SETFL`; one when the flag is already as asked.
- **`Fd::write_bytes`** (changed text only): a sentence that on a non-blocking descriptor, an `EAGAIN` after part of the bytes went says nothing of how many; `write_some` gives the count.
- **`PollEntry`**: one descriptor for `poll`, laid out as C's `struct pollfd`. The zero entry, `{}`, watches nothing. `found` need not be cleared before a call.
- **`poll`**: waits until at least one entry's descriptor is ready as asked, or has an error, a hang-up or is not open, or until the timeout passes. Parameters: `entries`, the caller's array, which it writes `found` into; empty waits only for the timeout. `timeout`: the longest wait, rounded up to whole milliseconds; zero or less returns at once; `time::FOREVER` waits until an entry is ready. Returns: `size_t`, the number of entries whose `found` is not 0, 0 when the timeout passed or on failure; `Error`: `EINTR` in `error::ERRNO` when a signal handler ran before any entry was ready, `EINVAL` for more entries than the process may open, `ENOMEM`, else success. Cost: one `poll` system call, O(n) in the kernel, which waits; two passes over the entries, an add each; one more `poll` per 24.8 days of a longer timeout.

### `std::net` (`lib/std/net.cove`)

```cove
import std::posix::poll;    // poll and POLLOUT, to finish a connect a signal interrupted

impl TcpListener {
    (TcpStream, Address, Error) accept(bool nonblocking = false) const;    // was accept()
}

impl TcpStream {
    static (TcpStream, Error) connect(Address address, bool nonblocking = false);    // was connect(Address)
    Error finish_connect() const;
    (size_t, Error) write_some(const void *data, size_t size) const;    // hides the promoted io::Fd::write_some
}
```

`set_nonblocking` and `write_some` reach `TcpListener`, `TcpStream` and `UdpSocket` through `compose io::Fd fd;`, as `read_some` does; `TcpStream`'s own `write_some` hides the promoted one, as its `write_bytes` does.

Doc comment facts:

- **`accept`**: `nonblocking`: true makes the accepted stream non-blocking (`SOCK_NONBLOCK`), with no extra call; the wait for a connection still follows the listener's own mode. A non-blocking listener with no connection waiting returns `EAGAIN`. Cost unchanged.
- **`connect`**: `nonblocking`: true returns as soon as the handshake has started, with a non-blocking stream: poll it for `io::WRITABLE`, then call `finish_connect()` for the result. False waits for the handshake; one that a signal interrupts is waited for to its end. Errors: as before, plus `poll`'s when the wait after a signal fails. Cost: `socket` and `connect`; after a signal, `poll` calls until the socket is writable, a `getsockopt` and a `getpeername`; on failure, a `close`.
- **`finish_connect`**: the result of a non-blocking connect, once `io::poll` found the stream `WRITABLE`. Returns: success when connected; the connection's failure in `error::ERRNO`, such as `ECONNREFUSED` or `ETIMEDOUT`, which it reads once; `ENOTCONN` when the handshake has not finished, or the stream never connected; `EBADF` for `{}`. Cost: a `getsockopt` system call, and a `getpeername` when that reports no failure.
- **`TcpStream::write_some`**: as `io::Fd::write_some`, but with `send` and `MSG_NOSIGNAL`, so a peer that closed gives `EPIPE` rather than `SIGPIPE`. Cost: one `send` system call, again per `EINTR`; none for `size` 0.

### `std::time` (`lib/std/time.cove`)

```cove
/** The longest `Duration`, about 292 years: `io::poll` given it waits until a descriptor is ready. */
enum : int64_t {
    FOREVER = INT64_MAX,    // INT64_MAX nanoseconds
};
```

### `std::posix::poll` (`lib/std/posix/poll.cove`, new)

`import c "poll.h";` and `export c "poll.h";`, a module doc comment, and a doc statement for every name `poll.h` declares (Internal Structure).

---

## Internal Structure

### `io::poll`

```cove
static_assert(sizeof(PollEntry) == sizeof(struct pollfd));
static_assert(offsetof(PollEntry, fd) == offsetof(struct pollfd, fd));
static_assert(offsetof(PollEntry, asked) == offsetof(struct pollfd, events));
static_assert(offsetof(PollEntry, found) == offsetof(struct pollfd, revents));

(size_t, Error) poll(Slice<PollEntry> entries, time::Duration timeout) {
    for (size_t i = 0; i < entries.len; i++) {
        entries.data[i].fd._plus_one -= 1;    // C's descriptor, in place: {} becomes -1, which poll skips
    }

    // Whole milliseconds, rounded up, so the wait is never shorter than asked.
    int64_t left = timeout <= 0 ? 0 : timeout / time::MILLISECOND + (timeout % time::MILLISECOND != 0 ? 1 : 0);
    int n = 0;

    do {    // poll takes at most INT_MAX ms, 24.8 days; a longer timeout waits again for the rest
        int chunk = left > INT_MAX ? INT_MAX : (int)left;
        n = cpoll::poll((struct pollfd *)entries.data, entries.len, chunk);
        left -= chunk;
    } while (n == 0 && left > 0);

    Error failed = n < 0 ? error::from_errno() : (Error){};

    for (size_t i = 0; i < entries.len; i++) {
        entries.data[i].fd._plus_one += 1;
    }

    return n < 0 ? 0 : (size_t)n, failed;
}
```

Index the slice through `entries.data[i]`, as `net::resolve` writes `out.data[count]`: an empty slice's `data` may be null, and `null + 0` is undefined behaviour that the UBSan run reports. `offsetof` comes from `std::libc::stddef`, as in `std::net`.

### `TcpStream::connect`

```cove
static (TcpStream, Error) connect(Address address, bool nonblocking = false) {
    int fd, Error e = open_socket(address, SOCK_STREAM | (nonblocking ? SOCK_NONBLOCK : 0));

    if (e.failed()) {
        return (TcpStream){}, e;
    }

    TcpStream stream = { .fd = io::Fd::from_raw(fd) };
    const struct sockaddr *raw, socklen_t size = address.raw();

    // EINPROGRESS: a non-blocking socket's handshake has started; a new blocking socket never gives it.
    if (socket::connect(fd, raw, size) == 0 || errno == EINPROGRESS) {
        return stream, (Error){};
    }

    if (errno != EINTR) {
        return (TcpStream){}, fail_and_close(fd);
    }

    // A signal interrupted the wait, and the handshake goes on in the kernel: wait until the socket is writable.
    struct pollfd done = { .fd = fd, .events = POLLOUT };
    int n = poll::poll(&done, 1, -1);

    while (n < 0 && errno == EINTR) {
        n = poll::poll(&done, 1, -1);
    }

    if (n < 0) {
        return (TcpStream){}, fail_and_close(fd);
    }

    Error finished = stream.finish_connect();

    if (finished.failed()) {
        (void)stream.close();    // the failure that matters is the connection's

        return (TcpStream){}, finished;
    }

    return stream, (Error){};
}
```

### `TcpStream::finish_connect`

```cove
Error finish_connect() const {
    int code = 0;
    socklen_t size = sizeof(code);

    if (socket::getsockopt(self.raw(), SOL_SOCKET, SO_ERROR, &code, &size) != 0) {
        return error::from_errno();
    }

    if (code != 0) {
        return (Error){ code, error::ERRNO };
    }

    Address peer = {};
    socklen_t peer_size = sizeof(peer);

    return socket::getpeername(self.raw(), (struct sockaddr *)&peer, &peer_size) != 0 ? error::from_errno() : (Error){};
}
```

### `write_bytes` over `write_some`

Both `io::Fd::write_bytes` and `net::TcpStream::write_bytes` become:

```cove
[[discardable]] Error write_bytes(const void *data, size_t size) const {
    const char *bytes = data;

    while (size != 0) {
        size_t n, Error e = self.write_some(bytes, size);

        if (e.failed()) {
            return e;
        }

        if (n == 0) {
            return (Error){ error::UNKNOWN, error::STD };    // a write that took no byte and reported nothing
        }

        bytes += n;
        size -= n;
    }

    return (Error){};
}
```

`io::Fd::write_some` is `read_some`'s body with `unistd::write` and a `const void *`; `TcpStream::write_some` the same with `socket::send(self.raw(), data, size, MSG_NOSIGNAL)`.

### `std::posix::poll`'s entries

In the order of plan posix-hover-docs (types; tags, each followed by its members; functions; families and constants; POSIX's names first, then the extras), each family a paragraph per name. Check each fact against POSIX.1-2024's `poll` and `<poll.h>` pages, glibc 2.39's `sys/poll.h` and `bits/poll.h`, and Linux's `poll(2)`.

| Statement | Form | Text, in short | See |
| --- | --- | --- | --- |
| `[[doc(nfds_t)]];` | type | the unsigned integer type of `poll`'s count of entries; `unsigned long` on Linux | POSIX `<poll.h>` |
| `[[doc(struct pollfd)]];` | tag | one descriptor for `poll`: the descriptor, the events asked, the events found | POSIX `<poll.h>` |
| `[[doc(struct pollfd.fd)]];` | member, `//` text | the descriptor; a negative one is skipped, its `revents` 0 | POSIX `<poll.h>` |
| `[[doc(struct pollfd.events)]];` | member | the events to wait for, `POLL` flags joined with `|` | POSIX `<poll.h>` |
| `[[doc(struct pollfd.revents)]];` | member | written by `poll`: the events asked that hold, and `POLLERR`, `POLLHUP` and `POLLNVAL` | POSIX `<poll.h>` |
| `[[doc(poll)]];` | function | `fds`, `nfds`, `timeout` (ms, -1 forever, 0 at once); returns the count of entries with `revents` not 0, 0 on timeout, -1 with `errno` (`EINTR`, `EINVAL`, `ENOMEM`, `EFAULT`); never restarted after a signal handler on Linux. Cost: one system call, `poll` (`ppoll` on AArch64 and RISC-V 64, which have no `poll` system call), O(n), which waits | POSIX `poll` |
| `[[doc(ppoll), optional]];` | function | `poll` with a `struct timespec` timeout (null for forever) and a signal mask set for the wait only; POSIX.1-2024 has it, glibc declares it only under `_GNU_SOURCE`. Cost: one system call, `ppoll` | POSIX `ppoll` |
| `[[doc(POLLIN, POLLRDNORM, POLLRDBAND, POLLPRI, POLLOUT, POLLWRNORM, POLLWRBAND)]];` | family | the events `events` takes and `revents` reports, a paragraph each | POSIX `<poll.h>` |
| `[[doc(POLLERR, POLLHUP, POLLNVAL)]];` | family | reported in `revents` whether asked or not, a paragraph each | POSIX `<poll.h>` |
| `[[doc(POLLMSG, POLLREMOVE, POLLRDHUP), optional]];` | family | Linux's own, declared only under `_GNU_SOURCE`; `POLLRDHUP`: a stream socket's peer closed or shut down writing | Linux `poll(2)`, or glibc's `bits/poll.h` for a name with no man page |

`struct timespec` comes into scope with `ppoll` under `-D_GNU_SOURCE`; its text stays in `std::libc::time` (`docs/std/posix.md`), and `__sigset_t` is a `_` name, out of scope. The module doc comment's first paragraph follows `wait.cove`'s; its example:

```cove
import std::posix::poll;

bool readable_now(int fd) {
    struct pollfd entry = { .fd = fd, .events = POLLIN };

    return poll::poll(&entry, 1, 0) == 1 && (entry.revents & POLLIN) != 0;
}
```

---

## Ordered Implementation Steps

1. **`lib/std/posix/poll.cove`** (new): the license header, the module doc comment with the example above, `import c "poll.h";`, `// Importers get every name its header makes visible here.`, `export c "poll.h";`, and the doc statements of Internal Structure's table, in its order. Check: `build/release/cove check --index` on a file importing `std::posix::poll` prints a `cdoc` line for `poll`, `POLLIN`, `struct pollfd` and `struct pollfd.revents`; with `--cflag -D_GNU_SOURCE`, for `ppoll` and `POLLRDHUP` too.
2. **`lib/std/time.cove`**: after the units enum ([lib/std/time.cove:42](../lib/std/time.cove#L42)), the `FOREVER` enum of Public API. Check: `grep -n 'FOREVER = INT64_MAX' lib/std/time.cove` gives one line.
3. **`lib/std/io.cove`**, imports ([lib/std/io.cove:35-43](../lib/std/io.cove#L35)): add the five imports of Public API. Update the comment above the imports ([lib/std/io.cove:30-34](../lib/std/io.cove#L30)): "and Fd's three loops" becomes "Fd's four loops, `set_nonblocking` and `poll`", the functions that are not `inline`. Update the module doc comment's first paragraph ([lib/std/io.cove:6-8](../lib/std/io.cove#L6)): after "`Fd`, a descriptor", add "and `poll`, which waits until descriptors are ready". The export line stays as it is.
4. **`lib/std/io.cove`**, `impl Fd`: add `write_some` after `read_some` and `set_nonblocking` after `write_bytes`; rewrite `write_bytes` ([lib/std/io.cove:553](../lib/std/io.cove#L553)) over `write_some`, with the added sentence in its doc comment. Check: `grep -c 'unistd::write(' lib/std/io.cove` gives 3, `FileWriter`'s drain and `write_some`'s two calls.
5. **`lib/std/io.cove`**, after `impl Fd`'s closing brace ([lib/std/io.cove:571](../lib/std/io.cove#L571)): `PollEntry`, the four `static_assert`s, the event enum and `poll`, as Internal Structure gives them. Check: in `tests/std`, `build/release/cove check` reports nothing.
6. **`lib/std/net.cove`**: add `import std::posix::poll;` after `std::posix::inet` ([lib/std/net.cove:46](../lib/std/net.cove#L46)). `accept` ([lib/std/net.cove:597](../lib/std/net.cove#L597)) takes `bool nonblocking = false`, computes `int flags = SOCK_CLOEXEC | (nonblocking ? SOCK_NONBLOCK : 0);` once and passes `flags` to both `accept4` calls. `connect` ([lib/std/net.cove:646](../lib/std/net.cove#L646)) becomes Internal Structure's. Add `finish_connect` after `connect`, `write_some` before `write_bytes`, and rewrite `write_bytes` ([lib/std/net.cove:678](../lib/std/net.cove#L678)) over it. Update the doc comments of `accept`, `connect` and `TcpStream` (its list of promoted methods gains `set_nonblocking`), the module doc comment's "Every call blocks" sentence ([lib/std/net.cove:8](../lib/std/net.cove#L8)) to "Every call blocks, unless the socket is non-blocking, when a call that would wait fails with `EAGAIN`; `io::poll` waits until sockets are ready", and the comment above the imports ([lib/std/net.cove:29-31](../lib/std/net.cove#L29)) with "A connect a signal interrupts is finished by polling for POLLOUT." Check: `grep -v '^\s*\(\*\|//\|/\*\)' lib/std/net.cove | grep -c 'MSG_NOSIGNAL'` gives 1, in `TcpStream::write_some`.
7. **Size check**: run Verification's formulas 1. Over the budget, simplify before going on.
8. **`tests/std/source/time_test.cove`**: the `FOREVER` test of Expected Behaviour.
9. **`tests/std/source/io_test.cove`**: add `import std::time;` and `import std::posix::signal;` (for the alarm test, as `time_test.cove` does) and the io tests of Expected Behaviour, with a `SIGALRM` handler and a `static volatile sig_atomic_t` as `time_test.cove:13-19`. Check: `build/release/cove test --filter io_test` in `tests/std`, debug and `--release`.
10. **`tests/std/source/net_test.cove`**: add `import std::io;` and `import std::time;`; the net tests of Expected Behaviour; rewrite `writing_after_the_peer_closed_fails_without_sigpipe` ([tests/std/source/net_test.cove:337](../tests/std/source/net_test.cove#L337)) to wait with `io::poll` over `io::PollEntry reset[1] = { { .fd = client.fd } };` and `10 * time::SECOND`, and to check `client.write_some("x", 1)` after it as well as `write_bytes`; drop `import c "poll.h";`. Check: `build/release/cove test --filter net_test`, debug and `--release`.
11. **`tests/project/test_vscode.sh`**: after `checkHovers('posixnethover', …)` ([tests/project/test_vscode.sh:2095](../tests/project/test_vscode.sh#L2095)), one more: `checkHovers('posixpollhover', ['import std::posix::poll;', '', 'int main() {', '    struct pollfd entry = { .fd = 0, .events = POLLIN };', '', '    return poll::poll(&entry, 1, 0) + entry.revents;', '}', ''], ['poll', 'POLLIN', 'struct pollfd', 'struct pollfd.revents']);`. The coverage check already reads every module of `lib/std/posix/`. Check: `make test ONLY='project/test_vscode'`.
12. **`make PROFILE=release api-docs`**: writes `docs/api/std/io.md`, `net.md`, `time.md`, the new `posix/poll.md` and the index line in `docs/api/README.md`. Check: `git status docs/api` shows those five files.
13. **Documents**, as Documentation Impact lists: `docs/std/io.md`, `docs/std/net.md`, `docs/std/time.md`, `docs/std/posix.md`, `docs/std/README.md`, `docs/rationale/networking.md`, `docs/from-c.md`. Check: `make test ONLY='site docs/*'`.
14. **Records**: `.agents/ssot/std-net.md`, `std-io.md`, `paths-and-files.md`, `time.md`, `c-standard-library.md`, `README.md`, and `ROADMAP.md`, as Documentation Impact lists. Check: `grep -n 'std-net-poll' .agents/ssot/std-net.md ROADMAP.md` names this plan as implemented, nowhere as to come.
15. **Targeted runs**: `make test ONLY='std* api* project/test_vscode fmt/std tools'`, through the guard; it runs std's UBSan run and its AArch64 and RISC-V 64 runs under QEMU.
16. **Full run**: one `make test` at the end, through the guard. No `make test-checked`: nothing under `src/` changes.

---

## Files to Create / Modify / Delete

| Action | File |
| --- | --- |
| Create | `lib/std/posix/poll.cove` |
| Modify | `lib/std/io.cove` |
| Modify | `lib/std/net.cove` |
| Modify | `lib/std/time.cove` |
| Modify | `tests/std/source/io_test.cove` |
| Modify | `tests/std/source/net_test.cove` |
| Modify | `tests/std/source/time_test.cove` |
| Modify | `tests/project/test_vscode.sh` |
| Create | `docs/api/std/posix/poll.md` (written by `make api-docs`) |
| Modify | `docs/api/README.md`, `docs/api/std/io.md`, `docs/api/std/net.md`, `docs/api/std/time.md` (written by `make api-docs`) |
| Modify | `docs/std/io.md` |
| Modify | `docs/std/net.md` |
| Modify | `docs/std/time.md` |
| Modify | `docs/std/posix.md` |
| Modify | `docs/std/README.md` |
| Modify | `docs/rationale/networking.md` |
| Modify | `docs/from-c.md` |
| Modify | `.agents/ssot/std-net.md` |
| Modify | `.agents/ssot/std-io.md` |
| Modify | `.agents/ssot/paths-and-files.md` |
| Modify | `.agents/ssot/time.md` |
| Modify | `.agents/ssot/c-standard-library.md` |
| Modify | `.agents/ssot/README.md` |
| Modify | `ROADMAP.md` |

---

## Expected Behaviour

Every test is a `[[test]]` in `tests/std`, so each runs in its own single-threaded process, natively, under UBSan and under QEMU. Sockets are on `127.0.0.1` with port 0, as `net_test.cove`'s helpers make them. A wait for something that will happen has a bound of 10 s, far longer than loopback takes, as the existing reset test has; a wait that must not end early is a lower bound only.[^tests-reliable]

### `std::time` (`time_test.cove`)

- `forever_is_the_longest_duration`: `time::FOREVER == INT64_MAX`.

### `io::poll`, `set_nonblocking` and `write_some` (`io_test.cove`, pipes from `unistd::pipe`)

- `poll_skips_zero_entries_and_times_out`: `io::PollEntry entries[2] = {};` with `20 * time::MILLISECOND` returns `(0, success)` after at least 20 ms; both `found` are 0, and both `fd.raw()` are -1 afterwards.
- `poll_of_zero_or_less_returns_at_once`: `{}` entries with `0` and with `-5 * time::SECOND` each return `(0, success)`. No upper time bound: a negative timeout taken as "forever" would hang until the runner's timeout and fail.
- `poll_rounds_a_timeout_up_to_a_millisecond`: `{}` entries with timeout `1` (1 ns) return after at least 1 ms.
- `poll_of_an_empty_array_waits_for_the_timeout`: `io::poll((Slice<io::PollEntry>){}, 5 * time::MILLISECOND)` returns `(0, success)` after at least 5 ms (and UBSan finds no null-pointer arithmetic).
- `poll_finds_a_pipe_readable_once_written`: entries `{ read end, READABLE }` and `{ write end, WRITABLE }` with timeout 0 give `(1, success)`, `found` 0 and `WRITABLE`. After a 1-byte write, with `time::FOREVER`: `(2, success)`, `found` `READABLE` and `WRITABLE`. Each `fd.raw()` is its pipe end again after each call.
- `poll_reports_hang_up_and_not_open`: close the write end; `{ read end, READABLE }` finds `HANG_UP` set; an entry holding the closed write end's number finds `NOT_OPEN`; the count is 2.
- `poll_after_a_signal_handler_is_eintr`: with a `SIGALRM` handler and `alarm(1)`, one `{}` entry and `5 * time::SECOND` return 0 and `e.is(EINTR, error::ERRNO)`, after about 1 s; the handler and the runner's alarm are put back, as `time_test.cove`'s `sleep_resumes_after_a_signal` does.
- `set_nonblocking_makes_an_empty_read_eagain`: on a pipe's read end, `set_nonblocking(true)` succeeds and `F_GETFL` shows `O_NONBLOCK`; `read_some` gives `(0, EAGAIN)`; `set_nonblocking(true)` again succeeds; `set_nonblocking(false)` clears `O_NONBLOCK`.
- `set_nonblocking_on_no_descriptor_is_ebadf`: `(io::Fd){}.set_nonblocking(true)` is `EBADF`.
- `write_some_writes_what_fits`: on a non-blocking pipe's write end, `write_some` of a 128 KiB static block returns `n` with `0 < n < 128 KiB` and success (Linux's pipe holds 64 KiB; the test does not assume the size); then `write_some(block, 1)` gives `(0, EAGAIN)`, `write_bytes(block, 1)` gives `EAGAIN`, and `write_some(block, 0)` gives `(0, success)`.

### Non-blocking sockets (`net_test.cove`)

- `a_nonblocking_connect_finishes_once_writable`: `TcpStream::connect(local, .nonblocking = true)` succeeds; `io::poll` of `{ client.fd, WRITABLE }` with `10 * time::SECOND` gives 1 and `WRITABLE` set; `client.finish_connect()` succeeds; `listener.accept()` succeeds; `client.write_bytes("ping", 4)` and `server.read_some` give `"ping"`; `client.read_some` gives `(0, EAGAIN)`.
- `a_refused_nonblocking_connect_reports_at_finish`: to a socket bound and not listening (as `connecting_where_nothing_listens_is_econnrefused` makes one), `connect(…, .nonblocking = true)` either fails with `ECONNREFUSED` at once, or succeeds and then `io::poll` for `WRITABLE` gives 1 and `finish_connect()` gives `ECONNREFUSED`. Both outcomes pass; the probe saw the second.
- `finish_connect_on_an_unconnected_socket_is_enotconn`: a `socket::socket(AF_INET, SOCK_STREAM, 0)` wrapped as `(net::TcpStream){ .fd = net::Fd::from_raw(fd) }` gives `ENOTCONN`; `(net::TcpStream){}.finish_connect()` gives `EBADF`.
- `accept_can_make_a_nonblocking_stream`: after a blocking connect, `listener.accept(.nonblocking = true)` gives a stream whose `read_some` is `(0, EAGAIN)` and which is close-on-exec (`closes_on_exec`); `listener.accept()` without the argument gives a stream without `O_NONBLOCK`.
- `a_nonblocking_listener_accept_is_eagain`: after `listener.set_nonblocking(true)`, `accept()` with no connection waiting gives `EAGAIN` and a stream whose `raw()` is -1.
- `poll_finds_a_listener_readable_with_a_connection_waiting`: `{ listener.fd, READABLE }` with timeout 0 gives 0; after a connect, with `10 * time::SECOND`, 1 and `READABLE` set; `accept` then succeeds.
- `a_nonblocking_udp_receive_is_eagain_until_a_datagram`: after `u.set_nonblocking(true)`, `receive_from` gives `EAGAIN`; after another socket's `send_to`, `io::poll` for `READABLE` with `10 * time::SECOND` gives 1 and `receive_from` gives the datagram.
- `a_stream_write_some_sends_what_it_can`: `client.write_some("ping", 4)` gives `(4, success)` and the server reads `"ping"`.
- `writing_after_the_peer_closed_fails_without_sigpipe` (rewritten): `io::poll` of `{ client.fd }` with `asked` 0 gives 1 within 10 s, `found` holding `ERROR` or `HANG_UP`; then `client.write_some("x", 1)` and `client.write_bytes("x", 1)` each give `EPIPE` or `ECONNRESET`, with no `SIGPIPE`.

### Reaching the new methods

One row per call, one column per type that has it, each cell the test that covers it:

| Call | `io::Fd` (pipe) | `TcpListener` | `TcpStream` | `UdpSocket` |
| --- | --- | --- | --- | --- |
| `set_nonblocking(true)`, then the call that would wait | `read_some`: `EAGAIN` (`set_nonblocking_makes_an_empty_read_eagain`) | `accept`: `EAGAIN` (`a_nonblocking_listener_accept_is_eagain`) | `read_some`: `EAGAIN` (`a_nonblocking_connect_finishes_once_writable`) | `receive_from`: `EAGAIN` (`a_nonblocking_udp_receive_is_eagain_until_a_datagram`) |
| `write_some` | `write(2)` (`write_some_writes_what_fits`) | not tested: a write on a listener is meaningless | its own, `send` with `MSG_NOSIGNAL` (`a_stream_write_some_sends_what_it_can`) | not tested |
| in an `io::PollEntry` | `READABLE`, `WRITABLE`, `HANG_UP`, `NOT_OPEN` (pipe tests) | `READABLE` (`poll_finds_a_listener_readable_with_a_connection_waiting`) | `WRITABLE`, `ERROR` or `HANG_UP` (connect and reset tests) | `READABLE` (UDP test) |

### Not testable by `cove test`

- The blocking `connect`'s wait after `EINTR`: a loopback handshake ends before any signal can interrupt it. Recorded as a known gap; its last step, `finish_connect`, is tested.
- `poll`'s second and later pieces of a timeout over 24.8 days. Recorded as a known gap.

---

## Verification

1. **Size:** `git diff --numstat main -- lib/std` gives at most 560 added lines in all. `git diff -U0 main -- lib/std | grep '^+[^+]' | grep -v '^+\s*$' | grep -v '^+\s*//' | grep -v '^+\s*/\?\*' | wc -l` gives at most 130.
2. **Targeted tests:** in `tests/std`, `build/release/cove test --filter io_test`, `--filter net_test` and `--filter time_test`, in debug and `--release`. Then `make test ONLY='std* api* project/test_vscode fmt/std'`, through the guard, which runs std's UBSan run and its QEMU runs for AArch64 and RISC-V 64, checks `docs/api/`, the `Example:` blocks and `std::posix::poll`'s doc statements under `-D_GNU_SOURCE`.
3. **Full run:** one `make test` at the end, through the guard. It compiles `docs/std/net.md`'s new whole-file example, builds the site strictly, and runs `tests/project/test_vscode.sh`, which finds Cove's text on every name `poll.h` makes visible and a doc comment on every new declaration.
4. **Style:** `python3 tools/style_check.py` finds nothing in `lib/`; `cove fmt --check --libraries` in a copy of `tests/std` prints nothing.
5. **Greps:**
    - `grep -c 'import c' lib/std/io.cove` gives 0: `std::io` reaches C only through modules.
    - `grep -v '^\s*\(\*\|//\|/\*\)' lib/std/net.cove | grep -c 'MSG_NOSIGNAL'` gives 1.
    - `grep -n 'poll.h' tests/std/source/net_test.cove` gives nothing.
    - `grep -n 'std::posix::poll' docs/std/posix.md docs/api/README.md` gives one line each.
    - `grep -n 'abandoned' .agents/ssot/std-net.md docs/std/net.md docs/rationale/networking.md` gives nothing.

---

## Documentation Impact

- **`docs/std/io.md`**:
    - Its first paragraph's list of imports ([docs/std/io.md:11-15](../docs/std/io.md#L11)) names `std::posix::fcntl`, `std::posix::poll` (as `cpoll`) and `std::time`, which pass on nothing.
    - "Descriptors: Fd" ([docs/std/io.md:215](../docs/std/io.md#L215)): "Its three methods for bytes" becomes four, `read_some` and `write_some` having names of their own; the table gains `fd.write_some(data, size)`, one `write`: the count it took, which may be fewer than `size` on a pipe, socket or terminal, and is must-use; a paragraph on `fd.set_nonblocking(on)`: what `EAGAIN` means, its two `fcntl` calls, and that `write_bytes`'s `EAGAIN` on a non-blocking descriptor hides the count, so a non-blocking writer uses `write_some`.
    - A new section after it, "Readiness: poll": `io::PollEntry` and its three fields; the six constants as the table of Architecture Decisions gives them; `{}` entries are skipped; the timeout's rounding, zero or less, and `time::FOREVER`; `EINTR`, and that a program with a signal handler polls in a loop; a fragment that waits for two pipes.
- **`docs/std/net.md`**:
    - The intro ([docs/std/net.md:5-8](../docs/std/net.md#L5)): "Every call blocks until it is done" becomes "Every call blocks until it is done, unless the socket is non-blocking", with a link to the new section.
    - "TCP": the table ([docs/std/net.md:189-196](../docs/std/net.md#L189)) gains `s.write_some(data, size)` (the stream's own: one `send` with `MSG_NOSIGNAL`), `s.set_nonblocking(on)` and `s.finish_connect()`.
    - "Signals and blocking" ([docs/std/net.md:217-225](../docs/std/net.md#L217)) becomes "Non-blocking sockets and polling": `connect(address, .nonblocking = true)`, `io::poll` for `io::WRITABLE`, then `finish_connect()`; `accept(.nonblocking = true)`; `set_nonblocking` for a listener or a UDP socket; `write_some` for writes; and the whole-file example below. Then "Signals": the `EINTR` paragraph, with `connect` now waiting for an interrupted handshake to end, and the `SA_RESTART` sentence kept. The line "Non-blocking sockets and readiness polling are to come" goes.
    - The example, which `make test` compiles with `cove emit` (it has no `main`):

        ```cove
        // connect_within.cove
        import std::net;
        import std::io;
        import std::time;
        import std::error;
        import std::libc::errno;
        import std::types { size_t };

        /**
         * Connects to an address, waiting at most `limit` for the handshake.
         *
         * Parameters:
         * - `to`: the peer.
         * - `limit`: the longest wait.
         *
         * Returns:
         * - `net::TcpStream`: the connection, non-blocking, which the caller closes; `{}` on failure.
         * - `net::Error`: `ETIMEDOUT` when the handshake takes longer than `limit`, else the connection's result.
         */
        (net::TcpStream, net::Error) connect_within(net::Address to, time::Duration limit) {
            net::TcpStream s, net::Error e = net::TcpStream::connect(to, .nonblocking = true);

            if (e.failed()) {
                return (net::TcpStream){}, e;
            }

            io::PollEntry entries[1] = { { .fd = s.fd, .asked = io::WRITABLE } };
            size_t ready, net::Error result = io::poll(entries, limit);

            if (!result.failed()) {
                result = ready == 0 ? (net::Error){ ETIMEDOUT, error::ERRNO } : s.finish_connect();
            }

            if (result.failed()) {
                (void)s.close();    // the failure that matters is the connection's

                return (net::TcpStream){}, result;
            }

            return s, (net::Error){};
        }
        ```

- **`docs/std/time.md`**, "Durations" ([docs/std/time.md:24](../docs/std/time.md#L24)): a sentence on `time::FOREVER`, the longest `Duration`, which `io::poll` takes as no timeout.
- **`docs/std/posix.md`**: a table row `| std::posix::poll | poll.h |` between `netdb` and `signal`; after the socket headers' paragraph, one sentence: `ppoll` brings `struct timespec` under `-D_GNU_SOURCE`, whose text stays in `std::libc::time`.
- **`docs/std/README.md`**: the `std::io` line ([docs/std/README.md:15](../docs/std/README.md#L15)) adds "descriptors, and `poll`, which waits until they are ready"; the `std::net` line adds "non-blocking or blocking".
- **`docs/rationale/networking.md`**: under Why, bullets for `poll` in `std::io` over the caller's array (the in-place conversion, the `struct pollfd` layout), the rounded timeout and `time::FOREVER`, `EINTR` returned, `nonblocking` on `connect` and `accept` only, `finish_connect`'s two calls, and `write_some`; under Cost, `poll` (one system call, two passes of adds), `set_nonblocking` (two `fcntl`, one when unchanged), `finish_connect` (a `getsockopt`, a `getpeername`), `write_some` (one call), and the blocking `connect`'s calls after a signal; under Not chosen, replace "Repeating an interrupted connect" ([docs/rationale/networking.md:66-68](../docs/rationale/networking.md#L66)) with the rejected options of the footnotes `entry-layout`, `timeout`, `eintr` and `set-nonblocking`, one bullet each.
- **`docs/from-c.md`**, the C-patterns table, after the `socket` and `connect` row ([docs/from-c.md:208](../docs/from-c.md#L208)):
    - `| poll over an array of struct pollfd | size_t n, io::Error e = io::poll(entries, timeout); over io::PollEntry entries[n], with import std::io; | [Networking](rationale/networking.md) |`
    - `| fcntl with F_GETFL, then F_SETFL with O_NONBLOCK | fd.set_nonblocking(true) | [Networking](rationale/networking.md) |`
    - `| A non-blocking connect, EINPROGRESS, poll for POLLOUT and getsockopt(SO_ERROR) | net::TcpStream::connect(address, .nonblocking = true), io::poll for io::WRITABLE, then s.finish_connect() | [Networking](rationale/networking.md) |`
    (each code span in backticks, as the table's other rows write them).
- **`docs/api/`**: `make PROFILE=release api-docs` (step 12); never edited by hand.
- **`.agents/ssot/std-net.md`**: the first line's "every call blocks" becomes "blocking, or non-blocking with `io::poll` from `std::io`"; Decisions gains this plan's user decisions, the four bullets of "The user's decisions" above, recorded in `plans/implemented/std-net-poll.md`; Plan choices gains, as choices of `plans/implemented/std-net-poll.md`: `accept` and `connect` take `nonblocking` (`SOCK_NONBLOCK`), the listener and UDP socket use `set_nonblocking`; a non-blocking `connect`'s `EINPROGRESS` is success; `finish_connect` reads `SO_ERROR`, then `getpeername`, `ENOTCONN` while unfinished; the blocking `connect` finishes a handshake a signal interrupted, by `poll` for `POLLOUT` and `finish_connect`; `TcpStream::write_some` with `MSG_NOSIGNAL`, `write_bytes` over it; `std::posix::poll` imported for `connect`. The bullet "`accept`, …; `connect` closes the socket and returns `EINTR`" becomes "… repeat a call after `EINTR`; `connect` waits for an interrupted handshake to end". Known gaps: remove "An interrupted `connect` is abandoned" (line 30); add "The blocking `connect`'s wait after `EINTR` is untested: a loopback handshake ends before a signal can interrupt it; `finish_connect`, its last step, is tested."
- **`.agents/ssot/std-io.md`**: Plan choices gains, as choices of `plans/implemented/std-net-poll.md`: `io::poll` and `io::PollEntry` in `std::io`; `PollEntry` laid out as `struct pollfd`, `fd` converted in place to C's descriptor for the call, `{}` skipped; six `short` constants; the timeout rounded up to milliseconds, zero or less at once, waits of at most `INT_MAX` ms repeated for the rest, `time::FOREVER`; `EINTR` returned, not retried; `set_nonblocking` by `F_GETFL` and `F_SETFL`, skipped when unchanged; `write_some`, must-use, and `write_bytes` over it; `std::posix::poll` imported `as cpoll`; `offsetof` from `std::libc::stddef`. Known gaps: "`poll`'s pieces after the first, for a timeout over 24.8 days, are untested."
- **`.agents/ssot/paths-and-files.md`**: rule 7 ([.agents/ssot/paths-and-files.md:41](../.agents/ssot/paths-and-files.md#L41)): after "(built: `io::Fd::read_some`, plan std-net)", add "and its write, `io::Fd::write_some` (plan std-net-poll), which a non-blocking writer needs, as `write_bytes`'s `EAGAIN` hides the count". Rule 10 ([.agents/ssot/paths-and-files.md:44](../.agents/ssot/paths-and-files.md#L44)): "streams and descriptors' reads and writes, and readiness polling (`io::poll`), in `std::io`". The layering sentence of the std-path-conventions plan choices: `std::io` also imports `std::time`.
- **`.agents/ssot/time.md`**: Plan choices gains `time::FOREVER`, `INT64_MAX` nanoseconds, an enumerator of its own enum, for waits with no timeout (plan std-net-poll).
- **`.agents/ssot/c-standard-library.md`**: under the posix-net-headers choices, a line: `std::posix::poll` (`poll.h`), made by plan std-net-poll, with `ppoll` and `POLLMSG`, `POLLREMOVE`, `POLLRDHUP` `optional`, and `struct timespec`'s text left in `std::libc::time`.
- **`.agents/ssot/README.md`**: the Networking line ([.agents/ssot/README.md:41](../.agents/ssot/README.md#L41)): "blocking" becomes "blocking or non-blocking, `io::poll`"; the std::io line adds "`poll` over the caller's `PollEntry` array; `write_some`".
- **`ROADMAP.md`**:
    - The "Today std holds" sentence ([ROADMAP.md:5](../ROADMAP.md#L5)): `std::io` (a readable API over `stdio.h`, descriptors and readiness polling); `std::net` (TCP and UDP sockets, blocking or not, and address resolution).
    - The Status table's tier 2 row ([ROADMAP.md:22](../ROADMAP.md#L22)): drop "`std::net`'s readiness polling" from What is left.
    - The `std::net` row ([ROADMAP.md:112](../ROADMAP.md#L112)): Done; "readiness polling is to come (plan std-net-poll)" becomes "readiness polling: `io::poll`, `io::Fd::set_nonblocking`, non-blocking `connect` and `accept`, `finish_connect` and `write_some`, and `std::posix::poll` (`plans/implemented/std-net-poll.md`)".
    - The recommended order's item 6 ([ROADMAP.md:327](../ROADMAP.md#L327)): drop "and `std::net`'s readiness polling" from Left.

---

## Potential Challenges

- **`poll` the function and `poll` the module.** In `io.cove`, import the module `as cpoll`, as Public API shows; the probe compiled a module imported `as cwait` beside a function named `wait`.
- **Restoring the descriptors.** `poll` must add 1 back to every entry on every path, failure included; read `errno` into the `Error` before that loop, as Internal Structure does.
- **Empty slices.** Index `entries.data[i]`; never form `entries.data + entries.len`, which is `null + 0` for `{}` and fails the UBSan run.
- **`POLLHUP` on a pipe.** Linux reports `HANG_UP` on a read end once every writer closed; the test checks the bit with `&`, not equality, since `READABLE` may join it.
- **The closed descriptor in the `NOT_OPEN` test.** Use the number right after `close`, with no call that opens a descriptor in between; the test's process is single-threaded.
- **QEMU and the alarm test.** QEMU's user mode passes `poll` to the host's `ppoll`; a 1 s alarm comes while the call waits in the host kernel, which returns `EINTR`. The finite 5 s timeout turns any restart into a failure rather than a hang.
- **WSL's mirrored loopback** delivers a reset after hundreds of writes' time (std-net's Implementation Notes); every wait on the network uses `io::poll` with a 10 s bound, never a count of writes.
- **Doc statements under `-D_GNU_SOURCE`.** `make test ONLY='api/posix-gnu project/test_vscode'` checks `ppoll` and the GNU family's `optional` entries; a name the check reports that the table lacks goes into the module and the Implementation Notes.

---

## Critical Files

- [lib/std/io.cove](../lib/std/io.cove): `Fd`, `read_some` and `write_bytes`, the precedent for `write_some` and the home of `poll`.
- [lib/std/net.cove](../lib/std/net.cove): `connect`, `accept`, `TcpStream::write_bytes`, `fail_and_close` and `open_socket`.
- [lib/std/posix/wait.cove](../lib/std/posix/wait.cove) and [lib/std/posix/socket.cove](../lib/std/posix/socket.cove): the layout of a `std::posix` module, member entries and `optional` statements.
- [lib/std/time.cove](../lib/std/time.cove) and [lib/std/thread.cove:318](../lib/std/thread.cove#L318): `Duration`, its units, and `wait_for`'s rule for zero or less.
- [plans/implemented/std-net.md](implemented/std-net.md) and [plans/implemented/posix-net-headers.md](implemented/posix-net-headers.md): the decisions and choices this plan builds on.
- [tests/std/source/net_test.cove](../tests/std/source/net_test.cove), [io_test.cove](../tests/std/source/io_test.cove) and [time_test.cove](../tests/std/source/time_test.cove): the helpers, the pipe tests and the alarm test.
- [docs/conventions.md](../docs/conventions.md): the doc comment layouts and `Cost:` sections.
- [.agents/ssot/std-net.md](../.agents/ssot/std-net.md), [std-io.md](../.agents/ssot/std-io.md), [paths-and-files.md](../.agents/ssot/paths-and-files.md) and [c-standard-library.md](../.agents/ssot/c-standard-library.md).

---

## Non-Goals

- **`epoll`, `kqueue` and `io_uring`.** Linux-only facilities come after POSIX, as the user decided; a later plan, with its own measurements.
- **`select` and `pselect`.** `poll` has no `FD_SETSIZE` limit and serves the same need.
- **`ppoll` in `std::io`.** Reachable raw through `std::posix::poll` under `-D_GNU_SOURCE`; a signal mask for the wait is for a program that manages signals itself.
- **An event loop, reactor or timer wheel.** `poll` over the caller's array is the layer; a loop is the program's.
- **A `nonblocking` argument on `TcpListener::bind` and `UdpSocket::bind`.** `set_nonblocking` serves a long-lived socket.
- **`is_nonblocking`, `peer_address`, socket timeouts (`SO_RCVTIMEO`, `SO_SNDTIMEO`).** No caller in this plan needs them.
- **Pipes in `std::os`.** The tests make pipes with `unistd::pipe`.
- **A benchmark.** std's own work is a few adds per entry around one system call.[^no-bench]
- **`-D_GNU_SOURCE` builds of `std::net`.** The transparent-union gap stays with plan `transparent-union-parameters`; `getpeername`, which `finish_connect` calls, is among the functions it covers.

---

## Notes

[^poll-in-io]: The roadmap row puts polling under `std::net`, and the brief left the placement to this plan. `poll` takes any descriptor, and a program waiting on a pipe from `os::spawn` or on standard input should not import `std::net` for it. `std::io` already holds `io::Fd`, the type of each entry, and rule 10 of `.agents/ssot/paths-and-files.md` places descriptors' operations there. Re-exporting `poll` from `std::net` was not chosen: rule 10 gives each operation one name in one module.

[^entry-layout]: Three other layouts were considered. An entry with a bare `int fd` would need no conversion, but its `{}` would watch standard input, the trap that made `io::Fd` hold the descriptor plus one, and it would leave the user's decision that `io::Fd` is the descriptor type. Copying the entries into a `struct pollfd` array would need a buffer: a fixed one on the stack caps the count, and an allocated one is the hidden allocation the principles forbid. A private `struct pollfd` inside the entry, with methods to read and set it, would add four or more methods with doc comments for what three public fields give. The in-place conversion costs one add per entry each way, against a system call that copies every entry into the kernel and back. Casting `PollEntry *` to `struct pollfd *` follows `net::Address`, cast to `struct sockaddr *` for every socket call; the C library's `poll` only passes the pointer to the kernel. While `poll` runs, the caller's entries hold C's descriptors; only a signal handler reading the same array could see that, and such a read would race with the kernel's writes anyway.

[^timeout]: Rounding down would turn a 0.5 ms timeout into 0, a busy loop; POSIX allows `poll` to round up to the clock's resolution, and Linux never wakes before the timeout, so rounding up keeps "at least as long as asked". Treating a negative timeout as "forever", as C's `poll` does with -1, was not chosen: a deadline computed as `deadline.since(now)` goes negative once it has passed, and would then block forever instead of returning at once; `Condition::wait_for` and `time::sleep` also return at once for zero or less. Capping a long timeout at `INT_MAX` milliseconds would report a timeout after 24.8 days when 30 days were asked; the loop of pieces is three lines and exact. `ppoll`, which takes a `struct timespec` and so needs no rounding or pieces, is in POSIX.1-2024, but glibc 2.39 declares it only under `_GNU_SOURCE`, so `std::io` would have to declare it, as `std::net` declares `accept4`, for a precision below 1 ms that the kernel's timer slack mostly erases. `time::FOREVER` is a named `INT64_MAX`, which `Condition::wait_for` already treats as no deadline; a separate `io::NO_TIMEOUT` would be the same value under a name only `poll` uses.

[^eintr]: Retrying, as `time::sleep` does after a handler, would need the time already waited, which `poll`, unlike `nanosleep`, does not report: every call with a finite timeout would read the clock first, about 20 ns through the vDSO, against a `poll` call of a few hundred. Retrying would also hide the signal from an event loop: a handler that sets a flag, such as on `SIGTERM`, would not be seen until a descriptor became ready, so `while (!stop) io::poll(…)` would never stop. Python retries with the time left (PEP 475) because its handlers can raise; a C handler can only set a flag. `accept`, `read_some` and the writes retry, since they have no timeout and their callers wait for one thing. Returning `EINTR` is the system call's own answer. The report asks the user to confirm.

[^set-nonblocking]: `ioctl(FIONBIO)`, one call that sets or clears the flag, is what Rust's `set_nonblocking` uses on Linux, but `FIONBIO` is not POSIX, and the principles ask for POSIX first. `F_SETFL` alone, without `F_GETFL`, would clear other status flags such as `O_APPEND` that the caller set. Skipping `F_SETFL` when nothing changes is what Rust's `fcntl` version does.

[^nonblocking-flags]: A server that polls its connections wants each accepted one non-blocking; `SOCK_NONBLOCK` in `accept4` costs nothing, where `set_nonblocking` would add two `fcntl` calls per connection. A non-blocking connect needs the flag before `connect`, and `connect` makes the socket inside, so the flag must be its argument. A listener or a UDP socket is made once and lives long, so its two `fcntl` calls do not matter, and keeping `bind` as it is leaves the API smaller. Rust's mio makes `connect` non-blocking the same way and treats `EINPROGRESS` as success.

[^finish-connect]: `SO_ERROR` alone reads 0 both when the connection succeeded and while the handshake is still going, so a `finish_connect` called too early would report success for a socket that is not connected, a wrong answer. `getpeername` succeeds only on a connected socket. The probe saw, on loopback, `SO_ERROR` 0 and `getpeername` `ENOTCONN` right after a non-blocking `connect`, `POLLOUT` with `SO_ERROR` 0 for a listener, and `POLLOUT|POLLERR|POLLHUP` with `ECONNREFUSED` for a port with no listener.[^probes] Mapping `ENOTCONN` to `EINPROGRESS` was not chosen: after a failure already read, `SO_ERROR` is 0 and the socket is not connected, and "in progress" would then be wrong; `ENOTCONN` is true in both cases.

[^connect-eintr]: A second `connect` after `EINTR` gives `EALREADY` or `EISCONN`, not the result, which is why std-net closed the socket. With `poll` available, the exact answer is the handshake's own: wait for `POLLOUT`, then read the result as `finish_connect` does. The wait repeats after `EINTR`, as `accept` does, since the caller asked for a blocking connect. On a non-blocking socket, `connect` never waits, so it never meets `EINTR`.

[^write-some]: Without a count, a non-blocking writer could not resend the rest of its bytes and would corrupt the stream. Rule 7 gives a method whose meaning differs from `File`'s its own name; `read_some`'s name sets the pattern. `write_some` is must-use, unlike `write_bytes`, since dropping its count drops the information it exists to give. Making `write_bytes` a loop over `write_some` keeps one `send` with `MSG_NOSIGNAL` in `TcpStream` and one `write` in `io::Fd`; the extra call per short write is nothing beside the system call.

[^posix-module]: Under Cove's default flags (`-D_DEFAULT_SOURCE`), `poll.h` declares `nfds_t`, `struct pollfd` with `fd`, `events` and `revents`, `poll`, and ten `POLL` flags; `-D_GNU_SOURCE` adds `ppoll`, `POLLMSG`, `POLLREMOVE` and `POLLRDHUP`, with `struct timespec` and `__sigset_t`. Read from glibc 2.39's `sys/poll.h` and `bits/poll.h`. No std module documents any of these yet; `signal.cove`'s `POLL_IN` and its kin are other names. At about 150 lines the module is small enough to come with its first user; `std::io` would otherwise need `import c "poll.h";`, and the principle of raw names through a module would wait for another plan.

[^probes]: The probes, on 2026-12-23, after `free -m` showed more than 6 GB available. A C program compiled with `clang -std=c2x -D_DEFAULT_SOURCE` on glibc 2.39: a non-blocking `connect` to a loopback listener returned `EINPROGRESS`, then `SO_ERROR` 0 and `getpeername` `ENOTCONN`, and `poll` gave `POLLOUT`; to a bound socket with no listener, `EINPROGRESS`, then `poll` gave `POLLOUT|POLLERR|POLLHUP` (0x1c), `SO_ERROR` `ECONNREFUSED`; an unconnected socket gave `SO_ERROR` 0 and `ENOTCONN`; an entry with `fd` -1 gave `poll` 0 and `revents` 0, clearing the 77 written there; a non-blocking pipe took 65,536 bytes of 1 MiB, then `EAGAIN`; `F_GETFL` of a non-blocking socket was `0x802`. A Cove file built with `.worktrees/posix-net-headers/build/release/cove` declared a struct of `io::Fd` and two `short`s with `static_assert(sizeof == sizeof(struct pollfd))`, an `enum : short` of `POLLIN` and `POLLOUT`, assigned `READABLE | WRITABLE` and `|=` to the `short` field, cast the struct to `struct pollfd *` for `poll`, and imported `std::posix::wait as cwait` beside its own function `wait`: it built and ran with no warning, and the emitted C named the enumerators `p__READABLE`, with the module prefix.

[^tests-reliable]: Port 0 lets the kernel pick a free port, so parallel `make test` runs never collide; only `127.0.0.1` is used, so no test needs IPv6 or a network. Lower bounds on time ("at least 20 ms") hold on any machine, since Linux never ends a `poll` timeout early; upper bounds appear only as the 10 s waits for events that loopback delivers in microseconds, and as the runner's own timeout, 10 s natively and 60 s under QEMU. The alarm test takes about 1 s, as `time_test.cove`'s sleep test does.

[^no-bench]: The roadmap's first principle asks for measurements against C, C++, Rust and Zig. `io::poll` adds two loops of one add per entry and a few instructions of arithmetic to one `poll` system call; Zig's `std.posix.poll` is the same system call, and Rust's standard library has no `poll`. `set_nonblocking` makes the calls Rust's `fcntl` version makes. There is nothing of std's own to measure; `epoll`'s plan, with its batching, will have.

---

## Implementation Notes

- **Drift from the plan's base (3114e644).** Plan transparent-union-parameters landed first, so `std::net` builds under `-D_GNU_SOURCE` and the Non-Goal on such builds no longer holds; `getpeername` in `finish_connect` takes `(struct sockaddr *)&peer` as `getsockname` does, and `io_test` and `net_test` pass with `--cflag -D_GNU_SOURCE` too. Plan std-time-calendar added `Time`, `DateTime` and `BUFFER_SIZE` to `lib/std/time.cove`; `FOREVER`'s enum goes right after the units enum, before `BUFFER_SIZE`. `lib/std/io.cove` and `lib/std/net.cove` were unchanged, so every line the plan names held.
- **`FOREVER`'s value is spelled out.** `FOREVER = INT64_MAX` in a public enum made cove warn that it cannot tell which names `__INT64_C` forms with `##` in `INT64_MAX`'s expansion (spec 8.5), since the enumerator goes into the module's header. The enumerator is `9223372036854775807`, with its comment naming `INT64_MAX` and the reason; `forever_is_the_longest_duration` checks it equals `INT64_MAX`.
- **Module descriptions.** The plan's added words took `std::io`'s and `std::net`'s module doc comments past the API reference's 60-word limit for a description (66 and 69 words). `std::io`'s lists `poll` beside `Fd` without the plan's "which waits until descriptors are ready"; `std::net`'s reads "Every call blocks unless the socket is non-blocking, when it fails with `EAGAIN` instead", without naming `io::poll`, which the guide's new section does.
- **The hover check's keys.** `checkHovers` hovers the first line holding a key's name, and for `poll` that is `import std::posix::poll;`, which shows the module's doc comment, so `poll` cannot be a key. The check hovers `nfds_t`, `POLLIN`, `struct pollfd` and `struct pollfd.revents`, with a line `nfds_t count = 1;` added to its program; the coverage check still finds Cove's text on `poll` and every other name of `poll.h`, with and without `-D_GNU_SOURCE`.
- **Test types.** `test::equal`'s parameter is `[[exact]]`, so the io tests compare a `found` with `test::equal<short>`.
- **Size (pending the user's review).** By Verification's formula 1, `lib/std/` gains 144 code lines against the budget's 130, and 449 lines in all against 560. The formula counts every added line, and the rewrites of both `write_bytes` loops, `accept`'s two `accept4` calls and `connect`'s body replace 23 code lines that it does not subtract; the net growth is 121 code lines, within the budget and near the plan's estimate of 112, which counted net lines. Nothing was simplified away for it.
- **`EINTR` from `io::poll` (kept, user decision 2026-12-23).** The plan's open point is decided as it stands: `poll` returns 0 and `EINTR` when a signal handler runs, and does not wait again; `poll_after_a_signal_handler_is_eintr` pins it.
- **`std::posix::poll`'s text.** `POLLMSG` is described as defined by Linux and never reported, and `POLLREMOVE` as a flag of Solaris's `/dev/poll` that Linux defines and acts on in no call, from Linux's `poll(2)` and glibc's `bits/poll.h`; `ppoll`'s parameters take POSIX.1-2024's names, `fds`, `nfds`, `timeout` and `sigmask`.
- **Checks run.** In `tests/std`, `cove test --filter io_test`, `net_test` and `time_test` in debug, `--release` and `--cflag -D_GNU_SOURCE` (44, 28 and 20 tests passing); `make test ONLY='project/test_vscode api* fmt/std tools site docs/std/* docs/from-c.md docs/rationale/*'` with simdutf's `PKG_CONFIG_PATH` (109 passed); `make test ONLY='std*'`, std's runs with UBSan, the wider instruction sets and QEMU for AArch64 and RISC-V 64; `python3 tools/style_check.py`. No full `make test`: the run's orchestrator makes it at the end.
- **Audit round 1: the interrupted blocking `connect` is tested.** The plan listed its wait after `EINTR` as not testable, since a loopback handshake ends at once; the audit showed a way. `an_interrupted_blocking_connect_finishes_its_handshake` fills a raw listener's queue (`listen` with a backlog of 0 and one connection), so Linux drops the next SYN; a `SIGALRM` handler installed by `sigaction` without `SA_RESTART` interrupts the second, blocking `connect` and accepts the queued connection, and the client's resent SYN then completes the handshake that `connect` must wait for. With `connect`'s `EINTR` branch reverted to std-net's close-and-return, the test fails. The known gap the plan wanted recorded is not recorded. Invariant: a blocking `connect` returns a connected stream or the handshake's own failure, never `EINTR`; only `connect` reads it, and the test pins it.
- **Audit round 1: `poll`'s writes to `fd` are documented.** `poll`'s `entries` parameter now says that while the call waits each `fd` holds C's descriptor and is restored on every path, and `PollEntry`'s doc comment says a call that succeeds writes `found` (a failed one may leave the previous values). `poll_after_a_signal_handler_is_eintr` checks the restore on the failure path. Invariant: outside the call, an entry's `fd` is the caller's `Fd`; only `poll` changes it, inside the call, and both loops run on every path.
- **Chaining: the interrupted-connect test waits for the queued connection.** The stack's full `make test` failed `an_interrupted_blocking_connect_finishes_its_handshake` once, in the `--release --cflag -UNDEBUG` run: the first connect returns at the SYN-ACK, before the listener has always queued the connection, so under load the second SYN found the queue not yet full, connected at once, and the handler never ran. The test now requires the listener to be readable, the queued connection's sign, before the second connect. With 24 busy loops on the CPUs, the old test failed 1 run of 10 and the new one none of 25.
