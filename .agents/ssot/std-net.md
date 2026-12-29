# Networking

`std::net`: `Address` by value as C's union of `sockaddr_in6` and `sockaddr_in`, one text form as Rust's `SocketAddr`; `resolve` into the caller's array, `EAI_` codes in domain `RESOLVE`; `TcpListener`, `TcpStream` and `UdpSocket` composing `io::Fd`, constructed by static functions; `MSG_NOSIGNAL` writes, `accept4`, `recvmsg` for truncation; blocking, or non-blocking with `io::poll` from `std::io`.

## Decisions

The user's decisions, recorded in `plans/implemented/std-net.md` (Decisions Made by the User): the roadmap's row, TCP and UDP sockets, address resolution, then readiness polling, built in Cove, POSIX first and Linux-only facilities such as `epoll` later; tier 2's conventions ([Paths and files](paths-and-files.md)): text is `Str`, every descriptor std opens is close-on-exec, `io::Fd` is the descriptor type and the code that opened a descriptor closes it; the roadmap's principles; the compiler port deferred (2026-12-23), so `std::net` is designed for general use; the simplest design under a hard size budget. The plan's questions were decided as recommended (2026-12-23): the raw socket headers get a header-only module in a later plan, `posix-net-headers`, and until then `net.cove` imports `sys/socket.h`, `netinet/in.h`, `netdb.h` and `arpa/inet.h` privately; the transparent-union parameters glibc gives the socket functions under `-D_GNU_SOURCE` were a compiler gap, closed by plan `transparent-union-parameters` (2026-12-23); `accept4`, declared in Cove by its C name under `#ifndef _GNU_SOURCE`, is accepted; error code 11 goes to whichever of `std-net` and `std-time-calendar` is implemented first, `std-net` (2026-12-23).

The user's decisions for readiness polling, recorded in `plans/implemented/std-net-poll.md` (2026-12-23): the roadmap's row, TCP and UDP, address resolution, then readiness polling, POSIX first and Linux-only facilities such as `epoll` later; tier 2's conventions, `io::Fd` the descriptor type, every descriptor std opens close-on-exec, text a `Str`; the roadmap's principles, performance first and memory second, each function's cost stated, nothing the caller did not ask for, no hidden allocation, so the poll array is the caller's, thin wrappers over POSIX with readable names, flag constants for events, values then an `Error`, raw C names through a header-only module, POSIX and 64-bit only; the simplest design under a hard size budget. Its open point, `io::poll` returning `EINTR` when a signal handler runs rather than waiting again, was decided as the plan recommends and kept by the user (2026-12-23).

## Plan choices

Plan choices of `plans/implemented/std-net.md` (2026-12-23), not the user's and open to change:

