# Arrays as slices

`Slice<T>` a language item, as `Str` is for literals: an array converts to a slice where a slice is the target, `Slice<T>` to `Slice<const T>`, `s[i]` and `Slice::at` checked in every build, `s.data[i]` unchecked, `x[a:b]`, the same subscripts on a `Str`, a `List` and a `SmallList`, and `[i]` alone on a `SegmentedList` and a `Deque`; a container with an impl of `AsSlice` or `AsSliceMut` becomes its slice as an argument and has `[a:b]`; after tier 1, before the compiler port, with a review of std's pointer-and-length APIs, which added slice versions beside them; five functions, std::sort's nine, the seven that fill a buffer with bytes and the seven that write text into a buffer of a fixed least size, whose length they check in every build, take a slice alone since 2026-12-27.

## Decisions

Language-level slices (user decisions, 2026-12-10, on `research/language-slices.md`'s questions: "go with recommendations"):

- The type stays `std::slice`'s `Slice<T>`, which the compiler knows as a language item, as it knows `Str` for string literals (spec 7.7); no new type syntax (`T[]`, `[]T`, `T a[..]`).
- An array of known length converts to a `Slice<T>` or `Slice<const T>` where a slice is the target, in 7.7's places, its length counted by the C compiler; a `Slice<T>` converts to a `Slice<const T>` there too.
- `s[i]` on a slice value is element `i`, its index checked in every build, release included, with a failure path of its own that prints the index, the length and the Cove line and aborts, since `cove_assert__` is compiled out under `NDEBUG` (user decision, 2026-12-10, replacing the report's recommendation of a check under `asserts`: "it might be the expected behaviour"). `Slice::at` checks in every build too, since `s[i]` is defined through it; `List::at` kept its debug `assert` until `List` got `[]`, on 2026-12-27 (below). No profile key turns the check off; one can come later if a real program needs it. `s.data[i]` stays the unchecked form for an index already proven, which std's hot code uses. `[]` does not auto-deref. Measured in the report's section 4: no cost in loops up to `s.len`, about 4–5% in a binary search, about 55% in a gather by data-dependent indices.
- Sub-slicing syntax `x[a:b]` with an exclusive end and optional bounds (`x[:b]`, `x[a:]`, `x[:]`), on arrays and slices.
- A string literal does not convert to a `Slice<const char>`; literals convert to `Str` only.
- Timing: after Completing tier 1, before the compiler port, so the port is written with these forms. The same work reviews std's pointer-and-length APIs (57 pairs in 12 files on 2026-12-09) for where taking a slice would give std an edge or clean up code.
- Answers of 2026-12-10 to plan `language-slices`' questions: where std::slice's impls are not in scope, the error for `s[i]` names what was written, `[]`, and the missing import, not `at`; `c ? a : s`, an array beside a slice, converts the array to the slice, as C23 6.5.16 gives `?:` a common type, handled rather than recorded as a gap.
- Later answers of 2026-12-10 (user decisions): a `?:` with a slice branch waits for its slice target, as a literal beside a `Str` does, so a branch that does not convert is reported once, at that branch, with the type it was written with; a pointer branch under a slice target gets the note that a pointer has no length, not C's `?:` error. `s[i]` with an index of no integer type, or with a negative constant index, is an error at compile time; `x[a:b]`'s bounds are checked by the same function (`check_slice_position`).
- A target that is no slice, such as a `Str`, ends a slice `?:`'s wait (user decision, 2026-12-10): `Str str = c ? s : "lit";`, with `Slice<int> s`, is one error, at the `?:`, converting its slice type to `Str`, not also the literal's against `Slice<int>`; a `?:` with no slice type, `c ? s : p`, keeps C23 6.5.16's error.
- Answers of 2026-12-10 to plan `language-slices-subslicing`'s questions: `x[a:b]`, `slice` and `slice_from` check their bounds in every build; where std::slice's impls are not in scope, the error for `x[a:b]` names what was written, `[a:b]`, and the missing import, not `slice`; a sub-slice of a static array with constant bounds works in a static initializer, handled rather than recorded as a gap.
- Add, don't replace (user decision, 2026-12-10, answering plan `std-slice-apis`' first draft; replaced on 2026-12-27 for five functions, below, and for std::sort's nine, and on 2026-12-29 for std::sort's methods on `Slice`, which went away, [Sorting](sorting.md)): every existing pointer-and-length function of std stays as it is. The slice versions are added beside them, under new names, or as methods where one already fits, such as std::sort's `s.sort()` and `s.search(k)` on `Slice`; the names follow the naming convention, and nothing that compiles today breaks.
- `FileWriter::make`'s slice version is `FileWriter::over` (user decision, 2026-12-10, answering that plan's second draft), an exception to the `_slice` rule below, since `make_slice` reads as if it made a slice.
- Answers of 2026-12-11 to the review of the slices stack (user decisions): a `Slice<T>` or an array converts to a slice of `T` with any qualifiers added, `const`, `volatile` or `restrict` where valid, never `_Atomic`, as C23 6.5.17.2 converts `T *`, widening `Slice<T>` or `Slice<const T>`, `_Atomic` aside, so `common_slice` and the conversion agree; a destructured value is a place a `Slice<T>` converts, read through the same union; an `[[exact]]` parameter takes no slice conversion, an array or a `Slice<T>` for an exact `Slice<const T>` being an error, while a string literal still converts to `Str` there, as `std::test`'s `equal_text` needs; a `void` target does not end a slice `?:`'s wait; the `?:`s that wait are settled at the end of each statement, which is where a `?:` meets its target, before the statements inside it, and after each top-level group outside function bodies, front to back, so their errors print in line order; `_Atomic` is no qualifier a slice conversion adds, so an atomic element beside a plain one gives a `?:` the first slice's type without the other's `_Atomic`, and the other branch its conversion error (2026-12-11, on the second and third review rounds).

