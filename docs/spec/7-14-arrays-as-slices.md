# 7.14 Arrays as slices

The compiler knows `std::slice::Slice` ([docs/std/slice.md](../std/slice.md)). An array, or a `Slice<T>`, converts to a slice where its value is converted to a slice as if by assignment, in the places 7.7 lists for a literal and `Str`, and a `Slice<T>` also as a destructured value (6.3). A container, such as a `List`, becomes its slice only as an argument (**Containers as arguments**, below). A struct named `Slice` in any other module is an ordinary struct.

```cove
// slices.cove
import std::io;
import std::slice { Slice };

static const int primes[] = { 2, 3, 5, 7 };

long total(Slice<const int> s) {
    long sum = 0;

    for (size_t i = 0; i < s.len; i++) {
        sum += s[i];
    }

    return sum;
}

void double_all(Slice<int> s) {
    for (size_t i = 0; i < s.len; i++) {
        s[i] *= 2;
    }
}

int main() {
    int counts[] = { 1, 2, 3 };
    Slice<int> all = counts;

    double_all(counts);
    io::printf("%ld %ld\n", total(primes), total(all));
    io::printf("%ld\n", total(counts[1:]));

    return 0;
}
```

It prints `17 12`, then `10`: after `double_all`, `counts` holds 2, 4 and 6, and `counts[1:]` is its last two elements.

- An array converts when it is an lvalue of known length: a variable at any scope, a member, an element of an array of arrays such as `grid[1]`, or a compound literal. The slice views the array, and its length is the array's element count. The slice's element type must be the array's, or that type with qualifiers added, as C converts `T *` to a pointer to `T` with any qualifiers added and to no other (C23 6.5.17.2); `atomic` is no qualifier that can be added or dropped, as an atomic type is no qualified version of its type and may differ in size and alignment (C23 6.2.5), so `Slice<atomic T>` and `Slice<T>` convert to neither: `const int ca[4]` converts to a `Slice<const int>` or a `Slice<const volatile int>`, never to a `Slice<int>`, and `long l[4]` to no `Slice<int>`.
- A `Slice<T>` converts to a slice of `T` with qualifiers added, such as a `Slice<const T>` or a `Slice<volatile T>`, with the same `data` and `len`; never to one that drops a qualifier, so a `Slice<const T>` never converts to a `Slice<T>`.
- Nothing else converts, and each refusal is the conversion error of 7.1 with a note that says why: a string literal, which converts to `Str` only (7.7); an array that is not an lvalue, such as `make().items`, which ends with its full expression; an array of no length, `extern int u[];`, which another module's array also is where Cove cannot tell the length that C gives it, as that module's header has none; a pointer, a parameter declared as an array among them, which C makes a pointer, with a note showing the slice written with its length, `(Slice<const int>){ p, n }`; and an array or slice of another element type. A container that is no argument, or whose slice does not fit, does not convert either (**Containers as arguments**). Cove cannot tell a length that depends on where C reads the initializer, as that of `char where[] = "in " __FILE__;` or `int at[] = { [__LINE__] = 1 };`, nor that of a list with a designator and a macro that reads such a place, nor that of an initializer that is a macro alone, as `int pair[] = PAIR;`, nor one that depends on the alignment of an `alignas` object; in the array's own module the slice has C's length, but in an exported `inline` function, or in another module's copy of a generic function, it is the C compiler's error. The `sizeof` of an array of no length is the C compiler's error.
- `return a;` of a slice converted from an array of automatic storage duration, a parameter, a block-scope variable neither `static`, `extern` nor `thread_local`, a compound literal in a function, or a member or element of one, `*&a` of one among them, is an error, `the slice would outlive the array it views, which ends when the function returns`, also as a value of `return a, b;` (6.2) and in either branch of a returned `?:`.
- A `?:` with a slice in one branch waits for its target, as a literal beside a `Str` does (7.7). Where its value is converted to a slice, each branch converts to that slice or gets its own error and note, at the branch and with the type it was written with: `take(c ? a : ca)`, with `int a[4]`, `const int ca[4]` and `void take(Slice<int>)`, is an error at `ca`. The same holds for every `?:` with a slice target, a brace list item's included, and so for two arrays or an array beside a pointer, which elsewhere keep C's meaning, a pointer. Where it gets no slice target, a slice beside an array or a slice gives the `?:` one slice type, as C23 6.5.16 gives two pointer branches one type: a slice of the first slice's element, with the other branch's qualifiers but `atomic` added when its element has the same type, so `c ? ca : s`, with `Slice<int> s`, is a `Slice<const int>`, and each branch converts to it or gets its error and note, as `xs` does in `c ? at : xs`, with `Slice<atomic int> at` and `int xs[2]`; beside anything else, the error is C23 6.5.16's, of the `?:`. A target of another type than `void` ends the wait: the `?:` with one slice type gets the one error of converting that slice, as `Str x = c ? s : "lit";` does, at the `?:`, and one without gets C23 6.5.16's.

