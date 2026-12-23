# String literals as Str

A string literal becomes a `std::string::Str`, a pointer and a length, where the compiler sees that a `Str` is wanted. Rules: [spec 7.7](../spec/7-7-string-literals-as-str.md).

```cove
// lengths.cove
import std::io;
import std::string { Str };

static const Str words[] = { "if", "else" };

size_t width(Str s) {
    return s.len;
}

int main() {
    io::printf("%zu %zu\n", words[1].len, width("a\0b"));

    return 0;
}
```
```c
// generated C, abridged
static const struct std__string__Str lengths__words[] = {{ "if", sizeof("if") - 1 }, { "else", sizeof("else") - 1 }};
size_t lengths__width(struct std__string__Str s) {
    return s.len;
}
int main(void) {
    std__io__printf("%zu %zu\n", lengths__words[1].len, lengths__width((struct std__string__Str){ "a\0b", sizeof("a\0b") - 1 }));
    return 0;
}
```

**Why.** `string::view("x")` has three faults. It runs `strlen`, which only an optimizing compiler folds. It stops at an embedded `\0`. And it is noise at every call. The checker already knows the target type of an initializer, argument, return or assignment, and of an operand beside a `Str` in `==` or `<`, whose impl takes two `Str`. So it can make the literal a `Str` there, with the length that C itself counts. A literal is never a `char *` value in disguise, so the conversion cannot hide a `strlen`.

**Cost.** None at run time: the length is a constant. Cove writes each converted literal twice in the generated C, the second time under `sizeof`. That creates no second string.

**Not chosen.**

- A prefix, `s"…"`: noise at every use, for a target type the compiler already knows.
- Exported macros: macros never cross modules, and making them do so would bypass the module system.
- Converting any `char *`: a hidden `strlen` per conversion. Passing one where a `Str` is expected is an error. Its note names `to_str()`, the conversion written out.
- Any struct shaped like `Str`, or a user's own `Str`: the compiler knows only std's `Str`, as Rust's compiler knows `str`.
- Converting to `Utf8`: it would skip validation.
- An error for `s == "lit"` naming `s.equals("lit")`: the target is known, as for an argument, and both forms compile to the same length test and `memcmp`.
