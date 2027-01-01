# Text, memory and containers

Each table shows how C handles text, memory and collections, beside the Cove form. The last column links to the reasons.

## Text and numbers

| In C | In Cove | Why |
| --- | --- | --- |
| `char *buf` grown with `malloc`, `realloc` and `strcat` | `String` with `append`, or `string::Builder`, whose appends keep the first failure for one check at the end, `import std::string;` | [The standard library](../rationale/the-standard-library.md) |
| `snprintf` into a buffer grown by hand, or `open_memstream` and `fprintf` | `b.printf(format, …)` on a `string::Builder`, checked once with `b.error()`, with `import std::fmt;` | [The standard library](../rationale/the-standard-library.md) |
| `printf("%.*s", (int)n, p)` for a text with a length | `io::printf("%s", s)` with a `Str` or a `String` `s` | [Named variadic parameters](../rationale/named-variadic-parameters.md) |
| `printf("%.3s", p)` for the start of a text | `io::printf("%.3s", s)` with a `Str` or a `String` `s` | [Named variadic parameters](../rationale/named-variadic-parameters.md) |
| `strncmp(s, p, strlen(p)) == 0` | `s.starts_with(p)` on a `Str` | [The standard library](../rationale/the-standard-library.md) |
| `strcmp(s, "quit") == 0`, or a length test and `memcmp` | `s == "quit"` on a `Str` or `String`, which compares the lengths, then the bytes | [String literals as Str](../rationale/string-literals-as-str.md) |
| A function taking a pointer and a length it only reads, called as `f(s.data, s.len)` | `f(s)` for a `Str` parameter, with a `Str`, `String`, `Utf8` or literal `s` | [Strings and text](../rationale/strings-and-text.md) |
| `strrchr(s, c)` or `memrchr(s, c, n)` | `s.rfind_byte(c)` on a `Str` | [The standard library](../rationale/the-standard-library.md) |
| `strpbrk(s, set)` or `strcspn(s, set)` | `s.find_any(set)` on a `Str` | [The standard library](../rationale/the-standard-library.md) |
| `p[i]` on a `char *`, which nothing checks | `s[i]` on a `Str`, checked in every build; `s.data[i]` where the index is proven | [Arrays as slices](../rationale/arrays-as-slices.md) |
| `p + i` with a length kept beside it | `s[i:]` or `s[i:j]` on a `Str`, checked in every build | [Arrays as slices](../rationale/arrays-as-slices.md) |
| `strdup(s)` | `String t, Error e = String::from(s.to_str());` | [The standard library](../rationale/the-standard-library.md) |
| `strlen(p)` to view a C string | `p.to_str()` | [The standard library](../rationale/the-standard-library.md) |
| `isdigit((unsigned char)c)` | `ascii::is_digit(c)`, `import std::text::ascii;` | [The standard library](../rationale/the-standard-library.md) |
| `snprintf(buf, sizeof buf, "%.17g", x)` | `fmt::format_double(buf, x)`, shortest and exact, into a `char buf[fmt::BUFFER_SIZE]`, with `import std::fmt;`; a shorter buffer aborts at the call | [The standard library](../rationale/the-standard-library.md) |
| `snprintf` of one number, then an append of the buffer to a string | `s.append_int(n)` on a `String`, with `import std::fmt;` | [Builders and writers](../rationale/builders-and-writers.md) |
| A loop of `sprintf(out + 2 * i, "%02x", p[i])` | `size_t n = encoding::to_hex(data, out);`, whose `out` is checked in every build, with `import std::encoding;` | [The standard library](../rationale/the-standard-library.md) |
| `strtod(s, &end)`, then tests of `errno` and `*end` | `double x, fmt::Error e = fmt::parse_double(text);`, exact and locale-free, with `import std::fmt;` | [The standard library](../rationale/the-standard-library.md) |
| `simdutf_validate_utf8(p, n)` from simdutf's C API | `simdutf::Utf8 text, bool ok = simdutf::validate(s);`, a checked `Utf8` and the valid prefix, `import std::text::simdutf;` | [The standard library](../rationale/the-standard-library.md) |
| cJSON's `cJSON_Parse` and `cJSON_GetObjectItem`, or yyjson's `yyjson_read` and `yyjson_obj_get` | `Document::parse(text)`, then `doc.root()?.get("port")`, `import std::json::tree { Document };`; or `json::Reader`, which steps through the text without memory, `import std::json;` | [JSON](../rationale/json.md) |
| `strtok(line, ",")`, or libcsv's callbacks | `while (r.next_row())` over a `csv::Reader`, whose `r.row[i]` is a field; quotes and empty fields are read right, with `import std::csv;` | [CSV](../rationale/csv.md) |
| tomlc99's `toml_parse` and `toml_int_in`, or tomlc17's `toml_parse` and `toml_seek` | `Document::parse(text)`, then `doc.root()?.find("server.port")` and `as_int()`, with `import std::toml { Document };` | [TOML](../rationale/toml.md) |
| inih's `ini_parse` with a handler, or `GetPrivateProfileString` | `while (r.next() != ini::END)` over an `ini::Reader`, whose `r.section`, `r.name` and `r.value` are the entry, with `import std::ini;` | [INI](../rationale/ini.md) |
| expat's handlers, or libxml2's `xmlTextReaderRead` and `xmlTextReaderConstName` | `while (r.child(1))` over an `xml::Reader`, whose `r.name` is the element's name; `r.next()` gives every step, with `import std::xml;` | [XML](../rationale/xml.md) |
| nanopb's `pb_decode_tag` and `pb_decode_varint`, or a hand-written loop over the bytes | `while (r.field(0))` over a `protobuf::Reader`, whose `r.number` is the field and `r.take_int32()` its value, with `import std::protobuf;` | [Protocol Buffers](../rationale/protobuf.md) |
| The structs that nanopb or protobuf-c generate, with `pb_decode(&stream, Order_fields, &order)` or `order__unpack` and `order__free_unpacked` | `Order::decode(bytes, &arena)` and `order.encode(&out)`, with texts, lists and maps as plain fields, and one arena to release; `protoc --cove_out=source` writes the module | [Generated messages](../rationale/protobuf.md#generated-messages) |
| A pointer and `strlen("…")`, or a macro using `sizeof("…") - 1` | `"…"` where a `Str` is wanted, with `import std::string;` | [String literals as Str](../rationale/string-literals-as-str.md) |

## Errors and memory

| In C | In Cove | Why |
| --- | --- | --- |
| `-1` and `errno`, or a result through a pointer and an error code | `int n, Error e = f(…);` and `e.failed()`, `import std::error;` | [The standard library](../rationale/the-standard-library.md) |
| Many `malloc`ed nodes freed together, or an obstack | `Node *n = arena.make<Node>();` and `arena.reset(mark)`, `import std::mem::arena;` | [The standard library](../rationale/the-standard-library.md) |
| `strdup` into an obstack, or `obstack_copy` | `Str copy = arena.copy_str(s);`, `import std::mem::arena;` | [The standard library](../rationale/the-standard-library.md) |
| `uint32_t next;` as an offset into a bump-allocated block, so the block can be copied or mapped | `Ref<Node> next;` into an `Arena`, `arena.at(next)`, `arena.ref(p)`, `import std::mem::arena;` | [Pools](../rationale/pools.md) |

## Lists and slices

| In C | In Cove | Why |
| --- | --- | --- |
| `int *items; size_t n, cap;` grown with `realloc` | `List<int>` with `push`, `import std::list;` | [The standard library](../rationale/the-standard-library.md) |
| `void show(const struct vec *v)`, which can still write `v->items[i]` | `void show(const List<int> *v)` with `(*v)[i]`: read-only; `(*v)[i] = x` needs a `List<int> *` | [The standard library](../rationale/the-standard-library.md) |
| `v.items[i]`, which nothing checks | `v[i]` on a `List`, checked in every build; `*v.at_unchecked(i)` where the index is proven, which only debug builds check | [Arrays as slices](../rationale/arrays-as-slices.md) |
| `memmove(&a[i + 1], &a[i], (n - i) * sizeof a[0]); a[i] = x; n++;` after growing | `v.insert(i, x)` on a `List`, and `v.remove(i)` for the reverse, both checked in every build | [The standard library](../rationale/the-standard-library.md) |
| `memcpy(&a[n], src, k * sizeof a[0]); n += k;` after growing | `v.extend((Slice<const int>){ src, k })` | [The standard library](../rationale/the-standard-library.md) |
| `void f(const int *a, size_t n)` | `void f(Slice<const int> a)`, called as `f(arr)` or, with a `List`, `f(v)`, with `a[i]` checked, `import std::slice;` | [Arrays as slices](../rationale/arrays-as-slices.md) |
| `a[i]` past `n`, found by a sanitizer or not at all | `s[i]` on a `Slice`, checked in every build; `s.data[i]` where the index is proven | [Arrays as slices](../rationale/arrays-as-slices.md) |
| `f(&a[i], n - i)` or `f(a + i, j - i)` | `f(a[i:])` or `f(a[i:j])`, checked in every build | [Arrays as slices](../rationale/arrays-as-slices.md) |
| An array of pointers to separately `malloc`ed objects, so pointers to them stay valid | `SegmentedList<T>`, whose `push` returns the element's address, `import std::list;` | [The standard library](../rationale/the-standard-library.md) |

## Other containers

| In C | In Cove | Why |
| --- | --- | --- |
| `struct node *next;` into an array of nodes, or `uint32_t next;` indexes with a hand-written free list | `Handle<Node> next;` into a `Pool<Node>`, `import std::pool;` | [The standard library](../rationale/the-standard-library.md) |
| A hand-written binary heap over an array, with sift-up and sift-down | `Heap<Node>` with `push` and `pop`, `import std::heap;`, or `heap::push_last_with` and `heap::pop_to_last_with` by a comparator over your own array | [The standard library](../rationale/the-standard-library.md) |
| `int *buf; size_t head, tail, mask;` grown with `realloc`, a ring buffer used as a queue | `Deque<int>` with `push_back` and `pop_front`, and `d[i]` for element `i` from the front, checked in every build, `import std::deque;` | [The standard library](../rationale/the-standard-library.md) |
| `hsearch`, khash's `kh_put`, or a hand-written open-addressing table | `Map<Str, int>` with `m.insert(key)` and `m.get(key)`, `import std::map;` | [The standard library](../rationale/the-standard-library.md) |
| A hand-written table whose keys are owned copies, `strdup`ed on insert, looked up by a `const char *` and a length so a parsed word needs no copy | `Map<String, int>` with `m.put(name, n)` and `m.get(view)`, `m.get(name)` or `m.get("word")`, each looked up by its `Str` form with no copy (`ops::Key`), `import std::map;` | [Maps and sets](../rationale/maps-and-sets.md) |
| `tsearch` and `tfind`, BSD `tree.h`'s `RB_INSERT`, or a hand-written balanced tree | `OrderedMap<Str, int>` with `m.put(key, v)`, `m.get(key)` and `m.iter_from(key)`, `import std::ordered;` | [The standard library](../rationale/the-standard-library.md) |
| khash's `for (k = kh_begin(h); k != kh_end(h); ++k) if (kh_exist(h, k))`, or glib's `GHashTableIter` | `auto it = m.iter(); for (const Entry<K, V> *e = it.next(); e != nullptr; e = it.next())` | [The standard library](../rationale/the-standard-library.md) |
| `uint64_t bits[(n + 63) / 64]` with `bits[i / 64] \|= 1ull << (i % 64)` and a `__builtin_popcountll` loop | `BitSet` with `s.insert(i)`, `s.contains(i)` and `s.count()`, `import std::bitset;` | [The standard library](../rationale/the-standard-library.md) |

## Sorting and hashing

| In C | In Cove | Why |
| --- | --- | --- |
| `crc32(0, buf, len)` from zlib, or a hand-written FNV-1a loop | `crc32::update(0, bytes_of(buf))` with `import std::hash::crc32;`, or `hash::rapidhash(bytes_of(buf), 0)` with `import std::hash;`, and `import std::string { bytes_of };`, for an array `buf`; `(Str){ p, n }` in place of `bytes_of(buf)` for a `char` pointer and a size | [The standard library](../rationale/the-standard-library.md) |
| `qsort(a, n, sizeof a[0], cmp)` and `bsearch` | `sort::sort(a)` and `size_t i, bool found = sort::search(a, key);` on an array or a `List`, or by a comparator, inlined in its own module or with link-time optimization, `sort::sort_with(a, by_age)` and `sort::search_with(a, 42, age_is)`; the first `n` elements are `a[:n]` and a pointer's `(Slice<int>){ p, n }`, both of which also need `import std::slice { Slice };`; `import std::sort;` | [The standard library](../rationale/the-standard-library.md) |
| `qsort` where equal elements must keep their order, which C does not promise and glibc's merge sort happens to give | `sort::Error e = sort::sort_stable(a);`, `import std::sort;` | [The standard library](../rationale/the-standard-library.md) |