**Indexing.** `s[i]`, where `s` has the type `Slice<T>` with any qualifiers, is `*s.at(i)`: an lvalue of type `T`, so `s[i] = x`, `s[i]++` and `&s[i]` work as they do on an array, and `sizeof s[i]` evaluates nothing. The index must have an integer type, and a constant index must not be negative: `s[1.5]` and `s[-1]` are errors at compile time, where C would convert either silently to the `size_t` that `at` takes. std::slice's impls must be in scope, as for any method call (3.5); where they are not, the error names what was written, `'[]' on 'struct Slice<int>' needs 'import std::slice;'`. `[]` does not auto-deref (4.1), so `ps[i]`, with `ps` a `Slice<int> *`, keeps C's meaning, element `i` of an array of slices, and `i[s]` is an error, not a slice's element (7.1). The index is checked in every build, whatever the profile's `asserts` says ([docs/build.md](../build.md)): an index at or past `len` prints `<file>:<line>: index <i> is past the end of a slice of length <n>` to `stderr`, naming the Cove line of `s[i]` or `s.at(i)`, and aborts as `abort()` does, without flushing `stdout`. `s.data[i]` is not checked.

**Sub-slices.** `x[a:b]`, where `x` is an array of known length that is an lvalue or a value whose type is `Slice<T>` with any qualifiers, is `x.slice(a, b)` on `x` converted to a slice of its element type first: the elements from `a` up to `b`, the end excluded. `x[a:]` is `x.slice_from(a)`, and a missing start is 0: `x[:b]` is `x[0:b]` and `x[:]` is `x[0:]`. `x` is evaluated once. A sub-slice is a new slice, not an lvalue, so `x[a:b] = s`, `&x[a:b]` and a write to its `len` or `data` are errors: `'=' needs an lvalue, but '[a:b]' makes a new slice` for the constant form below, and for a call that `=` cannot write to a value (7.1). An array that does not convert gets the error and note of a conversion above, and an array whose element type cannot be a type argument (8.3), such as `int grid[2][3]` or an array of a struct declared at block scope, has no sub-slice: `'[a:b]' would make a slice of 'int[3]', which cannot be a type argument`. Each bound must have an integer type, and a constant bound must not be negative, as an index (`a bound cannot be negative`). std::slice's impls must be in scope (3.5), for every form; where they are not, the error names what was written, `'[a:b]' needs 'import std::slice;'`. A container that gives a slice has `[a:b]` too (**Containers**, below). `[a:b]` does not auto-deref, and pointers and `String` have none (the error is `'[a:b]' takes an array, a slice, a 'Str' or a container, such as a 'List', with an impl of std::slice's 'AsSlice' or, if it is not const, 'AsSliceMut', but this has type 'int *'`). Only a pointer type that itself has such an impl has it. A type parameter has none, whatever its bounds: with the bound `T: AsSlice<int>`, `x.as_slice()[a:b]` works. It is not a member designator (2.4).

- The bounds are checked in every build, as an index is: `a > b` or `b > len` prints `<file>:<line>: range <a>:<b> is not within a slice of length <n>` to `stderr`, naming the Cove line of `x[a:b]` or of the call of `slice` or `slice_from`, and aborts.
- On an array of known length, bounds that are integer constant expressions Cove knows (7.13), a missing end counting as the length, must satisfy `a <= b <= length`, or the error is `'[2:9]' is not within the 4 elements of 'int[4]'`. Such a sub-slice is the slice `{ x + a, b - a }`, with no call and no check when the program runs; of an array with static storage duration it is a constant expression (C23 6.6), so a static initializer may hold it.
- `return` of a sub-slice of an array of automatic storage duration is the error above, at the `[` for constant bounds and at the array otherwise. A pointer into such an array that a std::slice method gives, as `return buf[0:2].at(0);` does, is the same error, named for the pointer: `the pointer would outlive the array it points into, which ends when the function returns`.

**`Str`.** `s[i]`, `s[a:b]`, `at`, `slice` and `slice_from` of std::string's `Str` ([docs/std/string.md](../std/string.md)) follow the rules of Indexing and Sub-slices.

- `s[i]` is `*s.at(i)`, an lvalue of type `const char`, so a write to it is an error, `'=' cannot write to an object of type 'const char'` (7.1), and `&s[i]` is a `const char *`.
- `s[a:b]` is `s.slice(a, b)` and `s[a:]` is `s.slice_from(a)`, each a new `Str`. The bounds are checked when the program runs, constant ones too. A negative constant is still the error above.
- The impls that must be in scope are std::string's: `'[]' on 'struct Str' needs 'import std::string;'`.
- The messages name the type: `<file>:<line>: index <i> is past the end of a Str of length <n>` and `<file>:<line>: range <a>:<b> is not within a Str of length <n>`.
- `s` must have the type `Str`, with any qualifiers. A string literal is an array, so `"abc"[0]` keeps C's meaning, and a `?:` with a literal beside a `Str` has no type here, which is 7.7's error. A struct that composes a `Str` (5.2) has `at`, `slice` and `slice_from` by promotion, and no `[]`.

**Containers.** Four containers of std have `[i]`. `c[i]`, `at` and `at_mut` of std::list's `List<T>`, `SmallList<T, C>` and `SegmentedList<T>` ([docs/std/list.md](../std/list.md)) and of std::deque's `Deque<T>` ([docs/std/deque.md](../std/deque.md)) follow the rules of Indexing. `c[a:b]` follows those of Sub-slices on every type with an impl of std::slice's `AsSlice` or `AsSliceMut` (**Containers as arguments**, below): std's `List`, `SmallList`, `Heap` and `std::mem::arena`'s `Builder`, and types of the user's own. A container owns its elements, so its own `const` decides whether they can be written, as an array's does.

- On a container that is not `const`, `c[i]` is `*c.at_mut(i)`, an lvalue of type `T`. On a `const` one it is `*c.at(i)`, an lvalue of type `const T`, so a write to it is an error, `'=' cannot write to an object of type 'const int'` (7.1). A container that is a member of a `const` object is `const` (4.1), as `self.items` is in a const method.
- `c[a:b]` is `c.as_slice_mut()[a:b]`, a `Slice<T>`, or on a `const` container `c.as_slice()[a:b]`, a `Slice<const T>`. A type without `AsSliceMut`, such as a `Heap`, always gives the second. A type with `AsSliceMut` alone has no `[a:b]` on a `const` value. The functions called are those of the container's impls, also where an inherent method of that name hides them. The bounds are checked when the program runs, constant ones too. A negative constant is still the error above.
- A `SegmentedList` and a `Deque` have no `[a:b]`, since their elements need not lie side by side. The error is the one of Sub-slices, which ends `but this has type 'struct Deque<int>'`.
- The impls that must be in scope for `c[i]` are those of the container's module: `'[]' on 'struct List<int>' needs 'import std::list;'`, and `import std::deque;` for a `Deque`. `c[a:b]` needs the module of the impl it calls and `std::slice`, whose `slice` it calls next. The error names the first that is missing: `'[a:b]' needs 'import rows;'`. `std::list`, `std::heap` and `std::mem::arena` pass `Slice` on, so importing one of them is enough for its container.
- An index at or past the length prints `<file>:<line>: index <i> is past the end of a List of length <n>`, with `a SmallList`, `a SegmentedList` or `a Deque` for the others. Wrong bounds print the message of a slice.
- `insert`, `remove` and `swap_remove` of a `List` and a `SmallList` check their index in every build too, with the same message. `insert` takes an index up to the length, which appends.
- `[]` does not auto-deref (4.1). With `List<int> *p`, `p[i]` keeps C's meaning, and `(*p)[i]` is the list's element. Most errors that `p[i]` causes, such as a conversion of the whole list, a missing member or an operator, have a note that shows `(*p)[i]`. `p[i].len()` is right C, the length of the list at position `i` counted from `p`, and gets no message.
- A value that is not an lvalue, such as the result of a call, is copied to a temporary first, as for any method (3.4). The copy shares the container's block; a `SmallList`'s copy holds the elements that are inside the struct.
- std's other containers have no `[]`: a `Pool`'s handle and a `Map`'s key are no positions, and a `String` is indexed through its `Str`, `s.as_str()[i]`. A struct that composes a container (5.2) has its methods by promotion, and neither `[i]` nor `[a:b]`: an impl does not transfer by composition (5.3), so its part is `bag.items[a:b]`.

**Containers as arguments.** An argument that is a container becomes its slice where the parameter is declared as a slice: `total(list)` is `total(list.as_slice())`. A container is a value of a type with an impl of one of two traits of std::slice, which the compiler knows by module and name:

- `AsSlice<T>`, whose `as_slice()` gives a `Slice<const T>`, to read;
- `AsSliceMut<T>`, whose `as_slice_mut()` gives a `Slice<T>`, to read and change.

std's `List`, `SmallList` and `Builder` (`std::mem::arena`) implement both, and a `Heap` only `AsSlice`, as a write could break its order. A type of the user's joins them with an impl. A `SegmentedList` and a `Deque` have neither, since their elements need not lie side by side, and neither has a `String`, a text.

The argument converts when all of these hold:

- The callee declares the parameter `Slice<…>`. A parameter declared `T` takes the container itself, also where `T` is a slice, so with `List<Slice<int>> parts`, `parts.push(list)` is an error.
- The parameter is not `[[exact]]` (7.13).
- The slice's element type is the parameter's, or the parameter's adds qualifiers to it, as for a slice above. A parameter whose elements are not `const` asks for `as_slice_mut()`, which a `const` container and a type without `AsSliceMut` do not have. One whose elements are `const` asks for `as_slice()`, or for `as_slice_mut()` where the type has no `AsSlice` and the container is not `const`.
- The argument is an lvalue, if the parameter's elements are not `const`. A change to a temporary copy could be lost.

| Call, with `int sum(Slice<const int>)` and `void raise(Slice<int>)` | Meaning |
| --- | --- |
| `sum(list)` | `sum(list.as_slice())` |
| `raise(list)` | `raise(list.as_slice_mut())` |
| `sum(make())`, a `List<int>` returned by value | converts: the copy lives until the call has returned |
| `raise(make())` | an error; `raise(make()[:])` compiles |
| `raise(fixed)`, a `const List<int>` | an error, as for a `const` array |
| `raise(heap)`, a `Heap<int>` | an error: it gives a slice only to read |
| `sum(p)`, a `List<int> *` | an error: a pointer does not convert; `sum(*p)` does |
| `sum(longs)`, a `List<long>` | an error: another element type |
| `sum(bag)`, a struct that composes a `List<int>` | an error: an impl does not transfer by composition (5.3) |

- The call that Cove makes is of the impl's function, also where an inherent method of that name hides it. The impl must be in scope, as for a method call (3.5). Where it is not, the error names its module: `'struct List<int>' becomes a 'struct Slice<const int>' here through its 'as_slice()'; 'as_slice' is defined in an impl in module 'std::list', which this file does not import`.
- An initializer, a default argument, the right operand of `=` and a `return` do not convert a container, and neither does a branch of a `?:` that has a slice in the other. There the slice is written, `list[:]` or `heap[:]`.
- The conversion error has a note for a container, and for a pointer to one. Where the slice that `c[:]` gives would do, the note shows how to write it, `list[:]` or `(*p)[:]`, and names each import that is missing, `'list[:]' with 'import std::list;'`. Where the slice would not do, the note for a container, not for a pointer to one, says of what type its slice is. A `const` container without `AsSlice` gives no slice, and its error has no such note.
- A callee that keeps the slice, or returns a part of it, keeps a view of the container's elements. It is valid until the container moves or frees them, as when a list grows.

When the array itself, not in parentheses, is the whole initializer of an object declared with its type or of a brace list item, outside a macro's argument (7.4), it lowers to a brace list of the slice's two fields; everywhere else, to a compound literal of the slice's struct type holding that list. A slice converted to a slice with qualifiers added is read through a union of the two slice types, a destructured one too. Each call of `at`, `at_mut`, `slice` or `slice_from`, from a subscript or written, and of `insert`, `remove` or `swap_remove` of a `List` or a `SmallList`, calls the function's twin with the call's file and line ([7.4](7-4-lowering.md)). A sub-slice of an array with constant bounds lowers to the brace list `{ (x) + (a), (b) - (a) }` in the same places, its bounds as written, a missing start as 0 and a missing end as the array's length. A length Cove knows is written as its count. The length of an array sized by a macro whose value depends on its place, as `__LINE__`'s does, is the C array's own, `sizeof (x) / (sizeof (x)[0] + !sizeof (x)[0])`, which is 0 for elements of size 0; a constant bound or index of such an array is checked at run time. In module `m`, with `static int primes[4]`, `static constexpr int FROM = 2`, `long total(Slice<const int> s)`, `Slice<int> w`, `int counts[4]`, `size_t k`, `Str text`, `List<int> list`, `const List<int> *fixed`, `Deque<int> line`, `Heap<int> heap` and `(Slice<int>, int) f()`, on line 12 of `main.cove`, the destructuring's temporary written `t`:

| Cove | Generated C |
| --- | --- |
| `Slice<int> s = primes;` | `struct std__slice__Slice__int s = { m__primes, 4 };` |
| `total(primes)` | `m__total((struct std__slice__Slice__const_int){ m__primes, 4 })` |
| `total(w)` | `m__total(((union { struct std__slice__Slice__int from; struct std__slice__Slice__const_int to; }){ w }).to)` |
| `Slice<const int> r, int n = f();` | `auto t = m__f(); struct std__slice__Slice__const_int r = ((union { struct std__slice__Slice__int from; struct std__slice__Slice__const_int to; }){ t._0 }).to; int n = t._1;` |
| `t += s[i];` | `t += std__slice__Slice___at__const_int(&s, i, "main.cove", 12)[0];` |
| `int *p = w.at(2);` | `int *p = std__slice__Slice___at__int(&w, 2, "main.cove", 12);` |
| `static Slice<int> part = primes[1:3];` | `static struct std__slice__Slice__int m__part = { (m__primes) + (1), (3) - (1) };` |
| `total(counts[FROM:])` | `m__total((struct std__slice__Slice__const_int){ (counts) + (m__FROM), (4) - (m__FROM) })` |
| `Slice<int> mid = counts[1:k];` | `struct std__slice__Slice__int mid = std__slice__Slice___slice__int(&(struct std__slice__Slice__int){ counts, 4 }, 1, k, "main.cove", 12);` |
| `Slice<int> whole = counts[:];` | `struct std__slice__Slice__int whole = { (counts) + (0), (4) - (0) };` |
| `w[1:]` | `std__slice__Slice___slice_from__int(&w, 1, "main.cove", 12)` |
| `text[i]` | `std__string__Str___at__inline__(&text, i, "main.cove", 12)[0]` |
| `text[1:]` | `std__string__Str___slice_from__inline__(&text, 1, "main.cove", 12)` |
| `list[i] = 5;` | `std__list__List___at_mut__int(&list, i, "main.cove", 12)[0] = 5;` |
| `(*fixed)[i]` | `std__list__List___at__int(&(*fixed), i, "main.cove", 12)[0]` |
| `line[i]` | `std__deque__Deque___at_mut__int(&line, i, "main.cove", 12)[0]` |
| `list.remove(i);` | `std__list__List___remove__int(&list, i, "main.cove", 12);` |
| `list[1:k]` | `std__slice__Slice___slice__int((struct std__slice__Slice__int[1]){ std__list__List__std__slice__AsSliceMut__as_slice_mut__int(&list) }, 1, k, "main.cove", 12)` |
| `heap[1:k]` | `std__slice__Slice___slice__const_int((struct std__slice__Slice__const_int[1]){ std__heap__Heap__std__slice__AsSlice__as_slice__int(&heap) }, 1, k, "main.cove", 12)` |
| `total(list)` | `m__total(std__list__List__std__slice__AsSlice__as_slice__int(&list))` |

Why the lowering is C23-equivalent: the array converts to a pointer to its first element, which initializes `data` (C23 6.3.2.1, 6.7.11). The length is an integer constant, or a `sizeof` that does not evaluate its operand (C23 6.5.4.4), so the array is evaluated once, by `data`, and the list is a constant initializer at file scope, as a brace list of an address constant and an integer constant expression is (C23 6.6); a compound literal is not, which is why a whole initializer gets the braces alone. Pointers to `T` and to `T` with non-atomic qualifiers added, such as `const T`, have the same representation and alignment (C23 6.2.5), so reading the union's other member gives the same pointer and length (C23 6.5.3.4), and the slice is evaluated once. `_at(i, file, line)` returns `&data[i]` after its check, so `_at(...)[0]` is `data[i]` (C23 6.5.3.2). `(x) + (a)` points at element `a` of the array, which converts to a pointer to its first element (C23 6.5.7), and `(b) - (a)` is an integer constant expression the C compiler evaluates.
