# A server and a client

Two programs can talk to each other over a network, even if they run on different computers. The **server** waits, and the **client** begins. This server answers each name it gets with a greeting:

```cove
// greeter.cove
import std::error { Error };
import std::io;
import std::net;
import std::string { Str };

// Greets each name that a client sends, until the client leaves.
Error greet(net::TcpStream client) {
    char buffer[200];
    io::LineReader reader = io::LineReader::over(client.fd, buffer);

    while (true) {
        Str name, Error e = reader.read_line();

        if (e.failed() || name.len == 0) {
            return e;
        }

        e = client.write("Hello, ");

        if (!e.failed()) {
            e = client.write(name);
        }

        if (e.failed()) {
            return e;
        }
    }
}

// Waits for one client and greets it.
Error serve() {
    net::Address any_port, Error e = net::Address::parse("127.0.0.1:0");

    if (e.failed()) {
        return e;
    }

    net::TcpListener listener, Error bind_error =
        net::TcpListener::bind(any_port);

    if (bind_error.failed()) {
        return bind_error;
    }

    defer (void)listener.close();
    net::Address address, Error address_error = listener.local_address();

    if (address_error.failed()) {
        return address_error;
    }

    char text[net::ADDRESS_BUFFER_SIZE];
    io::write_line(address.format(text));
    (void)stdout.flush();

    net::TcpStream client, _, Error accept_error = listener.accept();

    if (accept_error.failed()) {
        return accept_error;
    }

    defer (void)client.close();

    return greet(client);
}

int main() {
    Error e = serve();

    if (e.failed()) {
        stderr.printf("greeter: %s\n", error::message(e));

        return 1;
    }

    return 0;
}
```

The client sends it one name, and prints the answer:

```cove
// visitor.cove
import std::error { Error };
import std::io;
import std::net;
import std::string { Str };
import std::text::ascii;

// Sends a name to the server at an address, and prints the answer.
Error visit(Str server) {
    net::Address address, Error e = net::Address::parse(server);

    if (e.failed()) {
        return e;
    }

    net::TcpStream stream, Error connect_error =
        net::TcpStream::connect(address);

    if (connect_error.failed()) {
        return connect_error;
    }

    defer (void)stream.close();
    Error write_error = stream.write("Ada\n");

    if (write_error.failed()) {
        return write_error;
    }

    char buffer[200];
    io::LineReader reader = io::LineReader::over(stream.fd, buffer);
    Str answer, Error read_error = reader.read_line();
    io::write(answer);

    return read_error;
}

int main() {
    char buffer[100];
    io::write_line("Which address?");
    Str line, Error e = stdin.read_line(buffer);

    if (!e.failed()) {
        e = visit(ascii::trim(line));
    }

    if (e.failed()) {
        stderr.printf("visitor: %s\n", error::message(e));

        return 1;
    }

    return 0;
}
```

Try them in two terminals. Start the greeter in the first:

```text
$ cove run greeter.cove
127.0.0.1:57104
```

It prints its address, and waits. The last number will be another one for you. Start the visitor in the second terminal, and type that address:

```text
$ cove run visitor.cove
Which address?
127.0.0.1:57104
Hello, Ada
```

A `|` runs both at once, and hands the address on, as it did in [Reading input](reading-input.md):

```console
$ cove run greeter.cove | cove run visitor.cove
Which address?
Hello, Ada
```

## An address

An address has two parts. `127.0.0.1` says which computer, and always means "this one". The number after the colon is the **port**. It says which program on that computer, as many can use the network at once.

The greeter asks for port 0. That means "any free one", and the system picks it. `listener.local_address()` tells which it was.

## Making the connection

- The server calls `bind`, which claims the port. The result is a listener, and its `accept` waits until a client comes.
- The client calls `connect` with the address of the server.

Both get a `net::TcpStream`, their end of the **connection**. What one side writes, the other can read. When one side closes it, the other finds nothing more to read. TCP is the usual kind of connection. A copy of a stream is the same connection, so close it once.

`accept` also gives the address of the client. The greeter drops it with `_`.

## Where a message ends

A connection carries bytes, and knows nothing of messages. They may arrive in other pieces than you wrote:

```text
written:      "Ada\n"   "Grace\n"
arrives as:   "Ad"      "a\nGrac"    "e\n"
read_line:    "Ada\n"   "Grace\n"
```

So the two sides must agree on where a message ends. The usual way is a newline. An `io::LineReader` collects the bytes until it has a whole line, and keeps the rest in `buffer` for the next one.

Its `read_line` works as it does for a file. A `len` of 0 means that the other side has closed. A line that is too long for the buffer comes in pieces.

`client.fd` is the connection as an open file, which the reader reads from. Always read a connection through the same reader, as it may hold bytes that came early.

## Sending it now

What a program prints for another program waits in memory until there is more of it, as in [Writing files](writing-files.md). The visitor would then wait for an address that never comes. `stdout.flush()` sends it at once.

## Who can listen

Anyone who can reach the port can talk to the server. The text also travels as it is, so others on the way can read it. With `127.0.0.1`, only programs on your own computer can. Stay with that while you learn.

## Exercises

1. Let the visitor send its name in two halves, with a `time::sleep` between them. Does the answer change?
2. Let the greeter serve three clients, one after the other.

[std::net](../std/net.md) has the details, and `net::resolve`, which finds the address of a name such as `example.com`. [LineReader](../std/io.md#lines-from-a-descriptor-linereader) has a section of its own.

Next: [A key-value server](a-key-value-server.md)
