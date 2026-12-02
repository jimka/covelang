# C Declaration Records — Implementation Plan

## Overview

The header reader (`src/sema/c_headers.cpp`) keeps less of each C declaration than libclang reports, so later stages guess. This plan keeps, in `CName`, `TagInfo` and both caches, what libclang says and the decisions need:

- **What a name is.** `CName` has no declaration kind, so `first_pair.swap()` on a header's `static struct cpair first_pair` copies the global into a temporary and the method changes the copy, silently ([src/sema/check_impl.cpp:17](src/sema/check_impl.cpp#L17)). A macro whose expansion is an lvalue, `#define FIRST (g_pairs[0])`, is copied the same way.
- **Attributes.** `noreturn` is read from pretty-printed text ([src/sema/c_headers.cpp:637](src/sema/c_headers.cpp#L637)). libclang 18 prints `[[noreturn]]` as `[[_Noreturn]]` and does not show `[[gnu::noreturn]]` at all, so a mock of such a function is allowed ([src/sema/tests.cpp:276](src/sema/tests.cpp#L276)).
- **The spelling of a type Cove does not model.** `convert_unqualified` returns the one unknown type and drops `_Float16` ([src/sema/c_headers.cpp:1003](src/sema/c_headers.cpp#L1003)). Plan `unknown-reasons` (G) builds its reasons on this record.
- **Command-line macros.** A `-D` macro has no file, so the reader neither types nor binds it ([src/sema/c_headers.cpp:698](src/sema/c_headers.cpp#L698)): `cove check --cflag -DBUF=64` on `f(BUF)` with `[[exact]] int x` says it cannot tell the argument's type.
- **The defining place of a tag.** One `TagInfo` per USR (`c:@S@node`) is shared by the whole program ([src/sema/c_headers.cpp:1090](src/sema/c_headers.cpp#L1090)), so two headers that define `struct node` differently give `'struct node' has no member named 'y'` on valid C, and a module whose C file only declares a tag uses the members another module's header gives it, which its C does not see.

It touches the header reader and its caches, the checker's receiver rule, mocks, `TypeTable`, and the places that look up a C tag by name. **Size budget (hard):** `src/` may grow by at most **265 code lines** net, about **380** with comments and blank lines, counted by `## Verification`'s formula. The estimate is about 285 added and 45 removed.[^budget] Tests and documents are not counted.

---

## Architecture Decisions

### One record per C declaration, filled from libclang once

Every fact below is read where the reader already reads the declaration (`record`, `tag_of`, `type_macros`, `read_answer`), stored in `CName`, `TagInfo` or `MacroAnswer`, and written to the header cache (`write_entries`/`read_entries`) or the answers cache (`encoded`/`decoded`). Consumers read the record and never re-derive it.[^precedent] Where libclang's cursor API does not expose a fact, a probe asks clang in C, as the macro type probes and the role probes already do.

### `CName::kind` replaces `is_macro`

`CName` gets `CKind kind`, set from the cursor kind: `TypedefDecl` → `Typedef`, `FunctionDecl` → `Function`, `VarDecl` → `Variable`, `EnumConstantDecl` → `Constant`, `MacroDefinition` → `Macro`. A name a macro call statement declares (`MacroAnswer::Declared`) gets `Variable` or `Function` from its cursor. `is_macro` is deleted and every reader tests `kind == CKind::Macro`.

### The receiver rule asks whether C can take the address

`x.m()` passes `&x` when `x` is an lvalue (spec 3.4 step 6). For C names the rule becomes:

| Receiver | Today | After |
|---|---|---|
| `first_pair` (a header's variable) | copied | `&first_pair` |
| `FIRST` with `#define FIRST (g_pairs[0])` | copied | `&FIRST` |
| `ONE` with `#define ONE 1` | copied | copied |
| `PAIR_AT(i)` with `#define PAIR_AT(i) (g_pairs[i])` | copied | `&PAIR_AT(i)` |
| `GET()` with `#define GET() (make_pair())` | copied | copied |

- `names_variable` counts a C name of kind `Variable` as a variable, so the swizzle and spread sites that call it ([src/sema/check_expr.cpp:1085](src/sema/check_expr.cpp#L1085), [check_expr.cpp:1120](src/sema/check_expr.cpp#L1120), [check_compose.cpp:291](src/sema/check_compose.cpp#L291)) treat a C global as a variable too. A macro stays no variable there, since its expansion may have side effects.
- An object-like macro is an lvalue receiver when `static __typeof__(&(X)) __cove_addr_X;` is valid, a third probe beside the two `type_macros` writes: C's `&` takes exactly a function designator or an lvalue that is not a bit-field (C23 6.5.3.2). The answer is `CName::addressable`.[^addr-probe]
- A macro call is an lvalue receiver when the value question also holds `__typeof__(&(<call>)) *__cove_address__;` and libclang finds it valid: `MacroAnswer::addressable`, copied to `Expr::addressable` by `macro_call_type`.
- `is_lvalue` ([src/sema/check_impl.cpp:36](src/sema/check_impl.cpp#L36)) reads `names_variable`, `CName::addressable` for a macro name and `Expr::addressable` for a call.

The printed address stays `&x`: an lvalue's outermost operator binds at least as tightly as unary `&`, so `&FIRST` reads as `&(FIRST)`.[^address-print]

### `noreturn` is asked of clang, for mocked C functions only

`is_noreturn` and `CName::noreturn` are deleted. When a test mocks a C function, `mock_refusal` asks a question:

```c
int __cove_returns__(void) {
    sensor_park((*(__typeof__(int) *)0));
}
```

parsed without `-w` and with `-Wreturn-type` appended. clang 18 warns `non-void function does not return a value` exactly when the call can return, whatever spelling, macro or `[[gnu::noreturn]]` made it noreturn.[^noreturn] The diagnostic text is matched in full, as `read_roles` matches libclang 18's texts. That is exact: the warning is clang's own flow analysis of the call, and a clang that rewords it fails a test rather than answering wrong, since `test_mocks.sh`'s allowed rows (`sensor_twice`) are then refused. If the question has an error of its own, Cove cannot tell, and the mock is refused with libclang's error.

| Header declaration | Answer | `mock` |
|---|---|---|
| `void sensor_fatal(void) __attribute__((noreturn));` | no warning | refused: it does not return |
| `[[noreturn]] void sensor_halt(void);` | no warning | refused |
| `[[gnu::noreturn]] void sensor_park(void);` | no warning | refused (allowed today) |
| `int sensor_twice(int id);` | the warning | allowed |

### An unknown type keeps its C spelling

`SemType` gets `std::string spelling`, part of its interning key: for an unknown type a C declaration gives, the type as libclang spells it, unqualified (`_Float16`, `__float128`, `_Complex int`); empty for every other type. `TypeTable::unknown(std::string spelling = "")` interns one unknown per spelling; `is_unknown` is unchanged. `write_type` appends it to its `type` line and `read_type` reads it back, so both caches keep it. `c_type_spelling` and `c_declaration` print an unknown's spelling when it has one, so a question can write a stand-in of that type. Messages are left as they are: plan G decides how a reason-bearing unknown is reported.

### Command-line macros are `#define` lines of the C file libclang reads

The reader turns the `-D` and `-U` flags into the lines clang itself would put in its command-line buffer, writes them before the headers of every C file libclang reads (`context_source`, `assert_file`), and leaves the flags out of libclang's arguments.[^command-line] The C compiler keeps the real flags.

| Flags | Lines |
|---|---|
| `-DBUF=64` | `#define BUF 64` |
| `-DDEBUG` | `#define DEBUG 1` |
| `-D 'SQ(x)=((x)*(x))'` | `#define SQ(x) ((x)*(x))` |
| `-UNDEBUG` | `#undef NDEBUG` |

Their macros are then ordinary macros of the in-memory file: shaped from their tokens, typed by the probes, with uses and roles. `read_declaration` puts a macro defined in those lines into a new entry, `COMMAND_LINE`, with `CName::command_line` set and directive 0. `read_exports` makes that entry visible in the module, and `find_in_c_file` and `replacing_macro` search it after the headers. A module with no header and no preprocessor line gets a C file when the flags define a macro, so every module sees them. `Program::predefined_macros` and its `pmacro` cache lines keep only clang's predefined macros, which have no file. The collision message says `a '-D' flag defines it as a macro` for a command-line macro and `the C compiler predefines it` for the others ([src/sema/names.cpp:290](src/sema/names.cpp#L290)).

### A C tag means what the module's C file reads

A module's tags are those of its own C file, as the per-module C visibility decision (2026-11-30) has it for names and tags, and C's meaning follows from that file.[^tag-unit]

- **A definition** gets a TagInfo of its own, keyed by USR and definition place, `c:@S@node /usr/include/a.h:3:8`. The first definition of a kind and name is the one `TypeTable::c_tag` shares with Cove code that names a tag no C file declares; a later definition at another place is a `TypeTable::distinct_c_tag`, with its own members.
- **A declaration only**, in a parse that holds no definition of the tag, maps to one TagInfo per USR, `TypeTable::declared_c_tag`, with `c_declared_only` set and no members. Its `c_definitions` lists the places of every definition of that kind and name the program reads.
- **Type identity.** `same_type` ([src/sema/types.cpp:875](src/sema/types.cpp#L875)) counts a declared-only C tag and any C tag of the same kind and name as one type. This is C's rule for a tag declared in one translation unit and defined in another (C23 6.2.7), so a `struct node *` passes between modules as in C.
- **Use.** A member access, `sizeof` or `alignof` of a declared-only C tag is Cove's error: `'struct node' is incomplete here: this module's C file declares it but does not define it; 'a.h' and 'b.h' define it (spec 2.4)`, or `…; no header of the program defines it`. The files are named by their last path component, as `file_name` in names.cpp does.

| Program | In each module |
|---|---|
| modules a and b both import `node.h`, which defines `struct node` | one TagInfo, complete in both |
| module a imports `a.h`, `struct node { int x; };`; module b imports `b.h`, `struct node { int y; };` | a's has `x`, b's has `y` |
| module c imports `c.h`, `struct node;` only, beside a and b | incomplete in c: `p->x` is the error naming `a.h` and `b.h`; passing c's `struct node *` to a's function passes |
| only `a.h` defines it; c imports only `c.h` | incomplete in c, as c's translation unit reads it |

`CDeclarations::tags` maps a tag key to `CTag { uint32_t directive; TagInfo *tag; }`, so each module's C file records which TagInfo it means. `c_tag_in(module, kind, name)` returns that TagInfo through `find_in_c_file`. Every lookup of a C tag by name from Cove code goes through it before falling back to `TypeTable::find_c_tag` or `c_tag` for a tag no C file declares. The header cache writes a distinct or declared-only tag with a flag, each USR key on its `usr` line, the tag's index on each `ctag` line, and a `cdef <tag> <line> <col> <file>` line per entry of `c_definitions`.

---

## Public API

```cpp
// src/sema/c_headers.h
enum class CKind : uint8_t { Typedef, Function, Variable, Constant, Macro };

struct CName {
    const SemType *type = nullptr;
    bool must_use = false;
    CKind kind = CKind::Variable;       // replaces is_macro; noreturn is gone
    bool addressable = false;           // a macro whose expansion C can take the address of
    bool command_line = false;          // a macro a -D flag defines
    // ... the other fields unchanged
};

struct CTag {
    uint32_t directive = 0;             // as CName::directive
    TagInfo *tag = nullptr;
};
// CDeclarations::tags: std::unordered_map<std::string, CTag>

enum ExtraEntry : uint8_t { OWN_DEFINES, OWN_INCLUDES, COMMAND_LINE, EXTRA_ENTRIES };

/** The TagInfo `module`'s C file means by `struct name` (or union, enum); null when its C file declares none. */
TagInfo *c_tag_in(const Module &module, TagKind kind, const std::string &name);

struct MacroAnswer {
    // ... unchanged fields
    bool addressable = false;  // `__typeof__(&(<call>)) *__cove_address__;` is valid
    bool falls_off = false;    // the returns question: clang warns that control reaches its end
};

class CReader {
public:
    /** Whether the C function `name` of type `function` can return, asked in `module`'s C file (spec 7.9). */
    const MacroAnswer &returns(const Module &module, const std::string &name, const SemType *function);
};

// src/sema/types.h
struct SemType { /* ... */ std::string spelling; };     // Unknown: the C type's spelling, or empty
const SemType *TypeTable::unknown(std::string spelling = "");
TagInfo &TypeTable::distinct_c_tag(TagKind kind, const std::string &name);  // not shared by name
TagInfo &TypeTable::declared_c_tag(TagKind kind, const std::string &name);  // declared only, not shared by name
struct TagInfo { /* ... */ bool c_declared_only = false; std::vector<CPlace> c_definitions; };

// src/parse/ast.h
struct Expr { /* ... */ bool addressable = false; };   // a macro call whose value C can take the address of

// src/sema/tests.h
void check_mock(Program &program, const Module &module, const Expr &call, const Decl *caller);
```

---

## Internal Structure

The command-line source, one line per flag in order:

```cpp
/** The lines clang's command-line buffer holds for the -D and -U flags of `cflags`, after `#line 1 "<command line>"`. */
std::string command_line_source(const std::vector<std::string> &cflags);
```

A flag's value may be joined (`-DX=1`) or the next argument (`-D X=1`); `=` ends the name, and a name followed by `(` keeps its parameter list. The reader's constructor builds `_command_line` from `cflags` and pushes neither the flag nor its separate value into `_args`. `_command_lines`, the number of lines the text holds, offsets every in-memory line the reader computes: `note_inclusion`'s header-line test, `context_source`'s `first_line` and `directive_at` through `_starts`.

`tag_of` after the change:

```cpp
std::string usr = take(clang_getCursorUSR(declaration));
CXCursor definition = clang_getCursorDefinition(declaration);
// with a definition at `place`: _tags[usr + " " + place], made on first sight: c_tag(kind, name) when no
// definition of that kind and name was read before, else distinct_c_tag; its place goes to the c_definitions of
// the declared-only tag of the same kind and name, if any
// without one: _tags[usr], a declared_c_tag made on first sight, whose c_definitions get every definition read
```

`_definitions` (the definition places read per kind and name) is reader state, which fills a declared-only tag's `c_definitions` whichever comes first; `read_entries` restores the lists from the `cdef` lines.

---

## Ordered Implementation Steps

1. **`CKind`.** In [src/sema/c_headers.h:21](src/sema/c_headers.h#L21) replace `is_macro` and `noreturn` by `kind` as in `## Public API`, and fix every aggregate initialization (`record`, `read_entries`, the `c_locals` in [src/sema/resolve.cpp:1564](src/sema/resolve.cpp#L1564)). In `read_answer` give each `Declared` its cursor's kind. Replace each `is_macro` read (`check_expr.cpp:67`, `check_type.cpp:161`, `index.cpp:99,1073,1127`, `extract.cpp:84,457`) with `kind == CKind::Macro`. Check: `grep -rn 'is_macro\|\.noreturn\|->noreturn' src/` finds nothing.
2. **The header cache's entry line.** In `write_entries` and `read_entries` write `kind` in place of `is_macro`'s implied word value and drop the `noreturn` field; add `addressable` and `command_line` after `system`. ARCHITECTURE.md item 6 lists the fields.
3. **`noreturn` question.** Delete `is_noreturn`. Add `CReader::returns`: the snippet above, each parameter as `(*(__typeof__(<c_declaration(param, "")>) *)0)`, asked with a new `warnings` flag of `HeaderReader::ask` and `question_unit`. With the flag, the unit's arguments are `_args` without its last `-w`, then `-Wreturn-type`, then `ROLE_FLAGS`, and a unit kept for another flag value is not reparsed. `read_answer` sets `falls_off` for a diagnostic in `QUESTION_FILE` whose text is exactly `non-void function does not return a value`, at any severity, and leaves it out of `problem`. `encoded`/`decoded` write `addressable` and `falls_off` on the `result` line. `check_mock` gains `module`; `mock_refusal` refuses a `Function` when `problem` is set (`Cove cannot tell whether it returns: with stand-ins for its arguments, C reports "<problem>"`) or `falls_off` is false (`it does not return`). Check: `grep -n 'is_noreturn' src/` finds nothing.
4. **Addressable.** In `type_macros` write the third probe for each object-like macro, recognize its prefix `__cove_addr_` in `visit_probe`, and keep the valid ones in `_macro_addressable`, which `record` reads. In `macro_call_type` ([src/sema/check_macros.cpp:96](src/sema/check_macros.cpp#L96)) add the address line to the snippet and set `call->addressable`; `read_answer` sets `answer.addressable` from a valid `__cove_address__` and still takes the value from `__cove_result__` by name. Update `names_variable` and `is_lvalue` as decided.
5. **Unknown spelling.** Add `SemType::spelling` to `TypeTable::make`'s key ([src/sema/types.cpp:388](src/sema/types.cpp#L388)), give `unknown` its parameter, and return `_types.unknown(take(clang_getTypeSpelling(type)))` from each unknown exit of `convert_unqualified`. `write_type` ends its line with ` <spelling>` (nothing when empty); `read_type` reads the rest of the line after `bits`. `c_type_spelling` and `c_declaration` print a non-empty spelling for an unknown.
6. **Command-line macros.** Add `command_line_source`, `_command_line` and `_command_lines` to `HeaderReader` ([src/sema/c_headers.cpp:133](src/sema/c_headers.cpp#L133)); prefix `context_source` and `assert_file`'s source with it; offset the line computations. `context` ([src/sema/c_headers.cpp:1403](src/sema/c_headers.cpp#L1403)) keeps a C file when `_command_line` is not empty and adds the text to its key. In `read_declaration` send a cursor of `_own_file` on a line up to `_command_lines` to `COMMAND_LINE` with `command_line` set. Add `COMMAND_LINE` to `read_exports`' own-entry loop, to `find_in_c_file` and to `replacing_macro`'s search after the headers. Change `macro_collision_message`'s fallback. Check: the `g3b` row below.
7. **Tags.** Add `CTag`, `c_tag_in`, `TypeTable::distinct_c_tag` and `declared_c_tag`, and the two TagInfo fields. In `same_type` count a declared-only C tag as the same type as a C tag of its kind and name. In `lookup_unpromoted` and `sizeof_type` report a declared-only C tag's member access, `sizeof` or `alignof` with the message above. Rework `tag_of` as in `## Internal Structure`, and record `CTag{directive, &tag}` in `read_declaration` for a tag with a name of its own (`tag.name == c_tag_key(tag.kind, name)`). Update the readers of `CDeclarations::tags` values (`check_c_tag`, `bringing_line`, `merge`, `merge_reexported`, `drop_unlisted`'s erase, `write_entries`/`read_entries`). Route `lower_tag` ([src/sema/check_type.cpp:331](src/sema/check_type.cpp#L331)), `struct_reference_type` ([src/sema/lookup.cpp:96](src/sema/lookup.cpp#L96)), `lookup.cpp:425`, `collect_impls.cpp:186`, `names.cpp:69` and `index.cpp:523,790,935` through `c_tag_in` first. The cache's `tag` line gains a distinct flag, `ctag` its tag index. Check: `grep -rn 'find_c_tag' src/sema/` lists only fallbacks after `c_tag_in`.
8. **Tests** (rows of `## Expected Behaviour`), then the documents of `## Documentation Impact`, ARCHITECTURE.md items 4 and 6, and `.agents/ssot/c-headers.md`.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `src/sema/c_headers.h` |
| Modify | `src/sema/c_headers.cpp` |
| Modify | `src/sema/types.h`, `src/sema/types.cpp` (with `c_type_spelling` and `c_declaration`) |
| Modify | `src/sema/check_impl.cpp`, `src/sema/check_macros.cpp`, `src/sema/check_expr.cpp`, `src/sema/check_type.cpp` |
| Modify | `src/sema/tests.h`, `src/sema/tests.cpp` |
| Modify | `src/sema/resolve.cpp`, `src/sema/lookup.cpp`, `src/sema/collect_impls.cpp`, `src/sema/names.cpp`, `src/sema/index.cpp`, `src/sema/extract.cpp` |
| Modify | `src/parse/ast.h` |
| Create | `tests/run/c_lvalue_receivers/` (`main.cove`, `pairs.h`, `expected.txt`) |
| Create | `tests/run/c_tag_definitions/` (`main.cove`, `a.cove`, `b.cove`, `c.cove`, `a.h`, `b.h`, `c.h`, `expected.txt`) |
| Create | `tests/diagnostics/c_tag_definitions/` (`main.cove`, `a.cove`, `c.cove`, `a.h`, `b.h`, `c.h`, `expected.txt`) |
| Modify | `tests/project/test_mocks.sh`, `tests/project/test_c_header_cache.sh`, `tests/project/test_c_names.sh` |
| Modify | `docs/spec.md`, `docs/rationale.md`, `ARCHITECTURE.md`, `.agents/ssot/c-headers.md`, `.agents/ssot/tests.md` |

---

## Expected Behaviour

| # | Input | Result | Test |
|---|---|---|---|
| 1 | `first_pair.swap();` on a header's `static struct cpair first_pair = {1, 2}` with an impl `swap` | emits `main__cpair__swap(&first_pair)`; the program prints `2` | run |
| 2 | `FIRST.swap();` with `#define FIRST (g_pairs[0])` | `&FIRST`; `g_pairs[0]` changes | run |
| 3 | `ONE.twice()` with `#define ONE 1` and `impl int { int twice() }` | copied: `(int[1]){ ONE }` | run |
| 4 | `PAIR_AT(1).swap();` with `#define PAIR_AT(i) (g_pairs[i])` | `&PAIR_AT(1)`; `g_pairs[1]` changes | run |
| 5 | `GET().swap();` with `#define GET() (make_pair())` | copied | run |
| 6 | `first_vec.xy` on a header's `float<4>` global | no temporary, as for a Cove global | run |
| 7 | `cove check --cflag -DBUF=64` on `f(BUF)`, `int f([[exact]] int x)` | passes | project (`test_c_names.sh`) |
| 8 | `--cflag -DBUF=64u`, same call | the [[exact]] error for `unsigned int` | project |
| 9 | `--cflag '-DSQ(x)=((x)*(x))'`, `int k = SQ(3);` then `k.` in the index | `SQ(3)` typed `int` | project |
| 10 | `--cflag -DBUF=64`, `int BUF = 0;` | error ending `a '-D' flag defines it as a macro, which replaces it in the generated C` | project |
| 11 | `--cflag -DBUF=64` in a program whose module has no `import c` and no `#define` | 7's result | project |
| 12 | `--cflag -DBUF=64 --cflag -UBUF`, `f(BUF)` | `'BUF' is not declared` | project |
| 13 | `mock(sensor_park, fake)` with `[[gnu::noreturn]] void sensor_park(void);` | `cannot mock 'sensor_park': it does not return` | project (`test_mocks.sh`) |
| 14 | the existing `exit`, `sensor_fatal`, `sensor_stop`, `sensor_halt` rows | unchanged | project |
| 15 | `mock(sensor_twice, fake)` under `--cflag -Werror --cflag -Wno-return-type` | allowed | project |
| 16 | `mock(take_half, fake)` with `void take_half(_Float16 h);` | allowed: the stand-in is `(*(__typeof__(_Float16) *)0)` | project |
| 17 | 13 and 16 again from the caches | same | project (`test_c_header_cache.sh`) |
| 18 | modules a (`a.h`: `struct node { int x; };`) and b (`b.h`: `struct node { int y; };`), each reading its member | passes and prints both values | run |
| 19 | 18 from the header cache | same | project (`test_c_header_cache.sh`) |
| 20 | module c (`c.h`: `struct node;` only) passing a `struct node *` to a's function | passes | run |
| 21 | in module c, `p->x` and `sizeof(struct node)` | `'struct node' is incomplete here: this module's C file declares it but does not define it; 'a.h' and 'b.h' define it (spec 2.4)`, twice | diagnostics (`c_tag_definitions`) |
| 22 | only `a.h` defines it, module c reads `p->x` | the same error naming `a.h` | diagnostics |
| 23 | `typedef struct sqlite3 sqlite3;` in every header, `impl sqlite3 { void close() }`, `db.close()` | passes: no module reads its members | run |

---

## Verification

- `make` builds with clang-tidy as the gate; `make test` through the guarded wrapper passes with the rows above.
- `grep -rn 'is_macro\|is_noreturn\|\.noreturn\b' src/` finds nothing.
- `cove emit` of row 1 shows `&first_pair` in `cove-out/main.c`.
- Size: `git diff -U0 feature/editor-accuracy-debugger -- src/ | grep -E '^[+-]' | grep -vE '^(\+\+\+|---)' | grep -vE '^[+-]\s*($|//|/\*|\*)'` lists the counted lines. The `+` lines minus the `-` lines must stay at or below 265, and all `+` lines minus all `-` lines, comments and blank lines included, near 380.

---

## Documentation Impact

- `docs/spec.md`:
    - 2.4, the name rules: a macro that a `-D` flag defines is a visible C name of every module, typed like a `#define` of the file; a `-U` flag removes it.
    - 2.4, after the visibility bullets: a C tag means the definition the module's C file reads; two headers may define a tag of one name differently, each module seeing its own; where the module's C file only declares it, it is incomplete, and a member access or `sizeof` of it is an error that names the headers defining it; pointers to it pass to modules that define it, as in C.
    - 3.4 step 6: a C variable is an lvalue; a macro, or a call of one, is an lvalue when C can take the address of its expansion.
    - 7.9's error list: "a function that does not return, as clang reads its declaration, whatever attribute or macro says so".
- `docs/rationale.md`: the C headers section gains "what libclang reports is kept": kind, address, `noreturn` by a question, spellings, `-D` macros, tags per definition; cost one probe line per macro and one question per mocked C function.
- `docs/from-c.md`: the C-patterns row for `-D` flags: typed as in C.
- `ARCHITECTURE.md` item 4 (the receiver rule) and item 6 (the records, the `COMMAND_LINE` entry, the cache lines).
- `.agents/ssot/c-headers.md`: remove the gap "a `-D` macro in a program where no module has a C file"; add the plan choices (command-line lines, tag identity per definition and incomplete declared-only tags, the `noreturn` question).
- `.agents/ssot/tests.md`: mocks refuse a C function clang reads as not returning.

---

## Potential Challenges

- `TypeTable::make`'s key grows by a string: interning stays a map lookup; the string is empty for every type but C unknowns.
- A probe line per object-like macro grows the probe parse by a third; `std::libc` has about 2000 such macros, cheap declarations.
- `-D` values with quotes (`-DNAME="x"`): the flag text after `=` is the replacement list as the shell passed it, as clang reads it.
- The returns question parses without `-w`: header warnings appear in its diagnostics and are ignored, since only `QUESTION_FILE`'s are read.

---

## Critical Files

- [src/sema/c_headers.cpp](src/sema/c_headers.cpp): `record` (763), `read_declaration` (698), `type_macros` (903), `tag_of` (1090), `read_entries` (1622), `write_entries` (1858), `read_answer` (2035), `ask` (2103), `question_unit` (2000). `is_must_use` (the attribute-cursor precedent) and `read_roles` (the fixed-text precedent).
- [src/sema/check_impl.cpp:17](src/sema/check_impl.cpp#L17): `names_variable`, `is_lvalue`, `receiver_kind`.
- [src/sema/tests.cpp:276](src/sema/tests.cpp#L276): `mock_refusal`.
- [src/sema/check_macros.cpp:96](src/sema/check_macros.cpp#L96): `macro_call_type`, `question_argument` (stand-ins).
- [src/sema/types.cpp:388](src/sema/types.cpp#L388): `make`, `unknown`, `c_tag`.

---

## Non-Goals

- Messages for unknowns with a spelling, and warnings where an unknown decides something: plan G.
- Macros per definition and place, and the lines a macro's record applies from: `macro-definitions`, which builds on these records.
- Binding clang's predefined macros as visible names: the C compiler answers them (spec 2.4 rule 5), and libclang's predefines are clang's, not the configured compiler's.

---

## Notes

[^budget]: Estimate by step: `CKind` and its readers +30 −10; the cache line ±6; the returns question +45 −15; addressable +25; spelling +17; command-line macros +55; tags, incomplete declared-only tags and their message +95 −10; total about +285 −45.

[^precedent]: Precedent: `must_use` is read from libclang's `WarnUnusedResultAttr` child cursor in `record` and cached on the entry line; `uses` and `roles` were added the same way by checked-macro-calls. This plan widens the record rather than adding lookups beside it.

[^addr-probe]: Checked with libclang 18: `__typeof__(&(gp))` and `__typeof__(&((gp.x)))` are valid, while `&((f()))`, `&((gb.b))` for a bit-field and `&((1))` are invalid declarations (`clang_isInvalidDeclaration`). `__typeof__` does not evaluate its operand, so the probe has no effect.

[^address-print]: An lvalue is a primary expression, a postfix expression (`a[i]`, `p->f`, `s.f`, a compound literal) or `*p`, each binding at least as tightly as unary `&`, so the expansion of `&FIRST` groups as `&(…)` without new parentheses.

[^noreturn]: Checked with clang 18 and `-std=c23`: `int t(void) { h(); }` warns only when `h` returns; `[[gnu::noreturn]]` silences it although libclang shows no attribute cursor and no attribute in the type's spelling, and `[[noreturn]]` pretty-prints as `[[_Noreturn]]`, which `is_noreturn`'s patterns miss. `-w` suppresses every warning, a `-Werror` one included, so the question drops it; `-Wreturn-type` after the user's flags wins over a `-Wno-return-type` among them. Rejected: probing every function in the header parse (thousands of probes for the few that are mocked), and matching attribute spellings in the pretty-printed text (not exact, as row 13 shows).

[^command-line]: clang turns `-D` and `-U` into `#define` and `#undef` lines of a `<command line>` buffer read before the main file; the reader writes the same lines itself, so these macros get every record a file's macro gets. Rejected: probing the file-less macros libclang reports, which mixes the user's `-D` macros with clang's predefines (`__clang__`), and takes a function-like macro's shape from the flag text by a second tokenizer.

[^tag-unit]: A module's generated C includes its own C file's headers, and through its imports' module and types headers the headers of the modules it imports, which its C file already holds (`Program::c_headers`). So a module whose C file only declares a tag compiles in a translation unit where the tag is incomplete, also when exactly one header of the program defines it. The headers of modules a copy needs (`copy_includes`) can bring that definition into the unit, but only for the copy; counting on them is what the per-module C visibility decision closed. Rejected: identifying a declared-only tag with the first definition read, which lets a module use members its C never sees, and with several definitions guesses which one.
---

## Implementation Notes

- **The returns question's flags.** The plan called for `_args` without its last `-w`, then `-Wreturn-type`, then `ROLE_FLAGS`. With a user's `-Werror` (row 15), clang 18 turns the `-Wnull-dereference` warning every stand-in `(*(T *)0)` gives, and `-Wunused-result` for a `[[nodiscard]]` function, into errors in `cove-question`, so the question had a `problem` and the mock was refused as one Cove cannot tell. `RETURNS_FLAGS`, `-Wno-everything -Wreturn-type`, take the place of `-w` instead: every warning off, then the one the question reads, which a `-Werror` still makes an error and `read_answer` matches at any severity. Checked with clang 18 on the command line, with and without `-Werror -Wall -Wextra -pedantic-errors -Wno-return-type`.
- **The command-line lines.** The plan wrote one line per flag in order. libclang's preprocessing record keeps a `MacroDefinition` cursor for a macro a later `#undef` removes, so `-DBUF=64 -UBUF` (row 12) would still have recorded `BUF`. `command_line_source` writes, per name in the order of its first flag, an `#undef` when any `-U` names it, which also removes a predefined macro, then its last `-D`'s `#define` unless a `-U` follows that one: the state clang's buffer leaves, with one definition per macro.
- **Where the command line's macros are visible.** The plan made the `COMMAND_LINE` entry visible in `read_exports`' own-entry loop, before the module's exported and imported names. Since the command line comes before the headers in the C file, a header's definition of the same name is the one C reads; `CReader::read` merges the entry into `c_visible` last, after the imports' exports, matching `find_in_c_file` and `replacing_macro`, which search it after the headers as the plan says. The coordinator kept this choice (2026-12-02).
- **Row 8.** `-DBUF=64u` passed to `int f([[exact]] int x)` passes: spec 7.13 accepts a constant its parameter's type holds, and 64 fits `int`. The test checks that it passes, and checks the type error with `-DBUF=2.5` (`'double'`).
- **Rows 18 to 21 in one program.** A module's C file holds the headers of every module it imports, at any depth (`Program::c_headers`), so a `main` that imports modules a and b reads both definitions of `struct node`, which libclang reports as a redefinition. The tests give `a.h` and `b.h` one include guard, so `main` reads `a.h`'s definition while a and b each read their own; outside such headers, two definitions of one tag meet in test builds, whose test files each start an import tree of their own. The diagnostics test of rows 21 has a `b.cove` for that reason, and row 22 has a diagnostics test of its own, `c_tag_declared_only`, with a tag no header defines beside it.
- **Restructuring: resolution binds the C tag.** With `lower_tag` asking `c_tag_in(*_module, …)` as the plan said, a declaration's type was lowered in whichever module's check first asked for it (`decl_type` memoizes it), so `c::keep`'s `struct node *` became main's definition when main was checked first, and module c's own `keep(p)->x` then passed Cove's check although c's C file only declares the tag. Name resolution, which runs per module, now binds `struct X` to the tag its module's C file means (`NamePath::c_tag`, set by `check_c_tag`), as it binds C names to `c_decl`, and `lower_tag` reads it; the index reads the same field.
- **A declared-only tag in a module that reads a definition.** The plan's rule made every member access on a declared-only tag an error, so `c::keep(&n)->x` in `main`, whose C file defines `struct node`, was the incomplete-type error, though main's translation unit reads the member. See the restructuring below for how it is read now.
- **The file a tag only other C files declare.** `file_name` in names.cpp took that tag's place from `TypeTable::find_c_tag`, which no longer holds a tag that is only declared; it now takes the first C file's that declares it (`first_c_tag`, over `Program::c_contexts`), and the TagInfo of the module's own entry otherwise.
- **Small records the plan did not list.** `MacroAnswer::Declared` carries its `CKind`, written in the answers cache's `declared` lines; the index's `tag` lines take each visible tag's TagInfo from `CTag`; the `-D` member warning in check_macros.cpp names a `-D` flag or the compiler exactly by `CName::command_line`.
- **Row 6** is checked by hand: `cove emit` of `tests/run/c_lvalue_receivers` reads `first_vec.xy` as `{ first_vec[0], first_vec[1] }` with no temporary, and row 1 shows `main__cpair__swap(&first_pair)` in `cove-out/main.c`.
- **Audit rounds 1 to 3, and the restructuring that replaced their fixes.** Splitting tags per definition made a declared-only tag and the definition another module reads two TagInfos for one C type. The first fixes taught each reader the rule in turn: `same_tag` for type equality (round 1, B1: results, trait signatures, instances), `tag_here` and `type_here` for members, `sizeof`, operators (round 2, R1), `Tr::m(p)`, bounds and type arguments (round 3's FOUND LATER F1, F2). That was a rule per reader, and each later reader would have repeated the bug, so the coordinator decided (2026-12-02) to restructure: every type that enters a module's checks from a declaration, a field or a C name passes once through `Checker::view` (at `decl_type`, at `name_type` and `lower_type` for C names, and at each found field's type), which maps each C tag that another module's C file only declares, at any depth and inside an instance's arguments, to the definition the module's C file reads, memoized per module. Within one module's checks pointer identity is type identity again: `same_tag`, `tag_here` and `type_here` are gone, `same_type` and `trait_types_match` compare tags by pointer, and the struct-operator test is `left == right` as before the branch. The run test `c_tag_definitions` keeps every case the audit found: c's pointer through several results, an instance `c::Hold<struct node *>`, a trait c declares, main's method and `Eq` impl, `ops::Eq::equals(c::keep(&n), &n)` and `same<c::Node>(…)`. A review of the restructuring found that `view` read a C name's type in the module being checked, while lowering is memoized per declaration and field, so a declaration of module c spelling `Node`, a typedef of the tag c's C file only declares, became main's definition when main's check lowered it first, and c's own `keep_node(p)->x` then passed; and that positional initializers (`init_members`) took another module's member types unviewed, so a string literal after an instance member of c's struct lost its `Str` target. A C name's type is now read in the module that spells it (`view_in`, `spelling_module`), as resolution binds `struct X` there, so a lowered type always holds its spelling module's meaning, `view` maps it into the module being checked where it enters, and `init_members` views its members; `c_tag_declared_only` now reads c's function, struct field and instance spelled through `Node` from main first, and `c_tag_definitions` initializes `c::Rec` positionally. The same review found that an impl a module writes on a struct its C file only declares was not found where the struct is defined (`no member named 'id'`) and that a second `Eq` impl there was accepted. The coordinator decided (2026-12-02) on looking the declared-only twin up beside a definition: `shared_impl_symbol` gives the symbol whose impls apply to a type after its own, an instance's generic as before or, for a C struct a C file defines, the symbol of the declared-only struct of its kind and name (`ImplTable::declared_c_structs`, filled by `c_struct_symbol`), which `lookup_type_impls`, `own_or_generic_impl` and the member gates read, and `implements_already` reports a trait implemented for both twins. Two different definitions keep their impls apart. `c_tag_definitions` calls c's method and trait impl on main's `struct node`, and the diagnostics test `c_tag_twin_impls` gets the duplicate. The same rounds fixed `MacroAnswer::problem`'s stale comment, reflowed `check_c_tag`'s, and fixed a read of `segments[0]` on an unnamed tag in the index's tag-use loop, which `test_query.sh` caught under UBSan.
- **Cost of the command-line lines in release builds.** The release profile's `-DNDEBUG` gives every module a C file, but the modules with no header and no preprocessor line share one context, keyed by the command-line text alone, so a release build reads one more context than before, not one per module: a project of ten modules, six without C, reads 12 contexts where the start point read 11. Measured cold with the debug_checked compilers, four runs each, `cove check` of that project took 849–878 ms at the start point and 924–948 ms here in the debug profile, and 860–880 ms against 942–955 ms with `--release`, so the extra context costs about 10–20 ms, and most of the rest of the difference is in both profiles alike. Measured separately, again cold under the heavy lock, three or four runs each, with a copy of this branch built without the address probe: the start point took 851–886 ms (debug) and 861–884 ms (`--release`), this branch 920–948 ms and 938–956 ms, the copy 892–899 ms and 910–920 ms. The third probe per object-like macro, which the plan foresaw (`## Potential Challenges`), costs about 35 ms of the 70, half; the rest, about 30 ms in both profiles, is the other records and the module view. A later phase can make the probe lazy, asked only for a macro used as a receiver. Nothing was changed for it here.
- **Size.** By `## Verification`'s formula, `src/` grows by 456 − 158 = 298 counted lines, 33 over the budget of 265, and 723 − 234 = 489 lines in all, about 110 over the plan's 380, for the resolution binding, `Checker::view`, `view_in`, `spelling_module`, `first_c_tag`, `shared_impl_symbol` and the twin duplicate check above and their comments; the restructuring replaced `same_tag`, `tag_here`, `type_here` and their calls, which had stood at 259 counted lines; the coordinator accepted the 14-line overrun before the twin impl lookup, which added the other 19.
