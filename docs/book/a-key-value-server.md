# A key-value server

A **key-value server** remembers things for other programs. They give it a value with a name, and ask for it later. In this chapter you build one, `kv`, with threads and connections. It knows three commands:

| Command | What it does | Answer |
| --- | --- | --- |
| `SET name value` | keeps the value | `OK` |
| `GET name` | gives the value | the value, or `NONE` |
| `DEL name` | takes it out | `OK`, or `NONE` |

Any other line gets `ERROR` and these three forms.

```console
$ cove init kv
created project 'kv'
$ cd kv
```

## The values

Save this as `source/store.cove`:

```cove
// store.cove
import std::error { Error };
import std::map { Entry, Map };
import std::string { Str, String };
import std::thread;

// Values by name. Any thread may set, get and remove.
struct Store {
    thread::Mutex lock;    // guards the map
    Map<String, String> values;
}

impl Store {
    // Sets a value. Copies both texts.
    Error set(Str name, Str value) {
        String copy, Error e = String::from(value);

        if (e.failed()) {
            return e;
        }

        self.lock.lock();
        defer self.lock.unlock();
        String *old = self.values.get_mut(name);

        if (old != nullptr) {
            old.free();
            *old = copy;

            return e;
        }

        String key, Error key_error = String::from(name);
        e = key_error.failed() ? key_error : self.values.put(key, copy);

        if (e.failed()) {
            key.free();
            copy.free();
        }

        return e;
    }

    // Gives a copy of a value, and whether there is one.
    (String, bool, Error) get(Str name) {
        self.lock.lock();
        defer self.lock.unlock();
        const String *value = self.values.get(name);

        if (value == nullptr) {
            return (String){}, false, (Error){};
        }

        String copy, Error e = String::from(*value);

        return copy, !e.failed(), e;
    }

    // Takes a value out. Returns false if there is none.
    bool remove(Str name) {
        self.lock.lock();
        defer self.lock.unlock();
        Entry<String, String> removed, bool found = self.values.remove(name);
        removed.key.free();
        removed.value.free();

        return found;
    }

    // Frees the keys too, as the map is not used after that.
    void free() {
        auto walk = self.values.iter_mut();
        Entry<String, String> *entry = walk.next();

        while (entry != nullptr) {
            entry.key.free();
            entry.value.free();
            entry = walk.next();
        }

        self.values.free();
    }
}
```

In [Maps](maps.md), the keys were views of a text that stayed. Here each command is gone when the next one comes. So the store keeps copies in `String`s, which it owns and frees.

- **`set`** has two cases. If the name is there, `get_mut` gives a pointer to its value that you may change. A `Str` is enough to find a `String`. The new value takes the place of the old one, which is freed. If not, `put` adds both.
- **`get`** returns a copy, not a view. As soon as the lock is given back, another thread could free the value.
- **`remove`** gets the entry back from the map, and frees its two texts.

Each of them takes the lock, so any thread can call them.

## One client

Save this as `source/session.cove`:

```cove
// session.cove
import std::error { Error };
import std::io;
import std::net;
import std::string { Str, String };
import std::text::ascii;
import store { Store };

// Carries out one command, such as "GET ada", and writes the answer.
Error run_command(Str command, Store *store, String *answer) {
    Str action, Str rest, _ = command.cut(" ");
    Str name, Str value, _ = rest.cut(" ");

    bool is_set = action == "SET";
    bool is_known = is_set || action == "GET" || action == "DEL";

    // Only SET has a value, and it must have one.
    if (!is_known || name.len == 0 || is_set != (value.len > 0)) {
        return answer.append(
            "ERROR use SET name value, GET name or DEL name\n");
    }

    if (is_set) {
        Error e = store.set(name, value);

        return e.failed() ? e : answer.append("OK\n");
    }

    if (action == "GET") {
        String found, bool exists, Error e = store.get(name);
        defer found.free();

        if (e.failed()) {
            return e;
        }

        if (!exists) {
            return answer.append("NONE\n");
        }

        e = answer.append(found);

        return e.failed() ? e : answer.append("\n");
    }

    return answer.append(store.remove(name) ? "OK\n" : "NONE\n");
}

// Answers the commands of one client until it goes away.
Error serve_client(net::TcpStream client, Store *store) {
    char buffer[200];
    io::LineReader reader = io::LineReader::over(client.fd, buffer);
    String answer = {};
    defer answer.free();
    bool too_long = false;

    while (true) {
        Str line, Error e = reader.read_line();

        if (e.failed() || line.len == 0) {
            return e;
        }

        if (!line.ends_with("\n")) {
            too_long = true;    // a piece of a line; the rest comes next
            continue;
        }

        answer.clear();

        if (too_long) {
            e = answer.append("ERROR the line is too long\n");
            too_long = false;
        } else {
            e = run_command(ascii::trim(line), store, &answer);
        }

        if (!e.failed()) {
            e = client.write(answer);
        }

        if (e.failed()) {
            return e;
        }
    }
}
```