- `s[i]` and `s[a:b]` work on a `Str` with bounds checks (user decision, 2026-12-27).
- `list[i]` works on a `List` and is checked in every build, with an error that names the caller's line, before Part 2 of The Book of Cove is written (user decision, 2026-12-27). So `List::at`'s debug `assert` ended, as decided on 2026-12-10.
- `SmallList`, `SegmentedList` and `Deque` have `[i]`, checked in every build with their `at` and `at_mut`; and `insert`, `remove` and `swap_remove` check their index in every build, release included (user decisions, 2026-12-27). The user accepted what the check costs `Deque`'s random reads, expected to go from 0.46 to about 0.54 ns, behind a C ring buffer (0.46) and Zig's `Deque` (0.50). Making the containers that are behind their contenders faster is work of its own, later.
- `List`, `SmallList`, `SegmentedList` and `Deque` have `at_unchecked(i)` and `at_unchecked_mut(i)` (user decisions, 2026-12-27). "Unchecked variants is a good option." chose clearly named methods beside the checked forms. "Ok, keep the pointer, same as at." chose the element's address as the result; the element by value was considered and not chosen. "Yes, add them to List and SmallList too." chose all four containers, not only the two without `data()`.

A `p[i]` with `p` a pointer to one list (user decisions, 2026-12-27):

- There is no warning on `p[i]`: Cove cannot tell a pointer to one list from a pointer to an array of lists, and right code uses it.
- The errors that the mistake causes get a note that shows `(*p)[i]`, and a quick fix where it really solves the error.
- The message about `p[i].len` no longer advises to call `len()` where the element has a member of that name, as the call counts the list.
- The silent case is a known gap (below).

Containers as slice arguments (user decisions, 2026-12-31):

- A container becomes its slice as an argument, as a `String` becomes a `Str`, also where the slice is writable: `sort::sort(list)` changes the list with nothing at the call that shows it, as `sort::sort(array)` does. So the list guide and The Book of Cove teach `f(list)`, no longer `f(list[:])` (2026-12-27).
- `x[a:b]` on every type with the two traits got a plan of its own, `sub-slices-by-trait`, approved with its four recommendations (user decisions, 2026-12-31): no `x[a:b]` on a type parameter `T: AsSlice<int>` for now; `make()[a:b]` on a returned value still gives a writable slice; a struct that composes a `List` stays without `[a:b]`; and `return row[0:2];` of a local whose elements are inside it gets no message, a known gap (below).
- A `String` does not pass for a writable `Slice<char>`; `text.as_slice_mut()` stays written.

