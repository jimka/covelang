# `cove fmt` — Implementation Plan

## Overview

`cove fmt` is a gofmt-style formatter in the compiler. It keeps the developer's line breaks and changes the whitespace between tokens: spaces inside a line, indentation, blank-line runs and the gap before end-of-line comments. It adds the braces a one-statement body of `if`, `else`, `for`, `while` or `do` lacks, the one change that adds tokens. Lines that `#if` skips stay as written. The VS Code extension offers it as Format Document, on the text in the editor.

The formatter needs to know what each ambiguous token is: whether `*` is a declarator, a prefix or a binary operator, whether `)` closes a cast, whether `{` opens a block or a brace list, and what each `:` and `<` is. Only the real parser knows these, with every module's type names known, so the parser records them. It writes one `TokenMark` per token into `Module::token_marks` as it consumes each token ([src/parse/parser_internal.h:117](src/parse/parser_internal.h#L117)). The new `src/format/format.cpp` then re-lexes the file with its comments and writes the formatted text. Before anything is written, it checks that the output lexes to the same tokens and comments, plus the braces it added. `cove fmt` runs the front end that `cove check` runs, up to the parsed function bodies, through `generate_c` ([src/main.cpp:665](src/main.cpp#L665)). In a project it formats every `.cove` file of `source/`; with a file, that file only. `--check` lists the files it would change, and `--print FILE` prints one file's text, which the editor reads with `--unsaved`.

**Budget (hard).** `src/`: at most **500 code lines** added, about **780** with comments and blank lines. `editors/vscode/`: at most **50 code lines**, about **80** in all. Tests, fixtures and documents are not counted, and neither are the lines of `lib/` and `tests/std/source/` that formatting changes. The estimate is 480 and 44.[^budget]

---

## Architecture Decisions

### The parser marks the tokens; the formatter reads only marks, the file and its comments