`run_command` carries out one command, and knows nothing of the network. So it is easy to test.

`serve_client` reads the commands of one client, line by line. Clients do odd things:

- **It sends a line over 200 bytes.** The line comes in pieces, and only the last ends with a newline. The server skips them all, and answers with an error.
- **It stops in the middle of a command.** Then the line has no newline, and is not carried out. Half a `SET` could store a wrong value.
- **It goes away.** Reading or writing fails, or there is nothing more to read. Only this session ends.

## Testing it

Save this as `source/session_test.cove`:

```cove
// session_test.cove
import session;
import std::error { Error };
import std::io;
import std::net;
import std::string { Str, String };
import std::test;
import std::types { size_t };
import store { Store };

// Runs one command and compares the answer.
static void expect(Store *store, Str command, Str wanted) {
    String answer = {};
    defer answer.free();

    test::require(!session::run_command(command, store, &answer).failed());
    test::equal_text(answer, wanted);
}

[[test]] void sets_changes_and_removes() {
    Store store = {};
    defer store.free();

    expect(&store, "GET ada", "NONE\n");
    expect(&store, "SET ada Ada Lovelace", "OK\n");
    expect(&store, "GET ada", "Ada Lovelace\n");
    expect(&store, "SET ada Countess", "OK\n");
    expect(&store, "GET ada", "Countess\n");
    expect(&store, "DEL ada", "OK\n");
    expect(&store, "DEL ada", "NONE\n");
}

[[test]] void refuses_what_it_does_not_know() {
    Store store = {};
    defer store.free();
    Str wrong[] = { "", "FETCH ada", "get ada", "GET", "GET ada bo",
                    "DEL", "DEL ada bo", "SET", "SET ada", "SET  bo" };

    for (size_t i = 0; i < 10; i++) {
        expect(&store, wrong[i],
               "ERROR use SET name value, GET name or DEL name\n");
    }
}

[[test]] void answers_over_a_connection() {
    net::Address address, Error address_error =
        net::Address::parse("127.0.0.1:0");
    test::require(!address_error.failed());
    net::TcpListener listener, Error bind_error =
        net::TcpListener::bind(address);
    test::require(!bind_error.failed());
    defer (void)listener.close();
    net::Address local, Error local_error = listener.local_address();
    test::require(!local_error.failed());

    net::TcpStream client, Error connect_error =
        net::TcpStream::connect(local);
    test::require(!connect_error.failed());
    defer (void)client.close();
    net::TcpStream server, _, Error accept_error = listener.accept();
    test::require(!accept_error.failed());

    // The last command has no newline, so the server must not run it.
    test::require(!client.write("SET a 1\nGET a\nSET a 2").failed());
    test::require(!client.shutdown(net::WRITING).failed());

    Store store = {};
    defer store.free();
    test::require(!session::serve_client(server, &store).failed());
    (void)server.close();

    char buffer[100];
    io::LineReader reader = io::LineReader::over(client.fd, buffer);
    Str answer, Error read_error = reader.read_line();
    test::equal_text(answer, "OK\n");
    answer, read_error = reader.read_line();
    test::equal_text(answer, "1\n");
    test::check(!read_error.failed());
    expect(&store, "GET a", "1\n");
}
```

```console
$ cove test -j 1
ok   session_test::sets_changes_and_removes (2 ms)
ok   session_test::refuses_what_it_does_not_know (2 ms)
ok   session_test::answers_over_a_connection (3 ms)
3 passed, 0 failed, 0 skipped
```