- The shape of `std::fs` and `std::os`: one C call per operation, values then an `Error`; each socket is a struct that composes an `io::Fd` (`compose io::Fd fd;`), as `utf8::Utf8` composes a `Str`, so `close`, `raw`, `read_some` and `read_bytes` are promoted and `s.fd` is the borrowed `Fd`; `{}` is no socket.
- Three types named as Rust's, `TcpListener`, `TcpStream` and `UdpSocket`, so `accept` on a UDP socket is a compile-time error.
- Constructors are static functions, `TcpListener::bind`, `TcpStream::connect` and `UdpSocket::bind`, which hide no C name at module level.
- `net.cove` imports the four `std::posix` modules of the socket headers (`plans/implemented/posix-net-headers.md`), passes none on, and qualifies their functions, as `std::fs` calls `fcntl::open`.
- `Address` is an anonymous union of `struct sockaddr_in6 _v6`, `struct sockaddr_in _v4` and `sa_family_t _family`, 28 bytes, `_v6` first so `{}` zeroes it; the port is read and written through `_v4.sin_port` for both families, under a `static_assert` on the offsets; `{}` is `UNSPECIFIED`, and a socket for it fails with `EAFNOSUPPORT`.
- One text form, `127.0.0.1:8080`, `[::1]:443`, `[fe80::1%2]:80`, read by `Address::parse` through `inet_pton` and written by `format`, which returns a `Str` since 2026-12-29 ([Arrays as slices](array-slices.md)), into a `Slice<char>` of at least `ADDRESS_BUFFER_SIZE` bytes, checked in every build since plan `output-buffer-slices`; no host names, no interface names; every failure `INVALID_ADDRESS`.
- `resolve(host, port, out)` calls `getaddrinfo` once with `SOCK_STREAM`, `AF_UNSPEC` and no service, copies each address into `out` in order and returns the count, which may exceed `out.len`; the host is copied into `char[NI_MAXHOST]` on its stack: `INVALID_ADDRESS` at 1,025 bytes, `NULL_BYTE` for a null byte.
- `getaddrinfo`'s codes are domain `RESOLVE` (3) ([Errors](errors.md)); `EAI_SYSTEM` becomes errno's `Error`.
- `TcpStream::write` (`write_bytes` until plan `bytes-as-str`) sends with `MSG_NOSIGNAL` and hides the promoted `write(2)` one; since plan std-net-poll it is a loop over `TcpStream::write_some`.
- Sockets are made with `SOCK_CLOEXEC`, and `accept` uses `accept4(…, SOCK_CLOEXEC)`.
- `accept`, `send_to`, `receive_from`, `read_some` and the write loop repeat a call after `EINTR`; `connect` waits for an interrupted handshake to end (since plan std-net-poll).
- `TcpListener::bind` sets `SO_REUSEADDR` and listens with `SOMAXCONN`; `UdpSocket::bind` sets no option.
- `receive_from` uses `recvmsg` and reports `MSG_TRUNC` as `EMSGSIZE` in `ERRNO`, with the bytes that fit and the sender.

Plan choices of `plans/implemented/std-net-poll.md` (2026-12-23), not the user's and open to change:

- `TcpStream::connect(address, bool nonblocking = false)` and `TcpListener::accept(bool nonblocking = false)` take `nonblocking`, which sets `SOCK_NONBLOCK` on the socket and on each accepted connection with no extra call; `TcpListener::bind` and `UdpSocket::bind` take none, and those sockets use `io::Fd::set_nonblocking`.
- A non-blocking `connect`'s `EINPROGRESS` is success; `finish_connect()` reads `SO_ERROR`, then calls `getpeername`, so a handshake not yet finished, or a socket that never connected, is `ENOTCONN` rather than a false success. Linux may report a refusal as `POLLERR` alone, before `POLLOUT` (22 of 3,441 runs under QEMU, 2026-12-25), so a caller reads the result after any poll answer.
- The blocking `connect` finishes a handshake a signal interrupted: `poll` for `POLLOUT` with no timeout, repeated after `EINTR`, then `finish_connect`; on failure the socket is closed.
- `TcpStream::write_some` makes one `send` with `MSG_NOSIGNAL`, repeated after `EINTR`, and is must-use; `write` loops over it, so `MSG_NOSIGNAL` appears once.
- `net.cove` imports `std::posix::poll`, for the wait of the interrupted `connect`, and passes it on to no importer; `io::poll` is not re-exported, so a program imports `std::io` for it.

## Known gaps

- `IPV6_V6ONLY` is the system's default, so a listener on `[::]` accepts IPv4 peers as `::ffff:a.b.c.d` on Linux.
- Under QEMU's user mode, `UdpSocket::send_to` of a `Str` whose `data` is null fails with `EFAULT`, where Linux sends an empty datagram; `""` sends one on both. `net_test`'s `an_empty_send_is_an_empty_datagram` asks C's `sendto` which it is.
- `resolve` blocks for as long as the name servers take, with no timeout of its own.
- An interface name after `%` is not parsed by `Address::parse`; `resolve` reads one.
