# Networking

**Why.** `std::net` makes one C call per operation and returns its values, then an `Error`, as `std::fs` and
`std::os` do. Its choices:

- **Sockets as types that compose `io::Fd`.** `TcpListener`, `TcpStream` and `UdpSocket` each hold one composed
  `io::Fd` ([spec 5](../spec/5-composition.md)). So `close`, `raw`, `read_some` and `read_bytes` are the descriptor's
  methods, written once, and `s.fd` is the borrowed `Fd` for a function that takes one. A call that only one kind
  supports, such as `accept`, is a method of that type only, so calling it on another is a compile-time error. The
  names are Rust's, which leave room for Unix-domain sockets.
- **Constructors as static functions.** `TcpListener::bind`, `TcpStream::connect` and `UdpSocket::bind` hide nothing
  at module level. A module-level `bind` or `connect` would hide C's function of that name inside `std::net`, which
  then could not call it.
- **`Address` by value, as C's own union.** It holds `struct sockaddr_in6` and `struct sockaddr_in` in 28 bytes, so a
  system call takes `(const struct sockaddr *)&address` with no conversion, and `accept`, `getsockname` and `recvmsg`
  write into one directly. The IPv6 structure comes first, so `{}` zeroes every byte.
- **One text form.** `Address::parse` reads, and `format` writes, the address with its port, as Rust's `SocketAddr`
  does: a log line wants both, and a formatted address parses back to the same address. The scope is a number, since
  that is what an `Address` holds, and RFC 4007 allows a numeric zone.
- **`resolve` into the caller's array.** `getaddrinfo`'s list is copied into the caller's array and freed before
  `resolve` returns, so std allocates nothing and the caller owns no list. Its count may exceed the array, as
  `snprintf`'s length may exceed its buffer.
- **`getaddrinfo`'s codes as a domain.** Its `EAI_` codes go in `error::RESOLVE` as they are, and `error::message`
  takes their text from `gai_strerror`. `std::error` declares `gai_strerror` itself, so no program includes
  `netdb.h` for it.
- **`MSG_NOSIGNAL` on stream writes.** A `write` to a connection the peer closed raises `SIGPIPE` and ends the
  process. `send` with `MSG_NOSIGNAL`, which is in POSIX, fails with `EPIPE` instead. std runs no code at startup, so
  it cannot ignore the signal once, as Rust's runtime does.
- **`recvmsg` for truncation.** `receive_from` reads `MSG_TRUNC` in the message's flags and reports a datagram longer
  than the buffer as `EMSGSIZE`, where `recvfrom` cuts it short in silence.
- **`accept4` with `SOCK_CLOEXEC`.** An accepted descriptor does not inherit the listener's close-on-exec flag.
  `accept` followed by `fcntl` would leave a moment in which another thread's `fork` and `exec` pass it on, the race
  that made `std::fs` use `mkostemp`. glibc declares `accept4` only under `_GNU_SOURCE`, so `std::net` declares it
  where glibc does not.

**Cost.** `Address::from_raw` compares the family and copies at most 28 bytes; `raw`, `family` and `port` are a few
instructions. `format` costs `inet_ntop`, a `strlen` and one `fmt::format_uint` for the port and one for a nonzero
scope. `Address::parse` is O(n) in the text: a backward scan for `:`, `fmt::parse_uint` of the port, a copy of the IP
into a stack array and `inet_pton`.

`resolve` copies the host into a stack array, then calls `getaddrinfo`, which allocates its list in the C library and
may read `/etc/hosts` or ask a name server, blocking until it answers. It copies each address and calls
`freeaddrinfo`.

Each socket call is one system call, repeated after `EINTR` where the call allows it:

- `TcpListener::bind` makes four, `socket`, `setsockopt`, `bind` and `listen`, and a `close` on failure.
- `TcpStream::connect` makes two, `socket` and `connect`, and `UdpSocket::bind` two, `socket` and `bind`.
- `accept` is one `accept4`, `local_address` one `getsockname`, and `shutdown` one `shutdown`.
- A stream's `write_bytes` is one `send` per short write.
- `send_to` is one `sendto`, and `receive_from` one `recvmsg`.

**Not chosen.**

- One `Socket` type for every kind, as Python's `socket`: a call of `accept` on a UDP socket would fail at run time
  with `EOPNOTSUPP` rather than at compile time. Free functions over a bare `io::Fd` would do the same, and give no
  place for `accept`'s and `receive_from`'s results.
- `struct sockaddr_storage` as the address: 128 bytes, four times the size, returned and copied by every `accept` and
  `receive_from`. An address of Cove's own layout would need a conversion at every call. An address without its port
  would split what every socket call takes as one structure.
- Returning `getaddrinfo`'s list, or an iterator over it: the caller would have a C list to free and a lifetime to
  follow. A `List<Address>` from an allocator would allocate where a fixed array serves nearly every caller, as
  Rust's `ToSocketAddrs` allocates a `Vec`.
- `SO_NOSIGPIPE` or ignoring `SIGPIPE`: the option exists on BSD and macOS, not Linux, and ignoring the signal in the
  process would change it for the program's pipes too, which is the program's choice.
- Repeating an interrupted `connect`: a second `connect` gives `EALREADY` or `EISCONN`, not the result. Finishing it
  means waiting until the socket is writable and reading `SO_ERROR`, which needs readiness polling. Closing the socket
  abandons the attempt cleanly, and the caller gets an exact `EINTR`.
- A `std::posix` module for each of the four headers now: each must document every name its header makes visible,
  about 600 names in all, a plan of its own. Until it comes, a program imports the header it needs.
