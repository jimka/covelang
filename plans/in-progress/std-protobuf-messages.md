# std::protobuf, generated messages — Implementation Plan

## Overview

A new module, `std::protobuf::message`, is the runtime beneath generated Protocol Buffers code. A generated module holds, for each message of a `.proto` file, a struct, a few accessors, and two methods: `decode` turns bytes into the struct, and `encode` turns the struct into bytes.

There are two paths for both methods, chosen for each `.proto` file. The **direct path**, which is the default, has a function for reading and one for writing generated for each message. The **table path** has neither: one decoder and one encoder in std walk a table of the message's fields. The direct path is faster, and the table path gives a smaller program. Both use the same struct and the same calls, so a program does not change when its path does.

This is the second of four links. The first, the schema-free `Reader` and `Writer`, is merged. The third is `protoc-gen-cove`, the plugin that writes generated modules, and the fourth is `import generate proto a::b::c;`. This plan fixes what a generated module looks like. It proves the runtime with generated modules that are checked in as test fixtures.

**Hard budget:** `lib/` grows by at most **1,500 lines of code net**, and by at most **3,400 lines in all** with doc comments and blank lines. The prototype has about 1,240.[^size] Nothing under `src/` changes.

---

## Architecture Decisions

Decided by the user, and not open here:

- `std::protobuf` is built in Cove. The binary format comes first, then ProtoJSON. There is no text format. protoc is needed only at build time.
- Generated code treats a field of another wire type as unknown, as the protocol says.
- The settled core of [.agents/ssot/parsers.md](../.agents/ssot/parsers.md): the input is in memory, codes are shared, places are byte offsets, a writer appends to a `Builder`, and what hostile input can cost has a limit.
- Performance first, memory second. No hidden code. Output and errors are exact, also without asserts.
- From 2027-01-01, on this plan:
    - Two paths, direct and tables, with direct as the default. Each `.proto` file has one of them. Changing it changes no user code.
    - Plain fields where a plain value says everything, accessors where presence or a `oneof` needs them.
    - Strings are views of the input. The argument `.copy = true` asks for a copy: the whole input is copied once into the arena, and that copy is decoded.
    - A message always lives in an `Arena`. There is no variant with an `Allocator`.
    - Maps are entries in the order received, with `message::get`.
    - The benchmark may download protobuf 37.1's release archive and use the crate prost 0.14.6, both pinned.

Everything else below is a plan choice.

### Where it belongs

| Part | Place |
|---|---|
| The tables' types, both paths' functions, map entries | new `lib/std/protobuf/message.cove`, module `std::protobuf::message` |
| Varints and zigzag | `std::protobuf::wire`, unchanged |
| Unknown groups | `Reader::skip()` of [lib/std/protobuf.cove](../lib/std/protobuf.cove), unchanged |
| Test for UTF-8 | `utf8::is_valid`, made faster in place |
| An allocation that reports a full arena | new `Arena::try_alloc` |
| Shortening a builder | new `Builder::truncate` |

The precedent for a module beside a format's reader is `std::json::tree` ([lib/std/json/tree.cove:1399](../lib/std/json/tree.cove#L1399)), which is also built over the shared scanning code and not over the reader.

Three general functions change or appear in the modules that own them, so that `std::protobuf::message` does not carry private versions:

