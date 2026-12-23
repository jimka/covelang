# std::net, TCP and UDP sockets and address resolution — Implementation Plan

## Overview

A new tier 2 module, `std::net` (`lib/std/net.cove`), gives Cove programs TCP and UDP over IPv4 and IPv6, and host names resolved to addresses. It has four types: `Address`, an IPv4 or IPv6 address and port held by value in 28 bytes; and `TcpListener`, `TcpStream` and `UdpSocket`, each a struct that composes an `io::Fd` ([spec 5](docs/spec/5-composition.md)), so the descriptor's methods (`raw`, `close`, `read_bytes` and the new `read_some`) work on each. It also has the free functions `parse_address` and `resolve`. Every call blocks; readiness polling and non-blocking mode come in a later plan, `std-net-poll`, drafted once this one is implemented (Non-Goals).

The module touches three existing files. `std::io` gains `Fd::read_some`, one `read` call, which rule 7 of [.agents/ssot/paths-and-files.md:41](.agents/ssot/paths-and-files.md#L41) names and reserves for its first user. `std::error` gains a domain, `RESOLVE`, for `getaddrinfo`'s `EAI_` codes, and a code, `INVALID_ADDRESS`. The documents a new top-level module needs come with it: `docs/std/net.md`, a rationale page, the index lines, `mkdocs.yml`, `make api-docs` and the roadmap row. There is no compiler change.

**Budget: at most 330 lines of code in `lib/std/`** (lines that are neither blank nor only a comment, lines holding only a closing brace included), **and at most 1,150 lines in all**, by the formulas in Verification. The estimate is 305 code lines: `net.cove` about 282, `io.cove` 16 (`read_some`), `error.cove` 7. A prototype of `net.cove`'s address, resolve, listener and stream parts (about 150 code lines) compiled and ran on x86-64 under Cove's default flags; a C program making the same calls ran natively and under QEMU for AArch64 and RISC-V 64 (Notes, [^probes]). The sectioned doc comments with `Cost:` and the blank lines bring the total to about 1,050. Tests and documents are outside the budget.

---

## Decisions Made by the User

Not open:

1. The roadmap row (ROADMAP.md, tier 2): TCP and UDP sockets, address resolution, then readiness polling; built in Cove, not bound. POSIX first; Linux-only facilities such as `epoll` later.
2. Tier 2's conventions ([.agents/ssot/paths-and-files.md](.agents/ssot/paths-and-files.md)): text and paths are `Str`; every descriptor std opens is close-on-exec (rule 6); `io::Fd` is the descriptor type (rule 4), and the code that opened a descriptor closes it (rule 5).
3. The roadmap's principles: performance first, with each function's cost stated and nothing the caller did not ask for; thin wrappers over POSIX in `std::io`'s style, with readable names, enums for flags, and values then an `Error`; raw C names reachable through a module that only imports the header; explicit allocation; POSIX only, 64-bit only.
4. The compiler port is deferred (2026-12-23): `std::net` is designed for general use.
5. The simplest design, under a hard size budget.
6. The report's questions, answered with its recommendations (2026-12-23):
    - The raw socket headers get a header-only module in a separate later plan, `posix-net-headers`; until then `net.cove` imports `sys/socket.h`, `netinet/in.h`, `netdb.h` and `arpa/inet.h` privately, and programs reach the raw names with their own `import c` lines.
    - The transparent-union parameters that glibc gives `bind`, `connect`, `accept` and others under `-D_GNU_SOURCE` are a compiler gap, recorded in `.agents/ssot/std-net.md`; a compiler plan, `transparent-union-parameters`, closes it after this plan.
    - `accept4`, declared in Cove by its C name under `#ifndef _GNU_SOURCE`, as `_mkostemp` is, is accepted.
    - Error code 11 is also claimed by plan `std-time-calendar` (`INVALID_TIME`): whichever plan is implemented second takes the next free code.

Everything else below is a plan choice, open to change.

---

## Architecture Decisions

### Shape: free functions, an address value and three socket types over `io::Fd`

`std::net` follows `std::fs` and `std::os` ([lib/std/fs.cove:307](lib/std/fs.cove#L307), [lib/std/os.cove:117](lib/std/os.cove#L117)): one C call per operation, `error::from_errno()` when it fails, values then an `Error`. A socket is a struct holding an `io::Fd`, as `os::Child` holds a process id, so `{}` is no socket. This is the precedent for the whole module.

The socket types differ from that precedent in one respect: each composes its `io::Fd` (`compose io::Fd fd;`) rather than wrapping it in a `_` field. `stream.read_some(...)`, `stream.close()` and `stream.raw()` are then `io::Fd`'s methods, written once, and `stream.fd` is the borrowed `io::Fd` to hand to a function that takes one, such as `os::spawn`'s redirects. No std struct composes another today; this is the first.[^compose]

### Three types, named as Rust's

`TcpListener` accepts connections, `TcpStream` is one connection, and `UdpSocket` sends and receives datagrams. A call that only one kind supports, such as `accept`, is a method of that type only, so calling it on another is a compile-time error. The names are Rust's (`std::net::TcpListener`, `TcpStream`, `UdpSocket`), which leave room for Unix-domain sockets later.[^three-types]

### Constructors are static functions: `TcpListener::bind`, `TcpStream::connect`, `UdpSocket::bind`

A module-level function named `connect`, `bind` or `listen` would hide C's function of that name inside `net.cove`, which then could not call it, since no module passes `sys/socket.h` on for `m::connect` to reach. A static function in an impl hides nothing at module level: the prototype's `TcpListener::bind` called C's `bind` unqualified. The precedent is `io::Fd::from_raw` and `FileWriter::make`.

### `net.cove` imports the four C headers itself

`net.cove` writes `import c "sys/socket.h";`, `import c "netinet/in.h";`, `import c "netdb.h";` and `import c "arpa/inet.h";`, as `std::test` imports `sys/prctl.h` and `sys/resource.h` ([lib/std/test.cove](lib/std/test.cove)). It passes none of them on. Header-only modules for these headers, the roadmap's way to reach the raw C names, are left to a plan of their own, `posix-net-headers`, because each `std::posix` module must document every name its header makes visible, about 600 names for these four.[^raw-modules]

### `Address` is a union of C's two address structures

`Address` holds an anonymous union of `struct sockaddr_in6 _v6`, `struct sockaddr_in _v4` and `sa_family_t _family`, `_v6` first so that `{}` zeroes all 28 bytes.[^union-zero] A system call takes `(const struct sockaddr *)&address` and the family's size with no conversion, and `accept`, `getsockname` and `recvmsg` write into one directly. `{}` has family `AF_UNSPEC`, which `family()` reports as `net::UNSPECIFIED`, and a socket call on it fails with the kernel's `EAFNOSUPPORT`.[^address-layout]

### One text form, as Rust's `SocketAddr`

`parse_address` reads, and `Address::format` writes, an address with its port: `127.0.0.1:8080`, `[::1]:443`, and `[fe80::1%2]:80` for a link-local address with interface index 2. So a formatted address parses back to the same address.[^text-form] Host names are not parsed: they go to `resolve`. The IP part goes through `inet_pton`, which takes only the standard forms (a dotted quad of four decimal numbers for IPv4), and an interface name after `%` is refused; any failure is `error::INVALID_ADDRESS`.

### `resolve` copies into the caller's array

`resolve(host, port, out)` calls `getaddrinfo` once, copies each address into `out`, `getaddrinfo`'s order kept, and frees the list before it returns. It returns how many addresses the name has, which may exceed `out.len`; only the first `out.len` are written, as `snprintf` reports the length it needed. So std allocates nothing and the caller owns no list. `getaddrinfo` allocates its own list inside the C library, which the doc comment's `Cost:` names.[^resolve]

The hints are `SOCK_STREAM`, `AF_UNSPEC` and no flags, as Rust's `ToSocketAddrs` passes, so each address comes once rather than once per socket type. The service is null and `resolve` writes `port` into each address itself. The host is copied with a null byte into a `char[NI_MAXHOST]` (1,025 bytes) on `resolve`'s stack, as `io::to_c_path` copies a path. A host of 1,025 bytes or more is `INVALID_ADDRESS`, since glibc's longest host name is 1,024 bytes, and one that holds a null byte is `error::NULL_BYTE`, as `std::os` reports for other text.

### `getaddrinfo`'s codes are a domain of their own

`getaddrinfo` reports failure as an `EAI_` code, not through `errno`. `std::error` gets domain `RESOLVE` (3), whose codes are those values, and `error::message` gives `gai_strerror`'s text for it, as it gives `strerror`'s for `ERRNO`. `EAI_SYSTEM` means the reason is in `errno`, so `resolve` returns `error::from_errno()` for it. `error.cove` declares `gai_strerror` itself, `[[export("gai_strerror")]] const char *_gai_strerror(int code);`, by the `_mkostemp` precedent ([lib/std/fs.cove:65](lib/std/fs.cove#L65)), so that every program's C file does not include `netdb.h`.[^resolve-domain]

### Writes on a stream use `send` with `MSG_NOSIGNAL`

`TcpStream::write_bytes` calls `send(fd, …, MSG_NOSIGNAL)` in the loop of `io::Fd::write_bytes` ([lib/std/io.cove:520](lib/std/io.cove#L520)): every byte or an `Error`, `EINTR` retried. It hides the promoted `io::Fd::write_bytes`, whose `write(2)` on a connection the peer closed raises `SIGPIPE` and ends the process. With `MSG_NOSIGNAL` the write fails with `EPIPE` instead. std runs no code at startup, so it cannot ignore `SIGPIPE` once as Rust's runtime does.[^sigpipe]

### Every descriptor is close-on-exec, including accepted ones

Sockets are made with `SOCK_CLOEXEC`. `accept` calls `accept4(…, SOCK_CLOEXEC)`, since an accepted descriptor does not inherit the flag. glibc declares `accept4` only under `_GNU_SOURCE`, so `net.cove` declares it under `#ifndef _GNU_SOURCE`, by its C name, and under `-D_GNU_SOURCE` glibc's own declaration serves:[^accept4]

```cove
#ifndef _GNU_SOURCE
[[export("accept4")]] int accept4(int fd, struct sockaddr *address, socklen_t *size, int flags);
#endif
```

### Blocking calls, and what `EINTR` does in each

Each call blocks until it is done. `accept`, `send_to`, `receive_from`, `read_some` and the write loop repeat a call that a signal interrupts (`EINTR`), as `io::Fd`'s loops do. `TcpStream::connect` does not: an interrupted `connect` goes on in the kernel, and finishing it needs readiness polling, so `connect` closes the socket and returns `EINTR`, and the caller may connect again.[^connect-eintr] A handler installed with `SA_RESTART` never interrupts these calls on Linux.

### `TcpListener::bind` sets `SO_REUSEADDR` and listens with `SOMAXCONN`

`TcpListener::bind` calls `socket`, `setsockopt(SO_REUSEADDR)`, `bind` and `listen(fd, SOMAXCONN)`, as Rust's `TcpListener::bind` does, so a server restarted while its old connections wait in `TIME_WAIT` can bind its port again; a second listener on a port in use still fails with `EADDRINUSE`. The kernel caps the backlog at `net.core.somaxconn`. `UdpSocket::bind` sets no option, since `SO_REUSEADDR` on UDP lets two sockets share a port.

### A truncated datagram is reported

`receive_from` calls `recvmsg`, not `recvfrom`, to read `MSG_TRUNC` in `msg_flags`. A datagram longer than the buffer returns the bytes that fit, the sender, and the `Error` `EMSGSIZE` in `ERRNO` ("Message too long"), where `recvfrom` would cut it short in silence.

---

## Public API

```cove
// lib/std/net.cove
export { Error, Str, io::Fd };

enum Family {
    UNSPECIFIED = AF_UNSPEC,    // the zero Address's: no address
    IPV4 = AF_INET,
    IPV6 = AF_INET6,
}

enum Shutdown {
    READING = SHUT_RD,
    WRITING = SHUT_WR,
    READING_AND_WRITING = SHUT_RDWR,
}

enum : size_t {
    // "[", the address, "%", 10 digits of scope, "]", ":", 5 digits of port; INET6_ADDRSTRLEN counts the null byte
    ADDRESS_BUFFER_SIZE = INET6_ADDRSTRLEN + 19,
}

struct Address {
    union {
        struct sockaddr_in6 _v6;    // an IPv6 address, when _family is AF_INET6; first, so {} zeroes all of it
        struct sockaddr_in _v4;     // an IPv4 address, when _family is AF_INET
        sa_family_t _family;        // AF_INET, AF_INET6, or AF_UNSPEC for {}
    };
}

impl Address {
    static (Address, Error) from_raw(const struct sockaddr *address, socklen_t size);
    inline (const struct sockaddr *, socklen_t) raw() const;
    inline Family family() const;
    inline uint16_t port() const;
    size_t format(char *out) const;
}

(Address, Error) parse_address(Str text);
(size_t, Error) resolve(Str host, uint16_t port, Slice<Address> out);

struct TcpListener {
    compose io::Fd fd;    // the listening socket; its methods, close() among them, are the listener's
}

impl TcpListener {
    static (TcpListener, Error) bind(Address address);
    (TcpStream, Address, Error) accept() const;
    (Address, Error) local_address() const;
}

struct TcpStream {
    compose io::Fd fd;    // the connected socket; read_some, read_bytes, close and raw are the stream's
}

impl TcpStream {
    static (TcpStream, Error) connect(Address address);
    [[discardable]] Error write_bytes(const void *data, size_t size) const;
    Error shutdown(Shutdown how) const;
}

struct UdpSocket {
    compose io::Fd fd;    // the datagram socket; its methods, close() among them, are the socket's
}

impl UdpSocket {
    static (UdpSocket, Error) bind(Address address);
    [[discardable]] Error send_to(const void *data, size_t size, Address to) const;
    (size_t, Address, Error) receive_from(void *buffer, size_t size) const;
    (Address, Error) local_address() const;
}
```

```cove
// lib/std/io.cove, in impl Fd
(size_t, Error) read_some(void *buffer, size_t size) const;
```

```cove
// lib/std/error.cove
enum : uint32_t {
    ERRNO = 1,
    STD = 2,
    RESOLVE = 3,    // `code` is a `getaddrinfo` `EAI_` value (`EAI_NONAME`, `EAI_AGAIN`, …); std::net gives it
};

enum : int32_t {
    // … NULL_BYTE = 10,
    INVALID_ADDRESS = 11,    // a network address or host name std::net cannot read; std::net gives it
};
```

Costs, for the `Cost:` sections:

| Function | Cost |
| --- | --- |
| `Address::from_raw` | a compare of the family and a copy of at most 28 bytes |
| `raw`, `family`, `port` | a few instructions |
| `format` | `inet_ntop`, a `strlen`, and one `fmt::format_uint` for the port and one for a nonzero scope |
| `parse_address` | O(n) in `text`'s bytes: a backward scan for `:`, `fmt::parse_uint` of the port, a copy of the IP part into a stack array and `inet_pton`; for a scope, another `fmt::parse_uint` |
| `resolve` | a `memchr` and a copy of `host`; `getaddrinfo`, which allocates its list in the C library and may read `/etc/hosts` and ask a name server over the network, blocking until it answers or times out; a copy per address; `freeaddrinfo` |
| `TcpListener::bind` | `socket`, `setsockopt`, `bind` and `listen`; on failure, a `close` |
| `accept` | one `accept4`, which waits for a connection; again per `EINTR` |
| `local_address` | one `getsockname` |
| `TcpStream::connect` | `socket` and `connect`, which waits for the handshake; on failure, a `close` |
| `TcpStream::write_bytes` | one `send` per short write; one when the kernel takes every byte |
| `shutdown` | one `shutdown` |
| `UdpSocket::bind` | `socket` and `bind`; on failure, a `close` |
| `send_to` | one `sendto`; again per `EINTR` |
| `receive_from` | one `recvmsg`, which waits for a datagram; again per `EINTR` |
| `io::Fd::read_some` | one `read`; again per `EINTR`; none for `size` 0 |

---

## Internal Structure

Static helpers of `net.cove`, each with a full doc comment:

```cove
static (int, Error) open_socket(Address address, int type);    // socket(family, type | SOCK_CLOEXEC, 0)
static Error fail_and_close(int fd);                             // errno's Error first, then a close whose result is dropped
static (Address, Error) local_address_of(io::Fd fd);             // getsockname into an Address
static (const char *, Error) to_c_text(Str text, char *buffer, size_t size);    // INVALID_ADDRESS, NULL_BYTE
static bool parse_ipv4(Str text, Address *out);
static bool parse_ipv6(Str text, Address *out);                  // "ip" or "ip%scope", without brackets
```

`port()` reads `_v4.sin_port` for both families, and `resolve` and `parse_address` write it there, under `static_assert(offsetof(struct sockaddr_in, sin_port) == offsetof(struct sockaddr_in6, sin6_port));`.

`resolve`, the shape:

```cove
(size_t, Error) resolve(Str host, uint16_t port, Slice<Address> out) {
    char buffer[NI_MAXHOST];
    const char *name, Error e = to_c_text(host, buffer, sizeof(buffer));
    // e.failed() → return 0, e
    struct addrinfo hints = { .ai_socktype = SOCK_STREAM };
    struct addrinfo *found = nullptr;
    int code = getaddrinfo(name, nullptr, &hints, &found);
    // code == EAI_SYSTEM → error::from_errno(); other nonzero → (Error){ code, error::RESOLVE }
    defer freeaddrinfo(found);
    size_t count = 0;
    // for each entry: Address a, Error bad = Address::from_raw(p.ai_addr, p.ai_addrlen);
    //   skip it when bad.failed() (another family); else write port, copy into out.data[count] when count < out.len,
    //   and count++
    return count, (Error){};
}
```

`receive_from`, the shape:

```cove
Address from = {};
struct iovec part = { .iov_base = buffer, .iov_len = size };
struct msghdr message = { .msg_name = &from, .msg_namelen = sizeof(from), .msg_iov = &part, .msg_iovlen = 1 };
// n = recvmsg(self.raw(), &message, 0), repeated while n < 0 && errno == EINTR
// n < 0 → return 0, (Address){}, error::from_errno()
// (message.msg_flags & MSG_TRUNC) != 0 → return (size_t)n, from, (Error){ EMSGSIZE, error::ERRNO }
```

A function that fills a local through a pointer and returns it computes the call in a statement of its own before the `return`: `return a, getsockname(…, &a, …) != 0 ? … : …;` returned `a` as it was before the call in the prototype.

---

## Ordered Implementation Steps

1. **`lib/std/error.cove`:** add `RESOLVE = 3` to the domain enum after `STD`, `INVALID_ADDRESS = 11` to the code enum after `NULL_BYTE`, and `[INVALID_ADDRESS] = "invalid network address"` to `std_messages`. Declare `[[export("gai_strerror")]] const char *_gai_strerror(int code);` with a doc comment in `_mkostemp`'s layout (its last paragraph: declared here so that every program's C file need not include `netdb.h`). In `message`, after the `ERRNO` branch ([lib/std/error.cove:118](lib/std/error.cove#L118)), return `_gai_strerror(e.code)` when `e.domain == RESOLVE`. Update the module doc comment and the comment on the domain enum. Check: `grep -n 'RESOLVE\|INVALID_ADDRESS' lib/std/error.cove` shows the four lines.
2. **`lib/std/io.cove`:** add `Fd::read_some(void *buffer, size_t size) const` after `read_bytes`: for `size` 0, return `0, (Error){}` with no call; else one `unistd::read`, repeated while it returns -1 with `errno == EINTR`; -1 otherwise gives `0, error::from_errno()`, and n ≥ 0 gives `(size_t)n, (Error){}`, 0 meaning end of file. Doc comment: rule 7's meaning (one call, may return fewer bytes than asked before the end; end of file is 0 and not an error), and its cost from the cost table. `read_some` is not `inline`, as `read_bytes` is not: the module comment's list of exceptions ([lib/std/io.cove:34](lib/std/io.cove#L34)) says "Fd's three loops" for "Fd's two loops". Check: `cove test --filter io_test` in `tests/std` after step 9.
3. **`lib/std/net.cove`, head:** the license header, the module doc comment with an `Example:` (a `resolve` and `TcpStream::connect` loop over the addresses, which `api/examples` compiles), the imports (`std::error { Error }`, `std::string { Str }`, `std::slice { Slice }`, `std::io`, `std::fmt`, `std::libc::errno`, `std::libc::string as cstring`, `std::libc::stddef { offsetof }`, `std::libc::stdint { uint16_t, uint32_t, UINT16_MAX, UINT32_MAX }`, and the four `import c` lines with a comment each naming what it gives), `export { Error, Str, io::Fd };` with its comment, the guarded `accept4` declaration (Architecture Decisions) with a doc comment in `_mkostemp`'s layout, and the `static_assert` on the port's offset. Check: `cove check` of a file holding `import std::net;` succeeds.
4. **`net.cove`, addresses:** `Family`, `Shutdown`, `ADDRESS_BUFFER_SIZE`, `Address` and `impl Address` as Public API gives them. `from_raw` gives `EAFNOSUPPORT` for a family other than `AF_INET` and `AF_INET6` and `EINVAL` for a `size` below the family's structure, else copies that structure into a zeroed `Address`. `raw` returns `(const struct sockaddr *)&self._v6` and the family's size (`sizeof(struct sockaddr_in)` for `AF_INET`, `sizeof(struct sockaddr_in6)` otherwise). `format` writes by Architecture Decisions' text form: for IPv6, `[`, `inet_ntop(AF_INET6, …)`, `%` and the scope when `sin6_scope_id` is nonzero, `]`; for IPv4, `inet_ntop(AF_INET, …)`; then `:` and the port; then a null byte; it formats each number into a local `char digits[fmt::BUFFER_SIZE]` and copies it, since `fmt::format_uint` needs `BUFFER_SIZE` bytes of room. `format` asserts `self._family == AF_INET || self._family == AF_INET6`, a precondition that debug builds check; without asserts, `{}` formats as an IPv4 address of zeros. Check: the format rows of Expected Behaviour, after step 9.
5. **`net.cove`, text:** `to_c_text`, `parse_ipv4`, `parse_ipv6` and `parse_address`. `parse_address`: find the last `:` (`text.rfind_byte(':')`), else `INVALID_ADDRESS`; the port is `fmt::parse_uint` of the rest, at most `UINT16_MAX`; the host part is `[` … `]` for IPv6 (inside, `cut("%")` splits off a scope, which `fmt::parse_uint` reads, at most `UINT32_MAX`), anything else IPv4; the IP text goes through `to_c_text` into a `char[INET6_ADDRSTRLEN]` and `inet_pton`, which must return 1. Every failure is `(Address){}, (Error){ error::INVALID_ADDRESS, error::STD }`. Check: the parse rows of Expected Behaviour, after step 9.
6. **`net.cove`, `resolve`:** as Internal Structure shows; `to_c_text`'s errors are returned as they are (`INVALID_ADDRESS` for 1,025 bytes or more, `NULL_BYTE`). An empty `host` becomes `""`, which `getaddrinfo` answers itself (`EAI_NONAME` in glibc). Check: the resolve rows, after step 9.
7. **`net.cove`, sockets:** `open_socket`, `fail_and_close`, `local_address_of`; then `TcpListener` (`bind`, `accept` over `accept4` with `SOCK_CLOEXEC` and the `EINTR` loop, `local_address`), `TcpStream` (`connect`, `write_bytes` in `io::Fd::write_bytes`'s loop over `send(…, MSG_NOSIGNAL)`, a write that takes no byte giving `UNKNOWN` in `STD` as there, `shutdown`), `UdpSocket` (`bind`, `send_to` over `sendto` with the `EINTR` loop, `receive_from` as Internal Structure shows, `local_address`). Each struct gets a structured doc comment that says what `{}` is, who closes the socket, and which promoted methods apply; `TcpStream`'s names `stream.fd.write_bytes` as the call that can raise `SIGPIPE`. Check: `grep -v '^\s*\(\*\|//\|/\*\)' lib/std/net.cove | grep -c 'SOCK_CLOEXEC'` gives 2 (`open_socket`, `accept`).
8. **Doc comments and layout:** every declaration of `net.cove`, the union's fields and the enumerators included, has its doc comment by docs/conventions.md (Doc comments); every function's has Parameters, Returns and the Cost from the cost table. Run `build/release/cove fmt` on `net.cove`, `io.cove` and `error.cove`. Check: `python3 tools/docs/gen_api.py --doc-format build/release/cove std::net std::io std::error` passes, and `python3 tools/style_check.py` finds nothing in `lib/`.
9. **Tests:** `tests/std/source/net_test.cove` (new) with the cases of Expected Behaviour; a `read_some` test in `tests/std/source/io_test.cove`; two `message` tests in `tests/std/source/error_test.cove`. The file comment of `net_test.cove` says how they stay reliable: loopback only, port 0 everywhere, the IPv6 test adapting to a machine without `::1`, no host name but `localhost`. Check: `build/release/cove test --filter net_test`, `--filter io_test` and `--filter error_test` in `tests/std`, in debug and with `--release`.
10. **Documents:** as Documentation Impact lists, then `make PROFILE=release api-docs`. Check: the greps of Verification.
11. **Decisions:** `.agents/ssot/std-net.md` (new), its index line, and the lines in `errors.md` and `paths-and-files.md`, as Documentation Impact lists.

---

## Files to Create / Modify / Delete

| Action | File |
| --- | --- |
| Create | `lib/std/net.cove` |
| Modify | `lib/std/io.cove` |
| Modify | `lib/std/error.cove` |
| Create | `tests/std/source/net_test.cove` |
| Modify | `tests/std/source/io_test.cove` |
| Modify | `tests/std/source/error_test.cove` |
| Create | `docs/std/net.md` |
| Modify | `docs/std/README.md` |
| Modify | `docs/std/io.md` |
| Modify | `docs/std/error.md` |
| Create | `docs/rationale/networking.md` |
| Modify | `docs/rationale.md` |
| Modify | `docs/rationale/the-standard-library.md` |
| Modify | `docs/from-c.md` |
| Modify | `docs/tour.md` |
| Modify | `README.md` |
| Modify | `mkdocs.yml` |
| Create | `docs/api/std/net.md` (by `make api-docs`) |
| Modify | `docs/api/std/io.md`, `docs/api/std/error.md`, `docs/api/README.md` (by `make api-docs`) |
| Modify | `ROADMAP.md` |
| Create | `.agents/ssot/std-net.md` |
| Modify | `.agents/ssot/README.md` |
| Modify | `.agents/ssot/errors.md` |
| Modify | `.agents/ssot/paths-and-files.md` |

---

## Expected Behaviour

All rows are unit tests in `tests/std` unless marked otherwise. Every socket is on `127.0.0.1` or `::1` with port 0, so the kernel picks a free port and parallel runs never meet.

**Text form** (`parse_address`, then `format` of the result; one table-driven test):

| Text | `parse_address` | `format` gives |
| --- | --- | --- |
| `"127.0.0.1:8080"` | `IPV4`, port 8080 | `127.0.0.1:8080` |
| `"0.0.0.0:0"` | `IPV4`, port 0 | `0.0.0.0:0` |
| `"[::1]:443"` | `IPV6`, port 443 | `[::1]:443` |
| `"[fe80::1%2]:80"` | `IPV6`, scope 2 | `[fe80::1%2]:80` |
| `"[::ffff:1.2.3.4]:5"` | `IPV6` | `[::ffff:1.2.3.4]:5` |
| `"[ffff:ffff:ffff:ffff:ffff:ffff:255.255.255.255%4294967295]:65535"` | `IPV6`, the longest text `parse_address` reads, 64 bytes | `[ffff:ffff:ffff:ffff:ffff:ffff:ffff:ffff%4294967295]:65535`, since `inet_ntop` writes the dotted form only for `::ffff:` and `::` addresses; 58 bytes, below `ADDRESS_BUFFER_SIZE` |
| `"127.0.0.1"` | `INVALID_ADDRESS`: no port | — |
| `"::1:80"` | `INVALID_ADDRESS`: IPv6 needs brackets | — |
| `"127.0.0.1:65536"` | `INVALID_ADDRESS`: port above 65535 | — |
| `"127.1:80"` | `INVALID_ADDRESS`: not a dotted quad | — |
| `"localhost:80"` | `INVALID_ADDRESS`: names go to `resolve` | — |
| `"[fe80::1%eth0]:80"` | `INVALID_ADDRESS`: interface names are not read | — |
| `"[::1]:"`, `""` | `INVALID_ADDRESS` | — |
| `"1.2.3.4"`, a null byte, `":80"` | `INVALID_ADDRESS`: `inet_pton` never sees text cut short | — |

**Address values:**

- `(net::Address){}.family()` is `UNSPECIFIED`; `TcpListener::bind((net::Address){})` fails with `EAFNOSUPPORT`.
- `raw()` gives size 16 for an IPv4 address and 28 for IPv6, and `from_raw` of that pointer and size gives an address that formats the same.
- `from_raw` of a `struct sockaddr` with family `AF_UNIX` fails with `EAFNOSUPPORT`; of an `AF_INET` one with size 8, `EINVAL`.

**Resolution:**

| Call | Result |
| --- | --- |
| `resolve("127.0.0.1", 80, out)`, `out` of 4 | 1; `out[0]` formats as `127.0.0.1:80` |
| `resolve("::1", 7, out)` | 1; `[::1]:7` |
| `resolve("localhost", 9, out)` | 1 or more; each formats as `127.0.0.1:9` or `[::1]:9` |
| `resolve("127.0.0.1", 80, empty)`, an empty `Slice` | 1, nothing written |
| `resolve("", 80, out)` | fails with domain `RESOLVE` |
| `resolve` of 1,025 `a`s | `INVALID_ADDRESS`, no call |
| `resolve` of `"local"`, a null byte, `"host"` | `NULL_BYTE`, no call |

`error::message((Error){ EAI_NONAME, error::RESOLVE })` equals `gai_strerror(EAI_NONAME)`; `error::message` of `INVALID_ADDRESS` is `"invalid network address"` (`error_test`; the test imports `netdb.h` for `EAI_NONAME` and `gai_strerror`).

**TCP:**

- A listener bound to `127.0.0.1:0` reports a nonzero port by `local_address()`. `TcpStream::connect` to it succeeds before any `accept`, since the kernel completes the handshake into the backlog; `accept()` then gives a stream and a peer address on `127.0.0.1`.
- Bytes written with `write_bytes` on one end arrive by `read_bytes` on the other, in both directions. After the client writes 3 bytes, `read_some(buffer, 100)` on the server returns 3.
- `client.shutdown(net::WRITING)`, then the server's `read_some` returns 0 and success: end of file is not an error.
- Binding a second listener to the first one's address fails with `EADDRINUSE`.
- Connecting to a port bound by a socket that does not listen fails with `ECONNREFUSED`. The test binds a raw TCP socket itself (`import c "sys/socket.h";`), so the port stays taken and no other run can listen on it.
- After the server closes its accepted stream, the client's `write_bytes` fails within 100 writes with `EPIPE` or `ECONNRESET`, and the test goes on: no `SIGPIPE` ended it.
- `fcntl(F_GETFD)` shows `FD_CLOEXEC` on a listener, a connected stream, an accepted stream and a UDP socket.
- IPv6: a listener bound to `[::1]:0` either fails with `EADDRNOTAVAIL` or `EAFNOSUPPORT`, on a machine without IPv6 loopback such as a default Docker container, where the test ends there; or it accepts a connection, and its `local_address()` formats as `[::1]:<port>`. The test cannot skip, since std's debug run must skip none.
- `accept()` on `(net::TcpListener){}` fails with `EBADF`.

**UDP:**

- Two sockets bound to `127.0.0.1:0`: `send_to` of 5 bytes from one to the other's `local_address()`, then `receive_from` with a 64-byte buffer gives 5, the bytes, and the sender's address, which formats as the sender's `local_address()`.
- The same datagram received into a 3-byte buffer gives 3, the first 3 bytes, the sender, and `EMSGSIZE`.

**Promoted methods** (the grid; the cells marked "tested" are one test, `promoted_methods_reach_the_descriptor`):

| Call | `TcpListener` | `TcpStream` | `UdpSocket` |
| --- | --- | --- | --- |
| `x.raw()` | the descriptor (tested) | the descriptor (tested) | the descriptor (tested) |
| `x.close()` | closes it (tested) | closes it (tested) | closes it (tested) |
| `x.read_some(b, n)` | the kernel's error, not tested | one `read` (tested above) | one datagram, its sender dropped (tested) |
| `x.read_bytes(b, n)` | the kernel's error, not tested | reads until `n` bytes or the end (tested above) | not tested |
| `x.write_bytes(d, n)` | `io::Fd`'s, the kernel's error, not tested | `TcpStream`'s own, `send` with `MSG_NOSIGNAL` (tested above) | `io::Fd`'s `write`, `EDESTADDRREQ` on an unconnected socket (tested) |

**`io::Fd::read_some`** (`io_test`): on a file of 5 bytes opened with `fs::open`, `read_some(buffer, 64)` gives 5, then 0 with success; on `(io::Fd){}`, `EBADF`.

**Manual, not in `make test`:** `cove build --cflag -D_GNU_SOURCE` of a program importing `std::net` fails with `cannot convert 'struct sockaddr *' to '__SOCKADDR_ARG'`, the known gap Potential Challenges names.

---

## Verification

1. **Size:** `git diff --numstat main -- lib/std` gives at most 1,150 added lines in all. `git diff -U0 main -- lib/std | grep '^+[^+]' | grep -v '^+\s*$' | grep -v '^+\s*//' | grep -v '^+\s*/\?\*' | wc -l` gives at most 330.
2. **Targeted tests:** in `tests/std`, `build/release/cove test --filter net_test`, `--filter io_test` and `--filter error_test`, in debug and `--release`. Then `make test ONLY='std*'`, through the guard, which runs std's UBSan run and its AArch64 and RISC-V 64 runs under QEMU.
3. **Full run:** one `make test` at the end, through the guard, as the user's guarded-test-runs rule says. It compiles `docs/std/net.md`'s whole-file example and the new `Example:` blocks, checks `docs/api/` with `gen_api.py --check`, checks the site with `mkdocs build --strict`, and runs `tests/project/test_vscode.sh`, which finds a doc comment on every new declaration. No `make test-checked`: nothing under `src/` changes.
4. **Style:** `python3 tools/style_check.py` finds nothing in `lib/`; `cove fmt --check --libraries` in a copy of `tests/std` prints nothing (`fmt/std`).
5. **Greps:** `grep -n 'std/net.md' mkdocs.yml docs/std/README.md` gives one line each. `grep -n 'std::net' README.md docs/rationale/the-standard-library.md` gives one line each. `grep -c '^\[\[export' lib/std/net.cove` gives 1, `accept4`. `grep -v '^\s*\(\*\|//\|/\*\)' lib/std/net.cove | grep -c 'MSG_NOSIGNAL'` gives 1, the `send` in `TcpStream::write_bytes`.

---

## Documentation Impact

- **`docs/std/net.md`** (new), shaped as [docs/std/os.md](docs/std/os.md): the back link; an intro (TCP and UDP over IPv4 and IPv6, blocking calls, values then an `Error`, what `import std::net;` passes on: `net::Error`, `net::Str`, `net::Fd`); the whole-file example `// echo.cove` below; [the `std::net` reference](../api/std/net.md); sections "Addresses" (the text form and the parse table's first six rows and four refusals, `format` and `ADDRESS_BUFFER_SIZE`, `from_raw` and `raw` for C calls), "Resolving names" (`resolve`'s count against `out.len`, the hints, the blocking and allocation in the C library, `RESOLVE` errors and `error::message`), "TCP" (bind, accept, connect, the promoted methods in a table of what each does on a stream, `write_bytes` and `SIGPIPE`, `shutdown`, `SO_REUSEADDR`, close-on-exec), "UDP" (`bind`, `send_to`, `receive_from`, `EMSGSIZE`), "Signals and blocking" (the `EINTR` rules; non-blocking calls and polling are to come), "C names" (the four headers, `import c "sys/socket.h";` in the program until a `std::posix` module carries them).
- **`docs/std/README.md`**: a module line after `std::os`'s: "[`std::net`](net.md), TCP and UDP sockets over `io::Fd`, IPv4 and IPv6 addresses held by value, and host names resolved into an array of the caller's." In the Paths rule ([docs/std/README.md:109](docs/std/README.md#L109)), after the `std::os` sentence: "`std::net`'s `resolve` copies a host name with a null byte into a buffer of `NI_MAXHOST` bytes on its own stack, failing with `error::INVALID_ADDRESS` for a longer one."
- **`docs/std/io.md`**: in "Descriptors: Fd", "Its two methods for bytes" becomes three, with a row `fd.read_some(buffer, size)` | "one `read`, which may return fewer bytes than asked before the end, as a pipe or a socket gives what has arrived; 0 at end of file, which is not an error"; the sentence after the table says that `read_some` repeats only a call that a signal interrupts.
- **`docs/std/error.md:106`**: "3 to 255 are unassigned" becomes "3 is `RESOLVE`, `getaddrinfo`'s `EAI_` codes, which [std::net](net.md) gives and `message` turns into `gai_strerror`'s text, and 4 to 255 are unassigned."
- **`docs/rationale/networking.md`** (new), in the rationale's sections. **Why.** Sockets as types composing `io::Fd`; constructors as static functions; `Address` by value as C's own union; one text form; `resolve` into the caller's array; `MSG_NOSIGNAL`; `recvmsg` for `MSG_TRUNC`; `accept4`. **Cost.** The cost table's rows, in prose. **Not chosen.** The footnotes `three-types`, `address-layout`, `resolve`, `sigpipe`, `connect-eintr` and `raw-modules`, by their rejected options. An index line in `docs/rationale.md` after Processes ([docs/rationale.md:73](docs/rationale.md#L73)), and `- rationale/networking.md` in `mkdocs.yml` after `- rationale/processes.md`.
- **`mkdocs.yml`**: `- std/net.md` after `- std/os.md`.
- **`README.md:101`**: `std::net` after `std::os`.
- **`docs/rationale/the-standard-library.md`**: after the `std::os` line, "- `std::net`: TCP and UDP sockets and address resolution."
- **`docs/from-c.md`**: rows after the `getenv` row ([docs/from-c.md:205](docs/from-c.md#L205)), each linking [Networking](rationale/networking.md): `getaddrinfo`, a loop over its list and `freeaddrinfo` → `size_t n, net::Error e = net::resolve(host, port, found);` over an array `net::Address found[8];`; `socket`, `bind`, `listen` and `accept` → `net::TcpListener l, net::Error e = net::TcpListener::bind(address);` then `l.accept()`; `socket` and `connect` → `net::TcpStream s, net::Error e = net::TcpStream::connect(address);`; `inet_pton` and `htons` into a `struct sockaddr_in` → `net::Address a, net::Error e = net::parse_address("127.0.0.1:8080");`.
- **`docs/tour.md:601`**: after the `std::os` sentence: "`import std::net;` connects over TCP, as `net::TcpStream::connect(address)` does, and resolves host names with `net::resolve`."
- **`docs/api/`**: by `make PROFILE=release api-docs` only.
- **`ROADMAP.md`**: the "Today std holds" sentence ([ROADMAP.md:5](ROADMAP.md#L5)) gets `std::net` (TCP and UDP sockets and address resolution) after `std::os`; the Status row of tier 2 ([ROADMAP.md:22](ROADMAP.md#L22)) names "`std::net`'s readiness polling" for `std::net`; the tier 2 row `| std::net |` ([ROADMAP.md:112](ROADMAP.md#L112)) becomes Partly done, "Built: plan std-net (`plans/implemented/std-net.md`): `Address`, `parse_address`, `resolve`, `TcpListener`, `TcpStream` and `UdpSocket`; readiness polling is to come (plan std-net-poll)"; the recommended order's item 6 ([ROADMAP.md:327](ROADMAP.md#L327)) lists `std::net`'s readiness polling as left, in place of `std::net`.
- **`.agents/ssot/std-net.md`** (new), titled "Networking", in the layout of [std-os.md](.agents/ssot/std-os.md): a one-line summary; Decisions (the user's, as this plan's Decisions Made by the User lists them, by reference); Plan choices (this plan's Architecture Decisions, by name); Known gaps: (1) under `-D_GNU_SOURCE`, glibc's socket functions take transparent unions (`__SOCKADDR_ARG`), which Cove's type checker does not accept, so `std::net` and any Cove call of `bind`, `connect`, `accept`, `getsockname` or `sendto` fail to compile with `cannot convert 'struct sockaddr *' to '__SOCKADDR_ARG'`; (2) the four headers' raw names have no `std::posix` module yet (plan `posix-net-headers`); (3) an interrupted `connect` is abandoned, not finished; (4) `IPV6_V6ONLY` is the system's default, so a listener on `[::]` accepts IPv4 peers as `::ffff:a.b.c.d` on Linux; (5) `resolve` blocks for as long as the name servers take, with no timeout of its own; (6) an interface name after `%` is not parsed.
- **`.agents/ssot/README.md`**: after the Processes line ([.agents/ssot/README.md:40](.agents/ssot/README.md#L40)), "- [Networking](std-net.md): `std::net`; `Address` by value as C's union, one text form as Rust's; `resolve` into the caller's array, `EAI_` codes in domain `RESOLVE`; `TcpListener`, `TcpStream`, `UdpSocket` composing `io::Fd`, constructed by static functions; `MSG_NOSIGNAL` writes, `accept4`, `recvmsg` for truncation; blocking; no `-D_GNU_SOURCE` yet."
- **`.agents/ssot/errors.md`**, Plan choices: "`RESOLVE` (3), a domain, and `INVALID_ADDRESS` (11) in `STD`, from plan `std-net` (2026-12-23), plan choices: `RESOLVE`'s codes are `getaddrinfo`'s `EAI_` values, whose text `message` takes from `gai_strerror`, declared in `error.cove` so that no program includes `netdb.h` for it, `EAI_SYSTEM` becoming errno's `Error`; `INVALID_ADDRESS`, with the text `"invalid network address"`, is a text `parse_address` cannot read or a host name longer than `NI_MAXHOST` allows."
- **`.agents/ssot/paths-and-files.md`**: rule 7 ([.agents/ssot/paths-and-files.md:41](.agents/ssot/paths-and-files.md#L41)) gets "(built: `io::Fd::read_some`, plan std-net)"; in the first Plan choices paragraph, "rules 5 and 7's `into_file` and `read_some` wait for a user" becomes "rule 5's `into_file` waits for a user; rule 7's `read_some` came with plan std-net".

`docs/std/net.md`'s first example, which `make test` builds with the strict flags:

```cove
// echo.cove
import std::net;
import std::io;
import std::error;
import std::types { size_t };

/**
 * Sends a line from a client to the server side of `listener`, in this one process, and prints what the server read
 * and where it came from.
 *
 * Parameters:
 * - `listener`: a listener on the loopback address.
 *
 * Returns:
 * - `net::Error`: the first failure, or success.
 */
static net::Error send_one_line(net::TcpListener listener) {
    net::Address local, net::Error e = listener.local_address();

    if (e.failed()) {
        return e;
    }

    net::TcpStream client, net::Error connected = net::TcpStream::connect(local);

    if (connected.failed()) {
        return connected;
    }

    defer (void)client.close();    // its one write has reported its own failure

    net::TcpStream server, net::Address peer, net::Error accepted = listener.accept();

    if (accepted.failed()) {
        return accepted;
    }

    defer (void)server.close();    // a stream only read from loses nothing at close

    net::Error sent = client.write_bytes("ping\n", 5);

    if (sent.failed()) {
        return sent;
    }

    char line[16];
    size_t got, net::Error received = server.read_some(line, sizeof(line));

    if (received.failed()) {
        return received;
    }

    char from[net::ADDRESS_BUFFER_SIZE];
    (void)peer.format(from);    // the text ends with a null byte, so its length is not needed

    io::printf("from %s: %.*s", from, (int)got, line);

    return (net::Error){};
}

/**
 * Listens on a port of the loopback address that the system picks, and sends one line through it.
 *
 * Returns:
 * - `net::Error`: the first failure, or success.
 */
static net::Error run() {
    net::Address any, net::Error e = net::parse_address("127.0.0.1:0");

    if (e.failed()) {
        return e;
    }

    net::TcpListener listener, net::Error bound = net::TcpListener::bind(any);

    if (bound.failed()) {
        return bound;
    }

    defer (void)listener.close();    // a listener only accepted from loses nothing at close

    return send_one_line(listener);
}

int main() {
    net::Error e = run();

    if (e.failed()) {
        stderr.printf("echo: %s\n", error::message(e));

        return 1;
    }

    return 0;
}
```

---

## Potential Challenges

- **`-D_GNU_SOURCE`:** glibc then declares the socket functions with transparent-union parameters, which Cove refuses (the known gap above); state it in `docs/std/net.md` and ssot, and do not cast around it in `net.cove` (docs/conventions.md: record the limit, do not work around it in the library).
- **First std struct with `compose`:** check in `docs/api/std/net.md` that `fd` is listed with its comment, and that `test_vscode.sh`'s doc-comment check counts the composed field as a field; the guide, not the reference, lists the promoted methods.
- **The anonymous union's fields need doc comments** like any `_` field (CLAUDE.md, std doc comments); give each a trailing comment.
- **`return value, call(&value)`:** compute the call first, in its own statement (Internal Structure).
- **QEMU:** the target runs use the cross C libraries' `libnss_files.so.2`, which `QEMU_LD_PREFIX` supplies; `localhost` resolved under QEMU for both architectures in the probe. The tests resolve no other name, so no run needs the network.

---

## Critical Files

- [lib/std/io.cove](lib/std/io.cove) — `Fd` (line 422 on), its `read_bytes` and `write_bytes` loops, which `read_some` and `TcpStream::write_bytes` follow.
- [lib/std/fs.cove](lib/std/fs.cove) — `open` (line 307), the shape of a function that makes an `Fd`; `_mkostemp` (line 65), the precedent for declaring a hidden C function.
- [lib/std/os.cove](lib/std/os.cove) — a handle type whose `{}` means none, and its doc comments.
- [lib/std/error.cove](lib/std/error.cove) — the domains, codes and `message`.
- [lib/std/test.cove](lib/std/test.cove) — the precedent for a std module importing C headers directly.
- [docs/spec/5-composition.md](docs/spec/5-composition.md) — what `compose` promotes and hides.
- [.agents/ssot/paths-and-files.md](.agents/ssot/paths-and-files.md) — tier 2's rules for descriptors.
- [docs/conventions.md](docs/conventions.md) — doc-comment layouts and test rules.
- [plans/implemented/std-os.md](plans/implemented/std-os.md) — the last new tier 2 module's plan, whose documents this one mirrors.

---

## Non-Goals

- **Readiness polling and non-blocking mode.** A later plan, `std-net-poll`, drafted once this one is implemented, builds on these types: `io::Fd::set_nonblocking(bool)` (`fcntl` `O_NONBLOCK`), so a call that would block returns `EAGAIN`; a non-blocking connect that returns `EINPROGRESS` and a way to finish it, `getsockopt(SO_ERROR)` once the socket is writable; and POSIX `poll` over an array of the caller's, each entry an `io::Fd` with the readiness asked and found, and a `time::Duration` timeout. Whether `poll` lives in `std::io`, since it serves any descriptor, or in `std::net`, as the roadmap row puts it, is that plan's question. `epoll` comes after, as the user decided.
- **Header-only modules for the four headers** (`posix-net-headers`), whose coverage check needs about 600 names documented (Notes, [^raw-modules]). Until then a program reaches the raw names with `import c "sys/socket.h";`.
- **Transparent-union parameters in Cove's type checker,** which `-D_GNU_SOURCE` needs; a compiler change of its own (Potential Challenges).
- **Socket options beyond `SO_REUSEADDR`:** `TCP_NODELAY`, timeouts, buffer sizes, `IPV6_V6ONLY`, multicast. `x.raw()` with C's `setsockopt` reaches them.
- **Connected UDP** (`connect`, `send`, `recv` on a `UdpSocket`), **`peer_address` and `local_address` on a stream**, **service names** (`"http"` for 80), **Unix-domain sockets**, **`string::Writer` or buffered writes on a stream** (rule 9 of paths-and-files: `fd.into_file(mode)` when a user needs it), **address comparison** (`ops::Eq`), and a **connect that tries each resolved address** (the module's example shows the loop).
- **`make bench-compare` rows.** Each socket call is one system call with nothing added, and the text form's work is `inet_pton` and `inet_ntop`; a comparison would time the kernel and the C library.[^no-bench]

---

## Notes

[^probes]: The probes, on 2026-12-23. A C program with glibc 2.39 resolved `localhost` to `127.0.0.1`, listened on `127.0.0.1:0`, connected before accepting, accepted with `accept4(SOCK_CLOEXEC)`, sent with `MSG_NOSIGNAL` after the peer closed and got `EPIPE` without a signal, and saw `MSG_TRUNC` from `recvmsg` with a 3-byte buffer; natively, and under `qemu-aarch64` and `qemu-riscv64` with `QEMU_LD_PREFIX=/usr/<triple>`, with the same results. A Cove prototype on `COVE_PATH` (so with std's transitive C visibility) of `Address` as the anonymous union, `resolve`, `TcpListener::bind`, `accept`, `local_address`, `TcpStream::connect` and `write_bytes` compiled with the main tree's `build/debug_checked/cove` and ran: it resolved, listened, accepted from `127.0.0.1` and read back 5 bytes through the promoted `read_bytes`. Under `--cflag -D_GNU_SOURCE` it failed only with the four transparent-union errors, once the `accept4` declaration was guarded by `#ifndef _GNU_SOURCE`. A getaddrinfo of `""` read only the local files and returned `EAI_NONAME`, with no name-server query.

[^compose]: `compose` is the language's answer to "a type that is another type plus methods" ([docs/rationale/composition.md](docs/rationale/composition.md)). A `_fd` field with forwarding methods would add `close`, `raw`, `read_some` and `read_bytes` to each of three types, twelve methods that only forward, each needing a doc comment. Composing costs nothing at run time: a promoted call is `io__Fd__close(s.fd)`. The promoted methods that make no sense on a type, such as `read_some` on a listener, return the kernel's error, which is exact.

[^three-types]: One `Socket` type for every kind, as Python's `socket`, would turn a call of `accept` on a UDP socket into a run-time `EOPNOTSUPP` rather than a compile-time error. Free functions over a bare `io::Fd` would do the same and give no place for `accept`'s and `receive_from`'s results.

[^raw-modules]: `tests/project/test_vscode.sh` reads every module of `lib/std/posix/` and fails `make test` on any name its header makes visible without a doc statement, under Cove's default flags and under `-D_GNU_SOURCE` (plan posix-raw-hover-docs). A probe of a source-root module per header counted the names each makes visible itself under strict visibility, `_` names apart: `sys/socket.h` about 200 (the `AF_` and `PF_` families alone 100), `netinet/in.h` about 265, `netdb.h` about 110, `arpa/inet.h` 14, before tags, members and the `-D_GNU_SOURCE` extras. That is the size of plan posix-hover-docs, which documented 942 names as a plan of its own. Without the raw modules, `net.cove` cannot reach a C name its own declaration hides, which is why the constructors are static functions.

[^union-zero]: C23 6.7.11 initializes a union with `{}` by its first named member, recursively, with padding zeroed. With the 28-byte `sockaddr_in6` first, every byte is covered by the member itself; with `sa_family_t` first, all but 2 bytes would rest on the padding rule.

[^address-layout]: Considered and not chosen: `struct sockaddr_storage`, 128 bytes, four times the size returned and copied for every `accept` and `receive_from`; an `Address` of Cove's own layout (family, port, 16 bytes, scope), which would need a conversion to and from C's structures at every call, about 30 more code lines; and an address without a port, with the port passed beside it, which would split what every socket call takes as one structure.

[^text-form]: An IP-only text with the port beside it was considered, as `inet_pton` takes. It would give `format` no place for the port, while a log of a connection wants both; Rust's `SocketAddr` reads and writes them together. The scope is written as a number because that is what an `Address` holds, and RFC 4007 section 11 allows a numeric zone; `getaddrinfo` accepts both a number and an interface name there, so `resolve("fe80::1%eth0", …)` reads the name.

[^resolve]: Considered and not chosen: returning `getaddrinfo`'s list or an iterator over it, which leaves the caller a C list to free and a lifetime to follow; and a `List<Address>` from an allocator, which allocates where a fixed array of 8 serves nearly every caller. Rust's `ToSocketAddrs` copies the list into a `Vec`, the allocation this design leaves out.

[^resolve-domain]: Mapping the `EAI_` codes onto new `STD` codes was considered. It would need a code per `EAI_` value glibc can return, `EAI_NODATA` and `EAI_ADDRFAMILY` among them, which `_DEFAULT_SOURCE` hides, so `net.cove` could not name them and would have to guess. A domain keeps every code exact. Importing `netdb.h` in `error.cove` would put that header into every Cove program's C, since every module imports `std::error`.

[^sigpipe]: `SO_NOSIGPIPE`, the per-socket option, exists on BSD and macOS, not Linux. Ignoring `SIGPIPE` in the process would change it for the program's pipes too, which is the program's choice, not std's. `MSG_NOSIGNAL` is in POSIX.1-2008 and costs nothing.

[^accept4]: `accept` followed by `fcntl(F_SETFD, FD_CLOEXEC)` leaves a moment in which another thread's `fork` and `exec` pass the descriptor on, the race that made `std::fs` declare `mkostemp` rather than call `mkstemp` and `fcntl`. POSIX.1-2024 has `accept4`; glibc 2.39 declares it only under `_GNU_SOURCE`. A Cove declaration of the same function without the guard would conflict with glibc's in C under `-D_GNU_SOURCE`, where its address parameter is a transparent union, so the guard keeps one declaration in every build.

[^connect-eintr]: Finishing an interrupted `connect` means waiting until the socket is writable and reading `SO_ERROR`, which is what `std-net-poll` adds; retrying `connect` gives `EALREADY` or `EISCONN`, not the result. Closing the socket abandons the attempt cleanly, and the `EINTR` the caller receives is exact.

[^no-bench]: The roadmap's first principle asks each new module to be measured against the C, C++, Rust and Zig libraries. Here the wrappers add a test of the C result to one system call, as std's rules for every module describe, and Rust's and Zig's sockets make the same calls; a plan that adds buffered or batched I/O, or `std-net-poll`, has something of std's own to measure.

---

## Implementation Notes

- **Module example connects to the first address only.** The plan asked for a `resolve` and `TcpStream::connect` loop over the addresses in the module doc comment's `Example:`. Every loop form takes 13 or 14 lines, and `gen_api.py` caps a module example at 12. The example drops `resolve`'s count (`_`), which is exact since a successful `getaddrinfo` with `AF_UNSPEC` gives at least one IPv4 or IPv6 address, and connects to `found[0]`; the loop over the addresses moved to `docs/std/net.md`, "Resolving names", as a fragment.
- **A seventh static helper, `write_number`.** `format` writes two numbers, the scope and the port, where fewer than `fmt::BUFFER_SIZE` bytes of `ADDRESS_BUFFER_SIZE` may be left. The plan's "formats each number into a local `char digits[fmt::BUFFER_SIZE]` and copies it" became one helper rather than the same three lines twice (design cornerstones, rule 3).
- **`SOCK_CLOEXEC` appears three times in code, not two.** `accept`'s `EINTR` loop calls `accept4` before and inside the loop, as `std::os`'s `wait_for` writes its `waitpid` loop (`lib/std/os.cove:146`), the module's precedent; `read_some`, `send_to` and `receive_from` follow the same shape. Every descriptor is still close-on-exec.
- **The `SIGPIPE` test waits for the peer's reset with `poll`.** The plan's "fails within 100 writes" was not reliable: under WSL2's mirrored networking, the reset arrived after about 360 one-byte writes on 127.0.0.1. The test writes once, waits with `poll` (no events asked, so `POLLERR` and `POLLHUP` report the reset, 10 s at most), then expects the next write to fail with `EPIPE` or `ECONNRESET`. With `MSG_NOSIGNAL` removed, the test fails by `SIGPIPE` ("Broken pipe"), so it still catches the signal.
- **Manual check, run:** `cove build --cflag -D_GNU_SOURCE` of a program importing `std::net` fails with `cannot convert 'struct sockaddr *' to '__SOCKADDR_ARG'` (and `__CONST_SOCKADDR_ARG`), the known gap recorded in `.agents/ssot/std-net.md`.
- **Found on the way, outside the plan:** Cove accepted `test::check(got == "127.0.0.1:9")` with `got` a `Str` and emitted C that clang rejected (`invalid operands to binary expression ('struct std__string__Str' and 'char[12]')`): the type checker does not report `==` between a struct and an array. The test uses `Str::equals`; the compiler gap is reported for the user, pending review.
- **Audit round 1, fix 1, reshaped in round 2: `gen_api.py`'s `--cflag` runs read the named modules under the flags over a read of every module without them (pending the user's review; a tooling change outside the plan's files).** `make test`'s `api/posix-gnu` check runs `gen_api.py --doc-format --cflag -D_GNU_SOURCE … std::posix`, and `read_indexes` built a program that imported every module of `lib/` under the flags, so `std::net`'s known `-D_GNU_SOURCE` gap failed that check, which the plan had treated as reachable only by a manual build. Round 1's fix read only the named modules, which lost the internal names of every other module, so `--doc-format MODULE` stopped reporting a span naming another module's `_` or `static` declaration (round 2's reviewer showed it with a planted span). The rule now: every run reads every module without the flags, exactly as before; a run with `--cflag` also reads the modules named (every module when none is) and what they import under the flags, and that data wins for their files. Readers: `doc_faults`, `doc_dump` and `modules_named` read the named modules' files, from the flagged read when there are flags; `Reference.internal` reads every file, so the internal names stay complete; runs without flags, `make api-docs` and the `api-docs` check among them, are unchanged. `tests/project/test_api_docs.sh` pins it: under `--cflag -DBREAK`, a module the flag breaks stops a run of every module, but not a run of `std::bind`, which imports no module and still reports its span naming `geo`'s `_internal`; round 1's version fails that test. The alternative was ordering plan `transparent-union-parameters` before this one.
- **Audit round 1, fix 2: the ssot record named `std::net`'s sockets std's first `compose`.** `utf8::Utf8` composes a `Str` (`lib/std/text/utf8.cove:42`); the plan's "No std struct composes another today" was wrong. The record now names `Utf8` as the precedent.
- **Audit round 1, fix 3: one source for a family's structure size.** `from_raw` and `raw` each wrote `family == AF_INET ? sizeof(struct sockaddr_in) : sizeof(struct sockaddr_in6)`. Both now call `_family_size`, an internal function, not `static`, since the inline `raw` is copied into its callers' modules (spec 7.5), as `path::_normalize_onto` serves `std::fs`. `from_raw` calls it only after accepting `AF_INET` or `AF_INET6`; `raw` on `{}` keeps 28.
- **Audit round 1, advisories fixed for accuracy:** the guide said a handler with `SA_RESTART` never interrupts these calls; signal(7) excepts a socket with `SO_RCVTIMEO` or `SO_SNDTIMEO`, which the guide now says. Its `TCP_NODELAY` example names both headers `setsockopt` needs, and `raw`'s doc comment names `bind`, `connect` and `sendto` plainly.
- **Audit round 3 (the cap), fixed after it, with no reviewer round on the fix:** round 3 closed round 2's finding and found that no test pinned the precedence "the flags' data wins": reversing the merge made `api/posix-gnu` check nothing, silently. `tests/project/test_api_docs.sh`'s `--cflag` case now also declares `flagged` in the test's `dt.h` under `#ifdef BREAK` only, with an `optional` doc statement in `bind.cove` that lacks its `See:` reference: the run with `--cflag -DBREAK` reports it, the run without does not. With the merge reversed (`files = read_indexes(cove, read, flags) | files`), the test fails; as written, it passes. The record in `.agents/ssot/api-reference.md` and `tools/CLAUDE.md` now say what a `--cflag` run reads.
- **`parse_address` is `Address::parse`** (user decision, 2026-12-23, after the run): a static function of `Address`, as `time::DateTime::parse`, `TcpStream::connect` and `String::from` are, so text is read into a type by one pattern across std. The plan's text above keeps the old name.
