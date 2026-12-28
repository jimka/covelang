# A to-do list

This chapter puts Part 2 together in one program, a to-do list that you use by typing commands. A session can go like this:

```text
add Buy milk
add Call Ada
done 1
list
1 [x] Buy milk
2 [ ] Call Ada
clean
list
1 [ ] Call Ada
quit
```

You type the commands, and `list` answers with the numbered lines. The `x` marks a task that is done, and `clean` removes those tasks.

Make a project for it:

```console
$ cove init todo
created project 'todo'
$ cd todo
```

Then replace `source/main.cove` with this:

```cove
// main.cove
import std::error { Error };
import std::fmt;
import std::io;
import std::list { List };
import std::string { Str, String };
import std::text::ascii;
import std::types { int64_t, size_t };

// One thing to do. It owns its text.
struct Task {
    String text;
    bool done;
}

// Every task, in the order they were added. It owns them all.
struct TodoList {
    List<Task> tasks;
}

impl TodoList {
    // Adds a task with its own copy of the text.
    Error add(Str text) {
        String copy, Error e = String::from(text);

        if (e.failed()) {
            return e;
        }

        e = self.tasks.push((Task){ .text = copy });

        if (e.failed()) {
            copy.free();
        }

        return e;
    }

    // Finds a task by its number, from 1. Returns null when there is none.
    Task *find(int64_t number) {
        if (number < 1 || number > (int64_t)self.tasks.len()) {
            return nullptr;
        }

        return &self.tasks[number - 1];
    }

    // Removes the tasks that are done, and frees their texts.
    void remove_done() {
        size_t i = 0;

        while (i < self.tasks.len()) {
            if (self.tasks[i].done) {
                Task removed = self.tasks.remove(i);
                removed.text.free();
            } else {
                i++;
            }
        }
    }

    void print() const {
        for (size_t i = 0; i < self.tasks.len(); i++) {
            char mark = self.tasks[i].done ? 'x' : ' ';
            io::printf("%zu [%c] %s\n", i + 1, mark, self.tasks[i].text.data());
        }
    }

    // Frees the text of every task, and then the list.
    void free() {
        for (size_t i = 0; i < self.tasks.len(); i++) {
            self.tasks[i].text.free();
        }

        self.tasks.free();
    }
}

// Marks the task whose number the user typed.
void mark_done(TodoList *todo, Str typed) {
    int64_t number, Error e = fmt::parse_int(typed);
    Task *task = e.failed() ? nullptr : todo.find(number);

    if (task == nullptr) {
        io::write_line("There is no such task.");

        return;
    }

    task.done = true;
}

int main() {
    TodoList todo = {};
    defer todo.free();
    char buffer[200];

    while (true) {
        Str line, Error read_error = stdin.read_line(buffer);

        if (read_error.failed() || line.len == 0) {
            return 0;
        }

        Str command, Str rest, _ = ascii::trim(line).cut(" ");

        if (command == "add" && rest.len > 0) {
            Error e = todo.add(rest);

            if (e.failed()) {
                stderr.printf("Cannot add: %s\n", error::message(e));

                return 1;
            }
        } else if (command == "done") {
            mark_done(&todo, rest);
        } else if (command == "clean") {
            todo.remove_done();
        } else if (command == "list") {
            todo.print();
        } else if (command == "quit") {
            return 0;
        } else {
            io::write_line("Use: add <text>, done <number>, clean, list, quit");
        }
    }
}
```

Try it with a few commands at once:

```console
$ printf 'add Buy milk\nadd Call Ada\ndone 1\nlist\n' | cove run
1 [x] Buy milk
2 [ ] Call Ada
$ printf 'add Buy milk\nadd Call Ada\ndone 1\nclean\nlist\n' | cove run
1 [ ] Call Ada
$ printf 'done 7\nadd\n' | cove run
There is no such task.
Use: add <text>, done <number>, clean, list, quit
```

## Who owns what

Before you write a program like this, decide who owns the memory. Here, `todo` owns the list, the list holds the tasks, and each `Task` owns its text:

```text
todo  --->  tasks:  [ text, done ]  [ text, done ]
                       |               |
                       v               v
                    "Buy milk"      "Call Ada"
```

The rest of the program keeps to this picture.

## Reading a command

`ascii::trim(line).cut(" ")` splits the line at its first space. It has three results: the part before the space, the part after it, and whether there was a space. The program doesn't need the third, and `_` drops it.

For `add Buy milk`, `command` is `add` and `rest` is `Buy milk`. For `list`, `rest` is empty.

## Adding a task

`rest` is a view of `buffer`, and the next line overwrites that. So `add` makes a copy with `String::from`.

`push` puts the `Task` in the list, and the list has the text from then on. So `add` must not free `copy` when `push` worked, and must free it when `push` failed. A `defer` would free it in both cases, so there is none.

`e = self.tasks.push(…)` gives the variable `e` a new value, as the first error has been dealt with.

## Finding a task

People count from 1, and a list from 0. So `find` takes one from the number. `&self.tasks[number - 1]` is the address of the task in the list. `find` changes nothing itself, but others can change the task through that pointer, so it has no `const`.

`number` can be negative, and `len()` can't. The cast in `(int64_t)self.tasks.len()` makes both the same type before they are compared.

If there is no such task, `find` returns null. `mark_done` tests for that, and then changes the task itself through the pointer. It uses the pointer at once and doesn't keep it, since the list may move its tasks when it grows.

`mark_done` also has to handle a text that is no number, as in `done soon`. `a ? b : c` picks one of two values: `b` if `a` is true, and `c` if not. Here it picks null if reading the number failed, and calls `find` if not. Then one test covers both cases. A `void` function has no result, so its `return;` only ends it.

## Printing the list

`print` uses `? :` to pick the mark, an `x` or a space. `%c` prints one `char`. The method only reads, so it has a `const`.

## Removing tasks

`remove(i)` takes a task out, and the next one moves to position `i`. So `i` goes up only when nothing was removed. Otherwise the loop would skip a task.

`remove` returns the task. It has left the list, but its text is still on the heap, so `remove_done` frees it.

## Freeing everything

A list frees only its own memory. So `free` goes through the tasks and frees each text, and then frees the list. The other way round, there would be no tasks left to ask for their texts.

`free` is an ordinary method, with a name that fits the others. `defer todo.free();` in `main` calls it on every way out.

## What happens underneath

The tasks live in memory, so they are gone when the program ends. [Reading line by line](reading-line-by-line.md) has an exercise that saves them in a file.

`buffer` has room for 200 bytes. A longer line arrives in pieces, and the program takes the second piece for a new command.

## Exercises

1. Add a command `undo <number>`, which marks a task as not done.
2. After `list`, print how many tasks are left to do.
3. Remove `self.tasks[i].text.free();`, and find the leak with the longer command from [Finding memory mistakes](finding-memory-mistakes.md), without a file name. Add three tasks with texts of more than 22 letters, as the tool can miss one, and type `quit`.

[std::list](../std/list.md) and [std::string](../std/string.md) have the details of lists and texts.

That is the end of Part 2. Part 3 is about programs in several files, which read and write files of their own.

Next: [Modules](modules.md)
