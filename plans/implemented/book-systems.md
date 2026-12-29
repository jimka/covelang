---
depends-on: [std-lines-output-format, beginner-error-notes-2, run-tsan-and-messages]
---

# The Book of Cove, Part 5: Systems — Implementation Plan

## Overview

Part 5 of The Book of Cove follows [docs/book/a-log-analyser.md](docs/book/a-log-analyser.md). It takes a reader who knows Parts 1 to 4 through time, other programs, threads and the network, and ends with a tested key-value server. This plan holds every program with its real output, one finished chapter as the model, and for each other chapter what it explains and in what order. The implementer writes the prose.

It adds eight pages to `docs/book/`, and changes a few sentences elsewhere. The check that follows each page, `check_transcript` in [tests/run.sh:758](tests/run.sh#L758), covers new pages of `docs/book/` and stays as it is.

**Budget.** `src/`, `lib/` and `tests/`: 0 lines. Text: at most 3,690 words over the eight pages, counted by `python3 tools/docs/prose_check.py`, which leaves out code blocks. The other changed pages together may grow by at most 40 words.

---

## Architecture Decisions

### The form of Parts 1 to 4 is kept

The precedent is [plans/implemented/book-abstractions.md](plans/implemented/book-abstractions.md), and behind it [plans/implemented/book-of-cove-pilot.md](plans/implemented/book-of-cove-pilot.md). The pilot's sections "The shape of a chapter" and "The tone" apply word for word: one page per chapter, one idea per page, each file shown once and whole, `console` blocks run and compared, `text` blocks not run. Programs use full names such as `io::printf`, and code lines have at most 80 characters.

### Each chapter prepares one part of the server, or one part of the system

| What the server needs | Chapter that teaches it |
| --- | --- |
| `thread::Task`, `spawn`, `join` | Threads |
| `Store` with its `Mutex` | Sharing between threads |
| address, `bind`, `accept`, `connect`, `io::LineReader` | A server and a client |

The server uses nothing from the first three chapters or from Waiting for another thread. They are there because the user's outline asks for processes and time, and because a condition is the other half of `std::thread`.

### Running another program is one page

`Running other programs` shows one program, which reads the output of `diff`. A child that runs beside your program is a short fragment there, and stopping one is a link to the library's guide.

### Lines have no page of their own

That a connection carries bytes, not lines, is explained in A server and a client, beside the `io::LineReader` that deals with it. A page of its own would have had only a demonstration left to show.[^lines]

### A server page's transcript starts no server that must be stopped

A `console` block may not depend on a fixed port, on the order of threads, or on how fast the machine is. So:

- **A server and a client** pipes the server into the client. The server listens on a port that the system picks and prints its address. The client reads the address from its input, so it waits until the server listens. The server ends after one client.[^pipe]
- **A key-value server** runs `cove test`, which sends commands over a real connection on a port that the system picks. It also runs the two command lines that fail at once. The session with a running server is a `text` block, and `make test` doesn't check it. The implementer runs it by hand and pastes what it prints.

Every address is on 127.0.0.1.

### No page shows a refused connection

A client whose server isn't running gets an error at once on most machines. On some, such as WSL with mirrored networking, it waits for minutes instead. No page shows this case.

### The server has four threads that each accept clients

Each worker calls `listener.accept()` in a loop and serves one client at a time. The system gives each new connection to one of them. So the tasks live in one array for the whole run, no thread is detached, and the number of threads is fixed.[^workers] The price is that a fifth client waits, and that a silent client keeps a worker busy. The page says both.

### The server keeps its values in memory only

The page says that they are gone when the server ends. Writing them to a file is an exercise.

### What needs the branch `run-tsan-and-messages`

The sample chapter runs `doors.cove` with `cove run --cflag -fsanitize=thread`, as [Finding memory mistakes](docs/book/finding-memory-mistakes.md) does with AddressSanitizer. That command works only with that branch. Without it, most runs end with `execve failed, errno 2`. Its block is a `text` one, so `make test` doesn't notice.

Threads quotes one message that the same branch changes. There the plan says **copy the message**: make the mistake with the compiler of that branch's result, and paste what it prints. Don't write it from this plan or from memory.

---

## The chapters

A cap is a hard maximum by `prose_check.py`. The page order is the order of the `Next:` links.

| # | Page `docs/book/…` | Title | The one idea | Program | New in `std` | Cap |
| --- | --- | --- | --- | --- | --- | --- |
| 1 | `dates-and-times.md` | Dates and times | a moment is one number; a date is how it looks from a place | `flight.cove` | `time::Time`, `DateTime`, `Duration` | 400 |
| 2 | `measuring-time.md` | Measuring time | a clock for how long, and waiting without wasting | `await.cove` | `time::Instant`, `sleep` | 350 |
| 3 | `running-other-programs.md` | Running other programs | let another program do the work, and read its answer | `changes.cove` | `os::output`, `Status`, `os::run`, `os::spawn` | 430 |
| 4 | `threads.md` | Threads | two parts of a program at the same time | `primes.cove` | `thread::Task`, `spawn`, `join` | 430 |
| 5 | `sharing-between-threads.md` | Sharing between threads | take turns | `doors.cove`, `safe_doors.cove` | `thread::Mutex` | 500 |
| 6 | `waiting-for-another-thread.md` | Waiting for another thread | sleep until something changed | `kitchen.cove` | `thread::Condition` | 430 |
| 7 | `a-server-and-a-client.md` | A server and a client | two programs talk over a connection | `greeter.cove`, `visitor.cove` | `net::Address`, `TcpListener`, `TcpStream`, `io::LineReader` | 500 |
| 8 | `a-key-value-server.md` | A key-value server | putting Part 5 together | project `kv` | – | 650 |

### 1. Dates and times

```cove
// flight.cove
import std::error { Error };
import std::io;
import std::string { Str };
import std::time;
import std::types { int64_t };

// Reads a moment such as "2026-06-01T10:15:00+02:00".
(time::Time, Error) parse_moment(Str text) {
    time::DateTime date, Error e = time::DateTime::parse(text);

    if (e.failed()) {
        return (time::Time){}, e;
    }

    return time::Time::from(date);
}

int main() {
    time::Time start, Error start_error =
        parse_moment("2026-06-01T10:15:00+02:00");
    time::Time landing, Error landing_error =
        parse_moment("2026-06-01T13:05:00-04:00");

    if (start_error.failed() || landing_error.failed()) {
        stderr.write_line("That is no date and time.");

        return 1;
    }

    time::Duration flight = landing.unix() - start.unix();
    int64_t minutes = flight / (60 * time::SECOND);
    io::printf("%lld h %lld min in the air\n", (long long)(minutes / 60),
               (long long)(minutes % 60));

    time::DateTime at_home = time::DateTime::from(landing, 2 * 60 * 60);
    char buffer[time::BUFFER_SIZE];
    io::write("At home it is ");
    io::write_line(at_home.format(buffer));

    return 0;
}
```

```console
$ cove run flight.cove
8 h 50 min in the air
At home it is 2026-06-01T19:05:00+02:00
```

New, in this order:

- The problem: a plane leaves Stockholm at 10:15 and lands in New York at 13:05. That looks like 2 h 50 min, but the clocks differ.
- `2026-06-01T10:15:00+02:00` is the usual way to write a moment for programs: the date, a `T`, the time, and how far the local clock is ahead of the world's common clock, **UTC**. New York is 4 hours behind it in June, so `-04:00`.
- Two types. A `time::DateTime` is what a calendar and a clock on the wall show: year, month, hour and so on, with the offset. A `time::Time` is the moment itself, one number: the time since the start of 1970 in UTC. The same moment has many `DateTime`s and one `Time`.
- `DateTime::parse` reads the text, and `Time::from` turns it into a moment. Each can fail: a text that is no date, and a date that doesn't exist, such as February 30.
- `landing.unix() - start.unix()` is a `time::Duration`, a whole number of nanoseconds, the billionths of a second from [Tests and benchmarks](docs/book/tests-and-benchmarks.md). Never write the bare number. Dividing by `60 * time::SECOND` gives whole minutes.
- `time::DateTime::from(landing, 2 * 60 * 60)` goes the other way: what a clock 2 hours ahead of UTC shows at that moment. The offset is in seconds.
- `format` writes the text into a `char` array with room for `time::BUFFER_SIZE` bytes, and returns a `Str`, a view of that array. It is the pattern of `read_line`: you bring the room.
- The time now, as a fragment, with one output from the machine of the implementer in a `text` block:

    ```cove
    time::Time now = time::Time::now();
    time::DateTime local = time::DateTime::from(now, now.local_offset());
    ```

- `std` knows only the offset of the computer's own time zone, not that of New York. One sentence, so that nobody looks for it.

No "underneath" section. Exercises: print the day of the week of the landing (`weekday()` gives 1 for Monday to 7 for Sunday); print how many days are left until New Year.

Link: [std::time](docs/std/time.md).

### 2. Measuring time

```cove
// await.cove
import std::cli { Arg, Args };
import std::error { Error };
import std::fs;
import std::io;
import std::string { Str };
import std::time;

constexpr time::Duration LIMIT = 500 * time::MILLISECOND;

// Waits until there is a file. Returns false when the limit has passed.
bool wait_for_file(Str path) {
    time::Instant start = time::Instant::now();

    while (true) {
        _, Error e = fs::metadata(path);

        if (!e.is_not_found()) {
            return true;
        }

        if (start.elapsed() >= LIMIT) {
            return false;
        }

        time::sleep(10 * time::MILLISECOND);
    }

    return true;
}

int main(int argc, char **argv) {
    Args args = Args::make(argc, argv);
    Arg arg = {};

    if (!args.next(&arg)) {
        stderr.write_line("usage: await file");

        return 2;
    }

    if (!wait_for_file(arg.text)) {
        io::printf("Still missing after %lld ms\n",
                   (long long)(LIMIT / time::MILLISECOND));

        return 1;
    }

    io::write_line("The file is there");

    return 0;
}
```

```console
$ cove run await.cove report.txt
Still missing after 500 ms
$ echo done > report.txt
$ cove run await.cove report.txt
The file is there
```

New:

- What it does: other programs make a file when they are done, and this one waits for it.
- The clock of the last chapter can be set, by a person or by the network, while your program runs. Then a difference of two readings is wrong. `time::Instant` reads a clock that only goes forward. Its number says nothing about the date.
- `start.elapsed()` is the time since `start`, a `Duration`. The usual pattern: take `start`, and compare `start.elapsed()` with a limit.
- `time::sleep` puts the program to sleep. Without it, the loop would ask thousands of times each millisecond and keep a part of the computer busy for nothing. A sleep takes at least as long as you ask, and often a little longer.
- `time::sleep(250)` sleeps for 250 nanoseconds, which is nearly nothing. Cove doesn't warn about it. Always write the unit.
- To print a duration in seconds, as a fragment with its output in a `text` block: `io::printf("%.3f s\n", (double)start.elapsed() / time::SECOND);` printed `0.254 s` after a sleep of 250 ms.
- `fs::metadata` was in an exercise of [A small grep](docs/book/a-small-grep.md). Here only its error matters.

No "underneath" section. Exercises: take the limit from the command line, in seconds; print how long the program waited.

Links: [std::time](docs/std/time.md), and [Tests and benchmarks](docs/book/tests-and-benchmarks.md) for measuring small pieces of code.

### 3. Running other programs

```cove
// changes.cove
import std::error { Error };
import std::io;
import std::os;
import std::string { Str, String };
import std::types { size_t };

int main() {
    Str command[] = { "diff", "old.txt", "new.txt" };
    String text, os::Status status, Error e = os::output(command);
    defer text.free();

    if (e.failed()) {
        stderr.printf("Cannot run diff: %s\n", error::message(e));

        return 1;
    }

    if (status.code() > 1) {
        return 1;    // diff has said what is wrong
    }

    size_t gone = 0;
    size_t fresh = 0;
    Str rest = text.as_str();

    while (rest.len > 0) {
        Str line, Str after, _ = rest.cut("\n");
        rest = after;

        if (line.starts_with("<")) {
            gone++;
        } else if (line.starts_with(">")) {
            fresh++;
        }
    }

    io::printf("Lines gone: %zu, new: %zu\n", gone, fresh);

    return 0;
}
```

```console
$ printf 'milk\nbread\neggs\n' > old.txt
$ printf 'milk\neggs\ntea\nrice\n' > new.txt
$ cove run changes.cove
Lines gone: 1, new: 2
```

New, in this order:

- `diff` prints how two files differ. A line that begins with `<` is only in the first file, and one with `>` only in the second. This program lets `diff` do the hard part, and counts its lines.
- A running program is a **process**. It has memory of its own, which no other process can touch. Your program can start another, its **child**.
- `os::output` takes a slice of texts: the program's name, then its words, as `argv` has them. It waits until the child has ended, and gives three results: what the child printed, how it ended, and an `Error`. The text is a `String`, so free it.
- The `Error` and the `os::Status` answer two questions. The error says that the program didn't run, for instance because there is no such program. The status says how a program that did run has ended. `status.code()` is its exit status, from [The command line](docs/book/the-command-line.md).
- `diff` ends with 0 for no difference, 1 for some, and 2 for trouble. So "not 0" doesn't always mean a failure. Look it up for each program that you run.
- Only what goes to `stdout` is in the text. The child's `stderr` is your terminal's, so `diff` tells the user itself when a file is missing.
- Two more ways, as a table: `os::run(command)` waits too, but lets the child print to the terminal; it returns the `Status` and an `Error`. `os::spawn(command)` returns at once with an `os::Child`, and both programs run until you call `child.wait()`, which gives the `Status` and an `Error`. Every child has to be waited for once.
- To run a line as the terminal would, start `sh` with the words `-c` and the line. Never build such a line from words that a user typed, as they could hold a command of their own. A list of words has no such danger.

No "underneath" section. Exercises: print the names of the files in `.` that `ls` gives, each with a number; start `sleep 2` with `os::spawn`, print something, and wait for it.

Links: [std::os](docs/std/os.md), whose [Stopping a child](docs/std/os.md#stopping-a-child) shows how to end a program that takes too long. It also has `os::env`, which reads settings such as `HOME`.

### 4. Threads

```cove
// primes.cove
import std::error { Error };
import std::io;
import std::thread;

bool is_prime(int number) {
    for (int i = 2; i * i <= number; i++) {
        if (number % i == 0) {
            return false;
        }
    }

    return number > 1;
}

// Counts the primes from one number up to another, which is left out.
struct Counter {
    int from;
    int to;
    int found;
}

impl thread::Task for Counter {
    void run() {
        for (int number = self.from; number < self.to; number++) {
            if (is_prime(number)) {
                self.found++;
            }
        }
    }
}

int main() {
    Counter low = { .from = 0, .to = 100000 };
    Counter high = { .from = 100000, .to = 200000 };

    thread::Thread helper, Error e = thread::spawn(&low);

    if (e.failed()) {
        stderr.printf("Cannot start: %s\n", error::message(e));

        return 1;
    }

    high.run();
    helper.join();

    io::printf("%d and %d primes\n", low.found, high.found);

    return 0;
}
```

```console
$ cove run primes.cove
9592 and 8392 primes
```

New:

- A processor has several **cores**, and each can work on something of its own. A program uses one until you ask for more. A **thread** is a part of your program that runs at the same time as the rest. `main` is the first thread.
- The work is split: one half of the numbers for the helper, the other for `main`.
- A task is a struct with the trait `thread::Task`, whose one method is `run`. Its fields hold what the thread needs, and what it found.
- `thread::spawn(&low)` starts a thread that calls `low.run()`, and returns at once. Mind the `&`: the thread works on this very `low`, not on a copy. Without it, Cove reports an error that shows what to write. Quote it in a `text` block. **Copy the message** from this change: `thread::spawn(low)`.
- `high.run()` is an ordinary call. So both halves are counted at the same time.
- `helper.join()` waits until the thread has ended. Only then is `low.found` complete. Before it, don't touch `low`.
- Two rules, and Cove checks neither: join each thread once, and let its task live until then. If `main` returns first, the program ends, and the thread with it.
- Unlike two processes, two threads share all memory. That makes it easy to work together, and easy to get wrong. The next chapter is about that.
- How much faster: with 4,000,000 numbers instead of 200,000, one thread took about 0.6 s on our machine, and two took 0.37.[^primes] Not half: the larger numbers are more work, so `main` is still busy when the helper is done.

No "underneath" section. Exercises: use four threads, with an array of tasks and one of `thread::Thread`; split the work so that both parts take equally long.

Links: [std::thread](docs/std/thread.md); `os::cpu_count()` gives the number of cores.

### 5. Sharing between threads

[The sample chapter](#sample-chapter-docsbooksharing-between-threadsmd) is complete.

### 6. Waiting for another thread

```cove
// kitchen.cove
import std::deque { Deque };
import std::error { Error };
import std::io;
import std::string { Str };
import std::thread;
import std::types { size_t };

// The orders that wait for the cook.
struct Orders {
    thread::Mutex lock;    // guards the fields below
    Deque<Str> waiting;
    bool closed;                  // whether no more will come
    thread::Condition changed;    // signalled at each change
}

impl Orders {
    Error add(Str order) {
        self.lock.lock();
        defer self.lock.unlock();
        Error e = self.waiting.push_back(order);
        self.changed.signal();

        return e;
    }

    void close() {
        self.lock.lock();
        defer self.lock.unlock();
        self.closed = true;
        self.changed.signal();
    }

    // Takes the oldest order. Waits for one if there is none. Returns false
    // when there are none left and no more will come.
    (Str, bool) take() {
        self.lock.lock();
        defer self.lock.unlock();

        while (self.waiting.len() == 0 && !self.closed) {
            self.changed.wait(&self.lock);
        }

        return self.waiting.pop_front();
    }
}

struct Cook {
    Orders *orders;
}

impl thread::Task for Cook {
    void run() {
        Str order, bool found = self.orders.take();

        while (found) {
            io::printf("Cooking %.*s\n", (int)order.len, order.data);
            order, found = self.orders.take();
        }

        io::write_line("The kitchen is closed");
    }
}

int main() {
    Orders orders = {};
    Cook cook = { .orders = &orders };
    defer orders.waiting.free();
    Str wanted[] = { "soup", "fish", "cake" };

    thread::Thread helper, Error e = thread::spawn(&cook);

    if (e.failed()) {
        stderr.printf("Cannot start: %s\n", error::message(e));

        return 1;
    }

    for (size_t i = 0; i < 3 && !e.failed(); i++) {
        e = orders.add(wanted[i]);
    }

    orders.close();
    helper.join();

    return e.failed() ? 1 : 0;
}
```

```console
$ cove run kitchen.cove
Cooking soup
Cooking fish
Cooking cake
The kitchen is closed
```

New:

- A waiter brings orders, and a cook takes them. The cook must wait when there is no order, without asking all the time.
- The queue is a `Deque` from [Choosing a container](docs/book/choosing-a-container.md), with a mutex around it: the habits of the last chapter.
- A `thread::Condition` is a place to sleep until another thread says that something changed. `changed.wait(&lock)` does three things: it gives the lock back, sleeps, and takes the lock again when it wakes. If it kept the lock, nobody could add an order.
- `changed.signal()` wakes one thread that sleeps there. If none does, nothing happens. `broadcast()` wakes them all.
- Why `while` and not `if`: a wait may end without a signal, or another cook may have been quicker. So look again each time. Always write it this way.
- The condition carries no news itself. What a thread waits for is in the fields, here `waiting` and `closed`. Change them under the lock, then signal.
- `closed` is how `main` says that no more will come. Without it, the cook would wait forever, and `join` for the cook. Cove doesn't notice: the program stands still.
- In `order, found = self.orders.take();` no types stand in front, so the results go into the variables that are there.
- The output has always the same order, as one cook takes the orders one by one.

No "underneath" section. Exercises: start a second cook (`close` must then wake them all; does the output keep its order?); let `add` wait while three orders are waiting, with a second condition.

Link: [Condition variables](docs/std/thread.md#condition-variables), also for `wait_for`, which waits only so long.

### 7. A server and a client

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

        client.write("Hello, ");
        e = client.write(name);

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

```console
$ cove run greeter.cove | cove run visitor.cove
Which address?
Hello, Ada
```

Show in this order: `greeter.cove`, `visitor.cove`, a `text` block with the two terminals, and then the `console` block. The port in the `text` block is one that a real run gave.

New:

- Two programs, perhaps on two computers. The **server** waits, and the **client** begins. The greeter answers each name with a greeting.
- An **address** says which computer, and a **port**, a number up to 65535, which program on it. `127.0.0.1` always means "this computer", so nobody else can reach the server. Port 0 asks the system for one that is free, and `local_address()` tells which it was.
- The server: `bind` takes the port, `accept` waits for a client and returns a `net::TcpStream`, which is this one connection. The second result, dropped with `_`, is the client's address.
- The client: `connect` makes the connection. A stream works in both directions: each side writes to it and reads from it.
- **Where does a message end?** The connection doesn't say. It carries bytes, and may cut or join what you wrote, so one read can give half a name or two. The usual way is to end each message with a newline and read lines. Show it in a `text` block: written as `Ada\nGr` and `ace\n`, read as `Ada\n` and `Grace\n`.
- `io::LineReader` does that. It keeps what has come in your buffer until a whole line is there. `client.fd` is the plain open file inside the stream, which the reader works on. The rules are those of `file.read_line`: the newline comes along, an empty line means that the other side has left, and a line longer than the buffer comes in pieces. Read a connection only through its one reader.
- `(void)stdout.flush();`: text for another program waits in memory until there is much of it, as for a file. `flush` sends it now. In a terminal each line comes at once.
- In the `console` block, the `|` types the address for you, as with `echo` in [Reading input](docs/book/reading-input.md).

What the page must say plainly: anyone who can reach the port can talk to the server, and the text travels as it is, readable for anyone in between. On `127.0.0.1` that is fine.

No "underneath" section. Exercises: let the client write the name in two halves, with a `time::sleep` between them, and see whether the answer changes; let the server greet three clients, one after the other, before it ends.

Links: [std::net](docs/std/net.md), also for `net::resolve`, which finds the address of a name such as `example.com`; [LineReader](docs/std/io.md#lines-from-a-descriptor-linereader).

### 8. A key-value server

The page opens with what the server does: other programs give it values with names, and ask for them later. Many websites keep such a server beside them. The commands, as a table: `SET name value` answers `OK`; `GET name` answers the value or `NONE`; `DEL name` answers `OK` or `NONE`; anything else answers `ERROR` and a reason.

```console
$ cove init kv
created project 'kv'
$ cd kv
```

```cove
// store.cove
import std::error { Error };
import std::map { Entry, Map };
import std::string { Str, String };
import std::thread;

// Values by name. Any thread may use it.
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

    if (name.len == 0) {
        return answer.append("ERROR a command needs a name\n");
    }

    if (action == "SET") {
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

    if (action == "DEL") {
        return answer.append(store.remove(name) ? "OK\n" : "NONE\n");
    }

    return answer.append("ERROR no such command\n");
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

```cove
// session_test.cove
import session;
import std::error { Error };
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

    expect(&store, "GET", "ERROR a command needs a name\n");
    expect(&store, "FETCH ada", "ERROR no such command\n");
}

[[test]] void answers_over_a_connection() {
    net::Address address, Error address_error =
        net::Address::parse("127.0.0.1:0");
    net::TcpListener listener, Error bind_error =
        net::TcpListener::bind(address);
    test::require(!address_error.failed() && !bind_error.failed());
    defer (void)listener.close();

    net::Address local, Error local_error = listener.local_address();
    net::TcpStream client, Error connect_error =
        net::TcpStream::connect(local);
    net::TcpStream server, _, Error accept_error = listener.accept();
    test::require(!local_error.failed() && !connect_error.failed());
    test::require(!accept_error.failed());
    defer (void)client.close();
    defer (void)server.close();

    // The last command has no newline, so the server must not run it.
    client.write("SET a 1\nGET a\nSET a 2");
    test::require(!client.shutdown(net::WRITING).failed());

    Store store = {};
    defer store.free();
    test::require(!session::serve_client(server, &store).failed());
    test::require(!server.shutdown(net::WRITING).failed());

    char answers[100];
    size_t len, Error read_error = client.read_bytes(answers);
    test::require(!read_error.failed());
    test::equal_text((Str){ answers, len }, "OK\n1\n");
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

```cove
// main.cove
import session;
import std::cli { Arg, Args };
import std::error { Error };
import std::io;
import std::net;
import std::string { Str };
import std::thread;
import std::types { size_t };
import store { Store };

constexpr size_t WORKERS = 4;

// Serves one client after another.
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
    Worker workers[WORKERS] = {};
    thread::Thread threads[WORKERS] = {};
    size_t started = 0;

    while (started < WORKERS && !e.failed()) {
        Worker *worker = &workers[started];
        *worker = (Worker){ .listener = listener, .store = &store };
        threads[started], e = thread::spawn(worker);

        if (!e.failed()) {
            started++;
        }
    }

    for (size_t i = 0; i < started; i++) {
        threads[i].join();
    }

    return e;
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

```console
$ cove run
usage: kv address
$ cove run -- localhost
kv: invalid network address
```

After the last `console` block comes the session with two terminals, in a `text` block:

```text
$ cove run -- 127.0.0.1:4000
Listening on 127.0.0.1:4000
```

```text
$ nc 127.0.0.1 4000
SET ada Ada Lovelace
OK
GET ada
Ada Lovelace
GET grace
NONE
```

`nc` opens a connection and sends what you type. On Ubuntu, `sudo apt install netcat-openbsd` installs it. Ctrl-C ends each program. A second `nc` in a third terminal finds the value too. If the server says `Address already in use`, another program has that port, so choose another number.

Sections, with what each says:

- **The values** (`store.cove`). A `Map<Str, …>` holds views, and a line is gone when the next one comes. So the map's keys and values are `String`s, and the store owns both. `get_mut` gives a pointer to a value that you may change. `set` has two cases: a name that is there keeps its key and gets a new value, and the old one is freed. `get` returns a copy, as another thread could free the value as soon as the lock is given back. `remove` returns the entry, and its two texts are freed. `free` walks the map with `iter_mut`, which lets you change the entries.
- **A client's session** (`session.cove`). `run_command` knows nothing of the network, so a test can call it. `serve_client` reads a line with an `io::LineReader`, runs it, writes the answer. The buffer sets the longest line, 200 bytes. Three things that a client may do, and what happens: a line that is too long is skipped to its end and answered with an error; a last line without its newline is never run, since it may be half a command; a client that goes away makes the read fail or give an empty line, and only this session is over.
- **Testing it.** The third test uses a real connection. One thread is enough for both sides: what the client wrote waits in the system until the server reads it.
- **Several clients** (`main.cove`). Each `Worker` is a thread that waits for a client, serves it, and waits for the next. They share the listener and the store. The system gives each new connection to one of them. The main thread only joins them, and so waits forever.
- **What it lacks.** A list:
    - The values are in memory only. They are gone when the server ends.
    - There is no password, and nothing is encrypted. Keep it on `127.0.0.1`.
    - It serves four clients at once. A fifth waits, and four that say nothing keep everyone else out.
    - A client can fill the memory with values.

Exercises: add `COUNT`, which answers how many names there are; keep the values in a file. For the second, append each `SET` and `DEL` that worked to a file, and run them again when the server starts. A hint: use `run_command` for that, and think about which thread writes the file.

Links: [std::net](docs/std/net.md), [std::thread](docs/std/thread.md), and [Non-blocking sockets and polling](docs/std/net.md#non-blocking-sockets-and-polling) for servers with thousands of clients.

The page ends with: "That is the end of Part 5. Part 6, which is not written yet, is about going further: calling C, measuring speed, and vectors and matrices. There you will make the log analyser faster."

---

## Sample chapter: `docs/book/sharing-between-threads.md`

Copy this text as it is. Its links to other chapters need those pages to exist.

````markdown
# Sharing between threads

Two threads can use the same variable, but they must take turns. If they don't, the program goes wrong in a way that is easy to miss. This one counts the visitors of a museum with two doors. Each door has a thread, and 100,000 people come in through each:

```cove
// doors.cove
import std::error { Error };
import std::io;
import std::thread;

struct Museum {
    int visitors;
}

struct Door {
    Museum *museum;
}

impl thread::Task for Door {
    void run() {
        for (int i = 0; i < 100000; i++) {
            self.museum.visitors++;
        }
    }
}

int main() {
    Museum museum = {};
    Door north = { .museum = &museum };
    Door south = { .museum = &museum };

    thread::Thread helper, Error e = thread::spawn(&north);

    if (e.failed()) {
        return 1;
    }

    south.run();
    helper.join();
    io::printf("%d visitors\n", museum.visitors);

    return 0;
}
```

It should print 200000. Here are three runs:

```text
$ cove run doors.cove
167398 visitors
$ cove run doors.cove
162038 visitors
$ cove run doors.cove
184405 visitors
```

## Where the visitors went

`visitors++` looks like one step, but it is three: read the number, add 1, write it back. The threads can do them at the same moment:

```text
north                 south                 visitors
reads 41                                    41
                      reads 41              41
writes 42                                   42
                      writes 42             42
```

Two people came in, and the number went up by one.

This is a **data race**: two threads use the same variable at the same time, and at least one of them changes it. Cove doesn't warn about it. The result depends on which thread is quicker, so a program with a race may work for a year before it fails.

Threads that only read a value can share it freely.

## Taking turns

A **mutex** is a lock that one thread holds at a time. The name is short for "mutual exclusion". This version has one:

```cove
// safe_doors.cove
import std::error { Error };
import std::io;
import std::thread;

struct Museum {
    thread::Mutex lock;    // guards visitors
    int visitors;
}

impl Museum {
    void enter() {
        self.lock.lock();
        defer self.lock.unlock();
        self.visitors++;
    }
}

struct Door {
    Museum *museum;
}

impl thread::Task for Door {
    void run() {
        for (int i = 0; i < 100000; i++) {
            self.museum.enter();
        }
    }
}

int main() {
    Museum museum = {};
    Door north = { .museum = &museum };
    Door south = { .museum = &museum };

    thread::Thread helper, Error e = thread::spawn(&north);

    if (e.failed()) {
        return 1;
    }

    south.run();
    helper.join();
    io::printf("%d visitors\n", museum.visitors);

    return 0;
}
```

```console
$ cove run safe_doors.cove
200000 visitors
```

`lock()` takes the lock. If the other thread has it, `lock()` waits until it is free. `unlock()` gives it back. So the three steps of one thread are done before the other can begin.

`{}` makes a mutex that is free. `defer` gives the lock back whichever way the function ends. A lock that is never given back stops every thread that waits for it.

Nothing ties the lock to `visitors`. Cove doesn't complain if you forget to take it. Three habits help:

- Keep the mutex in the same struct as what it guards, and say so in a comment.
- Change the fields only in methods that take the lock.
- Hold it for as short a time as you can, since the others wait. And never call `lock()` again while you hold it, as you would wait for yourself.

After `join`, `main` is the only thread left, so it can read `visitors` without the lock.

## Finding a race

A tool called **ThreadSanitizer** finds races, as AddressSanitizer finds memory mistakes:

```text
$ cove run --cflag -fsanitize=thread doors.cove
WARNING: ThreadSanitizer: data race …
  Write of size 4 at 0x7fffffffd808 by main thread:
    #0 … doors.cove:17
  Previous write of size 4 at 0x7fffffffd808 by thread T1:
    #0 … doors.cove:17
```

The real report is longer. The first line names the mistake. Then come the two places that met, here line 17 in both threads. With `safe_doors.cove`, the tool prints nothing but the visitors.

It sees only what happens in that run, so give both threads something to do. A program can't be built with both tools at once.

## Exercises

1. Count the children as well, in a second field. Say that every tenth visitor is one.
2. Take the lock once in `run`, around the whole loop, instead of in `enter`. Is the result right? What does the other door do meanwhile?

[std::thread](../std/thread.md) has the details of a mutex. It also shows `atomic`, which is enough when all you share is one number.

Next: [Waiting for another thread](waiting-for-another-thread.md)
````

---

## Changes to other pages

| File | Now | Becomes |
| --- | --- | --- |
| `docs/book/a-log-analyser.md:452` | "That is the end of Part 4. Part 5, which is not written yet, is about programs that work with the system: processes, time, threads and the network. In Part 6, you will come back to this log analyser and make it faster." | "That is the end of Part 4. Part 5 is about programs that work with the system: time, other programs, threads and the network. In Part 6, you will come back to this log analyser and make it faster.", a blank line, and `Next: [Dates and times](dates-and-times.md)` |
| `docs/book.md:83`, Part 5 | the heading with "(not written yet)" and its paragraph | the heading `### Part 5: Systems` and a numbered list of the eight chapters, from 1 |

`mkdocs.yml` gets a new group after `Abstractions:`, named `Systems:`, with the eight pages in order.

---

## Ordered Implementation Steps

Start from a main that has the three branches of `depends-on`. Run `make PROFILE=release` first.

1. **`docs/book/sharing-between-threads.md`:** the sample text. Check: `make test ONLY='docs/book/sharing-between-threads.md*'` passes the build and the `:console` check. Run `doors.cove` three times. Run it with `--cflag -fsanitize=thread`, ten times: each report must name line 17 twice, and none may say `execve failed`.
2. **Chapters 1 to 4,** in order, each by its notes, with programs and `console` blocks as given. Check each page: `python3 tools/docs/prose_check.py docs/book/<page>.md` shows at most its cap, no paragraph over 150 words and no sentence over 40; `make test ONLY='docs/book/<page>.md*'` passes. For each error message and each claim about a mistake, make the change by hand and see it happen.
3. **Chapters 6 and 7,** in the same way. Run the first `:console` check of chapter 7 under `timeout 120`.
4. **`docs/book/a-key-value-server.md`,** in the same way. Run the server, and make the `text` session with `nc`.
5. **The other pages, the index and `mkdocs.yml`.** Check: `grep -rn 'Part 5, which' docs/book` prints nothing, and `make docs` succeeds. It fails before this step, as pages link to pages not written yet.
6. **Solve every exercise once,** from the book alone. One that needs something the book has not shown gets a hint or goes.
7. **Sanitizers.** Build `primes.cove`, `safe_doors.cove`, `kitchen.cove` and the server with `--cflag -fsanitize=thread`, and every program with `--cflag -fsanitize=address`, and run them. Set `LSAN_OPTIONS=use_stacks=0:use_registers=0` for the latter. Only `doors.cove` may be reported.
8. **First reading.** A fresh agent plays a reader who knows only Python. It gets the pages of Parts 1 to 5 and nothing else. It reads Part 5 in order and lists every term used before it is explained, every step it could not follow, every place too short to understand, and every claim it would misread. After chapters 5, 6 and 7 it writes down, in its own words, how two visitors became one, why `take` has a `while`, and why one read is not one line. A wrong answer is a finding about the page.
9. **Fix what it found,** within the caps. Where a cap stands in the way, cut something less useful.
10. **Second reading,** by a new agent with the same brief that is not told of the first. Fix again.
11. **The notes,** as [Documentation Impact](#documentation-impact) lists them, and the final checks.

Commits: time and other programs (chapters 1 to 3); threads (4 to 6); a server and a client; the key-value server; the other pages with the index and the navigation; the notes. Fixes from the readings fold into the commit of their page.

---

## Files to Create / Modify / Delete

| Action | File |
| --- | --- |
| Create | `docs/book/dates-and-times.md`, `measuring-time.md`, `running-other-programs.md`, `threads.md`, `sharing-between-threads.md`, `waiting-for-another-thread.md`, `a-server-and-a-client.md`, `a-key-value-server.md` |
| Modify | `docs/book/a-log-analyser.md`, `docs/book.md`, `mkdocs.yml` |
| Modify | `.agents/ssot/docs-writing.md`, `.agents/ssot/README.md` |

---

## Expected Behaviour

The programs exist and pass. These are the server's cases, for a check by hand after any change to it; the last column says which are in `session_test.cove`:

| The client sends | The server does | In the test |
| --- | --- | --- |
| `SET ada Ada Lovelace`, `GET ada` | `OK`, `Ada Lovelace` | yes |
| `GET` or an empty line | `ERROR a command needs a name` | yes |
| `FETCH ada` | `ERROR no such command` | yes |
| `SET a 2` without a newline, then the end | nothing; the old value stays | yes |
| a line of 1,000 bytes, then `SET b 2` | `ERROR the line is too long`, `OK` | by hand |
| 500 commands, then drops the connection | prints `A client was lost: …`, serves the next client | by hand |

---

## Verification

- `make test ONLY='docs/book* site'` passes: each program builds with `-Werror -Wall -Wextra`, and each `console` block prints what the page shows.
- The `:console` checks of the eight new pages pass 20 times in a row while another build runs.[^stable]
- `python3 tools/docs/prose_check.py docs/book/<the eight new pages>` adds up to at most 3,690 words, and each page is within its cap.
- This prints nothing for the new pages but error messages and reports in `text` blocks:

    ```sh
    awk '/^ *```/{c=!c;next} c&&length>80{print FILENAME": "FNR": "$0}' docs/book/*.md
    ```
- `git diff --stat <base> -- src lib tests` prints nothing.
- By eye, with `make docs-serve`: the index, Sharing between threads and A key-value server.

A stack that changes nothing under `src/` needs no `make test-checked`.

---

## Documentation Impact

- **`.agents/ssot/docs-writing.md`:** under Plan choices, those of this plan: the eight chapters and their caps, with no page of their own for lines over a connection; a race shown before its mutex, with ThreadSanitizer as the tool; a server piped into its client, so that a transcript needs no fixed port and no waiting; the session with the running server as a `text` block, which `make test` doesn't check; four workers that each accept; values in memory only.
- **`.agents/ssot/README.md`:** the file's line says that Parts 1 to 5 are written.
- `README.md`, `CLAUDE.md`, `WRITING.md` and `tests/CLAUDE.md` name the book as a whole and stay as they are.

---

## Potential Challenges

- **If `visitor.cove` fails before it connects, `greeter.cove` waits forever,** and with it the `:console` check of that page. The page's build check then fails too, and says why. Use `timeout` while changing either program.
- **The Docker image has neither `nc` nor `curl`.** Only `text` blocks use `nc`. `diff` is there.
- **The reports of ThreadSanitizer begin with a line about `[stack]`** from the tool that finds line numbers. The page leaves it out, as it shortens the rest.

## Critical Files

- [plans/implemented/book-abstractions.md](plans/implemented/book-abstractions.md) and [plans/implemented/book-of-cove-pilot.md](plans/implemented/book-of-cove-pilot.md), with their Implementation Notes.
- [docs/book/errors.md](docs/book/errors.md), [docs/book/writing-files.md](docs/book/writing-files.md), [docs/book/finding-memory-mistakes.md](docs/book/finding-memory-mistakes.md), [docs/book/maps.md](docs/book/maps.md) and [docs/book/a-log-analyser.md](docs/book/a-log-analyser.md): the voice, and what Part 5 builds on.
- [WRITING.md](WRITING.md) and [docs/conventions.md](docs/conventions.md).
- [tests/run.sh](tests/run.sh): `check_doc` and `check_transcript`.
- [docs/std/time.md](docs/std/time.md), [docs/std/os.md](docs/std/os.md), [docs/std/thread.md](docs/std/thread.md), [docs/std/net.md](docs/std/net.md), [docs/std/io.md](docs/std/io.md): the facts.

## Non-Goals

- **Calling C, measuring speed, vectors, the faster analyser.** Part 6.
- **`atomic` with memory orders, `fork`, `exec`, signals, UDP, non-blocking sockets and `poll`.** The pages link to the library's guide.
- **Handling Ctrl-C in the server.** `std` has no function for it, and nothing is lost that wasn't lost anyway.
- **Saving the values.** An exercise.
- **A name without a type in a declaration,** as in `T a, e = f();`. It stays an error (user decision, 2026-12-29), so the programs give each error a name of its own or assign to variables that exist.

## Addendum: Awkward spots found

These were fixed before the book, on the user's word:

- `std-lines-output-format`: `io::LineReader`, `os::output`, and `DateTime::format` and `Address::format` returning a `Str`.
- `run-tsan-and-messages`: `cove run --cflag -fsanitize=thread` on a file, an error of Cove's own for `constexpr Str`, a hint at `&low` for `thread::spawn(low)`, and what to write for `T a, e = f();`.

These are left. No program of this plan needs them:

1. **After an error in the call of `T a, Error e = f(…);`,** a second one follows that isn't true: `a destructuring declaration needs a call to a function with a return type list (spec 6.3)`. Seen on 2026-12-29 before `run-tsan-and-messages` was finished, so look again.
2. **`std::fs` has no `exists`.** `await.cove` asks `fs::metadata`, and `is_not_found` says whether the file is missing.
3. **`time::sleep(250)` sleeps for 250 ns,** without a warning. Measuring time says so.

## Implementation Notes

- **The branch was rebased on `run-tsan-and-messages`,** and every message that the book quotes, in all parts, compared with what its compiler prints for the mistake. They match.
- **The server's workers share one task, and the main thread is one of them.** The plan's `serve` joined its threads, so an error of `thread::spawn` was returned only after threads that never end. Now a failed start is printed, and the server goes on with fewer workers. The array of tasks, the array of threads and the joins are gone. Tried with a limit on the number of threads.
- **`run_command` tests the whole form of a command in one place,** and answers every wrong one with the three right forms. The plan's program took `SET ada` and `GET ada bo`. Three reviews found a wrong or a missing reason, as a separate message for each mistake depended on the order of the tests. The table of expected behaviour above shows the old messages.
- **The greeter checks both of its writes,** where the plan dropped the result of the first.
- **`await.cove` tests `e.failed()`,** not `is_not_found()`. With the latter, a file that may not be looked at counted as there.
- **`DateTime::parse` itself refuses February 30,** where the plan has `Time::from` do so. The page says that both can fail.
- **The test over a connection reads its answers with an `io::LineReader`** and closes the server's side first. The first reader was stopped by `read_bytes`, `(Str){ answers, len }` and the second `shutdown`, none of which the book had shown. Each error is now tested before the value beside it is used.
- **The wrong address on the server's page is `4000`,** a port alone, since `localhost` would need an explanation.
- **Exercises:** Threads asks to move the border between the halves, as giving each thread every other number leaves one with nothing but even ones. `COUNT` names `fmt::append_uint`. The exercise with New Year names the fields it needs.
- **The sample chapter changed in four sentences:** which visitors are children, that `T1` is the helper, that a struct with a mutex is passed by pointer, and that an optimized build may hide the race.
- **Several pages say why something is safe,** since both readers asked: why no order is lost between the look and the sleep, that a `defer` runs after the value of the `return` is ready, that a copy of a stream is the same connection, and that `io::printf` and `accept` may be called by several threads.

## Notes

[^lines]: Before `io::LineReader` was in `std`, a page of its own showed how to write one, in 55 lines. The user's decision named nine chapters, with that page still among them.

[^pipe]: Three other ways were considered. A server in the background with a file for its address needs a loop that waits for the file, and something to stop the server. A fixed port can be taken by a parallel check or another program. A fixed `sleep` fails on a slow machine.

[^workers]: One thread per client needs a task that outlives the function that accepts the client, so memory from the heap for each task, which the book has not taught for a struct of its own. It also has no upper limit.

[^primes]: Measured on 2026-12-29 with debug builds, on a machine with other work running: `primes.cove` with the ranges 0 to 2,000,000 and 2,000,000 to 4,000,000. Three runs took 0.59, 0.60 and 0.61 s one after the other, and 0.38, 0.36 and 0.37 s with a thread.

[^stable]: Done for this plan on 2026-12-29, with the release build and `lib/` of `std-lines-output-format` at 8b15d2337: `check_transcript` on each of the eight pages, 20 times, all pages at the same time, with a load of about 8 on the machine. All 160 runs passed. The Docker image and Arm were not tried.