The last test is client and server in one thread. That works because the system lets a client wait in line, and keeps what it wrote until the server reads it. `client.shutdown(net::WRITING)` says that the client won't write any more, so `serve_client` ends.

## Several clients

Now replace `source/main.cove`:

```cove
// main.cove
import session;
import std::cli { Arg, Args };
import std::error { Error };
import std::io;
import std::net;
import std::string { Str };
import std::thread;
import store { Store };

constexpr int WORKERS = 4;

// Serves one client after another. Several threads can share one.
struct Worker {
    net::TcpListener listener;
    Store *store;
}

impl thread::Task for Worker {
    void run() {
        while (true) {
            net::TcpStream client, _, Error e = self.listener.accept();

            if (!e.failed()) {
                e = session::serve_client(client, self.store);
                (void)client.close();
            }

            if (e.failed()) {
                stderr.printf("A client was lost: %s\n", error::message(e));
            }
        }
    }
}

// Serves clients at an address. Returns only if it cannot begin.
Error serve(Str text) {
    net::Address address, Error e = net::Address::parse(text);

    if (e.failed()) {
        return e;
    }

    net::TcpListener listener, Error bind_error =
        net::TcpListener::bind(address);

    if (bind_error.failed()) {
        return bind_error;
    }

    io::printf("Listening on %.*s\n", (int)text.len, text.data);

    Store store = {};
    Worker worker = { .listener = listener, .store = &store };

    // The main thread is a worker too, so it starts one less.
    for (int i = 1; i < WORKERS; i++) {
        _, e = thread::spawn(&worker);

        if (e.failed()) {
            stderr.printf("One worker less: %s\n", error::message(e));
        }
    }

    worker.run();

    return (Error){};    // never reached, as run has no end
}

int main(int argc, char **argv) {
    Args args = Args::make(argc, argv);
    Arg arg = {};

    if (!args.next(&arg)) {
        stderr.write_line("usage: kv address");

        return 2;
    }

    Error e = serve(arg.text);

    if (e.failed()) {
        stderr.printf("kv: %s\n", error::message(e));

        return 1;
    }

    return 0;
}
```

Each worker waits for a client, serves it until it leaves, and waits for the next. Four threads do that at once. The system gives each client to one that waits.

One `worker` is enough for all four, as they only read its fields. Several threads may call `accept`, and the store has a lock.

These threads never end, so nobody joins them, and `_` drops what `spawn` returns. `main` works as the fourth, so `worker` and `store` live as long as the program. If a thread can't start, the server goes on with fewer.

## Running it

```console
$ cove run
usage: kv address
$ cove run -- 4000
kv: invalid network address
```

Start it with a port of your choice:

```text
$ cove run -- 127.0.0.1:4000
Listening on 127.0.0.1:4000
```

If it says `Address already in use`, another program has that port, so choose another. In a second terminal, `nc` connects to the server and sends what you type. On Ubuntu, `sudo apt install netcat-openbsd` installs it:

```text
$ nc 127.0.0.1 4000
SET ada Ada Lovelace
OK
GET ada
Ada Lovelace
GET grace
NONE
```

A second `nc` in a third terminal finds Ada too. Ctrl-C ends each program.

## What it lacks

- The values are only in memory. When the server ends, they are gone.
- There is no password. Keep it on `127.0.0.1`.
- It serves four clients at a time. A fifth waits until one leaves, even if the four are silent.
- Nothing stops a client from filling the memory.

## Exercises

1. Add `COUNT`, which answers how many names there are. With `import std::fmt;`, `answer.append_uint(count)` adds a number to a `String`. `COUNT` has no name, so look for it first.
2. Keep the values in a file. Add each `SET` and `DEL` that worked at its end, and call `file.flush()` each time. When the server starts, first run them all again with `run_command`. Where do you need a lock?

[std::net](../std/net.md) and [std::thread](../std/thread.md) have the details. For servers with thousands of clients, there are [non-blocking sockets](../std/net.md#non-blocking-sockets-and-polling).

That is the end of Part 5. Part 6 is about going further: calling C, vectors and matrices, and measuring speed. There you will make the log analyser faster.

Next: [Calling C](calling-c.md)
