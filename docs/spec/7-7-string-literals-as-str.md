# 7.7 String literals as Str

The compiler knows `std::string::Str` ([docs/std/string.md](../std/string.md)). A string literal converts to it where its value is converted to a `Str` as if by assignment. A struct named `Str` in any other module is an ordinary struct.

```cove
// labels.cove
import std::string { Str };

struct Label {
    Str text;
    int width;
}

static Str units[] = { "B", "KiB", "MiB" };

Str unit(int i) {
    return i >= 0 && i < 3 ? units[i] : "?";
}

size_t measure(Str s) {
    return s.len;
}

int main() {
    Label total = { "total", 8 };
    Str nul = "a\0b";

    return measure("four") == 4 && nul.len == 3 && total.text.len == 5 && unit(1).len == 3 && unit(1) == "KiB" ? 0 : 1;
}
```

- A literal converts in these places: the initializer of an object at any scope, including a brace list item, wherever its position or designators place it (5.5); an argument whose parameter in the callee's prototype is `Str`, in any call form of 3.4, but not an argument after `...`; the value of `return` in a function returning `Str`, and a value of `return a, b;` whose element type is `Str` (6.2); the right operand of `=`; an operand beside a `Str` of an operator of 8.8's table, whose impl takes two `Str` (8.8); an operand beside a value of a string type in a comparison, which compares as its `Str` view (8.8); and a branch of `?:` that is itself in one of these places. A `?:` with a literal beside a `Str` anywhere else is an error, as C23 6.5.16 allows no array beside a structure: `(flag ? s : "lit").len`; so is a `??` with one, `p?.name ?? "none"`. Parentheses around the literal make no difference. The type may be `Str` with any qualifiers, through any typedef.
- A literal converts when it is a `char` array (2.4): its pieces have no encoding prefix and its string macros expand to none, so `"%" PRId64` and `PRId64 "\n"` convert. The `u`, `U` and `L` forms, a literal with such a piece, and one with no Cove type (2.4) keep their C meaning.
- **Views.** A value of a string type other than `Str` (8.8), such as a `String` or a `std::text::utf8::Utf8`, converts to `Str` as an argument whose parameter the callee declares `Str`. This holds in any call form of 3.4 and for an `[[exact]]` parameter (7.13), and for an argument under a [`%s`](7-6-named-variadic-parameters.md#a-str-under-s), but for no other argument after `...`. The value becomes `x.as_str()`, a call of the `as_str` of its impl of `AsStr`. No inherent `as_str`, other trait's `as_str` or `as_str` promoted from a composed field (5.2) replaces it, and the impl must be in scope as a method's (3.5). A callee that keeps the `Str` keeps a view of the value's bytes, as with `x.as_str()` written out.
- **Key forms.** A value converts to its key form (8.8) as an argument whose parameter the callee declares with a type parameter that a `std::ops::Key` bound of the same list names as its form, `L` of `impl<K: … + ops::Key<L>, V, L: …> Map<K, V>`, when the parameter's type at the call is not the value's, qualifiers aside, and is the value's form. The value becomes `x.key()`, a call of the `key` of its impl of `Key`, or for a type parameter of its bound's, which must be in scope as a method's (3.5). With `Map<String, int> m` and `String name`, `m.get(name)` passes `name.key()`, its `Str` view; `m.get(view)` with a `Str view` passes it as it is, `m.get("ada")` converts the literal as above, and `m.get(5)` on a `Map<long, int>` keeps C's conversion, since `int`'s form is `int`.
- Any other parameter declared with a type parameter does not convert, whatever type argument makes it `Str`. With `String s`, `width(s)` and `m.get(s)` pass views, while `names.push(s)` for a `List<Str> names` is an error. An inferred call decides by the argument's own type (8.3). The declaration is the callee's: a trait impl's function has its trait's (3.4), so a parameter the trait declares `Self` does not convert. A call through a pointer reads the pointer's type, the type arguments of an instance put in: for a field `int (*f)(T)` of a `Box<Str> b`, `b.f(s)` passes a view.
- A pointer to a string type does not convert. Nor does a value anywhere but an argument: `Str v = s;`, `v = s;` and `return s;` are the conversion error of 7.1. Where `x.as_str()` calls the impl's function, a note says that it gives the view, naming the impl's module where the file does not import it (3.5).
- The `Str`'s `data` points to the literal's array, which has static storage duration (C23 6.4.5), so it stays valid after the function returns. Its `len` counts every byte of the array but the terminating null character: `"a\0b"` has length 3, and `""` has length 0, with `data` pointing at the null character.
- A literal item for a `Str` member or element fills it whole; a `Str` is no aggregate that needs braces of its own (5.5). A brace list for a `Str` object itself keeps its C meaning, since its first member is `const char *`.

    | Cove | Meaning |
    | --- | --- |
    | `static const Str words[] = { "if", "else" };` | two elements, lengths 2 and 4 |
    | `Entry e = { "one", 1 };`, `Entry` being `struct Entry { Str key; int value; }` | `key` is `"one"` with length 3, `value` is 1 |
    | `Str s = { "abc", 2 };` | C's meaning: `data` is `"abc"`, `len` is 2 |
    | `Str s = { "abc" };` | C's meaning: `data` is `"abc"`, `len` is 0 |

- Everywhere else a literal is C's `char` array: `printf("hi")`, `const char *p = "hi";`. A literal never converts to a `std::text::utf8::Utf8` (section 9). A value that is not a literal converts to a `Str` only as a view (above); a `char *` never does: it is the conversion error of 7.1, with a note that a C string becomes a `Str` with its method `to_str()`, which also names `std::string` where the file does not import it (3.5). Nor does a `Str` or a `String` convert to a `const char *`: the error's note says that a `String` gives one with `data()`, and that a `Str`, which may lack the closing zero byte, is copied into a `String` first.

When the literal itself, not in parentheses, is the whole initializer of an object or of a brace list item, outside a macro's argument (7.4), it lowers to a brace list of `Str`'s two fields; everywhere else, to a compound literal of `Str`'s struct type holding that list. In module `m`:

| Cove | Generated C |
| --- | --- |
| `Str s = "hi";` | `struct std__string__Str s = { "hi", sizeof("hi") - 1 };` |
| `static const Str w[] = { "if" };` | `static const struct std__string__Str w[] = {{ "if", sizeof("if") - 1 }};` |
| `n = m::width("abc");` | `n = m__width((struct std__string__Str){ "abc", sizeof("abc") - 1 });` |
| `n = m::width(s);` with `String s` | `n = m__width(std__string__String__std__string__AsStr__as_str__inline__(&s));` |
| `n = got == "hi";` | `n = std__string__Str__std__ops__Eq__equals__inline__(&got, &(struct std__string__Str){ "hi", sizeof("hi") - 1 });` |
| `n = s == "hi";` with `String s` | `n = std__string__Str__std__ops__Eq__equals__inline__((struct std__string__Str[1]){ std__string__String__std__string__AsStr__as_str__inline__(&s) }, &(struct std__string__Str){ "hi", sizeof("hi") - 1 });` |
| `static const Entry e = { "one", 1 };` | `static const struct m__Entry e = {{ "one", sizeof("one") - 1 }, 1};` |

Why the lowering is C23-equivalent: the array converts to a pointer to its first element, which initializes `data` (C23 6.3.2.1, 6.7.11). `sizeof` of a string literal is the size of its array, the terminating null character included, and its operand is not evaluated (C23 6.4.5, 6.5.4.4), so the length is an integer constant expression and no second string exists. A brace list of an address constant and an integer constant expression is a valid initializer for an object of static storage duration (C23 6.6, 6.7.11); a compound literal is not, which is why a whole initializer gets the braces alone. The brace list stands where the literal stood, for the `Str` the literal initializes, since every enclosing aggregate has its own braces (5.5). A compound literal is an lvalue (C23 6.5.3.6), so its address is the `const struct std__string__Str *` an operator's impl function takes.
