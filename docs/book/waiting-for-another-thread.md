# Waiting for another thread

In a restaurant, a waiter brings orders to the kitchen, and a cook takes them. When there is no order, the cook waits. It would be a waste to ask "anything new?" all the time. In this program, `main` is the waiter and a thread is the cook:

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
    thread::Mutex lock;    // guards waiting and closed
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

`Orders` is what the two share. It has a `Deque` as a queue, and a mutex that guards it, as in [Sharing between threads](sharing-between-threads.md).

## Sleeping until something changes

A `thread::Condition` is a place where threads sleep until another thread wakes them. `self.changed.wait(&self.lock)` does three things:

1. It gives the lock back. Otherwise, `add` could never get it, and no order would ever come.
2. It sleeps.
3. When it is woken, it takes the lock again.

So after `wait`, `take` holds the lock as before. It keeps it until `pop_front` has taken the order, as a `defer` runs after the value of the `return` is ready.

`self.changed.signal()` wakes one thread that sleeps there. If nobody does, nothing happens. An order isn't lost then, because `take` looks at the queue before it sleeps. It holds the lock until then, so no order can come in between. `broadcast()` wakes all of them.

## Look again

The condition doesn't say what has changed. That is in the fields, here `waiting` and `closed`. So change the fields first, while you hold the lock, and then signal.

The one who wakes up has to look at the fields again. Another cook may have been quicker and taken the order. The system may also end a `wait` without any signal. That is why `take` has a `while` and not an `if`. Always write it that way.

## Knowing when to stop

When there are no more orders, the cook has to go home. `close` sets `closed`, and `take` stops waiting. The orders that are left are still cooked. After the last one, the queue is empty, and `pop_front` says so with a `false`.

If you forget to call `close`, the cook sleeps forever. `main` then waits forever at `join`. Cove gives no error: the program stands still, and you have to end it with Ctrl-C.

## Exercises

1. Start a second cook. `close` must then wake both. Do the lines still come in the same order? Several threads may call `io::printf`, and each line stays whole.
2. A kitchen has room for only three orders. Let `add` wait while there are three. Use a second condition, which `take` signals.

[Condition variables](../std/thread.md#condition-variables) has the details. It also shows `wait_for`, which waits only for a certain time.

Next: [A server and a client](a-server-and-a-client.md)
