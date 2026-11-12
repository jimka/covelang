# Simplify the Compiler — Implementation Plan

## Overview

A cleanup pass over `src/` that removes duplication, dead code and over-built helpers left by earlier sessions, plus a few cheap allocations. Nothing observable changes: diagnostic text and locations, which diagnostics fire, generated C, CLI output (including `cove deps`) and exit codes all stay the same. `make test` passes with no test file edited.

The one exception is a user decision: **source files may not contain a carriage return.** A `.cove` file with CRLF line endings, or a lone `\r` anywhere, is rejected when the import pre-pass loads it ([src/modules/module_graph.cpp:102](src/modules/module_graph.cpp#L102)), and so is a `cove.project` containing one. The lexer ([src/lex/lexer.cpp](src/lex/lexer.cpp)) and `SourceFile::line_text` ([src/support/source.cpp:23](src/support/source.cpp#L23)) then drop their `\r` handling, and the lexer's two copies of the comment and continuation skipping become one helper. Spec 7.1 gains a row and `tests/errors` gains one case.

The rest is grouped by area: lexer and parser, emitted names, collection and resolution, type checker, backend, and driver and support. Each commit leaves `make` (including the clang-tidy gate) and `make test` green, and the generated C of every test byte-identical to a snapshot taken before the work starts (Addendum: Snapshot check).

**Size budget (a net reduction).** `src/` is 12,817 total lines today, 8,760 of them code (`cloc src`). The plan removes about **630 total lines (range 580–680)**, about **430 code lines (range 400–470)**. Only step 1 (the carriage-return check) may add lines. Any other step that ends up adding lines is redone in a simpler form.

---

## Architecture Decisions

### The carriage-return check lives in the import pre-pass and rejects every `\r`

`ModuleLoader::read_module` ([src/modules/module_graph.cpp:102](src/modules/module_graph.cpp#L102)) checks the file right after `load_source`. If the text contains any `\r`, it reports an error without a location and marks the load failed, the way it reports a file it cannot read. A lone `\r` is rejected too, with the same message, so the lexer never sees a carriage return.[^cr-placement]

The message is `'<path>' contains a carriage return; Cove source files must use LF line endings, not CRLF (spec 7.1)`.

### Each refactor follows the shape the codebase already uses

- **`innermost(Type *)`** becomes a template in `src/parse/ast.h`, shaped like `strip_parens` in [src/sema/check_internal.h:19](src/sema/check_internal.h#L19), which already serves `Expr` and `const Expr`.
- **`Resolver::resolve_definitions`** copies `Checker::check_definitions` ([src/sema/check.cpp:31](src/sema/check.cpp#L31)).
- **The trait lookup shared by collection and resolution** goes in `src/sema/lookup.h`, whose stated job is module-level lookup "shared by declaration collection (impl targets and traits) and name resolution" ([src/sema/lookup.h:5](src/sema/lookup.h#L5)).
- **The builtin type-specifier counter** uses chibicc's weighted sum. The parser is written chibicc style (CLAUDE.md, architecture item 2), and the nested-declarator code already cites "the chibicc technique" ([src/parse/parse_decl.cpp:1043](src/parse/parse_decl.cpp#L1043)).
- **`collect_internal.h` stays.** Each stage that spans several files shares its private declarations through an `_internal.h` header (`parser_internal.h`, `check_internal.h`), and collection does the same.[^keep-collect-split]

### Builtin type specifiers: a saturating weighted sum and a table of valid sums

Each builtin type-specifier keyword gets a weight with a two-bit field of its own. The parser adds the weight of each keyword it reads, but stops counting a keyword at three, so a fourth one cannot carry into the next keyword's bits. Once the specifiers are read, the sum is looked up in a table of the 40 valid combinations. A sum that is not in the table gives the existing error, `invalid combination of type specifiers`, at the same place (the start of the specifiers).[^weighted-sum]

| Specifiers as written | Sum | Result |
|---|---|---|
| `long const unsigned long int` | `UNSIGNED + LONG + LONG + INT` | `unsigned long long` |
| `char signed` | `SIGNED + CHAR` | `signed char` |
| `signed` | `SIGNED` | `int` |
| `long double _Complex` | `LONG + DOUBLE + COMPLEX` | `long double _Complex` |
| `long long long` | `3 × LONG` | invalid combination |
| `long long long long` | `3 × LONG` (the fourth is not counted) | invalid combination, not `float` |
| `signed unsigned int` | `SIGNED + UNSIGNED + INT` | invalid combination |
| `bool _Bool` | `2 × BOOL` | invalid combination |
| `_Imaginary float` | `IMAGINARY + FLOAT` | invalid combination |

### Emitted names are derived from symbols, not copied

Name resolution stops copying C spellings into the AST. `NamePath::c_name`, `Decl::c_name` and `Enumerator::c_name` go away; `Enumerator` gets a `Symbol *sym` instead. The backend computes each spelling when it prints:

- a name bound to a module-level symbol prints the symbol's `c_name`, except a trait, which has none and prints as written;
- any other name prints as written;
- used as a type name (`Type::name`), a name bound to a tag symbol, or to a block-scope tag, gets its keyword in front (`struct geo__Vec2`, `struct Local`).

These rules give the same text as the copies did in every case.[^derived-names]

| Name | Bound to | Printed |
|---|---|---|
| `Vec2 v;` (type name) | tag symbol `geo__Vec2` | `struct geo__Vec2` |
| `struct Vec2` (tag reference) | tag symbol `geo__Vec2` | `struct geo__Vec2` (the keyword comes from the tag) |
| `Self *p` in a trait | the trait | `Self` |
| `Local l;` in a block, `Local` a block-scope struct | `NamePath::local.tag` | `struct Local` |
| `n` | a parameter | `n` |

### `ImplTable` becomes a plain struct

It holds `std::deque<ImplInfo> all` and `std::unordered_map<const Symbol *, TypeImpls> by_type`, and its four member functions go. Callers use the containers directly.

### The type-name oracle takes a module and a name, not a vector

`TypeOracle::names_type` becomes `names_type(std::string_view module, std::string_view name)`, with `module` empty for an unqualified name. `Parser::path_names_type` no longer builds a vector of segments for every identifier it looks at. The unqualified lookup that `names_type` and `lookup_module_level` share, the module's own symbol and then a selective import, becomes `find_unqualified` in `src/sema/lookup.h`.[^oracle-shape]

### Pointer and array types are made once per base type

`TypeTable` keeps a map from `(kind, base)` to the pointer or array type it already made, so `pointer_to`, `array_of` and `decayed` stop allocating a new `SemType` on every call. A tag's `SemType` moves from the `_tag_types` map onto a `TagInfo::type` field.[^interning]

### Imports record their target module

`Import` gets `Module *target`, set by the import pre-pass: the imported module, or null for a C header or an import that failed. It replaces the two lists that duplicated it, `Module::import_targets` (parallel to `imports.imports`) and `Module::deps` (the non-null targets).

### Exhaustive switches whose cases mostly do nothing become `if` chains

`-Werror=switch-enum` (Makefile) requires every enumerator in every `switch` over an enum, so a `switch` that handles 3 kinds of 24 lists 21 dead cases. Those functions become `if` chains, which the flag does not check. Switches whose cases all do work stay switches.

---

## Public API

Signatures that change across files. Everything else is private to its `.cpp`.

```cpp
// src/lex/lexer.h — moved from lexer.cpp, replaces parser.cpp's copy and parse_expr.cpp's is_one_of
template <size_t N>
bool contains(const std::array<std::string_view, N> &list, std::string_view word);

// src/parse/ast.h
std::string qualifiers_text(uint8_t quals);   // moved from c_printer; replaces types.cpp's qualifier_prefix
template <typename T> T *innermost(T *type);  // T is Type or const Type

struct Enumerator { /* … */ Symbol *sym = nullptr; };        // replaces std::string c_name
struct Designator { /* … */ std::string composed_path; };   // was std::vector<std::string>
struct Expr       { /* … */ std::string composed_path; };   // was std::vector<std::string>
// removed: NamePath::c_name, NamePath::emitted(), Decl::c_name, Decl::emitted_name(), Decl::body_end, Decl::impl

class Ast {
public:
    std::vector<DeclGroup *> items;
    template <typename Node> Node *make();                                   // Decl
    template <typename Node> Node *make(const Loc &loc);                     // Initializer, ImplDecl, TraitDecl
    template <typename Node, typename Kind> Node *make(Kind kind, const Loc &loc);  // Expr, Stmt, Type, TagDecl, DeclGroup
private:
    std::tuple<std::deque<Expr>, std::deque<Stmt>, std::deque<Type>, std::deque<TagDecl>, std::deque<Decl>,
               std::deque<DeclGroup>, std::deque<Initializer>, std::deque<ImplDecl>, std::deque<TraitDecl>> _nodes;
};

// src/parse/parser.h
virtual bool names_type(std::string_view module, std::string_view name) const = 0;  // TypeOracle

// src/modules/imports.h
struct Import { /* … */ Module *target = nullptr; };

// src/sema/lookup.h
Symbol *find_unqualified(const ModuleScope &scope, const std::string &name);
Symbol *lookup_trait(const Module &module, std::span<const Ident> reference, const Loc &loc);

// src/sema/impls.h
struct ImplTable {
    std::deque<ImplInfo> all;
    std::unordered_map<const Symbol *, TypeImpls> by_type;
};

// src/sema/types.h
struct TagInfo { /* … */ const SemType *type = nullptr; };

// src/backend/c_printer.h
std::string decl_name(const Decl &decl);              // replaces Decl::emitted_name()
std::string named_declarator_text(const Decl &decl);  // declarator under the C name, with its attributes
```

---

## Internal Structure

The specifier weights and the table of valid sums (step 4):

```cpp
enum SpecifierWeight : uint32_t {
    VOID = 1U << 0, BOOL = 1U << 2, CHAR = 1U << 4, SHORT = 1U << 6, INT = 1U << 8, LONG = 1U << 10,
    FLOAT = 1U << 12, DOUBLE = 1U << 14, SIGNED = 1U << 16, UNSIGNED = 1U << 18, COMPLEX = 1U << 20,
    IMAGINARY = 1U << 22, DECIMAL32 = 1U << 24, DECIMAL64 = 1U << 26, DECIMAL128 = 1U << 28, BITINT = 1U << 30,
};

uint32_t add_specifier(uint32_t sum, uint32_t weight) {
    constexpr uint32_t MAX_COUNT = 3;  // two bits per keyword
    return (sum / weight & MAX_COUNT) == MAX_COUNT ? sum : sum + weight;
}

// BUILTIN_COMBINATIONS, one {sum, BuiltinKind} pair each (40):
// VOID; BOOL; CHAR, SIGNED+CHAR, UNSIGNED+CHAR;
// SHORT, SHORT+INT, SIGNED+SHORT, SIGNED+SHORT+INT -> Short; UNSIGNED+SHORT, UNSIGNED+SHORT+INT -> UnsignedShort;
// INT, SIGNED, SIGNED+INT -> Int; UNSIGNED, UNSIGNED+INT -> UnsignedInt;
// LONG, LONG+INT, SIGNED+LONG, SIGNED+LONG+INT -> Long; UNSIGNED+LONG, UNSIGNED+LONG+INT -> UnsignedLong;
// LONG+LONG, LONG+LONG+INT, SIGNED+LONG+LONG, SIGNED+LONG+LONG+INT -> LongLong;
// UNSIGNED+LONG+LONG, UNSIGNED+LONG+LONG+INT -> UnsignedLongLong;
// FLOAT, FLOAT+COMPLEX -> FloatComplex; DOUBLE, LONG+DOUBLE -> LongDouble, DOUBLE+COMPLEX -> DoubleComplex,
// LONG+DOUBLE+COMPLEX -> LongDoubleComplex; DECIMAL32; DECIMAL64; DECIMAL128;
// BITINT, SIGNED+BITINT -> BitInt; UNSIGNED+BITINT -> UnsignedBitInt.
```

The name printer that replaces the copied spellings (step 10):

```cpp
std::string name_text(const NamePath &path, bool as_type) {
    const Symbol *sym = path.sym;
    bool has_c_name = sym != nullptr && sym->kind != SymbolKind::Trait;
    std::string name = has_c_name ? sym->c_name : path.spelling();

    if (as_type && has_c_name && sym->kind == SymbolKind::Tag) {
        return std::string(tag_keyword(sym->tag_kind)) + " " + name;
    }

    if (as_type && sym == nullptr && path.local.tag != nullptr) {
        return std::string(tag_keyword(path.local.tag->kind)) + " " + name;
    }

    return name;
}

std::string decl_name(const Decl &decl) {
    return decl.sym != nullptr ? decl.sym->c_name : decl.name.name;
}
```

---

## Ordered Implementation Steps

Before step 1, build the unchanged tree and capture the snapshot (Addendum: Snapshot check). After every step, run `make`, `make test` and the snapshot diff. Each **Commit** line closes a group of steps.

Line numbers are those of commit `c78b27e`, before any step. Earlier steps shift them, so find each spot by the symbol named next to it.

### Carriage returns

1. **Reject carriage returns in source files.**
   - `src/modules/module_graph.cpp`, `ModuleLoader::read_module` (line 102): after the `module.file == nullptr` check, if `module.file->text.find('\r') != std::string::npos`, call `error_general("'" + path + "' contains a carriage return; Cove source files must use LF line endings, not CRLF (spec 7.1)")`, set `_ok = false` and return.
   - `src/lex/lexer.cpp`: add a private `bool Lexer::skip_comment_or_continuation()` (declared in `src/lex/lexer.h`). It skips one `\` + `\n`, one `//` comment up to the newline, or one `/* */` comment (via `skip_block_comment`), and returns false when none starts at the cursor.
     - `skip_trivia` (line 140) keeps its `\n` branch and its whitespace branch without `'\r'` (line 147). Its last branch becomes `else if (!skip_comment_or_continuation()) { return; }`, which replaces the continuation (line 149), `//` and `/*` branches.
     - `lex_directive` (line 184) keeps its quote branch. Its other branches become `else if (!skip_comment_or_continuation()) { advance(); }`. The `/*` branch moves into the helper; within a directive the order of the three checks does not matter because their first two characters differ.
     - Line 77: the set becomes `" \t\f\v"`. Line 214: the trailing trim drops `'\r'`.
   - `src/support/source.cpp`: delete the `\r` trim in `line_text` (lines 23–25).
   - `src/project/project.cpp` (around line 233, after the `cannot read` check): if `file->text.find('\r') != std::string::npos`, report `error_general("'" + std::string(PROJECT_FILE) + "' contains a carriage return; it must use LF line endings, not CRLF")` and fail the read the same way. Add one case to `tests/project/test_project_file.sh` that writes a CRLF `cove.project` with `printf` and expects that message.
   - Add `tests/errors/crlf_line_endings/main.cove`, written with `printf 'int main(void) {\r\n    return 0;\r\n}\r\n'` so no editor strips the carriage returns, and `expect` containing `contains a carriage return; Cove source files must use LF line endings`.
   - Add `.gitattributes` with the line `tests/errors/crlf_line_endings/main.cove -text`, so git never converts that file's line endings.
   - Check: `grep -n "\\\\r" src/lex/lexer.cpp src/support/source.cpp` prints nothing, and `od -c tests/errors/crlf_line_endings/main.cove | grep -c '\\r'` is 3.

   **Commit (code):** "Reject carriage returns in source files".

2. **Spec.** `docs/spec.md` 7.1 table: add the row `| Source files use LF line endings | A file containing a carriage return, as CRLF line endings do, is rejected; convert it to LF |` after the `__` row.

   **Commit (docs):** "Specify that source files use LF line endings".

### Lexer, parser and AST

3. **Small parser duplication.**
   - Move the `contains` template from `src/lex/lexer.cpp:61` into `src/lex/lexer.h`, with a doc comment and `<algorithm>` and `<array>` included. Delete the copy at `src/parse/parser.cpp:27`. In `src/parse/parse_expr.cpp`, delete `is_one_of` (line 59) and test `peek().kind == TokenKind::Punct && contains(ASSIGNMENT_OPERATORS, peek().text)` (and the same for `PREFIX_OPERATORS`).
   - `describe` (`src/parse/parser.cpp:33`): `end of file` for `Eof`, `a preprocessor line` for `Directive`, and the quoted text otherwise, as two `if`s. Every message stays the same.
   - Delete `Parser::fail` (`parser_internal.h:100`, `parser.cpp:184`). Replace every `fail(` in `src/parse/*.cpp` with `fatal(` (33 calls), and include `support/diag.h` in `parser_internal.h`. Check: `grep -n "\bfail(" src/parse` prints nothing.
   - `parse_unary` (`parse_expr.cpp:200`): one branch for `++`, `--` and the prefix operators. The operand is `parse_unary()` for `++`/`--` and `parse_cast()` for the others, with a comment citing C23 6.5.3.
   - Replace `at_compound_literal_shape(size_t ahead)` (`parser.cpp:306`) with `bool at_parenthesized_type() const`, which is `at("(") && (at_type_name_start(1) || <the compound-literal shape at 0>)`, and use it in `parse_cast` (line 165) and `parse_sizeof` (line 233). `parse_compound_literal` returns `parse_postfix_tail(literal)`, since both callers wrap it that way. `parse_cast` keeps its `,` check; `parse_sizeof` gets none.
   - `parse_explicit_type_specifier` (`parse_decl.cpp:839–851`): merge the two identical `Named` blocks under `if (at_self_type(0) || (at_identifier() && (force_type_name || path_names_type(0))))`.
   - Replace `parse_while` and `parse_switch` (`parse_stmt.cpp:263`, `313`) with `Stmt *parse_while_or_switch(StmtKind kind)`. `parse_unlabeled_statement` calls it for `while` and `switch`.
   - Delete `DeclaratorName::present` (`parser_internal.h:69`). Readers test `!name.name.name.empty()` (`parse_decl.cpp:444`, `1147`); the assignment at line 1034 goes.
   - Delete `Decl::body_end` (`ast.h:259`) and its assignment (`parse_decl.cpp:482`). Fix `Decl::body`'s comment to name only `body_begin`.
   - Delete `Decl::impl` (`ast.h:266–267`) and its assignment (`parse_decl.cpp:539`). `Parser::parse_function_body` takes `bool in_impl`, and `parse_group_bodies` (`parser.cpp:52`) passes `false` for top-level groups and `true` for impl items.

4. **Builtin type specifiers.** In `src/parse/parse_decl.cpp`, replace `class BuiltinSpecifiers` (lines 14–194) with:
   - the `SpecifierWeight` enum (Internal Structure), whose doc comment explains the two-bit fields and the cap at three;
   - `SPECIFIER_WEIGHTS`, the 17 keyword-to-weight pairs of today's `KEYWORD_SLOTS` (`bool` and `_Bool` both `BOOL`), and `uint32_t specifier_weight(std::string_view keyword)`, which returns 0 for any other word;
   - `add_specifier` (Internal Structure);
   - `BUILTIN_COMBINATIONS`, the 40 `{sum, BuiltinKind}` pairs listed in Internal Structure, and `std::optional<BuiltinKind> builtin_kind(uint32_t sum)`, which returns `std::nullopt` for a sum not in the table.

   `parse_decl_specifiers` keeps a `uint32_t specifiers = 0;`. `builtins.add("_BitInt")` becomes `specifiers = add_specifier(specifiers, BITINT)`, the keyword branch adds `specifier_weight(peek().text)` when it is non-zero, and `builtins.empty()` becomes `specifiers == 0`. The resolution at line 671 calls `builtin_kind(specifiers)`, with the same error and location. Check: the specifier cases in Expected Behaviour.

5. **Block items and impl and trait functions.**
   - Add `void Parser::parse_items_until_brace(const Loc &loc, const std::string &what, std::vector<DeclGroup *> &items, const std::function<DeclGroup *()> &parse_item)`. Until the cursor is at `}`, it reports `what + " is never closed"` at `loc` on end of file, pushes `parse_directive()` for a directive, skips a `;`, and otherwise pushes `parse_item()`. It leaves the `}` for the caller.
   - `parse_impl` (line 486) and `parse_trait` (line 546) call it with `"impl block"` and `"trait"`, then keep their `advance(); accept(";");`. `parse_struct_body` (line 897) calls it with `"struct body"` and the lambda `at("compose") ? parse_compose_member(*tag) : parse_declaration(DeclContext::Member, true)`, then keeps `tag->body_end = advance().loc;`.
   - Replace `parse_impl_function` and `parse_trait_function` (lines 524, 576) with `DeclGroup *parse_impl_or_trait_function(DeclContext ctx)`:
     1. Parse the declaration and require one function without an initializer (`decls.size() == 1`; the trait version's `all_of` is the same test, since a declaration has at most one declarator).
     2. Report the old impl or trait message, chosen by `ctx`.
     3. In an impl, require a body.
     4. Call `apply_static`.

6. **`DeclSpec` becomes `DeclGroup`.** Delete `struct DeclSpec` (`parser_internal.h:53–63`) and `make_group` (`parse_decl.cpp:338`).
   - `parse_decl_specifiers` becomes `void parse_decl_specifiers(DeclGroup &spec, DeclContext ctx, bool force_type_name)`. It sets `spec.loc = peek().loc` first and fills the same fields as before.
   - `parse_storage_or_function_specifier`, `parse_alignment_specifier` and `check_specifiers_allowed` take `DeclGroup &` (`const DeclGroup &` for the check).
   - `parse_declaration` allocates the group, `_ast.make<DeclGroup>(GroupKind::Declarations, peek().loc)` (step 7's spelling; until then `new_group`), and passes it in.
   - `parse_parameter_list` (line 1138) and `parse_type_name` (line 1161) use a local `DeclGroup spec;`.

7. **One AST allocator.** Replace the nine `Ast::new_*` functions (`ast.h:531–539`, `ast.cpp:152–215`) and the nine `std::deque` members (`ast.h:543–551`) with the three `make` templates and the `std::tuple` member shown in Public API, defined in the header.
   - `make<Node>()` returns `&std::get<std::deque<Node>>(_nodes).emplace_back()`.
   - `make<Node>(loc)` also sets `loc`.
   - `make<Node, Kind>(kind, loc)` also sets `kind`.

   Keep the comment that a deque never relocates its elements. Rename the call sites mechanically: `new_expr(` → `make<Expr>(`, `new_stmt(` → `make<Stmt>(`, `new_type(` → `make<Type>(`, `new_tag(` → `make<TagDecl>(`, `new_group(` → `make<DeclGroup>(`, `new_initializer(` → `make<Initializer>(`, `new_impl(` → `make<ImplDecl>(`, `new_trait(` → `make<TraitDecl>(`, `new_decl()` → `make<Decl>()`. Check: `grep -rn "new_\(expr\|stmt\|type\|tag\|decl\|group\|initializer\|impl\|trait\)(" src` prints nothing.

8. **`innermost`.** Add the template to `src/parse/ast.h` after `is_derived` (Public API). Delete the copy at `src/backend/c_printer.cpp:9`. Replace the loops at `src/sema/resolve.cpp:138–140` and `src/sema/check.cpp:76–78` with `resolve_base(innermost(type))` and `check_base_exprs(innermost(type))`. `has_unrepeatable_type` (`src/backend/emit_c.cpp:393`) checks each layer as it walks, so it keeps its loop.

9. **Type-name lookups without a vector.**
   - `src/parse/parser.h:22`: the new `names_type(std::string_view module, std::string_view name)` (Public API); update its doc comment.
   - `Parser::path_names_type` (`parser.cpp:264`):
     - `length` 0, or any length other than 1 or 3: false.
     - Length 1: look the name up in the local scopes (`std::string(name)`), then ask `_oracle->names_type("", name)`, or `is_known_c_type_name(name)` without an oracle.
     - Length 3 (`module::name`): `_oracle != nullptr && _oracle->names_type(peek(ahead).text, peek(ahead + 2).text)`.

     Today's results are unchanged: without an oracle a qualified path was never a type, and the oracle answered false for anything but one or two segments.
   - Add `find_unqualified` to `src/sema/lookup.h`/`.cpp`: the module's own symbol, else the selective import's, else null. `lookup_module_level`'s one-segment branch (`lookup.cpp:150–158`) becomes `return find_unqualified(scope, first);`.
   - `ModuleTypeOracle::names_type` (`collect.cpp:452`):
     - Unqualified: `find_unqualified`, then `is_type()`; if nothing is found, not a module binding and `is_known_c_type_name`.
     - Qualified: the binding's `find_own`, not static, and `is_type()`.

   Update `collect.h:24`.

   **Commit (code):** "Simplify the lexer, parser and AST".

### Emitted names

10. **Derive C spellings in the backend.**
    - `src/parse/ast.h`: delete `NamePath::c_name` and `emitted()` (lines 58–59, 67–68), `Decl::c_name` and `emitted_name()` (lines 264, 274–275), and replace `Enumerator::c_name` (lines 223–224) with `Symbol *sym = nullptr;` documented as "Collection: the symbol of a file-scope enum's constant; null at block scope". Delete the definitions in `src/parse/ast.cpp` (lines 23–25, 121–123).
    - `src/sema/collect.cpp`: `declare_enumerators` sets `enumerator.sym = sym` (line 207). Delete `decl->c_name = sym->c_name;` (lines 242, 264). In `src/sema/collect_impls.cpp`, delete line 162.
    - `src/sema/resolve.cpp`: delete every assignment to `path.c_name` (lines 210, 221, 241, 292, 366, 588). The `Self` branch becomes `path.sym = _self_sym; return;`. Inline `bind_function` (line 586), now only `path.sym = &function`, into its two callers.
    - `src/sema/resolve.cpp`, block-scope names: delete `struct Local` (lines 13–18). `_locals` maps names to `LocalRef`, `find_local` returns `const LocalRef *`, and `declare_local(const Ident &name, LocalRef ref)` loses its `is_type` and `spelling` parameters and the dead `_locals.empty()` test (line 603). Add `static bool is_local_type(const LocalRef &ref)`: a tag, or a decl whose group has `STORAGE_TYPEDEF`. It replaces `local->is_type` at lines 217 and 339. Drop the `!param.name.name.empty()` guards at lines 118 and 165; `declare_local` already ignores an empty name.
    - `src/backend/c_printer.cpp`: add `name_text` (anonymous namespace) and `decl_name` (declared in `c_printer.h`), as in Internal Structure. Use `name_text(tag->name, false)` (line 63), `name_text(base->name, true)` (line 253), `name_text(expr->name, false)` (line 374), and `decl_name(...)` for `emitted_name()` (lines 197, 321 and `c_statements.cpp:78`, `272`). Enumerators print `enumerator.sym != nullptr ? enumerator.sym->c_name : enumerator.name.name` (line 39).
    - Update `src/sema/resolve.h`'s doc comment: resolution binds each name to a symbol or a local, and the backend prints the spelling.
    - Check: `grep -rn "c_name" src/parse src/sema/resolve.cpp` prints nothing.

    **Commit (code):** "Derive emitted C names from symbols instead of copying them".

### Collection and resolution

11. **Resolver duplication.**
    - Add `void resolve_definitions(DeclGroup *group)`: `resolve_group(group, false)` plus each body. `run()` (line 25) and `resolve_impl` (line 86) use it.
    - Inline `resolve_static_path` (line 414) into `resolve_impl_path`: `rest.size() == 1 ? resolve_type_function(…) : resolve_trait_function_of_type(…)` as an `if`/`else`.
    - `_function_depth` (line 717) becomes `bool _in_function`. Nested function bodies do not exist, so set and clear it around `resolve_function_body`.

12. **One trait lookup.** Add `lookup_trait(module, reference, loc)` to `src/sema/lookup.h`/`.cpp`. It holds the body of `Resolver::lookup_trait` (`resolve.cpp:543–562`), with the spelling built from the reference's one or two segments and errors reported at `loc`.
    - Delete the member, and call the free function with `path.loc()` at `resolve.cpp:483`.
    - `resolve_impl_trait` (`collect_impls.cpp:47`) keeps only its `does not name a trait` check, then returns `lookup_trait(module, path.segments, path.loc())`. The messages are identical, because after that check the path has the reference's one or two segments.
    - `resolve_impl_struct` keeps its own struct messages.

13. **`ImplTable` as a struct.** Replace the class (`impls.h:45–63`) with the struct in Public API, documented, and delete `impls.cpp:9–31`.
    - `collect_impl` (`collect_impls.cpp:181–182`) uses `table.by_type[type]` and `table.all.emplace_back()`, then sets the four fields as `add` did.
    - `lookup_impl_function` and `find_trait_impl` use `table.by_type.find(&type)`.
    - `check_impl.cpp:88` iterates `_impls.all`.

14. **Mangling.**
    - Replace `symbol_name_for` and `mangle` (`collect.cpp:292–309`) with one `std::string c_name_for(const std::string &name, const Attributes &group_attrs, const Attributes &decl_attrs, bool is_function)`: the `[[export]]` name, else `main` for a function named `main`, else `_module.mangle_prefix + "__" + name`.
    - Callers: `declare_tag` passes `(name, tag->attrs, {}, false)`, `declare_enumerators` passes `(name, {}, {}, false)`, and `collect_decl` passes `(name, group->attrs, decl->attrs, kind == SymbolKind::Function)`.
    - A trait gets an empty `c_name` (`collect.cpp:162`), since nothing reads it; say so in `Symbol::c_name`'s comment.

15. **Import bindings.** Delete `ModuleScope::binding_locs` (`symbols.h:69–70`). `bind_imports` (`collect.cpp:379`) owns a local `std::unordered_map<std::string, Loc> bindings` and passes it to `bind_name` and `bind_selected_names`.

    **Commit (code):** "Simplify declaration collection and name resolution".

### Type checker

16. **Exhaustive switches.**
    - `integer_rank`, `float_rank` and `is_unsigned_builtin` (`types.cpp:13–120`) become `if` chains, and `is_unsigned_builtin` becomes one `||` expression.
    - `same_type` (`types.cpp:600`): false for different kinds, `Unknown` or `Results`; compare `builtin` for `Builtin` and `tag` for `Tag`; true for `Nullptr`; recurse on `base` otherwise.
    - `lower_type` (`check_type.cpp:8`): `if`s for `Pointer`, `Array` and `Function`, then `return lower_base(type)`.
    - `lower_base` (`check_type.cpp:41`): `if`s for its six real cases, then `return _types.unknown()`.
    - Delete `literal_type` (`check_expr.cpp:197–233` and its declaration). Its six cases move into `compute_type`'s switch, one `return` each.
    - `warn_if_discarded` (`check.cpp:201`) and `is_lvalue` (`check_impl.cpp:26`) become `if` chains: `is_lvalue` returns true for `Index`, `CompoundLiteral` and `StringLiteral` after its four special cases.
    - Delete `ends_with` (`check_expr.cpp:20`) and use `std::string::ends_with`.

17. **One qualifier printer.** Move `qualifiers_text` from `c_printer.cpp:233` and `c_printer.h:47–48` to `src/parse/ast.h`/`ast.cpp`, next to the `QUAL_*` bits. Delete `qualifier_prefix` (`types.cpp:132–153`) and call `qualifiers_text` in `describe_type`. Both functions print the same words in the same order.

18. **Composed paths as text.** `Expr::composed_path` and `Designator::composed_path` (`ast.h:361`, `461`) become `std::string`, the dotted path (`outer.base`), empty at depth 0.
    - `check_expr.cpp:449` and `check_compose.cpp:348` assign `dotted_path(found.path)`.
    - Delete `field_names` (`check_type.cpp:191–200`, `check_internal.h:104–105`) and `joined_path` (`c_printer.cpp:76–85`). `designator_text`, `member_text` and `receiver_text` use the string directly.
    - Update both fields' doc comments.

19. **Fewer `SemType` allocations.**
    - Add `std::map<std::pair<SemKind, const SemType *>, const SemType *> _derived;` to `TypeTable` and a private `const SemType *derived(SemKind kind, const SemType *base)` that makes the type on first use. `pointer_to` and `array_of` (`types.cpp:342`, `351`) return `derived(SemKind::Pointer, …)` and `derived(SemKind::Array, …)`.
    - Add `const SemType *type = nullptr;` to `TagInfo` ("the tag's type, made on first use"). `tag_type` (`types.cpp:380`) uses it. Delete `_tag_types` (`types.h:108`).

    **Commit (code):** "Simplify the type checker".

### Backend

20. **One statement switch.** Merge `emit_simple` (`c_statements.cpp:202–244`) into `emit_statement`'s switch (line 279), so each `StmtKind` appears once. Move `emit_statement` into the anonymous namespace, with a forward declaration next to `emit_statement_body`'s (line 109), and delete it from `c_printer.h:83–84`.

21. **One declaration loop.** Replace the loops of `emit_module_header` (`emit_c.cpp:423–433`) and `emit_static_forward_declarations` (line 444) with `void emit_declarations(CWriter &out, const Module &module, bool statics)`.
    - It visits the symbols whose `is_static` equals `statics`; for statics, only those with a definition.
    - A function writes its results struct line (if any), `static ` for statics, and `prototype_text`.
    - A variable whose type is repeatable writes `variable_declaration_text(*sym, statics ? "static " : "extern ")`. A `constexpr` variable is skipped for statics only.
    - Call `primary_decl` only inside the function and variable branches, because tags have no `Decl`.
    - Inline `results_struct_line` (line 386), now used once.

22. **`TypeOrder`.** Delete the constructor and `_groups` (`emit_c.cpp:101–111`, `289`). `compute(const Program &program)` walks the build order and visits each type group directly, in the same order. Inline `collect_function_deps` (line 231) into the `Function` case.

23. **Function heads.** Add `named_declarator_text(const Decl &decl)` to `c_printer.h`: `declarator_text(decl.type, decl_name(decl) + attributes)`. Use it in `declarator_entry_text` (`c_printer.cpp:195`), `emit_function_definition` (`c_statements.cpp:270`) and `prototype_text` (`emit_c.cpp:374`). In `prototype_text`, `decl_name(*decl)` equals `sym.c_name`, because every declaration of a symbol points back to it.

24. **Private declarations.** Move `INDENT_WIDTH`, `base_type_text` and `initializer_text` out of `c_printer.h` (lines 16–17, 50–51, 75) into an anonymous namespace in `c_printer.cpp`. Add a forward declaration for `initializer_text` where `declarator_entry_text` needs it, and re-open the anonymous namespace around the later definitions where needed. Move `TYPES_HEADER` (`emit_c.h:11`) into `emit_c.cpp`.

    **Commit (code):** "Simplify the C backend".

### Driver, module graph and support

25. **One command flow in `main.cpp`.**
    - Merge `run_frontend` (line 172) into `generate_c` (line 229), its only caller.
    - Replace `run_command` (line 283) with `int run_program(const Options &opts, const cove::Project *project, const fs::path &start_dir)`. It holds the shared head: set `-Werror`, load the program (`source/main.cove` from `source` for a project, else `opts.entry` from `opts.root`), fail on errors, and handle `deps`. Then it hands a project to `build_project`, a single-file `run` to `build_and_run`, and otherwise builds a single file as `run_command` did. `default_executable` is inlined there.
    - `build_project` (line 307) takes the loaded `cove::Program &` and loses its copy of that head.
    - `run_project` calls `run_program(opts, &project, start_dir)`, and `main` calls `run_program(opts, nullptr, {})`.
    - Keep `make_cc_command` before the `emit` return in both flows; it runs there today.

26. **`Import::target`.** Add the field (Public API) with a forward declaration of `Module` in `imports.h`, and delete `Module::import_targets` and `Module::deps` (`program.h:32–36`).
    - `read_module` (`module_graph.cpp:119–121`) sets `import.target = resolve_import(module, import)` for each import.
    - The duplicate test in `resolve_import` (line 145) asks whether an earlier import of the same file has that target, and line 152 goes.
    - `BuildOrder::visit` (line 229), `impl_in_scope` (`impls.cpp:34`), `bind_imports` (`collect.cpp:379`) and `emit_module_source` (`emit_c.cpp:510`) iterate `imports.imports` and skip null targets. Visiting order and include order are unchanged.

27. **Dead and double work.**
    - Delete `Module::path` (`program.h:20–21`) and its assignment (`module_graph.cpp:89`).
    - In `src/support/source.cpp`, add `bool read_file(const std::string &path, std::string &text)` (anonymous namespace). It opens the file, returns false if that fails, and reads it with `text = std::move(buffer).str();`, so the text is copied once.
    - `load_source` reads through it and then does the size check and builds `line_starts` as before. `write_file` compares against `read_file`'s text, so it no longer builds `line_starts`.

    **Commit (code):** "Simplify the driver, module graph and source loading".

### Project docs

28. **CLAUDE.md and NOTES.md.**
    - CLAUDE.md architecture item 3: name resolution binds each name to `NamePath::sym` or `NamePath::local`, and the backend prints a symbol's C name and anything else as written.
    - CLAUDE.md item 4: `composed_path` holds the dotted path.
    - CLAUDE.md item 1: the pre-pass records each import's module in `Import::target`, and rejects a file containing a carriage return (spec 7.1).
    - Add to CLAUDE.md "Decisions already made" and NOTES.md "Settled": "Source files use LF line endings; a file containing a carriage return is rejected when loaded (spec 7.1), and the lexer has no `\r` handling."
    - Check: `grep -n "emitted\|c_name\|import_targets\|binding_locs" CLAUDE.md NOTES.md` finds no stale reference.

    **Commit (tooling):** "Record the LF-only rule and the simplified compiler structure".

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Create | `tests/errors/crlf_line_endings/main.cove` |
| Create | `tests/errors/crlf_line_endings/expect` |
| Create | `.gitattributes` |
| Modify | `src/modules/module_graph.cpp` |
| Modify | `src/modules/imports.h` |
| Modify | `src/lex/lexer.h` |
| Modify | `src/lex/lexer.cpp` |
| Modify | `src/support/source.cpp` |
| Modify | `src/parse/parser.h` |
| Modify | `src/parse/parser_internal.h` |
| Modify | `src/parse/parser.cpp` |
| Modify | `src/parse/parse_decl.cpp` |
| Modify | `src/parse/parse_expr.cpp` |
| Modify | `src/parse/parse_stmt.cpp` |
| Modify | `src/parse/ast.h` |
| Modify | `src/parse/ast.cpp` |
| Modify | `src/program.h` |
| Modify | `src/sema/symbols.h` |
| Modify | `src/sema/lookup.h` |
| Modify | `src/sema/lookup.cpp` |
| Modify | `src/sema/collect.h` |
| Modify | `src/sema/collect.cpp` |
| Modify | `src/sema/collect_impls.cpp` |
| Modify | `src/sema/resolve.h` |
| Modify | `src/sema/resolve.cpp` |
| Modify | `src/sema/impls.h` |
| Modify | `src/sema/impls.cpp` |
| Modify | `src/sema/types.h` |
| Modify | `src/sema/types.cpp` |
| Modify | `src/sema/check_internal.h` |
| Modify | `src/sema/check.cpp` |
| Modify | `src/sema/check_expr.cpp` |
| Modify | `src/sema/check_type.cpp` |
| Modify | `src/sema/check_impl.cpp` |
| Modify | `src/sema/check_compose.cpp` |
| Modify | `src/backend/c_printer.h` |
| Modify | `src/backend/c_printer.cpp` |
| Modify | `src/backend/c_statements.cpp` |
| Modify | `src/backend/emit_c.h` |
| Modify | `src/backend/emit_c.cpp` |
| Modify | `src/main.cpp` |
| Modify | `docs/spec.md` |
| Modify | `CLAUDE.md` |
| Modify | `NOTES.md` |

---

## Expected Behaviour

**Carriage returns** (`tests/errors` covers the first row; check the others by hand):

| Input | Result |
|---|---|
| `main.cove` saved with CRLF line endings | `cove: error: '<path>' contains a carriage return; Cove source files must use LF line endings, not CRLF (spec 7.1)`, exit 1, nothing emitted |
| an imported module with CRLF endings, the entry file LF | the same error naming the imported file, exit 1 |
| a lone `\r` inside a comment or a string literal | the same error |
| LF-only files | unchanged |
| `cove.project` saved with CRLF endings | `cove: error: 'cove.project' contains a carriage return; it must use LF line endings, not CRLF`, exit 1[^project-crlf] |

**Builtin type specifiers** (by hand, `cove emit` on a one-line file; no test is added): every row of the table in Architecture Decisions. Valid rows compile and appear in the generated C as `builtin_spelling` prints them. Invalid rows give `<file>:1:1: error: invalid combination of type specifiers`.

**Everything else:** no observable change. `make test` passes unchanged, and the snapshot of every test's generated C, stderr, exit status and `cove deps` output is identical to the baseline (Addendum: Snapshot check).

---

## Verification

- `make` (clang-tidy with `--warnings-as-errors='*'`, `-Werror=switch-enum` and the rest) and `make test` after every step.
- The snapshot diff after every step. Only `errors/crlf_line_endings` may differ, and only by being new.
- `make PROFILE=release` once at the end, since it compiles with `-O2` and no sanitizers.
- The grep checks in steps 1, 3, 7, 10 and 28.
- The hand checks under Expected Behaviour.
- `cloc src` at the end. Code should be about 8,330 lines (8,760 today) and the total about 12,190 (12,817 today). Report the actual numbers against the budget.

---

## Potential Challenges

- **A CRLF test file can lose its carriage returns.** Write it with `printf`, check it with `od -c`, and keep the `.gitattributes` line.
- **Combination table typos.** A missing row turns a valid type into an error, and the tests use only a few builtin spellings. Compare the 40 rows one by one against the C23 6.7.3.1 list before committing.
- **`std::move(buffer).str()`** needs the C++20 rvalue overload (libstdc++ 11 or later). If the toolchain lacks it, read with `std::string(std::istreambuf_iterator<char>(in), {})` instead.
- **Overload resolution of `Ast::make`.** `make<Expr>(kind, loc)` and `make<Initializer>(loc)` differ in argument count, so they cannot be confused. Keep the three templates with different parameter counts.
- **`main.cpp` ordering.** In both flows, `make_cc_command` must still run before the `emit` early return. The single-file `run` must still create its temporary directory after loading the program.
- **Snapshot paths.** The `#line` directives and banners contain the path as passed on the command line, so run the snapshot script from the repository root both times.

---

## Critical Files

- [CLAUDE.md](CLAUDE.md), [~/.claude/CODE_CONVENTIONS.md](~/.claude/CODE_CONVENTIONS.md): conventions every new helper follows (doc comments, blank lines, magic numbers).
- [Makefile](Makefile): the warning flags, `-Werror=switch-enum` among them, and the clang-tidy gate.
- [tests/run.sh](tests/run.sh): what `make test` checks.
- [src/sema/check_internal.h:19](src/sema/check_internal.h#L19): `strip_parens`, the precedent for the `innermost` template.
- [src/sema/check.cpp:31](src/sema/check.cpp#L31): `check_definitions`, the precedent for `resolve_definitions`.
- [src/sema/lookup.h](src/sema/lookup.h): home of the shared lookups.
- [src/backend/c_printer.cpp](src/backend/c_printer.cpp): every printer that today reads a copied C name.
- [docs/spec.md:356](docs/spec.md#L356): section 7.1.

---

## Non-Goals

- **Changes the user excluded:**
  - the arithmetic typing in `types.cpp`;
  - the whole-versus-promoted designator rule and the positional brace cursor in `check_compose.cpp`;
  - the Tarjan build order;
  - moving trait conformance checks to collection;
  - the composed-trait ambiguity message (`promoted_self_argument`);
  - `describe()` in every "found X" message;
  - the import-segment check at `module_graph.cpp:164–170`;
  - removing the stat before reading;
  - the `receiver_text` parentheses;
  - `report_self_containment`'s rescan;
  - the declaration-list hint wordings;
  - folding `tests/errors` into `tests/diagnostics`.
- **Findings dropped after checking** (Addendum: Dropped findings), because they would change behaviour or would not get simpler.
- **`load_source` callers in `cc.cpp` and `init.cpp`.** They build `line_starts` they never use, as `write_file` did. Switching them to `read_file` would mean exposing it. They are left alone.
- **Exhaustive switches outside the type checker** (`declarator_text`, `base_type_text`, `resolve_base`, `collect_type_deps`). Each of their cases does work or forwards, so they stay switches.

---

## Addendum: Snapshot check

Save this as `build/emit-check/snapshot.sh`. `build/` is ignored by git; `make clean` deletes it, so do not run `make clean` mid-plan. Run it from the repository root.

```bash
#!/usr/bin/env bash
# snapshot.sh COVE OUT: write every test's generated C, stderr, exit status and module graph under OUT.
set -u
cove=$(realpath "$1"); out=$2
rm -rf "$out"; mkdir -p "$out"
for dir in tests/run/*/ tests/errors/*/ tests/diagnostics/*/; do
    name=$(basename "$(dirname "$dir")")/$(basename "$dir")
    mkdir -p "$out/$name"
    flags=$(cat "$dir/flags" 2>/dev/null)
    "$cove" emit "$dir/main.cove" -d "$out/$name/c" $flags >/dev/null 2>"$out/$name/stderr"
    echo $? >"$out/$name/status"
done
for dir in tests/run/*/; do
    "$cove" deps "$dir/main.cove" >"$out/run/$(basename "$dir")/deps" 2>&1
done
```

- Before step 1: `make && bash build/emit-check/snapshot.sh build/debug_checked/cove build/emit-check/baseline`.
- After each step: `make && bash build/emit-check/snapshot.sh build/debug_checked/cove build/emit-check/current && diff -r -x crlf_line_endings build/emit-check/baseline build/emit-check/current`. It must print nothing.

The run takes about three seconds. Two runs of the unchanged compiler give identical snapshots, so any difference comes from the change.

---

## Addendum: Dropped findings

| Finding | Why it is dropped |
|---|---|
| `index_value` compared by literal text | `[0x1]` and `[1]` name the same element. Text comparison would stop reporting their mix, and the message prints the parsed index. That is a behaviour change. |
| `directive_name` re-derives the keyword | The parser stores no keyword, and its prefix test (`#includes "x.cove"` counts as an include) differs from the emitter's word scan. Sharing one would change which lines are rejected. |
| `StaticAssert` special case in `emit_module_source` | Moving it into `emit_top_level_group` needs extra conditions there (`decls.empty()`, `all_of` on an empty list). It is no shorter. |
| Option names listed twice in `main.cpp` | A single list needs a three-way result from `take_option_value` or a table plus a dispatch. Neither is shorter than the two lists. |
| "has no function named" written twice in `resolve.cpp` | Each copy sits in a different `if`/`else` chain. A shared reporter costs as many lines as it saves. |
| `lookup_member` allocates a one-element vector | Avoiding it needs a second path for depth 0. One small allocation per member access does not justify the code. |
| Cache `init_members` on `TagInfo` | It needs a cache field, a built flag and a cursor that points into the cache instead of owning a copy. That adds code for a per-brace-list cost. |
| `function_result` without decaying | After step 19, decaying a function type no longer allocates; it is a map lookup. The rewrite would be the same length. |
| `_builtins`, `_decl_types`, `_param_types` as fields or arrays | An array needs a `BuiltinKind` count constant. Fields on `Decl` and `Param` would be written through `const` pointers, needing `mutable` or a signature cascade. The maps are simpler. |
| Merge `collect_impls.cpp` into `collect.cpp` | Kept separate to match the `_internal.h` pattern of the other multi-file stages.[^keep-collect-split] |
| `find_project_dir()` called twice | It reports nothing and costs a few `stat` calls. Passing the directory through `main` adds a parameter for no visible gain. |

---

## Notes

[^cr-placement]: `load_source` also reads `cove.project`, C compiler depfiles, compile logs and command stamps (`src/backend/cc.cpp:98`, `132`, `269`), so a check there would reach files that are not Cove sources, and its callers already print "cannot read" on null. A check in the lexer would miss carriage returns inside `//` comments, literals and directives, which consume everything up to `\n`, so a file of comments and directives could still slip a `\r` into the generated C. One `find` on the whole file in the import pre-pass covers every module before anything is lexed. Rejecting a lone `\r` as well is the simplest answer to that open question: one check and one message, and the lexer never needs to know about carriage returns. The alternative, treating it as whitespace, would keep the very lexer handling the user asked to remove.

[^keep-collect-split]: `collect_internal.h` declares only `describe_symbol`, `export_name` and `collect_impls`, so merging the files would save about 30 lines of headers and boilerplate. But collect.cpp would grow to about 680 lines, and parsing and type checking split their stages the same way (`parser_internal.h`, `check_internal.h`). CLAUDE.md also names `src/sema/collect_impls.cpp` as the home of impl collection.

[^weighted-sum]: Today's `BuiltinSpecifiers` accepts exactly these 40 combinations, which are C23 6.7.3.1's list without `_Imaginary` (Annex G, rejected today). Every invalid outcome today gives the one message `invalid combination of type specifiers` at `spec.loc` after all specifiers are read, so a table lookup at the same point reproduces every diagnostic, `long long long` and `signed unsigned` included. chibicc's own weights are not capped: four `long`s carry into the next keyword's bits and equal `float`. The cap at three avoids that, and three of any keyword is invalid, so the capped sum is never in the table. Sixteen keywords times two bits fill a `uint32_t` exactly.

[^derived-names]: Checked case by case against today's assignments. A tag symbol used as a type name was copied as `"struct " + c_name` for `Self` and as `tag_keyword + " " + c_name` otherwise; impl targets are always structs, so both match. A block-scope tag was copied as `tag_keyword(kind) + " " + name`. A local typedef, a parameter or an enumerator was copied as its name, which equals the source spelling. `Self` in a trait was copied as an empty string, which `emitted()` turned into the spelling. `Tr::m` sets `sym` to the trait without a copy, and an emitted call of it prints `Expr::method->c_name` instead. `Decl::c_name` was set exactly where `Decl::sym` was, so `decl_name` gives the same text. The functions move to the backend because `ast.cpp` cannot see `Symbol` without the parser depending on `sema/`.

[^oracle-shape]: The brief proposed spans and transparent hashing. Transparent hashing needs a hash type and a map alias, and short names already fit in `std::string`'s small-string buffer, so building the key rarely allocates. The vector of segments was the real allocation, and the `(module, name)` signature removes it with less code, because the oracle only ever answered for one or two segments.

[^interning]: A map keyed by `(kind, base)` is safe because `SemType`s are compared structurally (`same_type`, `trait_types_match`); no code compares their addresses. A cache field on the base `SemType` was rejected: `with_quals` copies a whole `SemType`, so the copy would inherit a cached pointer to the unqualified type's pointer.

[^project-crlf]: The user chose to drop the `\r` trim in `SourceFile::line_text`, which was also what let a CRLF `cove.project` parse. The user then decided (2026-11-12) that `cove.project` rejects carriage returns too, with a clear message, rather than failing with the reader's generic line-1 error.

---

## Implementation Notes

- **Size.** `cloc src` code lines went from 8,760 to 8,310 (-450, inside the planned 400-470). Total lines went from 12,817 to 12,329 (-488), short of the planned 580-680: the code removed matches the plan, but the doc comments and blank lines the conventions require on the new helpers were kept, so fewer comment and blank lines went away than estimated.
- **Release test flake.** `make PROFILE=release test` fails `project/test_incremental` (line 53) now and then. The unchanged base commit does too (1 run in 8), so it predates this work.
- The type-specifier table was checked against the old `BuiltinSpecifiers` class over all keyword counts of 0 to 2 (43 million combinations) and all totals up to 7: same 40 valid sums, no difference.