One form for std's functions:

- One version, taking a slice (user decision, 2026-12-27), replacing "Add, don't replace" for these functions: `File::read_line`, `Builder::over`, `from_utf16`, `from_utf16_length` and `from_utf32` take a `Slice`, and their `_slice` versions are removed. Code that calls the old forms stops compiling, which the user accepted.
- Bytes to write, send or hash are a `Str` (user decision, 2026-12-27, answering `research/std-slice-parameters.md`'s groups 2 and 5): the functions of the table in plan `bytes-as-str` take a `Str`, `WriterFunctions::write` too, `bytes_of` gives an array's bytes, and `File::write_bytes` is removed.
- Buffers to fill are slices (user decision, 2026-12-27, approving group 3 of `research/std-slice-parameters.md`): `read_bytes`, `read_some` and `receive_from` take a `Slice<char>`, and `read_exact`, `Rng::fill` and `fill_entropy` a `Slice<T>`.
- Output buffers of a fixed least size are a `Slice<char>`, whose length every build checks (user decision, 2026-12-27, approving group 4 of `research/std-slice-parameters.md`, "checking the buffer size in group 4 in every build"): the four `format_` functions of std::fmt, `Address::format`, `DateTime::format` and `utf8::encode`.
- `DateTime::format` and `Address::format` return a `Str`, a view of the caller's buffer, instead of a length (user decision, 2026-12-29): `buffer[0:len]` is a `Slice<char>`, which `io::write_line` does not take. The buffer's check in every build stays. The scope, these two methods and not the functions that write pieces, is the choice of plan `std-lines-output-format`.

## Plan choices

From plan `language-slices` (implemented 2026-12-10), not the user's and open to change:

- An array converts as a brace list `{ a, 4 }`, or by `sizeof` where Cove does not know the length, in a compound literal unless a whole initializer; a `Slice<T>` converts to a `Slice<const T>` through a union of the two, which evaluates it once and needs no impl in scope, instead of a call of `as_const()`.
- An array that is not an lvalue, such as `make().items`, is refused everywhere, arguments included, one rule instead of the report's two.
- Each refusal gets a note saying why: a string literal, an array that is no lvalue, an array of no length, another element type, a pointer.
- A returned slice of an automatic array, also in `return a, b;` and through `?:`, is an error.
- `s[i]` is rewritten in the checker into `s.at(i)[0]`, an `Index` node still, so `?.` chains, `&s[i]`, `s[i]++` and `sizeof s[i]` work through the code that walks subscripts; the checker's only node-making.
- `?:` with a slice beside an array or a slice and no slice target has `common_slice`'s type: the slice's element, with the other branch's qualifiers when its element has the same type.
- The place reaches the check through a twin: std::slice's `_at(i, file, line)`, which the printer calls for every call of `at` with the call's file and line, so `at` keeps its signature; `_index_failed` in std::slice prints `<file>:<line>: index <i> is past the end of a slice of length <n>` and aborts, without flushing `stdout`.
- The rules are spec section 7.14, after 7.13, so no existing section number changes.

From plan `language-slices-subslicing` (implemented 2026-12-10), not the user's and open to change:

- `slice` and `slice_from` check through the twins `_slice` and `_slice_from`, and `_range_failed` prints `<file>:<line>: range <a>:<b> is not within a slice of length <n>` and aborts, as `_at` and `_index_failed` do.
- A missing start is 0, so `x[:]` is `x[0:]`. `x[a:b]` is rewritten in the checker into the call `x.slice(a, b)` or `x.slice_from(a)` on the array converted first; a sub-slice of an array of known length with constant bounds stays an `Index`, converted from the array, printed `{ (x) + (a), (b) - (a) }`, with no call, a missing end as the length. A length by `sizeof` is 0 for elements of size 0, whose count it cannot tell (plan c-macro-initializers).
- A sub-slice is no lvalue: Cove reports `=`, `&`, `++` and `--` on a constant one or a member of it, which C would take as a compound literal, and the C compiler on a call.
- A constant sub-slice prints as every conversion does inside a macro's argument (lowering.md); it counts as a use of std::slice's impls for the unused-import check.
- An array's slice type for `x[a:b]` comes from the module named `std::slice` among the program's modules, its element checked as a written type argument is (`unusable_type_argument`, spec 8.3).
- Constant bounds are checked when compiling on arrays only; a slice's bounds are checked when the program runs, its length being a run-time value. A negative constant bound gets `check_slice_position`'s error only, not the range error too.
- `[a:b]` in a member designator is an error, since it names no one element.

From plan `std-slice-apis` (implemented 2026-12-10), not the user's and open to change:

- A public std function gets a slice version when its pointer and length are a typed array the caller owns; none when they are the bytes of any object (`const void *` or `void *`, since there is no slice of `void` and a `Slice<const unsigned char>` would need a cast at every call), the size of an allocation, a table entry or trait method that programs implement and only std calls, or a call that generated C makes or an internal kernel of a leaf module. Since plan `bytes-as-str`, outgoing bytes and the writer's table take a `Str` (Decisions). Since plan `read-buffer-slices`, buffers to fill are slices too (Decisions).
- A version is a method on `Slice` named as the function where the slice is what the function works on and its module already gives `Slice` methods (std::sort's five, removed on 2026-12-29), else the function's name with `_slice`, which no function has since 2026-12-27 (Decisions). Each is an `inline` call of the function with the slice; the modules import `Slice` without passing it on.

From plan `str-indexing` (2026-12-27), not the user's and open to change:

- A `Str` takes the slice's path: one function, now `std_subscripts`, says which types' subscripts are calls of std's methods, and `index_type`, `sub_slice_type` and extract's `for_addresses` ask it. `slice_element` stays `Slice`'s alone, as it answers what converts to a slice, and an array never converts to a `Str`.
- `Str::slice`, `slice_from` and `s[a:b]` are one operation, with no unchecked sibling method (that `slice` is checked in every build is a user decision, [Strings](strings.md)); `(Str){ s.data + a, b - a }` is the unchecked form. No work measured in std's callers got more than 10% slower (`docs/rationale/arrays-as-slices.md`), so they keep calling `slice`.
- `Str` shares std::slice's `_index_failed` and `_range_failed`, whose parameter `of` is `"a slice"` or `"a Str"`, and since plans `list-indexing` and `container-indexing` also a container's name, such as `"a List"`.
- The compile-time errors say `an index` and `a bound` for every type, not a word per type.
- A type that composes a `Str`, such as `Utf8`, has its methods but no `[]`; that `String` has none is a user decision ([Strings](strings.md)). Constant bounds on a `Str` are checked when the program runs.
- `(c ? s : "lit")[0:2]` is 7.7's error, as `(c ? s : "lit")[0]` is: such a `?:` has no type until a `Str` target converts it.

From plan `list-indexing` (2026-12-27), not the user's and open to change:

- A `List` takes the same path as a container, not a view: it owns its elements (`owns` of `std_subscripts`). A type is named there, in one line, rather than found by its twin `_at` in std, which would let a private name of the library switch a language feature on.
- The list's own `const` decides between `at_mut` and `at` (`subscript_method`), as an array's does in C, not how the element is used.
- `list[a:b]` works too. It is `list.as_slice_mut()[a:b]`, or `as_slice()` on a `const` list, so `List` has no `slice` method and the message for wrong bounds speaks of a slice. `list[:]` is the slice where an argument does not already become one (plan `slice-argument-conversion`).
- `List::at` and `at_mut` are the same operation as `list[i]`, through the twins `_at` and `_at_mut`. `at_unchecked(i)` is the unchecked form that debug builds still check (plan `unchecked-access`), and `data()[i]` the one that no build checks. The measured cost is in `docs/rationale/arrays-as-slices.md`: nothing in a loop up to `len()`, and 4 to 5 ns a row where a check stays in the inner loop of a matrix product, which is twice the time at 64 elements a row and 14% more at 512. clang still vectorizes that loop, but leaves each row's last one to eight elements to scalar code (corrected 2026-12-30: this line and the rationale said that it does not vectorize it).
- `Pool` has an `assert` of its own, so its access stays checked in debug builds only ([Pools](pools.md)).

From plan `container-indexing` (2026-12-27), not the user's and open to change:

- `std_subscripts` returns a row per type with its facts, `owns` and `inside` (a third, `parts`, went with plan `sub-slices-by-trait`), in place of an enum that would need a value per combination.
- A function of std has a twin when its impl, or for a free function its module, defines one: defining `_insert` beside `insert`, with the parameters of `insert`, then `file` and `line`, is all that gives `insert` the call's place (`placed_twin`; since plan `std-release-checks` it asks neither the receiver's type nor `std_subscripts`). An attribute would be a language feature for one user, and a list of names in the compiler would have to be kept in step with the library.
- `[a:b]` works on a `SmallList`, whose elements lie side by side, and stays an error on a `SegmentedList` and a `Deque`, whose elements no single slice covers. `as_slices()` and `make_contiguous()[a:b]` are the ways there.
- All failures use `_index_failed` with the container's name. `insert` allows an index equal to the length, and its message for a wrong one is the same.
- Extract function treats the elements of a `SmallList` as it treats an array's, since they may be in the struct (`inside`). `&small[0]` and `small[1:]` take an address in the list, which a statement may not keep and a call may get. Reading `small[0]` takes none.
- `Deque` and `SegmentedList` had no unchecked read by index until plan `unchecked-access` (below). The measured costs of the check are in `docs/rationale/arrays-as-slices.md`.
- `Pool`, `Map` and `String` have no `[]`: a handle and a key are no positions, and `String` is the user's decision ([Strings](strings.md)).

From plan `pointer-subscript-notes` (2026-12-27), not the user's and open to change:

- The note comes after a conversion or a missing member only where the element would convert or has that member, and after an operator, a condition, a cast or a `?:` always. It states what `p[i]` is and names the element's type.
- It covers the types of `std_subscripts`, and for `p[a:b]` every container that gives a slice (plan `sub-slices-by-trait`). A parameter written as an array, `List<int> a[]`, gets none, nor does a `p` with a `?.` in it, `i[p]`, or a subscript over several lines. For a subscript over several lines or after a `?.`, the message about `p[i].len` still drops its advice to call `len()`; for `i[p].len` it keeps it.
- Some errors that the element would solve have no note: a swizzle of an element, `vs[i].x`; an element that converts by qualifiers added to a slice, to `void *` or to `bool`; and `p[i] ?? x` and `p[i]?.x`. `element_member` and `element_converts` judge the common cases only.
- The fix comes only for a container, as a `Str *` or `Slice<T> *` is often an array of them; not where a macro is in `p`, the member's field is `const` in the element and the member is on the left of an assignment, `++` or `--`, through any `.`, `->`, `*` or `[]`, a method that is not const is called on a `const` element, the member is a method of a type parameter's bound, whose call Cove does not judge there, or the container's module is not imported.
- A fix for a member can uncover a second error: wrong arguments of the method, a bound of its impl that the element does not satisfy, a field of a `const` element that a destructuring writes, a method that is not const called on such a field, `p[i].items.push(3)`, its address or array taken as a pointer to what is not `const`, or a write through a field that points to `const`.
- `element_member` judges only the type of the member itself, not of what the expression around it writes, so some writes that `(*p)[i]` would solve get the note without the fix: through a pointer field of a `const` element, `p[i].next->value = 3` and `*p[i].ptr = 3`, and to a field of a struct that also has a `const` one, `p[i].cell.x = 3`. Following the type outward would take an estimated 15 to 25 code lines.
- A static function of a bound counts as a method of the element, so `p[i].capacity` with a `T: Cap` whose `capacity` is static gets the note and no advice to call the list's `capacity()`.
- An operator gets no fix where an operand is a vector, a matrix or of a type parameter, whose further rules `operands_type` does not judge.

From plan `unchecked-access` (2026-12-27), not the user's and open to change:

- The names: `at_unchecked` is const and read-only, and its writable twin adds `_mut` at the end, `at_unchecked_mut`, as `as_slice_mut` does.
- The check is a plain `assert(i < self._len)`, as `Pool::at` has, so its message names a line of std and not the caller's. A twin `_at_unchecked` would name the caller's line at the cost of two more methods per type.
- `Slice` and `Str` get no such method, since `s.data[i]` is there.
- `insert`, `remove` and `swap_remove` get no unchecked form: their check is within the noise, or about 0.1 to 0.2 ns for `push` and `swap_remove` together.
- `data()[i]` stays, for code that needs the pointer itself. For work on whole rows, a slice of each row is as fast as `at_unchecked` on a `List`, within the noise, 8 times as fast on a `SmallList` and nearly 6 times on a `Deque`.

From plan `std-slice-parameters` (2026-12-27), not the user's and open to change:

- No alias is left for the old names. `out` of `from_utf16` and `from_utf32` stays a pointer.
- `FileWriter::make` and `FileWriter::over` both stay, since `make` also takes no buffer, `(file, nullptr, 0)`.
- The checks and their build modes are unchanged: `read_line` asserts a length of at least 2 in debug builds, and `Builder::over` with a length of 0 is `make(alloc)`.
- The old call `Builder::over(local, sizeof local)` is an error in `cove check`, as an integer is no allocator. `Builder::over(local, 0)` compiles: `0` is a null pointer constant, so the builder fills `local` and then allocates from the heap.

From plan `bytes-as-str` (2026-12-27), not the user's and open to change:

- `Fd` and `TcpStream` name the method that writes every byte `write`, as `File` does.
- `bytes_of` is in `std::string`, unchecked, with no helper for one object: `bytes_of((Slice<const T>){ &x, 1 })`.
- The parameter is `text` where the bytes go to a stream and `bytes` in `send_to` and the hashes.
- The internal kernels of the hashes keep a pointer and a size.
- No alias is left for the old forms. The compiler's notes for them are unchanged, and the guide of `std::io` says where they mislead.

From plan `read-buffer-slices` (2026-12-28), not the user's and open to change:

- `room_of` in `std::string` gives the memory of any array as a `Slice<char>`, the pair of `bytes_of`. It casts nothing, so that a slice of `const` elements is an error and is not written to. A `read_bytes` that took a slice of any type was not chosen: its result counts bytes, so `buffer[:n]` would be a wrong part.
- `read_exact`, `fill` and `fill_entropy` return no count of bytes, so they take elements of any type. No bound on `T` says that any bytes are a value of it; the doc comments do.
- `read_exact` reads by bytes, so an end inside an element is `END_OF_FILE`, as before.
- The generic `fill` and `fill_entropy` are `inline` calls of `_fill_bytes` and `_fill_entropy_bytes`, so their code exists once.
- No alias is left for the old forms, and the compiler has no note of its own for them.

From plan `output-buffer-slices` (2026-12-28), not the user's and open to change:

- The length asked for is fixed, whatever the value: `format_int(out, 7)` needs `BUFFER_SIZE` bytes, and `encode` 4 for every code point. So a wrong buffer fails at the first call and not at the first long number or emoji, and for an array the check is a compare of two constants.
- The result of `std::fmt`'s four functions and of `utf8::encode` stays a `size_t`, the length of the text, and not a `Str`: their callers write pieces into a larger buffer, and `used += fmt::format_int(buffer[used:], n)` stays short. `Address::format` and `DateTime::format` had the same until 2026-12-29, when they got a `Str` (Decisions).
- `utf8::ENCODE_BUFFER_SIZE` names `encode`'s 4 bytes, and std::text::simdutf passes it on. A bare `BUFFER_SIZE` would mislead there.
- Each function has a twin that takes the caller's line, and all report through `slice::_short_failed`, as `"the buffer"`. The number functions check in an `inline` function, which clang removes for an array, and call `_write_int` and its likes ([Asserts](asserts.md)).
- The `out` of simdutf's conversions stays a pointer: the room they need depends on the text.

From plan `beginner-error-notes` (2026-12-28; the user asked for the clearer message, the wording and design are the plan's and open to change):

- A container that does not become its slice keeps the conversion error and gets a note that shows the slice where it would convert, `list[:]` or `(*p)[:]`. Plan `slice-argument-conversion` widened the note and replaced this plan's rule for inference.
- A parameter declared as an array of lists gets no `(*lists)[:]`, which is the first list's, as for `(*p)[i]` (`array_parameter`).
- No quick fix is offered.

From plan `slice-argument-conversion` (2026-12-31), not the user's and open to change:

- Two traits of std::slice, `AsSlice<T>` and `AsSliceMut<T>`, say which types convert, not a column of `std_subscripts`: a `Heap`, an arena's `Builder` and a type of the user's own need no line in the compiler. A `Heap` has only the first, as a write could break its order.
- The argument becomes a call of the impl's function, `list.as_slice()`, so the generated C and its cost are those of the written call. `Checker::slice_view` answers how a type gives a slice, for the conversion, inference, `list[a:b]` and the error's note.
- Only where the callee declares the parameter `Slice<…>`, not for one declared `T`, and never for an `[[exact]]` one. An initializer, an assignment and a `return` do not convert, as the slice would outlive the statement.
- A type with `AsSliceMut` alone also passes for a read-only slice, through `as_slice_mut()`, unless it is `const`.
- A writable slice needs an lvalue. A `SmallList` returned by value holds its elements in the copy, so a change to it would be lost.
- Inference matches a container by the element type of the slice it gives, writable if it can be, as it matches an array: a `const List<int>` or a `Heap<int>` beside `Slice<T>` gives `T = const int`.
- The note shows the slice where it fits, and where it does not, it says of what type it is.

From plan `sub-slices-by-trait` (2026-12-31), not the user's and open to change:

- `x[a:b]` on a container is `x.as_slice_mut()[a:b]` or `x.as_slice()[a:b]` by its impls, asked of `Checker::slice_view` as for an argument, so the compiler lists no container that has it. `std_subscripts` is the table of `[i]` alone.
- `x[a:b]` needs the module of the impl and std::slice in scope, and the error names the first that is missing, the note after a refused conversion all of them. `Checker::sub_slice_imports` answers it for the error, the note and the fix.
- The general error names the two traits, and "if it is not const" explains it for a `const` value whose type has `AsSliceMut` alone. A type parameter gets the error that `[]` gives it.
- The note after a refused conversion shows `x[:]` for every container, with the imports that are missing, and asks for the slice that `x[:]` is. A type with an `AsSlice` and an `AsSliceMut` of two element types is so told of the writable one's.
- No `[i]` by the traits: it would call `as_slice` for each element, and `heap[:][i]` works.

## Known gaps

- With a `List<Str> *names`, some uses of `names[i]` take a whole list without a message (`gap:container-pointer-subscript`): `names[i].len()`, `names[i][j]`, `names[i] = names[j]`, `&names[i]` and an argument for a `List<Str>` parameter or, since 2026-12-31, for a slice of `Str`. Cove cannot tell a pointer to one list from one to an array of lists, and the user decided against a warning.
- An assignment of a slice of a local array to an object that outlives the array is not reported, as C's pointers are not; only `return` is (`gap:slice-outlives-its-array`).
- A returned part of a local `SmallList` is not reported, `return small[0:1];`, nor is `return small.as_slice();`, although the elements end with the list while they are inline (`gap:slice-outlives-its-small-list`). Whether they are inline is known only when the program runs. The same holds for a type of the user's own whose elements are in the struct, `return row[0:2];`, since Cove cannot tell where the slice of an impl points.
- `constexpr int k = sizeof(1 ? a : b);` with a `Slice<int>` and a `Slice<const int>` passes `cove check` and fails in clang (`gap:sizeof-of-converted-slices`), and so does such a `?:` in a file-scope array's designator (`gap:designator-of-converted-slices`), as the conversion to `Slice<const int>` prints a compound literal, whose initializer C wants constant at file scope (plan `checker-context`).
- `constexpr int k = sizeof(list[0:1]);` with a `List`, or any other container that gives a slice, at file scope passes `cove check` and fails in clang in the same way (`gap:sizeof-of-a-lists-part`), as a container's part is taken from the slice that `as_slice_mut()` or `as_slice()` returns, which prints as a compound literal; so does a part of a slice's part, `sizeof(s[0:1][0:1])`.
