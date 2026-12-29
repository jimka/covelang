# std::net

[The standard library](README.md)

`std::net` is TCP and UDP over IPv4 and IPv6. An `Address` holds an IP address and a port by value. `Address::parse`
reads one from text, and `resolve` turns a host name into addresses. `TcpListener`, `TcpStream` and `UdpSocket` are
sockets, each a struct that composes an [`io::Fd`](io.md#descriptors-fd). Every call blocks until it is done, unless
the socket is non-blocking ([below](#non-blocking-sockets-and-polling)), and every function that can fail returns its
values, then an `Error` from [std::error](error.md), which the caller must use.

`import std::net;` gives the functions and types as `net::name`, and passes on `Error`, `Str` and `io::Fd` as
`net::Error`, `net::Str` and `net::Fd`.

[The `std::net` reference](../api/std/net.md) gives each function with the C calls it makes and its cost.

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

    net::Error sent = client.write("ping\n");

    if (sent.failed()) {
        return sent;
    }

    char line[16];
    size_t got, net::Error received = server.read_some(line);

    if (received.failed()) {
        return received;
    }

    char from[net::ADDRESS_BUFFER_SIZE];
    io::write("from ");
    io::write(peer.format(from));
    io::printf(": %.*s", (int)got, line);

    return (net::Error){};
}

/**
 * Listens on a port of the loopback address that the system picks, and sends one line through it.
 *
 * Returns:
 * - `net::Error`: the first failure, or success.
 */
static net::Error run() {
    net::Address any, net::Error e = net::Address::parse("127.0.0.1:0");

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

## Addresses

An `Address` is 28 bytes, laid out as C's `struct sockaddr_in` and `struct sockaddr_in6`, so a socket call takes it
with no conversion. The zero `Address`, `{}`, is no address: its `family()` is `net::UNSPECIFIED`, and a socket made
for it fails with `EAFNOSUPPORT`. `family()` and `port()` read it back.

`net::Address::parse(text)` reads an address and its port in one text form, as Rust's `SocketAddr` does. An IPv6 address
goes in brackets, and a numeric scope follows a `%`. `a.format(out)` writes the same form into a `Slice<char>`, so a
formatted address parses back to the same address:

| Text | Address |
| --- | --- |
| `127.0.0.1:8080` | `IPV4`, port 8080 |
| `0.0.0.0:0` | `IPV4`, any address, a port the system picks |
| `[::1]:443` | `IPV6`, port 443 |
| `[fe80::1%2]:80` | `IPV6`, scope 2: the interface with index 2 |
| `[::ffff:1.2.3.4]:5` | `IPV6`, an IPv4-mapped address |

The IP part goes through C's `inet_pton`, which takes only the standard forms. These texts fail with
`error::INVALID_ADDRESS`:

| Text | Why |
| --- | --- |
| `127.0.0.1` | no port |
| `::1:80` | an IPv6 address needs brackets |
| `127.1:80` | not a dotted quad of four numbers |
| `localhost:80` | host names go to `resolve` |
| `[fe80::1%eth0]:80` | a scope is a number, not an interface name |

`format` writes into a `Slice<char>` of at least `net::ADDRESS_BUFFER_SIZE` bytes, the longest text with its null byte,
and returns the text as a `Str`, a view of the buffer, so `io::write_line(a.format(text))` prints it. A `char` array
converts to the slice. A shorter buffer prints the line of the call and aborts, in every build. `format` takes only
an IPv4 or IPv6 address, which debug builds assert.

For a C call that takes a socket address, `a.raw()` gives the `const struct sockaddr *` and its size, 16 for IPv4 and
28 for IPv6. `net::Address::from_raw(address, size)` makes an `Address` of one that C wrote, failing with
`EAFNOSUPPORT` for another family and `EINVAL` for a size too small.

## Resolving names

`net::resolve(host, port, out)` turns a host name, or an IP address as text, into addresses, through C's
`getaddrinfo`. It copies them into `out`, an array or `Slice` of the caller's, in `getaddrinfo`'s order, and gives each
one `port`. It returns how many addresses the name has, which may be more than `out` holds: only the first `out.len`
are written, as `snprintf` reports the length it needed. An array of 8 serves nearly every name.

Each address comes once, as for a TCP connection: `resolve` asks for stream sockets of any family. A connection tries
the addresses in order until one connects:

```cove
net::Address found[8];
size_t n, net::Error e = net::resolve("example.com", 443, found);

for (size_t i = 0; !e.failed() && i < n && i < 8; i++) {
    net::TcpStream stream, net::Error connected = net::TcpStream::connect(found[i]);
    …
}
```

`resolve` allocates nothing in std. `getaddrinfo` allocates its list inside the C library, which `resolve` frees
before it returns. The C library may read `/etc/hosts` and ask a name server over the network, so `resolve` blocks
until the name server answers or the C library's timeout passes.

A failure of `getaddrinfo` is an `Error` in the domain `error::RESOLVE`, whose code is its `EAI_` value, such as
`EAI_NONAME` for a name that does not exist. `error::message` gives `gai_strerror`'s text for it. `EAI_SYSTEM` comes
back as errno's `Error`. The host is copied with a null byte into a buffer of `NI_MAXHOST` bytes on `resolve`'s stack,
so a host of 1,025 bytes or more fails with `error::INVALID_ADDRESS`, and one that holds a null byte with
`error::NULL_BYTE`.

## TCP

`net::TcpListener::bind(address)` makes a socket that listens on `address`. Port 0 lets the system pick a free port,
which `listener.local_address()` reports. It sets `SO_REUSEADDR`, as Rust's `TcpListener::bind` does, so a server
restarted while its old connections wait in `TIME_WAIT` can bind its port again. A second listener on a port in use
still fails with `EADDRINUSE`. `listener.accept()` waits for a connection and returns its `TcpStream` and the peer's
`Address`.

`net::TcpStream::connect(address)` connects to a peer and waits for the handshake. A stream's other calls are the
descriptor's, promoted through `compose` ([spec 5](../spec/5-composition.md)), apart from `write_some`, `write` and
`finish_connect`:

| Call | What it does on a stream |
| --- | --- |
| `s.read_some(buffer)` | one `read`: what has arrived, at most `buffer.len` bytes; 0 once the peer has shut down writing |
| `s.read_bytes(buffer)` | reads until `buffer` is full or the end |
| `s.write_some(text)` | the stream's own: one `send` with `MSG_NOSIGNAL`; returns the count it took, which must be used |
| `s.write(text)` | the stream's own: `send` with `MSG_NOSIGNAL` until every byte is written |
| `s.set_nonblocking(on)` | makes the stream non-blocking or blocking ([below](#non-blocking-sockets-and-polling)) |
| `s.finish_connect()` | the stream's own: the result of a non-blocking connect ([below](#non-blocking-sockets-and-polling)) |
| `s.shutdown(how)` | ends `net::READING`, `net::WRITING` or `net::READING_AND_WRITING`; the descriptor stays open |
| `s.close()` | closes the connection, once, by the code that made it |
| `s.raw()` | C's descriptor, for a C call such as `setsockopt` |

A `write` on a connection that the peer closed raises `SIGPIPE`, which ends the process. The stream's `write_some` and
`write` send with `MSG_NOSIGNAL`, so the write fails with `EPIPE` instead. std runs no code at startup, so it cannot
ignore `SIGPIPE` for the process, as Rust's runtime does. `s.fd.write` still makes the descriptor's `write` call.

The bytes to write or send are a `Str`, which need not hold text; `bytes_of` gives those of an array. The buffer to
read into is a `Slice<char>`, which a `char` array converts to; `room_of` gives that of another array
([std::io](io.md#descriptors-fd)).

`s.fd`, the composed field, is the borrowed `io::Fd`, for a function that takes one, such as `os::spawn`'s redirects.

A connection carries bytes, and one read may bring half a line. `io::LineReader::over(s.fd, buffer)` reads it line by
line ([std::io](io.md#lines-from-a-descriptor-linereader)).

Every socket is close-on-exec, the ones `accept` gives included, so a program the process starts does not inherit it.

## UDP

`net::UdpSocket::bind(address)` makes a socket that sends and receives datagrams. It sets no option, since
`SO_REUSEADDR` on UDP lets two sockets share a port.

`u.send_to(bytes, to)` sends one datagram. `u.receive_from(buffer)` waits for one and returns its length
and its sender. A datagram longer than the buffer gives the bytes that fit, the sender and the `Error` `EMSGSIZE`
("Message too long"), where C's `recvfrom` would cut it short in silence. The promoted `u.read_some(buffer)`
receives one datagram and drops its sender.

## Non-blocking sockets and polling

On a non-blocking socket, a call that would wait fails with `EAGAIN` instead, and
[`io::poll`](io.md#readiness-poll), with `import std::io;`, waits until sockets are ready. A socket becomes
non-blocking in one of three ways:

- `net::TcpStream::connect(address, .nonblocking = true)` returns as soon as the handshake has started. Poll the stream
  for `io::WRITABLE`, then call `s.finish_connect()`, which gives the connection's result: success, its failure, such
  as `ECONNREFUSED`, or `ENOTCONN` while the handshake has not finished. Call it whatever `io::poll` found: a failed
  connection may be found as `io::ERROR` alone.
- `listener.accept(.nonblocking = true)` makes the accepted stream non-blocking, with no extra call, for a server that
  polls its connections. Whether `accept` itself waits follows the listener's own mode.
- `set_nonblocking(true)`, promoted from `io::Fd`, makes a listener, a UDP socket or any stream non-blocking, at the
  cost of two `fcntl` calls.

A non-blocking stream writes with `s.write_some(text)`, which returns how many bytes it took, and keeps the rest,
`text[n:]`, for when `io::poll` finds the stream `io::WRITABLE` again: `write`'s `EAGAIN` says nothing of how many bytes
went.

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

## Signals

`accept`, `send_to`, `receive_from`, `read_some` and the stream's writes repeat a call that a signal interrupts
(`EINTR`). A blocking `TcpStream::connect` that a signal interrupts waits on for the handshake, which goes on in the
kernel, by polling the socket until it is writable, then reads the result as `finish_connect` does. `io::poll` itself
returns `EINTR` ([Readiness: poll](io.md#readiness-poll)). On Linux, a signal handler installed with `SA_RESTART`
interrupts none of the other calls, unless the program set a timeout on the socket with `SO_RCVTIMEO` or `SO_SNDTIMEO`.

## C names

`std::net` imports the four [`std::posix`](posix.md) modules of the socket headers, `std::posix::socket`, `in`,
`netdb` and `inet`, and `std::posix::poll`, and passes none of them on. A program that needs a raw C name imports the module that holds it,
such as `import std::posix::socket;`, and calls it on `s.raw()`. `TCP_NODELAY` has no module: `setsockopt` with it
also takes `import c "netinet/tcp.h";`.