- **`utf8::is_valid`** ([lib/std/text/utf8.cove:273](../lib/std/text/utf8.cove#L273)) reads the last bytes of a text one at a time. It will read them as one word that overlaps the one before. Decoding the `items` work below by tables took about 9% less time with it, and encoding about 5% less. `std::json` and `Reader` gain too.
- **`Arena::try_alloc(size)`** gives null where `alloc` prints a report and aborts ([lib/std/mem/arena.cove:219](../lib/std/mem/arena.cove#L219)). The arena's `Allocator` does this already, but through a function pointer.
- **`Builder::truncate(len)`** gives up the text after `len`. The encoder needs it when it asks for a larger block.

### One message, one table, two functions

Every generated message has these parts, on both paths:

1. the struct and its accessors;
2. a **table**: a row for each field, with its tag, its place in the struct and its kind;
3. `_X_read` and `_X_write`, the two functions that read and write the body of a message `X`;
4. `X::decode` and `X::encode`, which pass the table and the two functions to the runtime.

**The paths differ only in the bodies of the two functions.** On the direct path each body names the message's fields one by one. On the table path each body is one call, to the runtime's walk over the rows.

**The rows stay on the direct path.** Four things read them there:

- what is rare: an unknown field, a group, a map to a closed enum, a repeated number in the other of its two forms. The direct function has no case for these, and hands the one field to the walk over the rows;
- repeated numbers, whose shared function takes a row;
- the search for a missing required field;
- later, ProtoJSON, which needs each field's kind and place on both paths.

So a direct module is a table module and two longer functions per message. The direct path adds about 60 lines to the runtime.[^share] Every rule stands in std once: growth of arrays, unknown fields, UTF-8, required fields, limits, errors and their places.

**Across files.** A module calls `_X_read` and `_X_write` of a message from another `.proto` file, and both exist on either path. So a module need not know which path another file has:

| The outer message is | The nested message is | The nested message is read and written |
|---|---|---|
| direct | direct | by its own functions |
| direct | table | by its own functions, which walk its rows |
| table | either | by the walk over its rows, which every message has |

A direct message inside a message on the table path therefore has the speed of tables. A program that needs the speed puts the outer file on the direct path too.

**How a file's path is chosen** belongs to the plan of `protoc-gen-cove`.

### What the two paths cost

| | Direct, the default | Tables |
|---|---|---|
| Decode `items`, 99 KB in 2,000 messages | 38 µs | 55 µs |
| Decode a map tile, 1 MB | 933 µs | 1,058 µs |
| Decode 345 KB of schema descriptions | 196 µs | 252 µs |
| Decode one message of 43 bytes | 19 ns | 25 ns |
| Encode `items` | 27.1 µs | 48 µs |
| Encode the map tile | 772 µs | 1,041 µs |
| Encode the schema descriptions | 175 µs | 276 µs |
| Encode the message of 43 bytes | 16 ns | 26 ns |
| Object file for `descriptor.proto`, 35 messages, rows included | 150 KB | 33 KB |
| The same for the four messages of the map tile | 14 KB | 3 KB |
| The runtime's own machine code | 19 KB, once | the same |

Direct code takes 12 to 31% less time to decode these works, and 26 to 43% less to encode them. It was also faster than upb, protobuf C++ and prost on every work (`## Verification`), while tables encode at about the speed of protobuf C++. Direct code takes 4 to 5 times the room. Calling shared functions instead of inlining them made direct code 6 to 20% smaller, and slower on some work each time, so the direct path is built for speed alone.[^smaller] A program that wants it small has the table path.

### What a generated message looks like

From this schema:

```text
syntax = "proto3";

message Order {
  int64 id = 1;
  string customer = 2;
  repeated Line lines = 3;
  optional string note = 4;
  map<string, string> labels = 5;
  oneof payment { string card = 6; Invoice invoice = 7; }
}
message Line { string name = 1; int32 count = 2; repeated int32 sizes = 3; }
message Invoice { int32 days = 1; }
```

the generator will write this for `Order`, and the like for the others:

```cove
enum Order_PaymentCase : uint32_t {
    Order_PAYMENT_NOT_SET = 0,
    Order_CARD_CASE = 6,
    Order_INVOICE_CASE = 7,
}

struct Order {
    message::Slice<message::Str> _unknown;    // the fields this schema does not have
    uint32_t _has[1];                         // which fields are set
    int64_t id;                               // field 1
    message::Str customer;                    // field 2
    message::Slice<Line> lines;               // field 3
    message::Str _note;                       // field 4
    message::Slice<Order_LabelsEntry> labels; // field 5
    Order_PaymentCase _payment;

    union {
        message::Str _card;                   // field 6
        Invoice *_invoice;                    // field 7
    };
}

typedef message::Entry<message::Str, message::Str> Order_LabelsEntry;

static const message::_Field _Order_fields[] = {
    { 1 << 3 | 0, offsetof(Order, id), 0, message::INT64, 0, nullptr },
    { 2 << 3 | 2, offsetof(Order, customer), 0, message::STRING, 0, nullptr },
    { 3 << 3 | 2, offsetof(Order, lines), 0, message::MESSAGE | message::REPEATED, 0, &_Line_table },
    { 4 << 3 | 2, offsetof(Order, _note), 1, message::STRING, 0, nullptr },
    { 5 << 3 | 2, offsetof(Order, labels), 0, message::MESSAGE | message::REPEATED, message::MAP,
      &_Order_LabelsEntry_table },
    { 6 << 3 | 2, offsetof(Order, _card), message::ONEOF | offsetof(Order, _payment), message::STRING, 0, nullptr },
    { 7 << 3 | 2, offsetof(Order, _invoice), message::ONEOF | offsetof(Order, _payment), message::MESSAGE, 0,
      &_Invoice_table },
    { message::NO_TAG, 0, 0, 0, 0, nullptr },
};

const message::_Table _Order_table = { _Order_fields, 7, 7, sizeof(Order), false };

impl Order {
    static (Self *, message::Error, size_t) decode(message::Str bytes, message::Arena *arena, bool copy = false) {
        void *made, message::Error e, size_t at = message::_decode(&_Order_table, bytes, arena, copy, _Order_read);

        return made, e, at;
    }

    message::Error encode(message::Builder *out) const {
        return message::_encode(&_Order_table, self, out, _Order_write);
    }

    inline bool has_note() const {
        return (self._has[0] >> 0 & 1) != 0;
    }

    inline message::Str note() const {
        return self.has_note() ? self._note : "";
    }

    inline void set_note(message::Str value) {
        self._note = value;
        self._has[0] |= (uint32_t)1 << 0;
    }

    inline void clear_note() {
        self._has[0] &= ~((uint32_t)1 << 0);
    }

    inline Order_PaymentCase payment() const {
        return self._payment;
    }

    inline void clear_payment() {
        self._payment = Order_PAYMENT_NOT_SET;
    }

    inline message::Str card() const {
        return self._payment == Order_CARD_CASE ? self._card : "";
    }

    inline void set_card(message::Str value) {
        self._card = value;
        self._payment = Order_CARD_CASE;
    }

    // invoice() gives null when the case is another one; set_invoice(Invoice *value) as set_card
}
```

It imports `std::protobuf::message`, `std::libc::stddef` for `offsetof`, and `std::types`.

**On the direct path,** the two functions name each field:

```cove
const char *_Order_read(message::_Decoder *d, void *to, const char *p, const char *end) {
    Order *m = to;

    while (p < end) {
        const char *at = p;
        uint32_t tag;
        p, tag = message::_read_tag(d, p, end);

        switch (tag) {
        case 1 << 3 | 0:
            p = message::_read_number(d, message::INT64, p, end, &m.id);
            break;
        case 2 << 3 | 2:
            p = message::_read_text(d, message::STRING, p, end, &m.customer);
            break;
        case 3 << 3 | 2:
            p = message::_read_messages(d, &_Line_table, _Line_read, tag, at, p, end, &m.lines);
            break;
        case 4 << 3 | 2:
            p = message::_read_text(d, message::STRING, p, end, &m._note);
            m._has[0] |= (uint32_t)1 << 0;
            break;
        case 5 << 3 | 2:
            p = message::_read_messages(d, &_Order_LabelsEntry_table, _Order_LabelsEntry_read, tag, at, p, end,
                                        &m.labels);
            break;
        case 6 << 3 | 2:
            p = message::_read_text(d, message::STRING, p, end, &m._card);
            m._payment = Order_CARD_CASE;
            break;
        case 7 << 3 | 2:
            m._invoice = m._payment == Order_INVOICE_CASE ? m._invoice : nullptr;
            p = message::_read_message(d, &_Invoice_table, _Invoice_read, at, p, end, &m._invoice);
            m._payment = Order_INVOICE_CASE;
            break;
        default:
            p = message::_read_other(d, &_Order_table, m, at, end);
            break;
        }

        if (p == nullptr) {
            return nullptr;
        }
    }

    return p;
}

char *_Order_write(message::_Encoder *e, char *p, const void *from) {
    const Order *m = from;
    Invoice *invoice = m._payment == Order_INVOICE_CASE ? m._invoice : nullptr;
    p = message::_write_message(e, p, 7 << 3 | 2, &_Invoice_table, _Invoice_write, invoice);
    p = message::_write_text(e, p, 6 << 3 | 2, message::STRING, m._payment == Order_CARD_CASE, &m._card);
    p = message::_write_messages(e, p, 5 << 3 | 2, &_Order_LabelsEntry_table, _Order_LabelsEntry_write, &m.labels);
    p = message::_write_text(e, p, 4 << 3 | 2, message::STRING, m.has_note(), &m._note);
    p = message::_write_messages(e, p, 3 << 3 | 2, &_Line_table, _Line_write, &m.lines);
    p = message::_write_text(e, p, 2 << 3 | 2, message::STRING, m.customer.len != 0, &m.customer);
    p = message::_write_plain(e, p, 1 << 3 | 0, message::INT64, &m.id);

    return p;
}
```

**On the table path,** these stand in their place, and nothing else in the module differs:

```cove
const char *_Order_read(message::_Decoder *d, void *to, const char *p, const char *end) {
    return message::_read_table(d, &_Order_table, to, p, end);
}

char *_Order_write(message::_Encoder *e, char *p, const void *from) {
    return message::_write_table(e, p, &_Order_table, from);
}
```

The writer runs from the last field to the first, as `### Encoding from the end backwards` explains. A failed read or write gives null. Each writing function gives null at once when it gets null, so the calls need no test between them.

This program uses the module, on either path. It decodes, changes and encodes:

```cove
Order *order, message::Error e, size_t at = Order::decode(bytes, &arena);

if (order == nullptr) {
    io::printf("byte %zu: %s\n", at, e.message());

    return 1;
}

for (size_t i = 0; i < order.lines.len; i++) {
    io::printf("%d %s\n", order.lines[i].count, order.lines[i].name);
}

if (order.has_note()) {
    io::printf("note: %s\n", order.note());
}

switch (order.payment()) {
case Order_CARD_CASE:
    io::printf("card %s\n", order.card());
    break;
case Order_INVOICE_CASE:
    io::printf("invoice, %d days\n", order.invoice().days);
    break;
case Order_PAYMENT_NOT_SET:
    break;
}

Invoice invoice = { .days = 30 };
order.set_invoice(&invoice);       // the card is gone
order.lines[0].count++;
order.clear_note();
e = order.encode(&out);            // out: a Builder
```

A message can also be made from nothing. Everything left out is unset:

```cove
Line lines[] = { { .name = "pears", .count = 3 }, { .name = "plums", .count = 12 } };
Order order = { .id = 4711, .customer = "Zoë", .lines = lines };
order.set_note("ring twice");
```

The prototype compiles and runs both programs, with `Order` direct and `Line` on tables, and the reverse.

### Plain fields where a value says everything, accessors where it does not

| Field in the `.proto` file | In the struct | Unset is |
|---|---|---|
| number, `bool`, enum, `string`, `bytes` without presence (proto3) | a plain field | 0, false, empty |
| the same with presence (`optional`, proto2, the default of editions) | `_x` with `x()`, `has_x()`, `set_x(v)`, `clear_x()` | `has_x()` is false; `x()` gives the schema's default |
| message | a plain pointer, `T *` | null |
| `repeated` | a plain `Slice<T>` | empty |
| `map` | a plain `Slice<Entry<K, V>>` | empty |
| member of a `oneof` | `_x` in a union, with `x()` and `set_x(v)`; `payment()` gives the case | `x()` gives the default, or null |

*Presence* means that a field which was sent as 0 differs from one that was not sent. Such a field needs a bit beside its value. If both were plain fields, a program could assign the value and forget the bit, and the encoder would leave the field out without a word. So the value is private and `set_x` does both.

A pointer to a message is null when the message is absent, so it needs no bit, may refer to its own type, and works with `?.`. Repeated messages lie in one array by value. An array of pointers was up to 5% slower and took more memory.

### Strings are views of the input, unless the program asks for a copy

A `string` or `bytes` field points into the bytes given to `decode`. So those bytes must outlive the message, as they must outlive a `Reader`.

A program whose buffer is reused or freed writes `Order::decode(bytes, &arena, .copy = true)`. The runtime copies the whole input into the arena, once, and decodes the copy. The fields are then views of that copy and live as long as the arena's memory. The place of an error counts from the start of the input either way.

### An arena holds the message

`decode` takes an `Arena *` and puts everything it makes there: the message, its nested messages, its arrays and the copy, if one was asked for. There is nothing to free one by one, and no function that walks a message to free it. `arena.reset(mark)` or `arena.release()` ends them all.

std's rule is that a function that allocates takes a `const Allocator *`. This one does not.[^arena]

- A full arena is the error `OUT_OF_MEMORY`, not an abort.
- After an error `decode` gives null, and the arena is as it was before the call.
- Input can ask for more memory than it has bytes: an empty nested message is 2 bytes there and a whole struct here. The arena's size is the limit, so a program that reads what strangers send reserves no more than it accepts to lose.

### Maps are entries in the order they came

A map field is a slice of `Entry<K, V>`, with the fields `key` and `value`. That is what the bytes hold: a repeated message of a key and a value. `message::get(order.labels, "color")` finds a value by walking from the end, so the last of two equal keys counts, as the protocol says.

- Decoding hashes nothing and encoding keeps the order, so the same message gives the same bytes.
- `get` is linear. A program that looks up many keys in a large map puts the entries into a `Map` of its own.
- Equal keys stay visible in the slice and are encoded again. Other implementations then read the last, as they did before.
- A value that is a message is a pointer. Null stands for an empty message.
- An entry leaves out a key or value that is 0 or empty. Every implementation reads that right, though most write both always.

### Enums, open and closed

A generated enum has the type `int32_t` beneath, so it can hold any number.

- **Open** (proto3, the default of editions): a number without a name is kept as it is.
- **Closed** (proto2): such a number is no value of the field. The field stays unset, and the number goes to the unknown fields, also from the middle of a packed run. In a map, the whole entry goes there.

A closed enum has a `_Values` table: its numbers in order, and how many of the first ones follow each other without a gap. The test is one compare for those, and a search by halves for the rest.

One number without a name sends a whole map entry to the unknown fields, also when a named one comes before or after it in that entry. protobuf's C++ does the same.

### Unknown fields are kept

Each struct starts with `_unknown`, a slice of views of the input. Fields that lie side by side share one view. `encode` writes them after the known fields. So a program that decodes, changes and passes on a message loses nothing that a newer sender added. Extensions are kept in the same way. Typed access to them is left for later.

### Required fields

Only old proto2 schemas have them. `encode` refuses a message without one, and `decode` too, with `MISSING_KEY`. A message can come in two parts that complete each other, so `decode` only takes a note while it reads, and looks through the finished message when it has one. That search walks the rows on both paths. A schema without required fields pays nothing.

### Merging

| Comes twice | Result |
|---|---|
| number, string, bytes | the last one |
| message | the second changes the first: its fields are set, its repeated fields added |
| another member of the same `oneof` | the last one, and the earlier one is unset |
| the same message member of a `oneof` | merged, as a message |
| `repeated`, `map` | added at the end |

### Encoding from the end backwards

A nested message stands behind its length, which is known only when it is written. The encoder writes the last field first, so each length is known when its turn comes. It writes into the builder's own free room, from the far end down, and moves the result into place once at the end. Sizes need no pass of their own and no field in the struct.

- `encode` appends to a `Builder`, so it works between a hand-written `Writer`'s `begin_delimited()` and `end_message()`.
- After an error the builder has failed with the same error, and holds the text it held before the call.
- A builder over a fixed buffer can be filled to its last byte, on both paths.
- `encode` checks that a `string` is UTF-8, as the protocol requires, unless the schema turns that off. Such a field has the kind `BYTES`.
- A message must not hold views of the builder's own memory, since encoding writes there. An `assert` finds it, as in `protobuf::Writer` ([lib/std/protobuf.cove:1836](../lib/std/protobuf.cove#L1836)).

### Limits and places

- 100 levels of messages below the outermost, `protobuf::MAX_DEPTH`, both ways: `TOO_DEEP`. `Reader` and protobuf's C++ draw the same line. The counters therefore start at 101, since the outermost message takes one. An unknown group is passed by `Reader::skip()`, which counts that group's levels from its own start.
- 2 GiB, the format's own limit, both ways: `OUT_OF_RANGE`.
- `decode` gives the place of an error as its third result, a byte index in the outermost message, as `Reader::offset()` does. The places are those of `Reader` ([docs/std/protobuf.md](../docs/std/protobuf.md#errors-and-places)), with the two below added. `at` is there because there is no reader to ask. A program that does not need it writes `_`.

| Error | Place |
|---|---|
| `MISSING_KEY` | the input's length |
| `OUT_OF_MEMORY` | 0 |

### Room for ProtoJSON and descriptions

A row's kind is the number that `descriptor.proto` gives the field's type, so a row says what a JSON writer must know about a value. Names are missing. A later link adds a pointer to them at the end of `_Table`, which changes generated modules but no program that uses one. ProtoJSON then works for both paths, since both have rows. Nothing of it is built now.

---

## Public API

`lib/std/protobuf/message.cove` passes on `Error`, `Str`, `Slice`, `Arena` and `Builder`. Programs use those, the generated methods, and this:

```cove
struct Entry<K, V> { Slice<Str> _unknown; K key; V value; }

V *get<K: ops::Eq, V>(Slice<Entry<K, V>> map, K key);    // the last entry's value, or null
```

Everything for generated code has a name with a leading `_`, std's sign for a name that programs do not use and that may change in any release ([docs/std/README.md](../docs/std/README.md#rules-for-every-module)). That fits, since each build writes the generated modules anew. So these names need no `Example:` and have no page in the API reference.

```cove
enum _Kind : uint8_t {    // the numbers of descriptor.proto's FieldDescriptorProto.Type, then two of our own
    DOUBLE = 1, FLOAT, INT64, UINT64, INT32, FIXED64, FIXED32, BOOL, STRING, GROUP, MESSAGE, BYTES, UINT32, ENUM,
    SFIXED32, SFIXED64, SINT32, SINT64, CLOSED_ENUM,
    REPEATED = 32,       // added to a kind
}

enum : uint32_t { ONEOF = 0x80000000, NO_TAG = UINT32_MAX };
enum : uint8_t { REQUIRED = 1, MAP = 2 };

struct _Field {
    uint32_t tag;         // the number and wire type that the encoder writes
    uint32_t offset;      // the place in the struct
    uint32_t presence;    // 0: none; else the bit in `_has` plus 1, or ONEOF with the offset of the case
    uint8_t kind;
    uint8_t flags;        // REQUIRED, MAP
    const void *sub;      // a message's _Table, or a closed enum's _Values
}

struct _Table {
    const _Field *fields;    // by number, then a row with NO_TAG
    uint32_t count;          // without that last row
    uint32_t dense;          // how many of the first are numbered 1, 2, 3 and so on
    uint32_t size;           // of the struct
    bool required;           // whether a field has REQUIRED
}

struct _Values {
    const int32_t *values;    // in order
    uint32_t count;
    uint32_t dense;           // how many of the first follow each other without a gap
}

typedef const char *(*_Read)(_Decoder *d, void *to, const char *p, const char *end);
typedef char *(*_Write)(_Encoder *e, char *p, const void *from);

(void *, Error, size_t) _decode(const _Table *table, Str bytes, Arena *arena, bool copy = false, _Read read = nullptr);
Error _encode(const _Table *table, const void *message, Builder *out, _Write write = nullptr);
```

Without `read` or `write`, `_decode` and `_encode` walk the rows. The tests use that to run both paths over one generated module.

**What a direct function calls.** `p` is the place, and a reading function gives the place after the field, or null after an error. A writing function gives the new, lower place, or null.

| Function | For |
|---|---|
| `(const char *, uint32_t) _read_tag(d, p, end)` | the next tag; null and 0 after an error |
| `_read_number(d, kind, p, end, to)` | every number, `bool` and open enum |
| `_read_text(d, kind, p, end, to)` | `STRING` and `BYTES` |
| `(const char *, bool) _read_closed(d, values, m, at, p, end, to)` | a closed enum; the second result says whether the number has a name, and only then does the caller set the bit or the case |
| `_read_message(d, table, read, at, p, end, to)` | a message, made if the pointer at `to` is null |
| `_read_messages(d, table, read, tag, at, p, end, to)` | one of a repeated message, and one entry of a map |
| `_read_repeated(d, field, m, p, end)` | repeated numbers, enums, strings and bytes, in the form that the row's tag names |
| `_read_other(d, table, m, at, end)` | the field that starts at `at` with its tag, by the rows |
| `_read_table(d, table, to, p, end)` | the whole body, by the rows: the table path |
| `_write_number(e, p, tag, kind, set, from)` | a number, when `set` is true |
| `_write_plain(e, p, tag, kind, from)` | a number without presence: left out when its bits are 0 |
| `_write_text(e, p, tag, kind, set, from)` | `STRING` and `BYTES`, when `set` is true |
| `_write_message(e, p, tag, table, write, message)` | a message; nothing for null |
| `_write_messages(e, p, tag, table, write, from)` | a repeated message and a map |
| `_write_group(e, p, field, message)` | a group; nothing for null |
| `_write_repeated(e, p, field, m)` | every other repeated field, repeated groups too |
| `_write_table(e, p, table, from)` | the whole body, by the rows: the table path |

`at` is the field's tag, for an error's place and for unknown fields. `to` and `from` are `void *` and `const void *` to the member. `m` is the message's struct. A direct function has no `case` for a group or for a map whose values are a closed enum. They reach `default`, and so the rows.

Elsewhere:

```cove
inline void *try_alloc(size_t size);     // impl Arena: null when the arena is full
inline void truncate(size_t len);        // impl Builder: keeps the first `len` bytes; an assert that there are as many
```

### What a generated module promises

`protoc-gen-cove` must keep these, and a comment for maintainers in the module lists them:

- The struct starts with `Slice<Str> _unknown;`, then `uint32_t _has[n];` when a field has a bit.
- Rows are in the order of the fields' numbers. Row `i` below `dense` has the number `i + 1`.
- A repeated number that may be packed has its row's tag in the form that the schema says to write. The decoder takes both forms.
- A map's entry is a table with two rows, for `key` and `value`, both with `presence` 0.
- A struct's size is a multiple of 8. `_unknown` sees to that.
- `_X_table`, `_X_read` and `_X_write` exist for every message and every map entry, on both paths, and are not `static`, so other modules can name them.
- `_X_write` writes the fields in the falling order of their numbers.
- A nested message is named `Outer_Inner`, and an enumerator of a nested enum gets its message's name before it.

How names are changed that Cove does not allow, or that collide with each other or with `decode` and `encode`, belongs to the plan of `protoc-gen-cove`.

---

## Internal Structure

### What both paths share

The functions of the table above are the only code that reads or writes a value. The walk over the rows calls the same ones, with the kind of its row. So both paths give the same values, errors and places.

Seven of them, `_read_tag`, `_read_number`, `_read_text`, `_read_message`, `_read_messages` and their two partners `_read_varint` and `_read_len`, are `[[gnu::always_inline]] inline`, as are `_write_number`, `_write_plain`, `_write_text`, `_write_message` and `_write_messages`. Called with a constant kind, tag and table, their `switch`es and tests fold away, and one line of generated code becomes the few instructions of its field. `_read_repeated`, `_read_other`, `_write_repeated` and `_write_group` are `gnu::noinline`, and so is the walk, `_read_rows` and `_write_rows`. Everything that fails is `gnu::cold`.

### Reading

`_nested` reads the body of a message that has been made. Both paths and `_decode` call it, so it alone counts levels and looks at required fields:

```cove
[[gnu::always_inline]] inline const char *_nested(_Decoder *d, const _Table *t, _Read read, char *sub, const char *at,
                                                  const char *p, const char *end, uint32_t group) {
    if (__builtin_expect(d.depth == 0, 0)) {
        return _fail(d, error::TOO_DEEP, at);    // the tag
    }

    d.depth--;
    p = read != nullptr ? read(d, sub, p, end) : _read_rows(d, t, sub, p, end, end, group);
    d.depth++;

    if (t.required && p != nullptr) {
        d.incomplete |= !_is_complete(t, sub);
    }

    return p;
}
```

The walk calls `_read_message` and `_read_messages` with a null `read`, so what lies below it is walked too.

**The walk:** `_read_rows(d, table, message, p, stop, end, group)` reads fields from `p` until it has reached `stop`. No field may pass `end`.

1. Read the tag. Expect the row after the last one used, since senders write fields in order. The row with `NO_TAG` matches no tag, so the test needs no check for the end.
2. If that fails, look the number up: directly below `dense`, else by halves.
3. If no row has this tag, there are four cases. The end of the group being read ends the message. The rest are in `_unmatched`, `gnu::noinline`: the other form of a repeated number; another end of a group, which is `MISMATCHED_TAG` inside a group and `INVALID_SYNTAX` outside one, as in `Reader`; an unknown field.
4. Else a `switch` over the kind calls the shared function, and sets the bit or the case.

A tag of 0 equals `group` when no group is open. The test is therefore `tag == group && group != 0`.

**One field by the rows:** `_read_other(d, table, m, at, end)` is `_read_rows(d, table, m, at, at + 1, end, 0)`. Any field is at least one byte long, so the walk stops after one. It reads the tag again. So a direct function needs no test after `_read_tag`: a tag that is damaged gives 0, which no `case` has, and the walk then finds the same error at the same place.

**Arrays.** The decoder counts how many fields with the same tag follow each other, and makes the array that long. When more come later, it doubles the array, in place if nothing lies behind it. The capacity lies in the 8 bytes before the first element. It counts only when the array has elements: an empty array has none, and `_capacity` then gives 0. New room for messages is cleared up to the capacity just stored, which must be read from the 8 bytes directly, since the array is still empty. Only arrays that this call of `_decode` made are grown, so a program's own array needs no such bytes. A run of packed varints is counted by its bytes without a top bit, eight at a time.

**A closed enum in a map.** `_read_closed` sets `d.unnamed` when a number has no name. The walk clears it before it reads an entry of such a map. If it is set afterwards, the walk takes the entry back and adds its bytes, tag included, to the unknown fields.

**Types seen from two sides.** The runtime sees a `Slice<T>` as `_Array`, a pointer to bytes and a length, and the start of a struct as `_Head`. C lets the compiler assume that such different types do not overlap. Both are therefore `[[gnu::may_alias]]`, and single values and pointers go through `memcpy`. The attribute cost no time.

**The copy.** `_decode` takes `bytes.len` bytes with `try_alloc`, copies the input there and uses them as its start. Places are counted from that start.

### Writing

`_body` is the writing partner of `_nested`, and is called from as many places:

```cove
[[gnu::always_inline]] inline char *_body(_Encoder *e, char *p, const _Table *t, _Write write, const char *message) {
    // depth 0: TOO_DEEP; then a missing required field: MISSING_KEY
    p = _write_unknown(e, p, message);
    // null: return it
    e.depth--;
    p = write != nullptr ? write(e, p, message) : _write_rows(e, p, t, message);
    e.depth++;

    return p;
}
```

`_room(e, p, n)` makes sure of `n` bytes below `p`. When they are missing, `_widen` commits the free room, asks the builder for exactly what is lacking, truncates, and moves the bytes written so far to the end of the larger block. A number and its tag ask for room together, so each field has one test, for its exact size:

```cove
[[gnu::always_inline]] inline char *_put_tagged(_Encoder *e, char *p, uint32_t tag, uint64_t value) {
    size_t n = value < 0x80 ? 1 : wire::varint_size(value);
    size_t k = _tag_size(tag);    // a constant where the tag is one
    p = _room(e, p, n + k);

    if (__builtin_expect(p == nullptr, 0)) {
        return nullptr;
    }

    p -= n;
    // the value: one byte by hand, more by wire::write_varint; then p -= k and the tag, one or two bytes by hand
    return p;
}
```

Four things made writing fast, and each gets a comment at its place:

- The place `p` is an argument and a result of each function, and never lies in `_Encoder`. An earlier prototype of the direct path kept it there and tested for room twice per field. It took up to 1.9 times as long.
- One test for room per field, as above.
- An array of 32-bit numbers asks for room once, for the longest form of all, and writes one and two bytes by hand. That was 10 to 17% faster than a test per number.
- Each writing function returns at once when `p` is null, and clang joins those tests into one jump to the end.

`_decode` is `[[gnu::always_inline]] inline` too, which made the message of 43 bytes 12% faster to decode. It costs about 460 bytes for each message that a program decodes by itself, and a release build drops the methods that nothing calls.

---

## Ordered Implementation Steps

Steps 1 to 6 are one commit each, with their tests. Write a step's tests first, from `## Expected Behaviour`. Run `make PROFILE=release` once at the start.

After each of steps 1 to 5, `python3 tools/style_check.py lib`, `build/release/cove fmt --check <file>` and `python3 tools/docs/gen_api.py --doc-format build/release/cove <module>` pass.

1. **The shared functions:** `utf8::is_valid`'s last bytes, `Arena::try_alloc` after [`alloc`](../lib/std/mem/arena.cove#L219), `Builder::truncate` after [`commit`](../lib/std/string.cove#L2546). Checks: their tests pass; the JSON write rows of `bench/compare`, before and after in turn, are at most 3% slower.
2. **The types and the fixtures.** The types of `## Public API` go into `message.cove`. Under `tests/std/source/protobuf/` go the three `.proto` files, their generated modules without `_X_read`, `_X_write`, `decode` and `encode`, and the sample bytes. Check: the modules compile.
3. **The decoder:** first the shared reading functions, the walk, `_decode` and `get`, then `_X_read` and `decode` in the fixtures. Check: the decoding tests pass on both paths, also under ASan and UBSan.
4. **Measure the decoder** with the benchmark's decoding works. This commit adds the contenders and the works. Tune against the target before going on.
5. **The encoder,** in the same order. Check: all tests pass on both paths, also under ASan and UBSan.
6. **The benchmark's encoding works** and the comparison of damaged messages.
7. **Documents,** as in `## Documentation Impact`, then `make PROFILE=release api-docs`. Check: `make docs`.
8. **Records:** the files under `.agents/ssot/`, `ROADMAP.md` and `docs/releases.md`.

**Making the fixtures.** `kinds` has some 80 fields, so write the modules with a throwaway script from the `.proto` files, outside the repository, and read the result against `### What a generated module promises`. The script is not checked in: `protoc-gen-cove` replaces it, and then writes these files.

The full `make test` and the published benchmark rows belong to the coordinator, once at the end.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Create | `lib/std/protobuf/message.cove` |
| Modify | `lib/std/text/utf8.cove`, `lib/std/mem/arena.cove`, `lib/std/string.cove`, `lib/std/error.cove` (comments of `MISSING_KEY` and `TOO_DEEP`) |
| Create | `tests/std/source/protobuf/message_test.cove`, `tests/std/source/protobuf/samples.cove` |
| Create | `tests/std/source/protobuf/shop.proto`, `shop.cove`, `old.proto`, `old.cove`, `kinds.proto`, `kinds.cove` in the same directory |
| Modify | `tests/std/source/text/utf8_test.cove`, `tests/std/source/mem/arena_test.cove`, `tests/std/source/string_test.cove` |
| Create | `bench/compare/source/messages.cove`, `bench/compare/source/messages_test.cove`, `bench/compare/cxx/upb.c` |
| Modify | `bench/compare/source/foreign.h`, `bench/compare/rust/src/lib.rs`, `bench/compare/rust/Cargo.toml`, `bench/compare/rust/Cargo.lock`, `bench/compare/run.py`, `bench/compare/protobuf.sha256`, `Makefile`, `bench/CLAUDE.md` |
| Modify | `docs/std/protobuf.md`, `docs/std/README.md`, `docs/std/mem.md`, `docs/std/string.md`, `docs/std/error.md`, `docs/rationale/protobuf.md` |
| Modify | `docs/tour/input-output-and-text.md`, `docs/from-c/text-memory-and-containers.md`, `docs/releases.md` |
| Modify | `docs/performance.md`, `docs/performance/contenders.md`, `docs/performance/how-it-measures.md` |
| Create, generated | `docs/api/std/protobuf/message.md` |
| Modify, generated | `docs/api/README.md` and the pages of `std::protobuf`, `std::error`, `std::string`, `std::text::utf8` and `std::mem::arena` |
| Modify | `ROADMAP.md`, `.agents/ssot/README.md`, `.agents/ssot/protobuf.md`, `.agents/ssot/parsers.md`, `.agents/ssot/errors.md`, `.agents/ssot/inlining.md`, `.agents/ssot/memory.md`, `.agents/ssot/benchmarks.md` |

---

## Expected Behaviour

### The fixtures

Each is the module that the generator would write.

| Schema | Path | Holds |
|---|---|---|
| `shop.proto`, proto3 | direct | the `Order` above |
| `old.proto`, proto2, imports `shop.proto` | tables | required fields at two depths; defaults; closed enums single, repeated, packed, in a `oneof` and as a map's value, one with gaps and one with negative numbers; single and repeated groups; strings without a check for UTF-8; a `shop.proto` `Line`, single and repeated |
| `kinds.proto`, proto3, imports `old.proto` | direct | a message `Kinds` with every scalar type without presence, with `optional`, as packed and as unpacked `repeated`, and in one `oneof`; an open enum; maps with keys `int32`, `string` and `bool`, and values `int32`, `string` and message; a message that holds itself, single and repeated; field numbers 1, 15, 16, 2047 and 536870911; a message of `old.proto`, single and repeated |

So a direct message nests one on tables, and one on tables nests a direct one. `old.proto` has closed enums and groups, which must also be tested on the direct path. Its module therefore has a second pair of functions for each message, `_X_direct_read` and `_X_direct_write`, with the bodies that the direct path would have. Only the tests call them.

### Both paths in every test

Every module has rows, so one module serves both paths, and there is no second copy to keep in step. The tests list each root message with its table and its direct functions, and run each case twice:

| Run | Decoding | Encoding |
|---|---|---|
| direct | `_decode(table, bytes, &arena, false, direct_read)` | `_encode(table, m, &out, direct_write)` |
| tables | `_decode(table, bytes, &arena)` | `_encode(table, m, &out)` |

The two runs must give the same error code, the same place, and the same bytes when each result is encoded by each path. A line that a direct function lacks or has wrong shows there, and a wrong row too.

`X::decode` and `X::encode` themselves are tested with the samples.

**The samples** in `samples.cove` are made once by protoc 37.1's `--encode` and checked in as string literals. Each stands beside the text that it was made from. `make test` needs no protoc. A sample decodes to the values in its text, and encodes to the same bytes, but for the maps, whose entries protoc orders in its own way.

### Every way to reach a field

| | alone | twice | in a `oneof` | repeated | value of a map | other wire type |
|---|---|---|---|---|---|---|
| number, `bool` | set | last | case set | one by one, packed, both mixed | set | unknown |
| `string`, `bytes` | view of the input | last | case set | in order | set | unknown |
| open enum, number without a name | kept | last | case set | kept | kept | unknown |
| closed enum, number without a name | unset, unknown | the named one stays | case as before | left out, unknown | entry left out, unknown | unknown |
| message | new | merged | merged in the same case, else new | in order | pointer | unknown |
| group | new | merged | as message | in order | not possible | unknown |

Each cell is a test on both paths, decoded and encoded again.

### Single cases of decoding

| Case | Expected |
|---|---|
| Empty input | a message with nothing set, no error |
| `00` and `00 01` at the top; the same inside a nested message | `INVALID_SYNTAX` at the tag |
| `0B` for a field that is not a group; `0C` with no group open | `UNEXPECTED_END` at 1; `INVALID_SYNTAX` at 0 |
| A group closed by another number | `MISMATCHED_TAG` at that end |
| `optional int32` sent as 0; not sent | `has_x()` true, `x()` 0; false, and the default |
| `x()` of a proto2 field with the default 41 | 41 when unset |
| A member read when another is set | its default, or null |
| Two runs of a packed field with other fields between them, 1,000 times | all numbers in order |
| `items` and unknown fields in turn, 100,000 of each | all read; the arena holds at most 5 times the bytes of the finished arrays |
| The same, in an arena that was filled with `\xFF` and reset | the same values: nothing old shows through |
| A map entry with a key, an unknown field and a closed enum's number without a name | the entry's bytes are unknown |
| The same entry with a named number before or after the one without a name | the same |
| A nested message with a required field in its second part only | no error |
| A required field missing, at the top, two deep, and in a message of another file | null, `MISSING_KEY`, the input's length |
| 100 levels below the outermost message; 101 | read; `TOO_DEEP` at the tag of level 101 |
| A string `a\xFFb` two deep; the same in a `bytes` field | `INVALID_ENCODING` at the `\xFF`, counted from the outermost start; read |
| An arena with too little room, for every size up to what is needed, with and without `copy` | null, `OUT_OF_MEMORY`, and the arena's top where it was |
| `.copy = true`, then the input overwritten | all strings, bytes and unknown fields as they were |
| `.copy = true` with an error at byte 7 | the place is 7 |
| A `Str` of length 2^31 | `OUT_OF_RANGE` |

### Single cases of encoding

| Case | Expected |
|---|---|
| Fields without presence that are 0, false or empty | left out |
| The float -0.0 without presence | written, since its bits are not 0 |
| Fields with presence that are 0 | written |
| Repeated numbers | packed or one by one, as the schema says; an empty one is left out |
| Unknown fields, at the top and nested | written after the known ones of their message |
| Each scalar with 0, 1, -1 and the type's limits | decodes equal |
| Nested bodies of 0 to 300 and around 16,384 and 2^21 bytes | decode equal, with each length in its shortest form |
| A fixed buffer of every capacity up to the message's size, behind 3 bytes of text | the same bytes when it fits; else `OUT_OF_MEMORY`, and the 3 bytes stay |
| A builder that had failed before | its first error, nothing written |
| A missing required field; a string that is not UTF-8; 101 levels below the outermost; a message that holds itself | `MISSING_KEY`; `INVALID_ENCODING`; `TOO_DEEP`; `TOO_DEEP` |

### The judge

A second reader in the test walks a message with `std::protobuf::Reader` and the same tables. It enters every message that the table names and checks strings, required fields and depth. It has no fast path, no arrays and no merging. Its texts are the samples: each truncation, and at each place a byte replaced by each of the 256 values. For each text, in a heap block of its exact size:

1. Both paths and the judge agree on whether it is right.
2. Both paths give the same error and place.
3. What decodes also encodes, to the same bytes on both paths, and encoding, decoding and encoding again gives them once more.

The judge is needed beside the comparison, since a fault in a shared function shows on both paths alike.

### The shared functions

`is_valid`: texts of 0 to 40 bytes with a two-byte character, or half of one, at each place, in blocks of the exact size. `try_alloc`: all of the room, then one byte. `truncate`: to 0, to the length, in a block and in a fixed buffer.

**By hand:** hover on a generated field and on `decode` in VS Code.

---

## Verification

- **Size:** `git diff main -- lib | grep -E '^\+[^+]' | sed 's/^+//' | grep -cvE '^\s*(//.*|/\*\*.*|\*|\* .*|\*/)?$'`, less the same count for the removed lines (`^-[^-]`), is at most 1,500.
- **While working:** `make test ONLY='std debug'`; after step 5, `make test ONLY='std*'`; after doc comments, `make test ONLY='api*'`. `make test-checked` is not needed, since nothing under `src/` changes.
- **ASan and UBSan:** in `tests/std`, `../../build/release/cove test --filter message --cflag -fsanitize=address,undefined` passes.
- **Both paths in the fixtures:** `grep -c _read_table tests/std/source/protobuf/shop.cove` prints 0. In `old.cove` it prints the number of its messages and map entries.
- `git diff --stat main -- src` prints nothing.

### The benchmark and its target

Two contenders join `bench/compare`:

| What | Pin | How it is built |
|---|---|---|
| upb, Google's C runtime, from protobuf 37.1 (BSD-3-Clause) | the release archive `protobuf-37.1.tar.gz`, 7.7 MB, SHA-256 `860ce50b453364b758cec7edd13d9adbb999e00eca5a535bc5bbe5c0d2e7cb61` | `run.py` compiles upb's C files, without its JSON, text, test and command-line parts, with `-O3 -DUPB_ENABLE_FASTTABLE`, its `third_party/utf8_range/utf8_range.c`, and `cxx/upb.c` |
| prost, the common Rust library (Apache-2.0) | crate `prost` `=0.14.6` in `Cargo.toml` | with the other crates, once `cargo fetch --locked` has put it in cargo's cache; its structs are written by hand with prost's attributes |

upb builds its tables at start from a schema in binary form. The two schemas have 217 and 743 bytes and are string literals in `messages_test.cove`, so the benchmark needs no protoc. The archive goes through `UPB_VERSION`, `UPB_URL`, `UPB_DIR` and `UPB_STAMP` in the `Makefile` after the form of the map tile's ([Makefile:433](../Makefile#L433)), into `bench-deps`, `BENCH_ENV` ([Makefile:324](../Makefile#L324)) and `run.py`'s check ([bench/compare/run.py:158](../bench/compare/run.py#L158)). Its sum joins `protobuf.sha256`. Nothing is vendored.

protobuf's own C++ library is not added. It needs CMake and a pinned Abseil, and takes minutes to build. Its figures below come from the plan's prototype.

The works are `items`, the map tile and one message of 43 bytes, each decoded and encoded, on both paths: twelve rows against each contender. `messages.cove` holds direct modules, and the table rows call `_decode` and `_encode` without the functions. upb runs with strings as views, as std does. The same-answer test compares each side's encoded bytes, decoded by the other. A second test changes the samples some 20,000 times and requires the same answer from upb to whether a message is right, but for numbers that are too long for their field, which std refuses and others cut.

**Target,** on all three works:

- **Direct:** decode and encode in at most 0.8 of the time of the faster of upb and prost.
- **Tables:** decode and encode in at most 0.8 of upb's time.

The prototype, in µs:[^measured]

| Decode | Direct | Tables | upb | protobuf C++ | prost |
|---|---|---|---|---|---|
| `items`, 99 KB | 38 | 55 | 77 | 123 | 287 |
| map tile, 1 MB | 933 | 1,058 | 2,269 | 1,343 | 3,656 |
| schema descriptions, 345 KB | 196 | 252 | 474 | 511 | 1,249 |
| a message with every kind of field, 29 KB | 21.9 | 23.0 | 58 | 42 | – |
| one message of 43 bytes | 0.019 | 0.025 | 0.045 | 0.070 | 0.061 |

| Encode | Direct | Tables | upb | protobuf C++ | prost |
|---|---|---|---|---|---|
| `items` | 27.1 | 48 | 78 | 47 | 56 |
| map tile | 772 | 1,041 | 1,554 | 1,018 | 2,407 |
| schema descriptions | 175 | 276 | 250 | 215 | 575 |
| a message with every kind of field | 13.5 | 20.0 | 28.1 | 15.5 | – |
| one message of 43 bytes | 0.016 | 0.026 | 0.048 | 0.022 | 0.022 |

| Memory after decoding, KB | Both paths | upb | protobuf C++ |
|---|---|---|---|
| `items` | 211 | 231 | 315 |
| map tile | 5,008 | 5,739 | 5,411 |
| schema descriptions | 1,954 | 2,131 | 2,266 |

The schema descriptions and the message with every kind of field need generated modules of thousands of lines, so they join the benchmark with `protoc-gen-cove`.

**If the target is missed:** compare the four points of `### Writing`, the list of inlined functions in `### What both paths share` and the row prediction with the code first. If std still misses it on a work, stop after that step and report.

---

## Documentation Impact

- **`docs/std/protobuf.md`:** a section on messages, with the two programs above as fragments, which `message_test.cove` also runs as tests; the two paths, with their speed and size, and what changing one asks of a program: nothing; the table of fields and accessors; views and `.copy = true`; the arena and hostile input; maps; enums; unknown fields; required fields; merging; errors and places. It says that the generator is still to come. "What is left out" names extensions, reflection and ProtoJSON.
- **`docs/rationale/protobuf.md`:** why two paths and why direct is the default, with the table of their cost; why rows stay on the direct path; why accessors only where they are needed; why an arena; why maps are slices; why backwards; the cost beside upb and prost. Its sentence on faster code that knows the schema (line 57) then links to that section.
- **`docs/std/mem.md`:** `try_alloc`, beside the sentence on the abort. **`docs/std/string.md`:** `Builder::truncate`. **`docs/std/error.md`:** `MISSING_KEY` also stands for a missing required field. **`docs/std/README.md`:** the line of `std::protobuf`, and the arena as an exception to the rule on allocators.
- **`docs/tour/input-output-and-text.md`:** two sentences and a link. **`docs/from-c/text-memory-and-containers.md`:** a row for the structs of nanopb and protobuf-c.
- **`docs/performance.md`, `docs/performance/contenders.md`, `docs/performance/how-it-measures.md`, `bench/CLAUDE.md`:** upb and prost.
- **`docs/releases.md`,** under Unreleased: `std::protobuf::message`, `Arena::try_alloc`, `Builder::truncate`.
- **`ROADMAP.md`:** the runtime is done; the generator is next.
- **`.agents/ssot/protobuf.md`:** the user's decisions of 2027-01-01 as listed above, the plan choices, the figures, and the closed points under Open. **`parsers.md`:** the two departures below. **`inlining.md`:** the functions that are `always_inline`, and why. **`errors.md`, `memory.md`, `benchmarks.md`, `README.md`:** a line each.

`mkdocs.yml` needs no new entry, since the guide and rationale pages exist. The spec does not change.

Departures from the parsers' convention, for `parsers.md`: a decoder allocates, as a tree does, but from an `Arena` only; and the place is a result of `decode`, since there is no reader that could keep it.

Write all prose by [WRITING.md](../WRITING.md).

---

## Potential Challenges

- **A fixture can be wrong in a row or in a line of a direct function.** The comparison of the two paths finds either, and a sample that sets every field to another value finds what is wrong in both.
- **A direct function that is changed without its rows,** or the reverse, would differ without a test. Generated modules are never edited by hand after this plan, and the comparison runs over all of them.
- **The inlined functions look large to clang,** which declines `inline` alone. They need `gnu::always_inline`, as `Reader::field` does (`.agents/ssot/inlining.md`).
- **A debug build inlines them too, without folding.** Direct code is then large and slow. That costs only build time and speed while debugging.
- **A generic function cannot call a static function of a type parameter** (spec 8.7). So there is no `decode<T>`, and each struct has its own `decode`.
- **Several results can be assigned to declared variables or declare the first one,** but not assign the first and declare the second. So `tag` is declared on its own line.
- **A field and a method may not share a name.** That is why the value behind an accessor is `_note`.
- **Names with `__` are not allowed in Cove.** The fixtures avoid them.
- **`std::libc::string` and `std::string` bind the same name.** Import the first `as cstring`.
- **The order of checks decides the error.** The judge compares only right and wrong. The table of cases compares codes and places.
- **Two builds of the same code differ by 2 to 6%.** Compare forms with `-falign-functions=64` before acting on less.
- **Shared files.** Other branches change `error.cove`, `ROADMAP.md`, `parsers.md` and the index pages. Keep each change to its own lines.

---

## Critical Files

- [lib/std/protobuf.cove](../lib/std/protobuf.cove) and [lib/std/protobuf/wire.cove](../lib/std/protobuf/wire.cove): the reader, its errors and places, and the varints.
- [lib/std/json/tree.cove](../lib/std/json/tree.cove): the precedent for a module beside a format's reader.
- [lib/std/string.cove:2010](../lib/std/string.cove#L2010): `Builder`; [`commit`](../lib/std/string.cove#L2546) and `spare` above it.
- [lib/std/mem/arena.cove:219](../lib/std/mem/arena.cove#L219): `alloc`; [`mark`](../lib/std/mem/arena.cove#L666) and [`reset`](../lib/std/mem/arena.cove#L698).
- [lib/std/error.cove:77](../lib/std/error.cove#L77): the shared codes.
- [tests/std/source/protobuf_test.cove](../tests/std/source/protobuf_test.cove) and [tests/std/source/protobuf/cases.cove](../tests/std/source/protobuf/cases.cove): the form of the tests.
- [bench/compare/source/protobuf_test.cove](../bench/compare/source/protobuf_test.cove): `items` and the tile, whose helpers the new test shares.
- `.agents/ssot/protobuf.md`, `.agents/ssot/generated-modules.md`, `.agents/ssot/parsers.md` and `research/protobuf.md`.
- The protocol: <https://protobuf.dev/programming-guides/encoding/>, <https://protobuf.dev/programming-guides/field_presence/>, <https://protobuf.dev/programming-guides/enum/>.

---

## Non-Goals

- **`protoc-gen-cove`, `import generate proto`, ProtoJSON,** and how a file's path is chosen. The later links.
- **A path for each message, or a third path between the two.** A file has one path.
- **Google's conformance suite.** It needs a program built from its own schema, so it comes with the generator.
- **Typed access to extensions, and `MessageSet`.** Extensions are kept as unknown fields.
- **Merging two messages by a call.** Decoding two parts laid end to end merges them.
- **Descriptions of messages at run time, and access to a field by its name.**
- **Growing a decoded array in place.** A program fills a `List` and assigns its slice.
- **Copying only the strings.** `.copy = true` copies the input whole, so there is no second decoder.
- **Decoding nested messages only when they are asked for.** `Reader` does that.

---

## Notes

[^size]: Counted as the conventions lay code out, the prototype has about 1,240 lines. They hold everything above but the `assert` on views of the builder's memory.
    28 of them are the test for UTF-8, which goes into `utf8::is_valid` in place of 17. The large functions must be split to follow the conventions, about 60 lines. The two functions in other modules take about 20. That gives some 1,300, and the budget adds 15%.
    About 65 functions, most of them private, with 15 to 20 lines of doc comment each, and the blank lines give some 3,000 lines in all.

[^share]: By the same count, a prototype with tables alone had about 1,180 lines, and the one with both paths has about 1,240. An earlier prototype of the direct path had helpers of its own for each kind and its own encoder, and was slower to encode than the tables on two works of four.
    Three other designs were set aside. Two modules per `.proto` file, one for each path, would have to be kept in step. Function pointers in `_Table` would let a message on tables reach a direct one's functions, but would cost a test per nested message on the table path, and the tests could no longer walk the rows of a direct module. A direct module without rows would need its own search for required fields, its own code for groups and unknown enums, and a second description for ProtoJSON.

[^smaller]: Each of these was built and measured alone. The size is that of the object file of `descriptor.proto`.

    | Done by a call instead of inline | Smaller by | Worst effect |
    |---|---|---|
    | reading varints longer than one byte | 11% | `items` decoded 14% slower |
    | reading strings | 6% | the tile decoded 4% slower |
    | reading nested messages | 13% | the descriptions decoded 11% slower |
    | writing strings | 7% | `items` encoded 15% slower |
    | writing nested messages | 19% | the descriptions encoded 27% slower |
    | writing varints longer than one byte | 6% | `items` encoded 17% slower |

    Only lengths above 127 read by a call came close to free, 8% smaller. It made decoding the tile 3% slower in two runs of two, and decoding `items` 1 to 10%.

[^arena]: With an allocator, every message would need a generated `free`, and a program that replaced a decoded string by one of its own would have to say who frees what. The parsers' `text(&arena)` already takes an arena for the same reason. Every fast C and C++ implementation uses one.
    Decoding with `malloc` and freeing afterwards took 1.5 to 1.9 times as long as the arena: 32 ns against 16 for the message of 43 bytes, 73 µs against 50 for `items`, and 1.50 ms against 0.92 for the tile.

[^measured]: Measured on 2027-01-01, on a Ryzen 9 7900 with clang 20, in the release profile. Each work ran alone on one core, and the best of several rounds counts. Two runs of one program differ by up to 6%.
    The others were upb 37.1 with its fast tables and strings as views; protobuf C++ 37.1 with an arena; prost 0.14.6. `bench/compare` interleaves the sides, so its figures may be higher.
    Both paths were compared with each other and with protobuf C++ on random messages of its proto2 and proto3 test schemas, on `items`, the tile and the descriptions, each changed in one or two bytes or cut short, some 70,000 texts. The paths never differed in a value, an encoded byte, an error or a place. What both they and C++ accepted always gave the same message again. Under 1% of the texts were refused by both paths and accepted by C++. In the same test of the earlier prototype with tables alone, each of those had a varint of more than 64 bits, or a tag of more than 32, which C++ cuts and std refuses; here they were not sorted again. Required fields were tested on the tile, and on messages that lack some. About 4,000 texts also ran under ASan and UBSan without a report.
    Builders of every capacity gave the same bytes or the same failure on both paths, also for an `Order` whose `Line` has the other path.
    If the prototype still exists, it is in `/tmp/claude-1000/s/748794610763/scratchpad/plan-protobuf-messages/rev2`: `w/source/message.cove`, the generator `gen3.py`, and the example in `ex/`. The plan does not depend on it.

---

## Implementation Notes

- **The targets hold on eleven rows of twelve. The user accepted the twelfth on 2027-01-01.** Direct code takes 0.41 to 0.54 of the time of the faster of upb and prost on five of its six rows, and tables 0.50 to 0.75 of upb's on all six. Encoding one item takes direct code 12.6 ns and prost 13.2, 0.95 where 0.8 was wanted, and between 0.91 and 0.95 in each of seven runs. In the plan's prototype prost took 22 ns for its message of 43 bytes.
- **`docs/performance/results.md` is unchanged.** The full `make bench-compare` and the full `make test` are the coordinator's, as this run's rules say.
- **The size.** `lib/` grows by 1,157 lines of code net, of 1,500 allowed, and 2,778 in all, of 3,400 allowed. Nothing under `src/` changes.
- **The module is the prototype, rewritten to the conventions,** with these differences:
    - An array's capacity is judged by its pointer, not its length. An entry of a map of a closed enum that is taken out again leaves an array that may be empty, and by its length each such entry would take new room. With many of them, the prototype needed time and memory that grew with their square.
    - `_read_long_tag` refuses a tag of 32 set bits, which the prototype compared with the row that ends the table.
    - A required message or group has no bit in `_has`, since its pointer tells.
    - A map's value has `_REQUIRED` in its row when its message type has required fields of its own, which is a promise of the generated code.
- **`Builder::truncate`** has the plan's `assert`. Without asserts, a length past the text is the builder's failure `OUT_OF_RANGE`.
- **A field number of 2^28 or more** is written `536870911U << 3`. Without the `U`, the shift passes `int`, as UBSan found.
- **`utf8::is_valid`** has no `#pragma clang loop unroll(disable)`. With it, writing `twitter.json` as JSON took 4% more time or worse, above the 3% allowed. Without it, the best times of 9 and 7 rounds lie between 3.6% less and 1.9% more than before, and two copies of the old code differ by as much.
- **The enumerators for generated code** start with `_`, as `docs/std/README.md` asks of an internal enum's. The plan listed them without it.
- **The benchmark.** upb is timed with texts as views and without its check for required fields, which std makes. The test of damaged messages turns the check on, and upb and std agree on every one, so no exception was needed for long varints.
- **The fixtures** were written by a generator kept outside the repository. `protoc-gen-cove` replaces them. Each of 25 faults put into the module on purpose made one of its tests fail.
- **The audit** found three things that blocked, in its first round:
    - On the table path, an entry of a map of messages went to the unknown fields when a closed enum anywhere in its message had no name. The rule is now that an entry is taken out only when its own value is a closed enum, which its table says. `d.unnamed` has one reader, `read_by_row`, and such an entry holds no message that could set it. `Old` has a map of messages with closed enums for it, and the case `a closed enum without a name in a message in a map` failed before.
    - `Builder::truncate` was silent without asserts. `giving_up_the_text_after_more_than_there_is_is_an_error` failed before.
    - The enumerators had no `_`, as said above.
- **A tag with the number 0 and wire type 4 in a group** gives `INVALID_SYNTAX`, as `Reader` does, and not `MISMATCHED_TAG`. The case `a tag of 0 and wire type 4 in a group` failed before.
- **An unknown group's levels** count with those of the messages around it, so that `decode` and `Reader` draw the same line. The plan counted them from the group's own start, and a message that `Reader` refuses was read. `unknown_groups_count_as_levels` failed before.
- **Not done by hand:** the hover on `order.` in VS Code.