The parser fills `Module::token_marks` at the places where it consumes a token whose role the spelling does not give (table below). It does this for every command, since the cost is four bytes per token. The precedent is the parser recording places the editor index needs (`Expr::commas`, `Expr::close`, `Type::commas` in `parse_postfix_tail`, [src/parse/parse_expr.cpp:342](src/parse/parse_expr.cpp#L342)), facts that a later reader cannot rebuild from the tokens.[^why-marks] The formatter re-lexes the whole file from offset 0 with `LexRecords`, which gives the import section, the skipped lines and every comment. It then finds each token's mark by its byte offset in `Module::tokens`.

What each decision needs, and where that information comes from:

| Decision | Information | Source |
|---|---|---|
| `*` is a declarator's, a prefix or a binary operator (`T * x;` against `a * b;`) | type names of every module and header | the parser in pass 2: `TokenRole::Pointer`, `Prefix`, else binary |
| `)` closes a cast (`(T)-x` against `(a) - x`) | whether `(` starts a type name | `parse_cast`, `parse_compound_literal`: `CastClose` |
| `<`/`>` are type arguments, parameters or a lane count (`f<T>(x)` against `a < b`) | generic function names (`TypeOracle::names_generic_function`) | `parse_type_params`, `parse_type_args`, `close_angle`, the lane count: `Angle` |
| `{` opens a block or a brace list | the grammar | `parse_compound`, struct, enum, impl and trait bodies: `Block` |
| a `:` or `,` with its own spacing | the grammar | `Spaced` (`?:`, bit-field, enum base), `Tight` (`x[a:b]`, `float<3,4>`) |
| a line starts a statement or a continuation | the grammar | `TokenMark::item_start` |
| a body lacks braces | the grammar | `TokenMark::body`, `braces_after` (`Parser::parse_body`) |
| tokens C's preprocessor reads, which may be stringized | libclang's macro roles (`TypeOracle::macro_roles`) | `Verbatim` on `MacroRole::Other` pieces, attribute arguments and a type macro call's arguments |
| which lines `#if` skips | libclang (`decide_conditionals`) | `Module::skipped` |

### The rules the formatter applies

The formatter applies the mechanical rules of the Formatting section of `docs/conventions.md` that change no line break: the spacing below, four spaces per block level, `case` and `default` one level out, preprocessor lines in column 1, `*` with the name, `{}` for an empty body, a compound literal's `{` right after its `)`, one space inside a one-line brace list, and braces on every body. From "Comments and numbers" it applies: an end-of-line comment starts four spaces after its code, and the one-line end-of-line comments of consecutive lines line up. It also collapses blank lines: at most one in a row, none directly after a block's `{` or before its `}`, none at the start of the file, and the file ends in one LF. It does not add the blank lines the conventions ask for (before `return`, around a statement over several lines), and it does not report lines over 120 characters. `tools/style_check.py` keeps checking those rules.[^no-blank-rules]

### Spacing: one ordered rule list, the first rule that applies decides

Between two tokens on one output line, the first matching rule gives the gap. A *word* is an identifier, keyword, number or character or string literal. A *paren keyword* is one of `alignas alignof export sizeof static_assert typeof typeof_unqual _Atomic _BitInt`.[^paren-keywords]

1. Both tokens are `Verbatim`: one space when the source has any blank or comment between them, else none.
2. `{` directly followed by `}`: none.
3. After `(`, `[`, `.`, `->`, `?.`, `::`, `...`, `!`, `~`, a `Prefix`, a `Pointer`, a `CastClose`, an `Angle` `<` or a `Tight` token: none.
4. Before `)`, `]`, `,`, `;`, `::`, an `Angle` token, a `Tight` token, a `++` or `--` without a role (postfix), or a `:` without a role (a label, `case`, `default`, a bound): none.
5. Before `(`, none after an identifier, a paren keyword, `)`, `]` or an `Angle` `>`. Before `.`, `->`, `?.` or a `[` whose next token is not `[`, none after a word, `)`, `]`, `}` or an `Angle` `>`.
6. Otherwise one space.

When the result is none and both tokens are punctuators, the formatter checks whether the two texts joined would lex as a longer punctuator (`punct_length`, new in `src/lex/lexer.cpp`). If so, it keeps one space, so `- -x` stays `- -x` and never becomes `--x`.

| Before | After | Rule |
|---|---|---|
| `int*p=&x;` | `int *p = &x;` | `*` is `Pointer` (3), `&` is `Prefix` (3), `=` (6) |
| `T * x;` where `T` is a typedef | `T *x;` | the parser read a declaration |
| `a * b;` where `a` is a variable | `a * b;` | binary, no role (6) |
| `x=( uint64_t )*p` | `x = (uint64_t)*p` | `CastClose` (3), then `Prefix` (3) |
| `y = (a) - b` | `y = (a) - b` | grouping `)` has no role; binary `-` (6) |
| `List< int >l; if(a<b){` | `List<int> l; if (a < b) {` | `Angle` (3, 4); comparison (6); `if` is no paren keyword (6) |
| `float< 4 , 4 > m; s[ a : b ]` | `float<4,4> m; s[a:b]` | `Tight` (3, 4) |
| `x?y:z; case 1 : ; unsigned m:3;` | `x ? y : z; case 1:; unsigned m : 3;` | `Spaced` (6); a role-less `:` (4) |
| `<T : ops::Ord>`, `enum E:int` | `<T: ops::Ord>`, `enum E : int` | bound `:` (4); enum base `Spaced` (6) |
| `(Error) {a,b}`, `= {1,2}`, `{ }` | `(Error){ a, b }`, `= { 1, 2 }`, `{}` | (3), (6), (2) |
| `f (a,.y=2)`, `sizeof (int)`, `return(x)` | `f(a, .y = 2)`, `sizeof(int)`, `return (x)` | (5), (6), paren keyword (5), (6) |
| `p -> x`, `i ++`, `++ i`, `[[ nodiscard ]]` | `p->x`, `i++`, `++i`, `[[nodiscard]]` | (3, 5), (4), (3), (3, 4) |
| `STR(a+b)`, where `STR` stringizes its argument | `STR(a+b)` | `Verbatim` (1) |

### Indentation: block frames, item starts, and continuation lines that keep their alignment

Every line's indentation is a multiple of four spaces, from a stack of frames, except on continuation lines. A frame is pushed by a `Block` `{` or an added `{`. It holds `outer`, the level its `}` stands at, and `inner`, the level of its items. A line that starts with:

- a preprocessor line (a `Directive` token) starts in column 1, its text as written;
- the `}` of a frame stands at `outer`;
- a token with `item_start` stands at `inner`, or one level less for `case` and `default`;
- a `Block` `{` (a body on a line of its own) stands at the frame's `inner`;
- any other token is a *continuation line*.

Only an item start that begins a line becomes the frame's *current item*: its level and its output line are recorded. A `{` pushes `outer` = the current item's level and `inner` = `outer + 1`. So `case 1: {` puts its statements one level in and its `}` under `case`, as `tools/style_check.py` expects.

A continuation line keeps lining up with what it lined up with.[^continuation] Let `c` be its first token's old column. The formatter searches the output lines from the current item's line to the line above, nearest first, for a token whose old column is `c`. If it finds one, the line starts at that token's new column. Otherwise the line moves by as many columns as the current item's first line moved.

| Before | After |
|---|---|
| `x=foo(a,`<br>`      b);` | `x = foo(a,`<br>`        b);` (`b` lined up with `a`, which moved two columns) |
| `int t[] = {`<br>`    1,`<br>`};` | unchanged: `1` matches no token at column 4 and the item did not move; `}` matches `int` at column 0 |
| `   if (x) {`<br>`   }`<br>`   else {` | `    if (x) {`<br>`    }`<br>`    else {` (`else` matches the `}` above) |

In the import section, which the parser does not read, each `import` and `export` token is an item start. Columns count code points, not bytes, everywhere the formatter measures one (a byte that is not `0b10xxxxxx` counts one).

### Braces: the parser marks unbraced bodies, the formatter adds `{` and `}`

`Parser::parse_body(BodyStart kind)` replaces `parse_statement()` for the body of `if`, of `else` unless an `if` follows, of `while` (not `switch`), of `for` and of `do`. For a body that does not start with `{`, it sets `TokenMark::body` on the body's first token and increments `braces_after` on its last token.

The formatter writes ` {` right after the token before the body, on that token's line and before any comment. It writes each `}` right after the body's last token. A `}` goes on a line of its own, at the frame's `outer` level and after that line's end-of-line comment, when the body started on a later line than its head. A `}` also goes on its own line when an earlier `}` of the same token did. Otherwise it follows the body's last token after one space. An `else` after a `Then` body's `}`, or the `while` after a `Do` body's, joins the `}`'s line when that `}` stands alone and no comment comes between. Otherwise, a token that followed the body on its line starts a new line after a `}` that stands alone.

| Before | After |
|---|---|
| `if (x) return;` | `if (x) { return; }` |
| `if (x)`<br>`    a();`<br>`else`<br>`    b();` | `if (x) {`<br>`    a();`<br>`} else {`<br>`    b();`<br>`}` |
| `do`<br>`    x();`<br>`while (c);` | `do {`<br>`    x();`<br>`} while (c);` |
| `if (x) // why`<br>`    y();` | `if (x) { // why`<br>`    y();`<br>`}` |
| `else if (y) z();` | `else if (y) { z(); }` (the `if` after `else` takes no braces) |
| `while (busy()) ;` | `while (busy()) { ; }` |

A preprocessor line between the body's first and last token (an `#if` with an `#else` inside the body) makes the added braces wrong in some build. So the formatter adds none for that body. It warns at the head: `cove fmt adds no braces around this body, as preprocessor lines stand inside it; add them in every branch by hand`.[^if-in-body]

### Comments

- A comment alone on its lines takes the indentation of the next line of code. If that line starts with the `}` that closes the comment's frame, or is a preprocessor line, it takes the frame's `inner` level. At the end of the file it takes column 1.
- An end-of-line comment (code before it, nothing after its last line) starts four spaces after the code. One-line end-of-line comments on consecutive lines start at one column: four past the longest code among them.
- A comment with code after it on its line keeps the blanks written on both sides of it.
- A comment that spans lines moves its later lines by as many columns as its first line moved. Blanks are added or removed at their start, never anything else, so doc-comment prose is untouched.
- A comment inside a `Directive` token's lines is part of the directive and is not placed again.

### Lines `#if` skips, preprocessor lines and the first `#!` line stay as written

Each run of `Module::skipped` is copied line for line, and so is a `#!` first line. Tokens and comments inside them are not formatted, and they open and close no frame. A `Directive` token moves to column 1 and keeps its text, continuation lines included.

### Safety check: the output must lex as the input did

After writing a module's text, the formatter lexes it with `tokenize` from offset 0 and compares two things. First, the token texts must equal the input's, with the added `{` and `}` in their places. Second, the comments must equal the input's after each comment line loses its leading blanks. A difference, or a lexer error, is reported as `cove fmt cannot format '<path>': its formatted text reads differently at line <n>, which is a bug in cove fmt; the file is left as it was`. That file is then neither written nor printed.

### What `cove fmt` formats, and when it formats nothing

| Command | Formats |
|---|---|
| `cove fmt` in a project | every `.cove` file of `source/`, test files included |
| `cove fmt FILE` | `FILE` only, not the modules it imports |
| `--libraries` | also the modules the run reads from `COVE_PATH` and the system directory |

In a project, `load` loads every file of `source/` with `load_files`, through the list `find_test_files` gives ([src/main.cpp:1073](src/main.cpp#L1073), the way `check_unloaded_files` loads unloaded files). It then sets `is_test_file` from `is_test_module` on each module, since the parser reads a test file differently (spec 7.9).[^all-files]

`cove fmt` writes nothing unless the whole run parses: the import pre-pass, lexing, the `#if` decisions, both parse passes and collection, with no error. Otherwise the errors are reported as by `cove check`, and `run_program` adds `cove: note: nothing is formatted: cove fmt needs a program that parses`.[^whole-program]

| Mode | Writes | Prints | Exit |
|---|---|---|---|
| default | each file whose text changes | each such path, sorted, one per line | 0 |
| `--check` | nothing | each path that would change | 1 if any, else 0 |
| `--print FILE` | nothing | `FILE`'s formatted text | 0 |
| any, after an error | nothing | the errors and the note | 1 |

`--print` finds its module by `std::filesystem::equivalent`, as `write_extract` does ([src/sema/extract.cpp:730](src/sema/extract.cpp#L730)). A `FILE` that the run does not format is the error `'<FILE>' is not a file cove fmt formats in this run`. `--check` and `--print` exclude each other. `--unsaved` needs `--print`, so text the editor has not saved is never written to disk.

### The driver: a `generate_c` parameter, as `check`, `--index` and `--extract` are

`generate_c` gets a last parameter, `const cove::FormatRequest *format`, null except for `cove fmt`. When `format` is set, `collect_tests` is skipped, since `cove fmt` reads no marks. After the bodies, the function returns `done(ok && error_count() == 0 && format_program(program, *format))` and prints no C. The precedent is `generate_c`'s `check_only`, `index` and `extract`. `build_project` and `build` pass `&opts.format` for `fmt`. `run_loaded` gives a single file's `fmt` the C directory `check` uses (`run_build_dir`). Bodies are parsed without recovery, as in a build, since nothing is formatted after an error anyway.

### The extension: Format Document runs `cove fmt --unsaved --print`

`editors/vscode/format.js` registers a `DocumentFormattingEditProvider` for `cove` files. It runs `cove fmt --print <file>`, adding `basename(file)` for a file alone, in the target's directory that `checkTarget` gives. It goes through `checkWith`, which adds `--unsaved` and sends every unsaved document, with the document's own text given explicitly, as `extract.js`'s `query` does ([editors/vscode/extract.js:140](editors/vscode/extract.js#L140)). On status 0 it returns one `TextEdit` that replaces only the part between the common prefix and the common suffix of the old and new text, so the cursor outside it stays put. It returns no edit when the document changed while cove ran. It shows cove's first stderr line on any other status, and the cove-is-older message on status 2. It refuses in an untrusted workspace, as extract does.[^unsaved-print]

---

## Public API

```cpp
// src/program.h, beside Module

/** What cove fmt (src/format/format.cpp) cannot tell from a token's spelling; set by the parser. */
enum class TokenRole : uint8_t {
    Other,      // the spelling and the tokens beside it decide
    Prefix,     // a prefix operator: & * + - ++ -- ! ~ (C23 6.5.3)
    Pointer,    // the * of a declarator or a type name
    CastClose,  // the ) of a cast, or of a compound literal's type
    Angle,      // a <, > or >> of type parameters, type arguments or a lane count
    Tight,      // the : of x[a:b], the , of float<3,4>
    Spaced,     // the : of ?:, of a bit-field and of an enum's fixed type
    Block,      // the { of a compound statement, or of a struct, union, enum, impl or trait body
    Verbatim,   // read as C's preprocessor reads it: a macro argument C looks nothing up in, an attribute's argument,
                // a type macro call's argument
};

/** The unbraced body of `if`, `else`, `for`, `while` or `do` that starts at a token, which cove fmt braces. */
enum class BodyStart : uint8_t {
    None,
    Then,   // of `if`: an `else` after it joins its `}`
    Do,     // of `do`: the `while` after it joins its `}`
    Other,  // of `else`, `for` or `while`
};

/** What the parser found about one token of Module::tokens, for cove fmt. */
struct TokenMark {
    TokenRole role = TokenRole::Other;
    BodyStart body = BodyStart::None;
    bool item_start = false;   // the first token of a declaration, statement, member, enumerator, or impl or trait item
    uint8_t braces_after = 0;  // how many unbraced bodies end at this token
};

// in struct Module, after `tokens`:
    /** One per token of `tokens`, filled by the parser (Parser::mark); sized by the module's first Parser. */
    std::vector<TokenMark> token_marks;
```

```cpp
// src/format/format.h
namespace cove {

/** What `cove fmt` does with the files it formats (docs/build/commands.md, Formatting). */
struct FormatRequest {
    bool check = false;      // --check: write nothing, print each file that would change
    std::string print;       // --print FILE: write nothing, print FILE's formatted text
    bool libraries = false;  // --libraries: also the modules of COVE_PATH and the system directory
};

/**
 * The formatted text of `module`'s file (docs/conventions.md, Formatting), from its tokens, comments, skipped lines and
 * the marks its parse left; nullopt after reporting that the safety check failed.
 */
std::optional<std::string> format_module(const Module &module);

/**
 * Format the modules `request` selects of a program whose parse reported no error: a project's source root, or a
 * single file's entry, and with `libraries` the rest. Writes, lists or prints as `request` says.
 *
 * @returns false after reporting an error, or under `check` when a file would change.
 */
bool format_program(const Program &program, const FormatRequest &request);

} // namespace cove
```

```cpp
// src/lex/lexer.h
/** The length of the punctuator the lexer takes at the start of `text`, 0 when none starts it. */
size_t punct_length(std::string_view text);

// src/support/source.h
/** A SourceFile of `text` named `path`, its line starts filled; load_source and cove fmt's check build theirs so. */
std::unique_ptr<SourceFile> make_source(const std::string &path, std::string text);
```

```cpp
// src/parse/parser_internal.h, Parser, a new group "parser.cpp: marks for cove fmt (Module::token_marks)"
void mark(size_t at, TokenRole role);          // token `at`, when it is a token of the module
void mark_item(size_t at);
void mark_verbatim(size_t begin, size_t end);  // tokens begin up to end
Stmt *parse_body(BodyStart kind);              // parse_stmt.cpp
std::vector<TokenMark> &_marks;                // the module's token_marks
```

---

## Internal Structure

The formatter's state, in `format.cpp`'s anonymous namespace:

```cpp
/** A token or comment of the file in source order, with its mark; tokens of skipped lines and comments inside a
 * directive are left out. */
struct Piece { const Token *token; const Comment *comment; TokenMark mark; uint32_t line, col, end_line; };

/** An open `{`, real (`added` None) or added. */
struct Frame { uint32_t outer, inner, item_level; size_t item_line; int32_t item_shift; BodyStart added; bool own_line; };

/** An output line: its indentation and code, its one-line end-of-line comment (aligned at the end), and each token's
 * old and new column, which continuation lines search. */
struct OutLine { std::string code; std::string comment; std::vector<std::pair<uint32_t, uint32_t>> columns; };
```

`format_module` runs in this order:

1. Re-lex: `tokenize(*module.file, 0, &records)`.
2. Build the offset-to-mark map from `module.tokens` and `module.token_marks`. Tokens before `module.imports.end` spelled `import` or `export` get `item_start`.
3. Find each unsafe unbraced body: walk the pieces with a stack of body starts, and at each `braces_after` pop that many, marking a body unsafe when a `Directive` token lies between its start and the current token.
4. Walk the pieces and skipped runs in source order, writing `OutLine`s:
    - Blank lines come from the source line numbers: at most 1, and 0 at the places the blank-line rule names.
    - A piece that starts a source line starts an output line, indented by the Indentation rules.
    - Comment lines wait until the next code line's indentation is known.
    - Any other piece follows on the line with the gap rules.
    - Added braces are written as the Braces decision says.
5. Align the end-of-line comments by runs, join the lines with LF, and end the text with one LF.
6. Run the safety check.

---

## Ordered Implementation Steps

Work in a worktree. Bracketed numbers are each step's estimated share of the code-line budget.

1. **Marks** ([src/program.h](src/program.h)) [18]: add `TokenRole`, `BodyStart`, `TokenMark` and `Module::token_marks` as in Public API. Check: `make` builds.
2. **Parser marks** ([src/parse/parser_internal.h](src/parse/parser_internal.h), `parser.cpp`, `parse_decl.cpp`, `parse_expr.cpp`, `parse_stmt.cpp`) [55]:
    - Add `_marks`, bound in `Parser::Parser` ([src/parse/parser.cpp:242](src/parse/parser.cpp#L242)), which first does `module.token_marks.resize(module.tokens.size())` when the sizes differ.
    - Add `mark`, `mark_item` and `mark_verbatim`, which ignore an index past the end. A synthetic `;` of `_line_end` comes only after an error, and `cove fmt` formats nothing after an error.
    - `Prefix`: before `advance()` in `parse_unary` ([parse_expr.cpp:217](src/parse/parse_expr.cpp#L217)).
    - `CastClose`: before `expect(")", "after the type name")` in `parse_cast` (line 188), and on `_pos - 1` at the start of `parse_compound_literal` (line 205), which also covers `sizeof(T){…}`.
    - `Pointer`: in `parse_declarator`'s `while (at("*"))` loop ([parse_decl.cpp:1310](src/parse/parse_decl.cpp#L1310)).
    - `Angle`: the `<` and the `>` of `parse_type_params` (lines 520 and 535), the `<` of `parse_type_args` (line 545), the token at the cursor in `close_angle` (line 559) whatever the branch, and the lane count's `<` (line 879).
    - `Tight`: the matrix `,` (line 882, on `_pos - 1` after `accept`), and the slice `:` in `parse_postfix_tail` ([parse_expr.cpp:302](src/parse/parse_expr.cpp#L302)).
    - `Spaced`: the `:` before `expect(":", "in conditional expression")` (parse_expr.cpp:128), the bit-field `:` (parse_decl.cpp:438), and the enum base `:` (line 1116).
    - `Block`: the `{` of `parse_compound` (parse_stmt.cpp:251), `parse_struct_body` (parse_decl.cpp:1173), `parse_enum_body` (1239), the impl (615) and the trait (715).
    - `item_start`: at the start of `parse_top_level_item` (169) and `parse_statement` (parse_stmt.cpp:191); for each item in `parse_compound`'s loop (259), in `parse_items_until_brace` before each directive and item (702, 704), and for each enumerator in `parse_enum_body`'s loop.
    - `Verbatim`: the piece of a `MacroTokens` argument in `parse_macro_argument` ([parse_expr.cpp:549](src/parse/parse_expr.cpp#L549)); from the first piece's `begin` to the last piece's `end` in `parse_attribute` ([parser.cpp:1048](src/parse/parser.cpp#L1048)); and the tokens inside the parentheses that `skip_balanced` steps over for a type macro call (parse_decl.cpp:1059).
    - `parse_body` in `parse_stmt.cpp`, called from `parse_if` (then `Then`, else `Other` unless `at("if")`), `parse_while_or_switch` (`Other` for `While` only), `parse_do_while` (`Do`) and `parse_for` (`Other`).

    Check: `make`, then `tests/run.sh` on `tests/run` and `tests/diagnostics`. Behaviour must not change, since nothing reads the marks yet.
3. **Lexer and source helpers** [12]: `punct_length` over `PUNCTUATORS` ([src/lex/lexer.cpp:84](src/lex/lexer.cpp#L84)); `make_source`, which `load_source` ([src/support/source.cpp:190](src/support/source.cpp#L190)) now calls for its line starts. Check: `make`.
4. **Formatter** (`src/format/format.h`, `src/format/format.cpp`, each with the license header) [335]: everything under Architecture Decisions from Spacing to Safety check, plus `format_program`'s module choice and its three modes. The Makefile finds `src/**/*.cpp` by itself ([Makefile:69](Makefile#L69)). Check: `make`, `make lint`.
5. **Driver** ([src/main.cpp](src/main.cpp)) [60]:
    - `Options::format` (a `cove::FormatRequest`). `parse_options` reads `--check`, `--libraries` and `--print FILE`, the last in `takes_value` and `take_option_value`.
    - Add `"fmt"` to `known_command`.
    - In `OPTION_USES`, split `--c-visibility` into a row of its own, for `emit check build run test query fmt`. Add `fmt` to the rows of `--release`, `--root`, `--cflag` and `--unsaved`. Add the row `{"--check --print --libraries", "fmt", OptionMode::Any, ""}`.
    - In `check_mode_options`, add `--check` with `--print`: `'--check' and '--print' exclude each other`. Add `fmt --unsaved` without `--print`: `'cove fmt --unsaved' needs '--print FILE': it never writes a file the editor has not saved`.
    - `load` for `fmt` in a project, as decided above. Its error for an empty `source/` is `no .cove files in source/`.
    - The `generate_c` parameter and its two callers. `build_project` returns 0 after `fmt`, as after `check`.
    - `run_loaded`'s `run_dir` for `fmt`.
    - The `run_program` note.
    - `USAGE`: the command `fmt  rewrite the source files in the layout of docs/conventions.md, keeping line breaks`, the three options, and `fmt` in `--unsaved`'s line.

    Check: `build/debug_checked/cove fmt --check` in `tests/project/fixture` runs.
6. **Fixtures** (`tests/format/<name>/main.cove` and `expected.cove`, plus any module a fixture imports) and `check_format` in [tests/run.sh](tests/run.sh), started by a loop after the diagnostics loop (line 772). `check_format` copies the directory to `$work`, runs `cove fmt main.cove` there, diffs `main.cove` against `expected.cove`, then runs `cove fmt --check expected.cove`, which must exit 0 and print nothing (idempotence). Fixtures: `spacing`, `types` (the rows that need type names: a typedef against a variable, a generic function against comparisons, a cast against grouping), `indentation`, `braces`, `comments`, `blank-lines`, `preprocessor` (a skipped `#if 0` run with odd spacing, `#pragma` in a body, a body with `#if`/`#else` inside left unbraced). Add the header comment line for `tests/format/<name>/`.
7. **CLI test** `tests/project/test_fmt.sh`, which builds its own project as `test_extract.sh` does: the cases marked *project* under Expected Behaviour.
8. **Format std and its tests:** run `cove fmt --libraries` in `tests/std` with the release build, then read the whole diff of `lib/` and `tests/std/source/`. A change that breaks a convention is a formatter bug: fix it in step 4, or stop and report it. Commit the result as a change of its own, run `make api-docs`, and check `python3 tools/style_check.py lib` prints nothing.
9. **std check** in `tests/run.sh`: `check_fmt_std` copies `tests/std` to `$work/std` and runs `cove fmt --check --libraries` there. It passes when the command exits 0 and prints nothing. Report it as `fmt/std`, started after `check_std`.
10. **Extension** ([editors/vscode/format.js](editors/vscode/format.js), new, with the license header; [editors/vscode/extension.js](editors/vscode/extension.js): `registerFormatting(context)`) [44]. In `tests/project/test_vscode.sh`, add `registerDocumentFormattingEditProvider` and `TextEdit.replace` to the stub, and test the cases marked *editor* below against the real cove.
11. **Documents:** every item of Documentation Impact.
12. **Verification** as below.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Create | `src/format/format.h` |
| Create | `src/format/format.cpp` |
| Modify | `src/program.h` |
| Modify | `src/parse/parser_internal.h` |
| Modify | `src/parse/parser.cpp` |
| Modify | `src/parse/parse_decl.cpp` |
| Modify | `src/parse/parse_expr.cpp` |
| Modify | `src/parse/parse_stmt.cpp` |
| Modify | `src/lex/lexer.h` |
| Modify | `src/lex/lexer.cpp` |
| Modify | `src/support/source.h` |
| Modify | `src/support/source.cpp` |
| Modify | `src/main.cpp` |
| Create | `editors/vscode/format.js` |
| Modify | `editors/vscode/extension.js` |
| Create | `tests/format/{spacing,types,indentation,braces,comments,blank-lines,preprocessor}/main.cove`, `expected.cove` |
| Modify | `tests/run.sh` |
| Create | `tests/project/test_fmt.sh` |
| Modify | `tests/project/test_vscode.sh` |
| Modify | `lib/**/*.cove`, `tests/std/source/**/*.cove` (as step 8 formats them) |
| Modify | `docs/api/*.md` (by `make api-docs`, if step 8 moves a line) |
| Modify | `docs/build/commands.md`, `docs/build.md` |
| Modify | `docs/editors/checking-and-navigation.md`, `docs/editors.md` |
| Modify | `docs/conventions.md` |
| Modify | `README.md` |
| Modify | `ARCHITECTURE.md`, `CLAUDE.md`, `tests/CLAUDE.md` |
| Create | `.agents/ssot/formatting.md` |
| Modify | `.agents/ssot/README.md`, `.agents/ssot/code-conventions.md` |

---

## Expected Behaviour

The tables under Architecture Decisions are cases too: each Spacing, Indentation and Braces row is one fixture line, unit-tested through `tests/format`. Beyond them:

**Fixtures** (`tests/format`, unit-testable):

- `case 1:` and `default:` one level left of the statements under them; `case 1: {` with its statements one level in and its `}` under `case`.
- A goto label stays at the level of its statements.
- A function body's `{` alone on its line (Allman) stays on its line, at the function's level.
- `struct`, `enum`, `impl` and `trait` bodies are one level in. An enumerator after a `,` on a new line is at the items' level.
- Tabs in indentation become spaces.
- Two statements on one line, `}` with `else` on the next line, and a one-line block `{ return x; }` keep their line breaks.
- Three blank lines become one.
- A blank line after a block's `{` or before its `}` goes, as do blank lines at the file's start. The file ends in exactly one LF, and no line ends in blanks.
- End-of-line comments of three consecutive lines line up four columns past the longest code. A lone one gets exactly four spaces.
- A `/** … */` doc comment that moves from column 0 to column 4 has its ` *` lines moved by 4 too.
- A comment line before `}` stands at the block's item level, and before `case` at the label's level.
- An inline `f(a /* x */, b)` keeps its blanks.
- `#if 0` … `#endif` lines are output byte for byte, odd spacing included. An indented `#pragma` moves to column 1.
- `if (x)` with `#if A` / `#else` inside its unbraced body gets no braces, and the warning goes to stderr.
- `cove fmt --check expected.cove` exits 0 for every fixture.

**Project** (`test_fmt.sh`, unit-testable):

- In a project with `main.cove`, `util.cove` (which `main` does not import) and `util_test.cove`, all unformatted, `cove fmt` prints the three paths, sorted, and rewrites them. A second `cove fmt --check` prints nothing and exits 0.
- `cove fmt --check` on an unformatted file prints its path, exits 1 and leaves the file unchanged.
- `cove fmt --print source/util.cove` prints the formatted text and leaves the file unchanged.
- `cove fmt --unsaved --print source/util.cove`, with an unformatted text for that file on stdin, prints that text formatted.
- A syntax error in `util.cove` gives the error, then `cove: note: nothing is formatted: cove fmt needs a program that parses`, exit 1, and no file changed.
- `--check --print x` and `--unsaved` without `--print` exit 2 with their messages. `--print` of `source/missing.cove` gives `is not a file cove fmt formats in this run`.
- With `COVE_PATH` naming a library directory whose module `main` imports, the module is not touched without `--libraries` and formatted with it.
- `cove fmt other.cove` on a file outside a project formats that file and not the sibling module it imports.

**Editor** (`test_vscode.sh`, against the real cove, unit-testable through the stub):

- Format Document on an unsaved, unformatted document returns one edit that covers only the changed middle, and the text after the edit is `cove fmt`'s.
- An already formatted document gets no edit.
- An untrusted workspace refuses with a message, and a syntax error shows cove's first error line.

**Manual** (VS Code): Format Document and format on save (`editor.formatOnSave`) format the buffer, keep the cursor where the text around it did not change, and leave the file on disk alone until saved.

**Not directly testable:** the safety check's error, which only a formatter bug triggers. Check it once by hand, by breaking the gap rules so they glue `- -x`, and then restore the rules.

---

## Verification

- `make`, `make PROFILE=release` and `make lint` pass.
- Size, from the worktree, against the start point `main`:

    ```sh
    git diff main -U0 -- src/ | grep '^+[^+]' | grep -vE '^\+\s*(//|/?\*|$)' | wc -l        # at most 500
    git diff main --numstat -- src/ | awk '{a+=$1} END {print a}'                          # at most 780
    git diff main -U0 -- editors/vscode/ | grep '^+[^+]' | grep -vE '^\+\s*(//|/?\*|$)' | wc -l   # at most 50
    ```

    More than a few lines over the budget: stop and report, rather than trimming by cleverness.
- `tests/run.sh` checks: every `format/*`, `fmt/std`, `project/test_fmt`, `project/test_vscode`, then the whole `make test`, run through the memory-guarded wrapper, one heavy run at a time.
- `python3 tools/style_check.py lib` prints nothing.
- `make docs` builds with `--strict`, which checks the new anchors.
- `grep -rn 'cove fmt' docs/build/commands.md docs/editors/checking-and-navigation.md docs/conventions.md README.md` finds each section.
- Manual: Format Document in VS Code with the packaged extension, as under Expected Behaviour.

---

## Documentation Impact

- **[docs/build/commands.md](docs/build/commands.md):**
    - A `cove fmt` row in Commands ("rewrite every `.cove` file of `source/` in Cove's layout ([Formatting](#formatting))" | "the file only").
    - Option rows for `--check`, `--print FILE` and `--libraries`. `--unsaved` gains `cove fmt`. `--release`, `--root`, `--cflag` and `--c-visibility` apply to `fmt`.
    - A new `## Formatting` section after Checking. It covers what the formatter changes and what it keeps (line breaks, long lines, skipped lines, preprocessor text) with a before/after `cove` fragment; that it needs a program that parses and why (type names decide `*`); the files it formats; the modes table; the safety check; the warning for a body with `#if` lines; and the stringizing note for a value argument that a macro also stringizes, as `assert` does, whose text then shows the formatted spacing.
- **[docs/build.md](docs/build.md):** under "The command line", `- [Formatting](build/commands.md#formatting)`.
- **[docs/editors/checking-and-navigation.md](docs/editors/checking-and-navigation.md):** a `## Formatting` section covering Format Document, format on save through VS Code's `editor.formatOnSave`, the unsaved text, a trusted workspace, and that a file whose program does not parse is not formatted. **[docs/editors.md](docs/editors.md):** "formats a file with `cove fmt`" in the opening paragraph's list, and the index line `- [Formatting](editors/checking-and-navigation.md#formatting)`.
- **[docs/conventions.md](docs/conventions.md)** Formatting section, first paragraph: `cove fmt` applies the spacing, indentation, brace and comment rules below, keeping line breaks, so the rules about where lines break, blank lines between steps and line length stay the writer's, which `tools/style_check.py` checks in Cove's repository.
- **[README.md](README.md):** after the Queries item, "- Formatting: `cove fmt` lays out spaces, indentation, braces and end-of-line comments by the code conventions, keeping your line breaks, and VS Code's Format Document runs it ([how](docs/build/commands.md#formatting))."
- **[ARCHITECTURE.md](ARCHITECTURE.md):**
    - Item 2: the parser's marks (`Module::token_marks`, `TokenMark`, `Parser::mark`, `mark_item`, `mark_verbatim`, `parse_body`).
    - Item 7: `cove fmt`, its `load` of every file of `source/`, `generate_c`'s `format`, the note.
    - Item 9: `format.js`.
    - A new item 10, **Formatter** (`src/format/`), describing `format_module`'s steps and `format_program`.
- **[CLAUDE.md](CLAUDE.md):** the CLI line gains `fmt`; the Architecture list gains item 10, Formatter (`src/format/`). **[tests/CLAUDE.md](tests/CLAUDE.md):** the `tests/format` fixtures, `fmt/std` and `test_fmt.sh` in "What `make test` checks".
- **[.agents/ssot/formatting.md](.agents/ssot/formatting.md)** (new), with three parts:
    - Decisions: the user's four (2026-12-18).
    - Plan choices: everything else this plan chose.
    - Known gaps: none known.

    It also gets a line in [.agents/ssot/README.md](.agents/ssot/README.md), after Code conventions: "- [Formatting](formatting.md): `cove fmt` keeps line breaks and changes only the whitespace between tokens, adding braces to one-statement bodies; `#if`-skipped lines verbatim; the parser marks each token's role; nothing formatted unless the program parses; `--check`, `--print`, Format Document." [.agents/ssot/code-conventions.md](.agents/ssot/code-conventions.md): one line saying that `cove fmt` applies the layout rules that change no line break, and that `style_check.py` stays for the rest.
- No spec, tour, rationale or `docs/from-c.md` change: formatting is tooling and changes no rule of the language.

---

## Potential Challenges

- **A token the parser consumes in a place this plan does not list** keeps `TokenRole::Other`, and a `*`, `&`, `+` or `-` then reads as binary. Mitigation: the `types` fixture covers every declarator form (`T *x`, `(T *)p`, `List<T *>`, `T (*f)(int)`, `impl T *`). The std run of step 8 shows any other place as a visible `a * b` in a declaration.
- **`_split_greater`**: the `>>` that closes two type argument lists is one token. `close_angle` marks it `Angle` on both calls, which is harmless.
- **Comments in directive tokens**: `lex_directive` skips comments inside a preprocessor line, so the `LexRecords` of the re-lex may list them. Leave out every comment whose first line lies within a `Directive` token's lines.
- **Continuation lines matching a token by chance** at the same old column align to that token's new column. The result is stable, since a second run moves nothing, and the `indentation` fixture has a case.
- **A test file loaded outside a test build**: `is_test_file` must not change what collection does before bodies are parsed. Run `tests/project/test_fmt.sh`'s test file case, and `tests/std` (all test files) in step 8.
- **Speed**: `cove fmt` in `tests/std` parses all of std. The release build takes seconds, so the `fmt/std` check uses the `$COVE` that `make test` gives and stays one check.

---

## Critical Files

- [src/main.cpp](src/main.cpp): `generate_c` (665), `build_project` (913), `build` (791), `load` (1073), `run_loaded` (1101), `run_program` (1229), `OPTION_USES` (382), `check_mode_options` (455): the precedent for the driver.
- [src/parse/parser_internal.h](src/parse/parser_internal.h), [src/parse/parser.cpp](src/parse/parser.cpp) (`Parser::Parser`, `parse_or_defer`, `close_angle`, `parse_attribute`), [src/parse/parse_decl.cpp](src/parse/parse_decl.cpp), [src/parse/parse_expr.cpp](src/parse/parse_expr.cpp), [src/parse/parse_stmt.cpp](src/parse/parse_stmt.cpp): every marking site.
- [src/lex/lexer.h](src/lex/lexer.h), [src/lex/lexer.cpp](src/lex/lexer.cpp): `tokenize`, `LexRecords`, `PUNCTUATORS`, `lex_directive`.
- [src/support/source.h](src/support/source.h): `Comment`, `TextRange`, `load_source`, `unsaved_text`, `write_file`.
- [src/program.h](src/program.h): `Module` (`tokens`, `skipped`, `imports`, `in_source_root`, `is_test_module`), `Program::entry`, `project_build`.
- [src/sema/extract.cpp](src/sema/extract.cpp) `write_extract` (712): finding a module by its file.
- [editors/vscode/extract.js](editors/vscode/extract.js) `query` (140) and [editors/vscode/check.js](editors/vscode/check.js) `checkTarget` (154) and `checkWith` (317): the precedent for format.js.
- [docs/conventions.md](docs/conventions.md) Formatting (254) and Comments and numbers (327); [tools/style_check.py](tools/style_check.py), which must still pass on `lib/`.
- [.agents/ssot/preprocessor.md](.agents/ssot/preprocessor.md), [.agents/ssot/code-conventions.md](.agents/ssot/code-conventions.md), [.agents/ssot/editor-index.md](.agents/ssot/editor-index.md) (`--unsaved`).

---

## Non-Goals

- **Moving or adding line breaks**, the added braces aside: a `{` on a line of its own, `}` and `else` on separate lines, a one-line block, two statements on one line and a long line all stay. This follows from the user's decision to keep line breaks.
- **Adding blank lines** that the conventions ask for (before `return`, around a statement over several lines, before the export lines). Those are the writer's, and `style_check.py` reports them in Cove's repository.
- **Replacing `tools/style_check.py`** with `cove fmt --check`: the checker covers rules the formatter does not apply (line length, one statement per line, block lines, the blank-line rules), so a replacement would have to grow a checker of its own. This is a follow-up.
- **Reporting lines over 120 characters**: left to `style_check.py`.
- **Range formatting** and format-on-type in the editor.
- **Formatting the documents' `cove` blocks** and the test programs under `tests/run`, `tests/errors` and `tests/diagnostics`, whose layout may be what they test.
- **Formatting a file of a program that does not parse.** Each file's parse depends on every module's type names, and nothing is formatted after an error.

---

## Notes

[^budget]: Estimated code lines. `src/program.h` 18. The parser 55: helpers 22, sites 28, `parse_body` and its five callers 5. `punct_length` 8 and `make_source` 4. `format.cpp` and `format.h` 335: gap rules 45, pieces and the mark map 35, frames and indentation 60, added braces with the unsafe-body pass 40, comments 40, blank lines 12, line joining and comment alignment 20, the safety check 25, `format_program` 38, header 12, the rest glue. `main.cpp` 60: options 20, `OPTION_USES` 4, `check_mode_options` 6, `load` 10, `generate_c` and its callers 8, the note 4, `USAGE` 8. That is 480 in all. The extension: `format.js` 42 (registration 6, arguments 6, the run and its failures 14, the edit's prefix and suffix 10, trust and version 6) and `extension.js` 2, 44 in all. Comments and blank lines follow the conventions' doc comment on every function, about 1.6 times the code.

[^why-marks]: Deriving roles from the AST after parsing was considered. `Expr::loc` sits on a binary or unary operator, and `Cast` and `Compound` statements record their first token. But the pointer `*`, the cast's `)`, the generic `<`/`>`, every `:` and the item starts are recorded nowhere, so a walk would need new fields at most of the same sites plus a per-node-kind walk. Marking at consumption is one line per site and needs no walk. Context-free rules (a `*` after an operand is binary) were rejected because `T * x;` and `a * b;` differ only by whether `T` is a type, which the accuracy rule forbids guessing.

[^no-blank-rules]: The brief proposed also adding the blank lines that `style_check.py` checks. gofmt adds none, and the user chose gofmt's model of keeping the writer's lines. Adding them would also need each statement's extent and the case-scope rule (about 30 lines). Collapsing blank-line runs only removes lines, which gofmt does too.

[^paren-keywords]: `export` is in the list because `[[export("c_name")]]` names an attribute by the keyword. No `export` line has a `(` after the keyword.

[^continuation]: The conventions say a continuation line lines up with what it continues: an opening parenthesis, the first operand, or four spaces more. Which one the writer meant is not recorded anywhere, but the old column is. So the formatter keeps whatever alignment the line had, measured against the tokens that moved, and moves an unaligned line with its statement. Recomputing alignments from the grammar would choose for the writer, which keeping line breaks rules out.

[^if-in-body]: `drop_skipped_lines` removes conditional lines before parsing, so the parser sees one branch's body. Braces placed around it would close inside one branch of the `#if`, and the other build would not compile. The formatter can see the directive tokens in its re-lex, so it knows exactly when this happens and says so, rather than guessing.

[^all-files]: A project's program build reads only what `source/main.cove` imports, and its test build only the test files and their imports. Formatting either alone would leave files untouched without saying so. `check_unloaded_files` already loads the files a build does not, with `load_files`. Loading every file as an entry parses each the way its own build parses it, since a module's parse depends only on the type names of what it imports, and `is_test_file` is set as the test build sets it.

[^whole-program]: Per-module refusal was considered: format the modules whose bodies parsed. A syntax error outside a body stops every module, and a body's error leaves its tokens half-marked. Telling the cases apart would need per-module error accounting across three stages (about 15 lines) for the case of an editor formatting one file while another has a body error. The note says plainly why nothing was formatted.

[^unsaved-print]: Printing every unsaved file's formatted text in `--unsaved`'s own `<bytes> <path>` framing was considered. The extension would then have to match cove's canonical path against its own `fsPath`. `--print FILE` names the file the way `--extract` does, so the output is just the text.

## Implementation Notes

- Spacing: the plan's rules glued a parenthesized declarator to its type (`T(*f)(int)`) and a return list to the attribute before it (`]](K, bool)`). The parser also marks the `(` of `parse_nested_declarator` and of `parse_return_list` as `Spaced`, which rule 5 does not take, so each keeps its one space.
- Spacing: a `Block` `{` gets one space before it whatever comes before, so `impl Hash for void * {` keeps the space after `*`, which rule 3 would have removed after a `Pointer`; and after any `{` there is one space unless `}` follows, so `{ ; }` of an added body and `{ 1, 2 }` read alike.
- Item starts: `parse_labeled_body` also calls `mark_item`, so a declaration after a case label (`case 1: int x = 0;`) starts an item and its next line is no continuation.
- Unsafe bodies: the plan's range was "between the body's first and last token"; an `#if` between the head's `)` and the body's first token is also inside the braces that would be added, so the range runs from the head's last token, and the warning stands at that token (the `)` before the body), which `tests/format/preprocessor/expected.txt` shows. The parser decides it, not a pass of the formatter: `parse_body` marks the body `BodyStart::Conditional` when a token of `Module::skipped_tokens`, a conditional line or a skipped line, lies in that range, so a kept `#pragma` there no longer stops the braces, which would be right in every build.
- An unbraced body that gets no braces is still indented one level in, by a frame that writes no braces, so the layout of `if (x)` / `    y();` stays.
- End-of-line comments: aligning consecutive comments could push a line over 120 characters, as in `lib/std`; a comment that would pass 120 keeps four spaces after its own code instead of the common column.
- `Program::formatted`, beside `Program::indexed`, tells `run_program` whether `generate_c` went on to format, so the note `nothing is formatted` is printed exactly when it did not; the plan's API had no field for it.
- `lib/std/sort.cove`'s tables of comparator pairs, brace lists of `{ a, b }` pairs, passed 120 characters once spaced inside their braces; they were rewrapped by hand to ten pairs a line, and `docs/api/std/sort.md` regenerated.
- Target files: loading every file of `source/` as an entry failed on a module with target files (`'fast.x86_64' is not a valid module name segment`), so nothing was formatted in such a project. The run now loads every module of `source/` as an import finds it (`load_source_root`: `module_candidates` of the source root, each through `find_or_add`), so module search alone picks a module's file, and naming a target file as an entry stays an error for every command (spec 2.7). Invariant: a module's file is only ever chosen by `locate`; the readers of that choice, imports and `importable_modules`, are unchanged. `format_program` names each file of `source/` that no module is in, after formatting and never under `--print`, so an error is always cove's first stderr line, which the extension shows. The note gives the reason `why_unread` finds: that the file is outside the source root or no `.cove` file; else the source root's module of the file's name, with one `.<arch>` taken off, and that module's file, a library's module never, so `source/std/io.cove` gets spec 2.6's reason whether std's `io` is loaded or not (`'source/fast.riscv64.cove' is not formatted: module 'fast' of this run is 'source/fast.x86_64.cove' (spec 2.7)`, and likewise for `fast.cove`), else why the path cannot name a module, by `path_problem`, the one rule `module_path_of` and `load_modules` also use (`'source/if.cove' is not formatted: 'if' is not a valid module name segment`). `--print` of such a file is that error; `--print` of a missing file, or of a file read but not formatted, keeps the plan's `is not a file cove fmt formats in this run`. `--cflag --target=<triple>` formats another target's file. `test_fmt.sh` checks it, the error's order included.
- Warnings in the editor: the plan had Format Document show cove's first stderr line only on a failure, which dropped the warning for a body that gets no braces, as it comes with status 0; `format.js` shows each warning of a successful run about the formatted file, matched by the path cove gives it relative to the directory it runs in, not those of the project's other modules, which `test_vscode.sh` checks.
- Size: the first implementation added 813 code lines to `src/`, `format.cpp` alone 604 against an estimate of 335. The user asked for a simpler design that keeps every feature (2026-12-18). The rework keeps the algorithm and its output, std's included, byte for byte, and simplifies its state: a line of comments alone waits (`OutLine::waits`) and `joined_lines` gives it the next code line's indentation in one backward pass, in place of the pending list filled at four places; a brace list's `{` pushes a copy of the current frame, in place of a second stack of braces; whether the last line opens a block is read from the last token, not kept as a flag; end-of-line comments align in one pass, since the line with the longest code never drops out of the common column, which made the plan's repeated pass needless; preprocessor lines and skipped runs share one placement; and the unsafe-body pass moved into the parser (above). `src/` now adds 787 code lines, 1,157 in all, against a budget of 500 and 780; `format.cpp` has 538. The audit's fixes added 58 of them: target files by module search (`load_source_root`) and the note on each file no module is in, with its exact reason (`why_unread`, `path_problem`). What remains over the estimate is the plan's own behaviour written to the conventions: the continuation-line search, the added braces with their own-line `}` and the `else`/`while` join, the comment placements, and the safety check, which compares the tokens with the added braces and the comments. No smaller structure was found that keeps all of it. The user accepted this size, 783 code lines against the budget of 500 (user decision, 2026-12-18); the third audit round's fix added 4 more. `editors/vscode/` adds 50 code lines, 95 in all, against 50 and 80.
