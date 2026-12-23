# Networking

`std::net`: `Address` by value as C's union of `sockaddr_in6` and `sockaddr_in`, one text form as Rust's `SocketAddr`; `resolve` into the caller's array, `EAI_` codes in domain `RESOLVE`; `TcpListener`, `TcpStream` and `UdpSocket` composing `io::Fd`, constructed by static functions; `MSG_NOSIGNAL` writes, `accept4`, `recvmsg` for truncation; every call blocks; no `-D_GNU_SOURCE` yet.

## Decisions

The user's decisions, recorded in `plans/implemented/std-net.md` (Decisions Made by the User): the roadmap's row, TCP and UDP sockets, address resolution, then readiness polling, built in Cove, POSIX first and Linux-only facilities such as `epoll` later; tier 2's conventions ([Paths and files](paths-and-files.md)): text is `Str`, every descriptor std opens is close-on-exec, `io::Fd` is the descriptor type and the code that opened a descriptor closes it; the roadmap's principles; the compiler port deferred (2026-12-23), so `std::net` is designed for general use; the simplest design under a hard size budget. The plan's questions were decided as recommended (2026-12-23): the raw socket headers get a header-only module in a later plan, `posix-net-headers`, and until then `net.cove` imports `sys/socket.h`, `netinet/in.h`, `netdb.h` and `arpa/inet.h` privately; the transparent-union parameters glibc gives the socket functions under `-D_GNU_SOURCE` are a compiler gap (Known gaps), which plan `transparent-union-parameters` closes; `accept4`, declared in Cove by its C name under `#ifndef _GNU_SOURCE`, is accepted; error code 11 goes to whichever of `std-net` and `std-time-calendar` is implemented first, `std-net` (2026-12-23).

## Plan choices

Plan choices of `plans/implemented/std-net.md` (2026-12-23), not the user's and open to change:

- The shape of `std::fs` and `std::os`: one C call per operation, values then an `Error`; each socket is a struct that composes an `io::Fd` (`compose io::Fd fd;`), as `utf8::Utf8` composes a `Str`, so `close`, `raw`, `read_some` and `read_bytes` are promoted and `s.fd` is the borrowed `Fd`; `{}` is no socket.
- Three types named as Rust's, `TcpListener`, `TcpStream` and `UdpSocket`, so `accept` on a UDP socket is a compile-time error.
- Constructors are static functions, `TcpListener::bind`, `TcpStream::connect` and `UdpSocket::bind`, which hide no C name at module level.
- `net.cove` imports the four `std::posix` modules of the socket headers (`plans/implemented/posix-net-headers.md`), passes none on, and qualifies their functions, as `std::fs` calls `fcntl::open`.
- `Address` is an anonymous union of `struct sockaddr_in6 _v6`, `struct sockaddr_in _v4` and `sa_family_t _family`, 28 bytes, `_v6` first so `{}` zeroes it; the port is read and written through `_v4.sin_port` for both families, under a `static_assert` on the offsets; `{}` is `UNSPECIFIED`, and a socket for it fails with `EAFNOSUPPORT`.
- One text form, `127.0.0.1:8080`, `[::1]:443`, `[fe80::1%2]:80`, read by `Address::parse` through `inet_pton` and written by `format` into `ADDRESS_BUFFER_SIZE` bytes; no host names, no interface names; every failure `INVALID_ADDRESS`.
- `resolve(host, port, out)` calls `getaddrinfo` once with `SOCK_STREAM`, `AF_UNSPEC` and no service, copies each address into `out` in order and returns the count, which may exceed `out.len`; the host is copied into `char[NI_MAXHOST]` on its stack: `INVALID_ADDRESS` at 1,025 bytes, `NULL_BYTE` for a null byte.
- `getaddrinfo`'s codes are domain `RESOLVE` (3) ([Errors](errors.md)); `EAI_SYSTEM` becomes errno's `Error`.
- `TcpStream::write_bytes` sends with `MSG_NOSIGNAL` in `io::Fd::write_bytes`'s loop and hides the promoted `write(2)` one.
- Sockets are made with `SOCK_CLOEXEC`, and `accept` uses `accept4(…, SOCK_CLOEXEC)`.
- `accept`, `send_to`, `receive_from`, `read_some` and the write loop repeat a call after `EINTR`; `connect` closes the socket and returns `EINTR`.
- `TcpListener::bind` sets `SO_REUSEADDR` and listens with `SOMAXCONN`; `UdpSocket::bind` sets no option.
- `receive_from` uses `recvmsg` and reports `MSG_TRUNC` as `EMSGSIZE` in `ERRNO`, with the bytes that fit and the sender.

## Known gaps

- Under `-D_GNU_SOURCE`, glibc declares `bind`, `connect`, `accept`, `getsockname`, `sendto` and others with transparent-union parameters (`__SOCKADDR_ARG`, `__CONST_SOCKADDR_ARG`), which Cove's type checker does not accept, so `std::net`, and any Cove call of those functions, fails to compile with `cannot convert 'struct sockaddr *' to '__SOCKADDR_ARG'`; plan `transparent-union-parameters` closes it.
- An interrupted `connect` is abandoned, not finished: finishing it needs readiness polling (plan `std-net-poll`).
- `IPV6_V6ONLY` is the system's default, so a listener on `[::]` accepts IPv4 peers as `::ffff:a.b.c.d` on Linux.
- `resolve` blocks for as long as the name servers take, with no timeout of its own.
- An interface name after `%` is not parsed by `Address::parse`; `resolve` reads one.
