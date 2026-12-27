# Null pointers

A search doesn't always find something. A function that returns a pointer can say so with a pointer that leads nowhere. This program looks up phone numbers:

```cove
// contacts.cove
import std::io;
import std::slice { Slice };
import std::string { Str };
import std::types { size_t };

struct Contact {
    Str name;
    int phone;
}

const Contact *find(Slice<const Contact> contacts, Str name) {
    for (size_t i = 0; i < contacts.len; i++) {
        if (contacts[i].name == name) {
            return &contacts[i];
        }
    }

    return nullptr;
}

int main() {
    Contact contacts[] = {
        { .name = "Ada", .phone = 5512 },
        { .name = "Grace", .phone = 5540 },
    };

    const Contact *grace = find(contacts, "Grace");

    if (grace != nullptr) {
        io::printf("Grace: %d\n", grace.phone);
    }

    int phone = find(contacts, "Linus")?.phone ?? 0;
    io::printf("Linus: %d\n", phone);

    return 0;
}
```

```console
$ cove run contacts.cove
Grace: 5540
Linus: 0
```

The result of `find` is a `const Contact *`, a pointer to a contact. The `const` says that you can read the contact through it, but not change it.

`contacts` is an array of structs, so there are braces inside the braces, one pair for each contact. `contacts[i].name` is the name of the contact at position `i`.

## Found: a pointer

`&contacts[i]` is the address of the contact at position `i`, in the array of the caller. No contact is copied.

Does that contact live as long as the pointer? Yes: the slice is a view of the array in `main`, and `main` is still running.

## Not found: null

If the loop ends without a match, `find` returns `nullptr`. That is a **null pointer**, a pointer to nothing. It is the usual way to say "not found".

So test the pointer before you follow it, as `if (grace != nullptr)` does. Without that test, a search for `Linus` ends like this:

```text
Segmentation fault
```

The program tried to read where there is nothing, and the system stopped it. Your terminal may add words around these. Cove doesn't warn about a missing test, and the message names no line. [Finding memory mistakes](finding-memory-mistakes.md) shows how to get the line.

Don't count on the crash, as it is what the debug build does. The release build may end without a message, or go on with wrong values.

## A shorter test

`?.` is a `.` that tests the pointer first, and `??` gives a value to use when it was null:

```cove
int phone = find(contacts, "Linus")?.phone ?? 0;
```

If `find` returns a contact, `phone` is its number. If it returns null, nothing is followed, and `phone` is 0. The two belong together here: without `?? 0`, there would be no number for the second case, and Cove reports an error.

Use `if` when the two cases do different things. Use `?.` with `??` when another value will do instead.

## What happens underneath

A null pointer holds the address 0. No variable ever lives there, so it can't be mistaken for a real address.

## Exercises

1. Print "Linus is not in the list" instead of a 0.
2. Write `find_by_phone`, which takes a number and returns a pointer to the contact, or null.

[Null-safe access](../spec/4-member-access-and-auto-deref.md#44-null-safe-access) has the exact rules for `?.` and `??`.

Next: [Memory](memory.md)
