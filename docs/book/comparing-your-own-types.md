# Comparing your own types

`==` and `<` work on numbers and texts. They can work on your own types too, once you say what they mean. This program sorts the versions of a program, and compares each with the one you have:

```cove
// versions.cove
import std::io;
import std::ops;
import std::sort;
import std::types { size_t };

// The version of a program, such as 2.10.
struct Version {
    int major;
    int minor;
}

impl ops::Eq for Version {
    bool equals(const Version *other) const {
        return self.major == other.major && self.minor == other.minor;
    }
}

impl ops::Ord for Version {
    int compare(const Version *other) const {
        if (self.major != other.major) {
            return ops::compare(self.major, other.major);
        }

        return ops::compare(self.minor, other.minor);
    }
}

int main() {
    Version versions[] = {
        { .major = 2, .minor = 10 },
        { .major = 1, .minor = 4 },
        { .major = 2, .minor = 9 },
    };
    Version installed = { .major = 2, .minor = 9 };

    sort::sort(versions);

    for (size_t i = 0; i < 3; i++) {
        Version version = versions[i];
        io::printf("%d.%d ", version.major, version.minor);

        if (version == installed) {
            io::write_line("is the one you have");
        } else if (version < installed) {
            io::write_line("is older");
        } else {
            io::write_line("is newer");
        }
    }

    return 0;
}
```

```console
$ cove run versions.cove
1.4 is older
2.9 is the one you have
2.10 is newer
```

As a number, 2.10 is less than 2.9. As a version, it is newer. Cove can't know which you mean, so it leaves the question to you.

## A promise

A **trait** is a list of functions that a type promises to have. `std::ops` has a trait `Eq`, which asks for the function `equals`, and a trait `Ord`, short for "order", which asks for `compare`.

`impl ops::Eq for Version { … }` keeps the first promise. It is an `impl` as in [Methods](methods.md), with the name of the trait in front.

## Equal or not

`equals` gives you `==` and `!=`. When you write `version == installed`, Cove calls `equals`. `self` is the value on the left, and `other` is a pointer to the one on the right.

Without `impl ops::Eq`, `==` is an error:

```text
versions.cove:37:21: error: '==' on 'struct Version' needs an impl of 'Eq' from std::ops that applies to it (spec 8.8)
   37 |         if (version == installed) {
      |                     ^
```

## Which comes first

`compare` gives you `<`, `<=`, `>` and `>=`. Your `compare` calls `ops::compare`, which is another function, one of `std`. Both answer with a number:

| Result | Meaning |
| --- | --- |
| below 0 | the first value, or `self`, comes first |
| 0 | neither comes first |
| above 0 | the second value, or `other`, comes first |

`ops::compare(a, b)` works for two values that have an order already, such as two `int`s.

Take 2.9 and 2.10. Both have the major number 2, so the first `if` is passed by. The minor numbers decide: 9 is less than 10, so the result is below 0, and 2.9 comes first.

A type can have one of the two traits without the other. If it has both, Cove doesn't check that they agree. `equals` should be true exactly when `compare` gives 0.

## What the promise is good for

`sort::sort` was written long before your `Version`, and knows nothing of major and minor numbers. It sorts versions all the same, because all it needs is `compare`. That is the point of a trait: other code can build on the promise without knowing the type.

## Exercises

1. Add a third number, `patch`, so that 2.9.1 is newer than 2.9.0.
2. Give the `Walk` of [Structs](structs.md) an order by speed, and sort some walks. `self` is a pointer, so the walk itself is `*self`.

[std::ops](../std/ops.md) also has traits for `+`, `-`, `*` and `/`. [Impl blocks and traits](../spec/3-impl-blocks-and-traits.md) has the exact rules.

Next: [Generic functions](generic-functions.md)
