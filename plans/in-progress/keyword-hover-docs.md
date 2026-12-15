# Keyword and Attribute Hover — Implementation Plan

## Overview

Hovering a keyword (`struct`, `inline`, `defer`, `sizeof`, `nullptr`, …), an attribute (`[[nodiscard]]`, `[[exact]]`, `[[gnu::format]]`, …) or a word of an import or export line (`c`, `as`, `pkg`, `link`) in a `.cove` file shows what it is, then its contract, ending with a `See:` line. The text lives in one table in the compiler, `WORDS` in a new header [src/lex/words.h](src/lex/words.h). `cove check --index` writes a `word` line at each keyword token, attribute name and import-line word, and the text of every entry once per index as `worddoc` lines. The VS Code extension shows that text on hover, and as the documentation of the completion items of keywords, `self` and `Self`.

The places come from tokens the lexer made, as the import pre-pass and the indexer recognise them, so a word inside a comment, a string or a skipped `#if` region gets no help, and `c` or `as` used as a name gets none either. The extension never scans words. The same table becomes the list of the attributes Cove accepts without a prefix, so the parser's `C23_ATTRIBUTES` ([src/parse/parser.cpp:33](src/parse/parser.cpp#L33)) and the list inside `is_cove_attribute` ([src/parse/ast.cpp:37](src/parse/ast.cpp#L37)) go. A compile-time check ties the table's keywords to the lexer's `KEYWORDS` ([src/lex/lexer.cpp:23](src/lex/lexer.cpp#L23)).

**Budget (hard): at most 130 added lines of code in `src/` and at most 200 added lines in all, the `WORDS` table's entries not counted; `editors/` gains at most 45 lines.** About 113 code lines are planned.[^budget] The table's text is counted apart: about 79 entries, roughly 475 lines. If the implementation passes a limit, stop and report instead of trimming by special cases.

---

## Architecture Decisions

### Places come from tokens, by a walk in the indexer

The indexer walks each module's tokens once (`Indexer::words`) and writes a `word` line for each keyword token and each attribute name token. It follows the precedent of the index's other per-file facts, written by `Indexer::module` ([src/sema/index.cpp:167](src/sema/index.cpp#L167)) from what earlier stages kept: here `Module::tokens`, after `drop_skipped_lines` took the skipped lines out. The import section, which `Module::tokens` does not hold, gets its `word` lines from the import pre-pass, as the next decision says.[^tokens]

An attribute name is told from a keyword by C23's grammar, which makes `[[` start an attribute list and nothing else (C23 6.7.13.1, attribute specifiers): after `[[` or a `,` at the list's own level, the next identifier or keyword token is an attribute name, and a `::` after it makes it a prefix followed by the name. Tokens inside an attribute's parentheses are ordinary tokens, so `alignof` in `[[gnu::aligned(alignof(long))]]` is the keyword.[^walk]

| Tokens | `word` keys written |
|---|---|
| `[[nodiscard, gnu::cold]] static int` | `[[nodiscard]]` at `nodiscard`; `[[gnu::cold]]` at `gnu` and at `cold`; `static`; `int` |
| `[[gnu::const]] int` | `[[gnu::const]]` at `gnu` and at `const`, not the keyword `const`; `int` |
| `[[__gnu__::__format__(printf, 1, 2)]]` | `[[gnu::format]]` at both name tokens; nothing for `printf` |
| `[[gnu::aligned(alignof(long))]]` | `[[gnu::aligned]]` twice; `alignof`; `long` |
| `[[inline]] x = f();` / `inline int f()` | `[[inline]]` / `inline` |
| `// int` and `"struct"` | none: comments and literals are no tokens |

### Import-line words come from the import pre-pass

`c`, `as`, `pkg` and `link` are not keywords: they are identifiers that only the import pre-pass gives a meaning, and only in an import or export line. So the pre-pass records each token it recognises as such a word, together with each `import` and `export` keyword that starts a line, in a new `ImportSection::words` (`std::vector<Token>`, in source order). The indexer writes a `word` line for each, with the token's text as its key. This follows the precedent of `Import::path_locs`, places the pre-pass records for the index ([src/modules/imports.h:51](src/modules/imports.h#L51)).[^import-words]

The pre-pass records a word only where its grammar takes it as that word ([src/modules/imports.cpp](src/modules/imports.cpp), `ImportScanner`):

| Word | Recorded where `ImportScanner` accepts it | Not recorded |
|---|---|---|
| `import`, `export` | at the start of each import and export line (`parse_import`, `parse_export`) | — |
| `c` | after `import` or `export`, where `at_c_header` holds (`parse_c_header`, `parse_export`'s header branch) | `import c;` of a module named `c`; a variable `c` |
| `as` | in `parse_alias`: `import a::b as z;`, `import a::b { n as z };` | `as` in an export list, which is an error; a variable `as` |
| `link`, `pkg` | in `parse_name_strings` when its clause is there | the same clause after `export c`, which is an error |

`c`, `as`, `pkg` and `link` are in scope by the user's decisions of 2026-12-15.

### One table, its kinds, and how it is checked

`WORDS` holds one entry per keyword, import-line word and attribute, each with a kind, a name and its text. The kinds are `Keyword`, `ImportWord` (`c`, `as`, `pkg` and `link`), `Attribute` (C23's seven standard attributes, by name with `__name__` unwrapped), `CoveAttribute` (Cove's six, by their only spelling) and `CompilerAttribute` (a prefixed attribute such as `gnu::format`). One `CompilerAttribute` entry with an empty name holds the text shown for every prefixed attribute that has no entry of its own. The parser accepts an attribute without a prefix exactly when `WORDS` has an `Attribute` or `CoveAttribute` entry for it, so the table cannot miss or keep a stale attribute.[^single-list]

`KEYWORDS` stays in the lexer, as `tools/vscode/gen_grammar.py` reads it there. A `static_assert` in `lexer.cpp` checks that `WORDS`' `Keyword` names are exactly `KEYWORDS`' words, each once, so adding or removing a keyword without its text stops the build. A second `static_assert` checks each text's form: paragraphs separated by single `\n`, none empty, no tab, the last starting with `See: `.

### The index carries the text, once per index

Each `word` line names its key: a keyword or import-line word as written (`struct`, `as`), an attribute in brackets with its canonical name (`[[nodiscard]]`, `[[gnu::format]]`). After the `keyword` lines come `worddoc` lines: one per paragraph of each entry's text, in order, for every entry of `WORDS`, and for each key of a prefixed attribute without an entry that a `word` line names, the shared entry's paragraphs under that key. Every key that a `word` or `keyword` line names therefore has its text in the same index, and the extension looks text up by key alone.[^text-lines]

The text sits in the index as text, not as a place in a file, which is a path the sibling plans can reuse for C names documented in Cove. The existing `doc` lines stay as they are.

### Hover and completion

Hover answers from a record, a `word` line, or both at one place. A word alone shows a `cove` code block with its key, then its text. Where a record answers too, as for `self` and `Self`, the record's hover comes first and the word's text follows it. Completion gives a keyword item, and the `self` and `Self` items, the text of the `worddoc` lines of their name as documentation.

### Prefixed attributes Cove gives a meaning to

Of the prefixed attributes, only those the spec gives a Cove rule have entries: `gnu::vector_size` (spec 7.11), `gnu::format` and `gnu::sentinel` (spec 7.6). Every other prefixed attribute, `gnu::cold`, `gnu::noinline` or `clang::…`, shows the shared text: the C compiler's own attribute, passed on as written, with spec 7.9's rule that a function carrying one of the listed attributes cannot be mocked.[^compiler-attributes]

### C23 citations follow N3220, the repository's too

Every C23 clause cited, in `WORDS` and anywhere else in the repository, is numbered as N3220 numbers it, the public draft of ISO/IEC 9899:2024 on open-std.org (user decision, 2026-12-15). The implementer checks each number against N3220's own text, and fixes the repository's existing citations that differ in the same change (user decision, 2026-12-15).[^c23]

### Text follows the doc-comment standard

Each text follows [docs/conventions.md](docs/conventions.md), Doc comments, for "any other declaration": prose, what the word is, then its contract, written by WRITING.md's six rules, in Markdown with code in backticks. Its last paragraph is `See:` with the spec section (a link to its page on `https://covelang.org/spec/`, as module doc comments link by site address) where Cove states a rule for the word, then the C23 clause by number and title for a C word: `See: [spec 7.5](https://covelang.org/spec/7-5-inlining/); C23 6.7.4, function specifiers.`

---

## Public API

`src/lex/words.h` (new):

```cpp
/** What a word of WORDS is, which decides how it is looked up. */
enum class WordKind : uint8_t {
    Keyword,            // a word of the lexer's KEYWORDS
    ImportWord,         // `c`, `as`, `pkg` or `link`, a word only in an import or export line
    Attribute,          // a C23 standard attribute, by its name with `__name__` unwrapped
    CoveAttribute,      // one of Cove's attributes, by its only spelling
    CompilerAttribute,  // a prefixed attribute, `gnu::format`; the empty name stands for every other
};

/** A keyword or attribute and what hover shows for it. */
struct Word {
    WordKind kind;
    std::string_view name;
    std::string_view text;  // paragraphs separated by '\n', the last starting with "See: "
};

/** Every keyword, import-line word and attribute with its explanation (docs/conventions.md, Doc comments). */
inline constexpr auto WORDS = std::to_array<Word>({ /* the entries */ });

/** The entry of `kind` named `name`, or null. */
constexpr const Word *find_word(WordKind kind, std::string_view name);

/** The text for an index key: `struct`, `[[nodiscard]]`, `[[gnu::format]]`; the shared text for an unlisted `[[p::n]]`. */
constexpr std::string_view word_text(std::string_view key);

/** The index key of an entry: its name for a keyword or import-line word, else `[[<name>]]`. */
std::string word_key(const Word &word);

/** True if the names of `kind` in WORDS are exactly `names`, each once. */
template <size_t N>
consteval bool names_exactly(WordKind kind, const std::array<std::string_view, N> &names);
```

`src/modules/imports.h`, in `ImportSection`:

```cpp
/**
 * Each token the scanner took as a word of the import section's grammar, in order: the `import` and `export` that
 * start a line, `c` before a header, `as` before an alias, `link` and `pkg` before their strings (cove check --index).
 */
std::vector<Token> words;
```

`src/parse/ast.h`:

```cpp
/** An attribute name or prefix as C23 6.7.13.1 reads it: `format` for `__format__`, `gnu` for `__gnu__`. */
std::string canonical_attribute_name(std::string_view name);
```

---

## Internal Structure

An entry, and the shared one (the texts are the implementer's, per the step that writes them):

```cpp
{WordKind::Keyword, "defer",
 "`defer` before a statement postpones it until control leaves the block that holds the `defer`: at the block's "
 "closing `}`, or by a `return`, `break`, `continue` or `goto` that leaves it.\n"
 "Deferred statements run in the reverse order of their `defer`s. A `defer` is an item of a block; it cannot be the "
 "body of `if`, `else`, a loop or a `case`.\n"
 "See: [spec 7.12](https://covelang.org/spec/7-12-deferred-statements/)."},
{WordKind::CoveAttribute, "exact",
 "`[[exact]]` before a parameter's type makes the parameter take no implicit conversion: its argument must already "
 "have the parameter's type, or be a constant that the type holds exactly.\n"
 "Every call Cove resolves to the function checks it; a call through a function pointer is not checked.\n"
 "See: [spec 7.13](https://covelang.org/spec/7-13-exact-parameters/)."},
{WordKind::CompilerAttribute, "",
 "A compiler's own attribute, written with its prefix. Cove passes it to the C compiler as written, and the "
 "compiler's documentation says what it does.\n"
 "A test cannot mock a function that carries one of the attributes spec 7.9 lists, such as `pure` or `const`, with "
 "any prefix.\n"
 "See: [spec 7.1](https://covelang.org/spec/7-1-supported-c/); [spec 7.9]"
 "(https://covelang.org/spec/7-9-mocks-and-statics-in-tests/)."},
```

`word_text(key)`: a key not starting with `[[` is a `Keyword` lookup, then an `ImportWord` one; no name is both, as `c`, `as`, `pkg` and `link` are not keywords. Otherwise the name between the brackets is looked up as `Attribute`, then `CoveAttribute`, then `CompilerAttribute`; a name holding `::` with no entry gets the empty-named `CompilerAttribute` entry's text. An unprefixed attribute without an entry never reaches the index, as the parser rejects it.

`Indexer::words()` in `index.cpp`, called from `Indexer::module` after `arguments()`:

```cpp
void words() {
    // The import section's words, which Module::tokens leaves out, as the import pre-pass took them.
    for (const Token &t : _module->imports.words) {
        word(t, std::string(t.text));
    }

    // After `[[` or a `,` of the list, a name (C23 6.7.13.1); a keyword anywhere else, attribute arguments included.
    const std::vector<Token> &tokens = _module->tokens;
    bool list = false;
    bool name = false;
    int depth = 0;

    for (size_t i = 0; i < tokens.size(); i++) {
        const Token &t = tokens[i];
        bool top = list && depth == 0;

        if (!list && t.is("[") && tokens[i + 1].is("[")) {
            list = name = true;
            i++;
        } else if (top && t.is("]")) {
            list = false;
            i++;
        } else if (top && t.is(",")) {
            name = true;
        } else if (top && name && (t.kind == TokenKind::Identifier || t.kind == TokenKind::Keyword)) {
            bool prefixed = tokens[i + 1].is("::");
            const Token &last = prefixed ? tokens[i + 2] : t;
            std::string key = "[[" + (prefixed ? canonical_attribute_name(t.text) + "::" : "") +
                              canonical_attribute_name(last.text) + "]]";
            word(t, key);

            if (prefixed) {
                word(last, key);
                i += 2;
            }

            name = false;
        } else {
            depth += list ? int(t.is("(")) - int(t.is(")")) : 0;

            if (t.kind == TokenKind::Keyword) {
                word(t, std::string(t.text));
            }
        }
    }
}

/** Write the `word` line of `token`, and note a prefixed attribute without an entry, whose text is the shared one. */
void word(const Token &token, const std::string &key);
```

`word` writes `word\t<file>\t<line>\t<col>\t<length>\t<key>\n` straight to `_out` (the walk is in token order, so no map is needed) and adds `key` to `_unlisted` (a `std::set<std::string>` member) when it starts with `[[`, holds `::` and `find_word(WordKind::CompilerAttribute, …)` finds no entry. `write_index` ([src/sema/index.cpp:1762](src/sema/index.cpp#L1762)), after its `keyword` loop, calls `indexer.word_docs()`, which writes for each `WORDS` entry with a name, under `word_key(entry)`, then for each `_unlisted` key, under that key, one `worddoc\t<key>\t<paragraph>\n` per paragraph of the text.

`ImportScanner` gains a member `std::vector<Token> _words`, moved into `out.words` at the end of `scan`, and a helper called where the table of the decision above says, before the `advance()` that passes the word:

```cpp
/** Keep the current token as a word of the import section's grammar (ImportSection::words). */
void note() {
    _words.push_back(_tok);
}
```

The calls: `parse_import` at its first token, and at the `import` of `export import`; `parse_export` at its `export`, and at `c` in its header branch; `parse_c_header` at `c`; `parse_alias` at `as`, inside its `if`; `parse_name_strings` at the keyword, after its early `return`, on the first pass of its loop only (the later passes stand at `,`). `reject_import_clause` and `parse_export_entry`'s `as` record nothing, as both report an error, after which no index is printed.

The extension (`index.js`), in `parseIndex`:

```js
// FIELDS gains word: 6 and worddoc: 3.
const entryFor = file => files.get(file) ?? files.set(file, { lines: linesOf(file), records: [], words: [] })
    .get(file);
word: f => {
    const [file, line, column] = [fileOf(f[1]), f[2] - 1, f[3] - 1];
    entryFor(file).words.push({ line, start: columnOf(file, line, column),
        end: columnOf(file, line, column + Number(f[4])), key: f[5] });
},
worddoc: f => wordDocs.set(f[1], wordDocs.has(f[1]) ? `${wordDocs.get(f[1])}\n\n${f[2]}` : f[2]),
```

The record fallback's `if (!files.has(file)) { files.set(…) }` ([editors/vscode/index.js:584](editors/vscode/index.js#L584)) becomes `entryFor(file).records.push(…)`, and `wordDocs` (a `Map`) joins the `Object.assign` of the index's properties.

---

## Ordered Implementation Steps

1. **`src/parse/ast.h`, `src/parse/ast.cpp`:** add `canonical_attribute_name`, the body of the `unwrapped` lambda of `Parser::parse_attribute` ([src/parse/parser.cpp:984](src/parse/parser.cpp#L984)) taking a `std::string_view`; the parser's `take_name` results go through it in place of the lambda, which is deleted. Check: `grep -n 'unwrapped' src/parse/parser.cpp` finds nothing.
    Also **`src/modules/imports.h`, `src/modules/imports.cpp`:** include `lex/lexer.h` in `imports.h` for `Token`; add `ImportSection::words`, `ImportScanner::_words` and `note()`, with the calls Internal Structure lists. Check: `make` builds and `tests/project/test_reexports.sh` passes.
2. **`src/lex/words.h` (new):** the license header, `WordKind`, `Word`, `WORDS` with the four shapes of entry and, for now, one entry per keyword and attribute with a placeholder text `"Placeholder.\nSee: placeholder."` (step 8 writes the texts), `find_word`, `word_text`, `word_key` (inline), `names_exactly`, and `static_assert(well_formed())`, a `consteval` check of every text's form as Architecture Decisions states it. The entries, in this order: the 58 keywords in `KEYWORDS`' order, the 4 import-line words (`c`, `as`, `pkg`, `link`), C23's 7 attributes (`deprecated`, `fallthrough`, `maybe_unused`, `nodiscard`, `noreturn`, `unsequenced`, `reproducible`), Cove's 6 (`export`, `discardable`, `inline`, `test`, `bench`, `exact`), `gnu::vector_size`, `gnu::format`, `gnu::sentinel`, then the shared entry. Check: `make` builds.
3. **`src/lex/lexer.cpp`:** include `lex/words.h`; after `KEYWORDS`, `static_assert(names_exactly(WordKind::Keyword, KEYWORDS), "every keyword needs its entry in WORDS (src/lex/words.h)");`. Check: removing one keyword entry from `WORDS` makes `make` fail with that message; put it back.
4. **`src/parse/parser.cpp`, `src/parse/ast.cpp`:** delete `C23_ATTRIBUTES`. The unknown-attribute check ([src/parse/parser.cpp:1036](src/parse/parser.cpp#L1036)) becomes `attr.prefix.empty() && !is_cove_attribute(attr) && find_word(WordKind::Attribute, attr.name) == nullptr`. `is_cove_attribute` returns `find_word(WordKind::CoveAttribute, attr.spelling) != nullptr`. Its error message keeps its text. Check: `grep -rn C23_ATTRIBUTES src` finds nothing; `tests/errors` still pass (step 11).
5. **`src/sema/index.cpp`:** include `lex/words.h`; add `words()`, `word()`, `_unlisted` and `word_docs()` as Internal Structure shows; call `words()` in `Indexer::module` after `arguments()`, and `indexer.word_docs()` at the end of `write_index`. Check: in `tests/project/fixture`, `cove check --index | grep -c '^word	'` is positive, and `grep '^worddoc	struct	'` gives the placeholder's two lines.
6. **`editors/vscode/index.js`:** `FIELDS` gains `word: 6` and `worddoc: 3`; `parseIndex` gains `entryFor`, the two readers and `wordDocs`, and its doc comment names `words` (each file's `{ line, start, end, key }`) and `wordDocs` (from a key to its text). Add `wordAt(document, position)`, beside `recordAt`, giving `{ index, entry, mapping, word, text }` for the `word` whose range holds the position on its saved line, or null. Rewrite `hoverAt` ([editors/vscode/index.js:350](editors/vscode/index.js#L350)) so that it answers null only when neither `recordAt` nor `wordAt` finds anything; builds the record's part as today when there is a record; then, for a word, appends its text after `\n\n`, preceded by a `cove` code block of the key when there is no record; then the kept-index line as today; its range is the record's, else the word's. Update `hover`'s doc comment. Check: step 11's hover tests, as `index.js` needs VS Code's API to load.
7. **`editors/vscode/completion.js`:** in `itemsFrom`'s `text` ([editors/vscode/completion.js:169](editors/vscode/completion.js#L169)), an item without a file that is not a module (`!m.file && m.kind !== 'namespace'`) and whose name `index.wordDocs` holds gets `() => index.wordDocs.get(m.name)`; update `item`'s and `itemsFrom`'s doc comments. The `*` item of an import list has no text, as no key is `*`.
8. **The texts of `WORDS`:** replace each placeholder. Before writing an entry, read the spec section that states Cove's rule for it (`grep -n '`<word>`' docs/spec/*.md`) and, for a C word, the C23 clause. Write by the rules of Architecture Decisions, Text follows the doc-comment standard. The `See:` references:

    | Entries | See |
    |---|---|
    | `import` | spec 2.1, 2.4 (`import c`), 2.5 |
    | `c` | spec 2.4 (`import c`), 2.2 (`export c`) |
    | `as` | spec 2.5 |
    | `link`, `pkg` | spec 2.4 |
    | `export` | spec 2.2 |
    | `impl`; `trait`; `self`, `Self` | spec 3.2, 3.3, 8.6; spec 3.3; spec 3.1 |
    | `compose` | spec 5 |
    | `defer` | spec 7.12 |
    | `__int128`, `int128_t`, `uint128_t` | spec 7.10 |
    | `struct`, `union` | spec 7.2; C23 6.7.2.1, structure and union specifiers |
    | `enum` | spec 7.2, 7.4; C23 6.7.2.2, enumeration specifiers |
    | `inline` | spec 7.5, 8.1 (inline parameters); C23 6.7.4, function specifiers |
    | `static` | spec 3.1; C23 6.2.2, linkages of identifiers; C23 6.7.1, storage-class specifiers |
    | `const` | spec 3.1 (const methods); C23 6.7.3, type qualifiers |
    | `return` | spec 6.2, 7.12; C23 6.8.6.4, the return statement |
    | `break`, `continue`, `goto` | spec 7.12; C23 6.8.6.3, 6.8.6.2, 6.8.6.1 |
    | `auto`, `constexpr`, `extern`, `thread_local`, `typedef` | C23 6.7.1; also 6.7.9, type inference (`auto`) and 6.7.8, type definitions (`typedef`) |
    | `bool`, `char`, `short`, `int`, `long`, `float`, `double`, `signed`, `unsigned`, `void`, `_BitInt`, `_Complex` | C23 6.7.2, type specifiers; C23 6.2.5, types |
    | `volatile`; `restrict`; `_Atomic` | C23 6.7.3; 6.7.3.1, formal definition of restrict; 6.7.2.4, atomic type specifiers |
    | `typeof`, `typeof_unqual` | C23 6.7.2.5, typeof specifiers |
    | `alignas`; `alignof`, `sizeof` | spec 7.1; C23 6.7.5, alignment specifier; C23 6.5.3.4, the sizeof and alignof operators |
    | `static_assert` | C23 6.7.11, static assertions |
    | `true`, `false`, `nullptr` | C23 6.4.4.5, predefined constants |
    | `if`, `else`; `switch`, `case`, `default` | C23 6.8.4.1; 6.8.4.2 and 6.8.1, labeled statements |
    | `while`, `do`, `for` | C23 6.8.5.1, 6.8.5.2, 6.8.5.3 |
    | C23's seven attributes | spec 6.1 (`nodiscard`), 7.9 (`noreturn`, `unsequenced`, `reproducible`); C23 6.7.13, attributes, and the attribute's own subclause |
    | `[[export]]`; `[[discardable]]`; `[[inline]]`; `[[test]]`, `[[bench]]`; `[[exact]]` | spec 3.6; 6.1; 7.5; 7.8; 7.13 |
    | `[[gnu::vector_size]]`; `[[gnu::format]]`, `[[gnu::sentinel]]` | spec 7.11; spec 7.6 |

    A C23 clause is cited by its number in N3220 with its title. The numbers in the table are provisional: download `https://www.open-std.org/jtc1/sc22/wg14/www/docs/n3220.pdf`, extract its text with a PDF text tool (such as `pdftotext` or Python's `pypdf`), and check every number and title in the table against N3220's table of contents and the clause itself before committing, correcting the table where it differs. Record the tool and the checked list in Implementation Notes. Check: `make` builds (the form check), and `python3 tools/docs/prose_check.py` is not run on the table; read each text against WRITING.md instead.
9. **Documents** (Documentation Impact lists each): edit them.
10. **The repository's C23 citations:** with N3220's extracted text from step 8, list every citation, `grep -rnoE 'C23 [0-9]+(\.[0-9]+)*' src lib docs tests editors tools ARCHITECTURE.md CLAUDE.md README.md WRITING.md .agents`, leaving out `research/` (reports kept as written) and `docs/api/` (generated). For each, read the sentence and the clause it names, and correct the number where N3220 numbers that subject otherwise. A corrected citation in a diagnostic's text changes the expected text of its `tests/errors/*/expect` or `tests/diagnostics/*/expected.txt`, updated with it; one in a `lib/` doc comment needs `make api-docs`. Do it after measuring the size (Verification) and before the tests of step 11, and list each correction (file, line, old, new) in Implementation Notes. Check: the grep's list, read against N3220, has no wrong number left.
11. **Tests:** `tests/project/test_index.sh` and `tests/project/test_vscode.sh` as Verification says; run `make test` through the guard.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Create | `src/lex/words.h` |
| Modify | `src/lex/lexer.cpp` |
| Modify | `src/modules/imports.h`, `src/modules/imports.cpp` |
| Modify | `src/parse/ast.h`, `src/parse/ast.cpp` |
| Modify | `src/parse/parser.cpp` |
| Modify | `src/sema/index.cpp` |
| Modify | `editors/vscode/index.js`, `editors/vscode/completion.js` |
| Modify | `tests/project/test_index.sh`, `tests/project/test_vscode.sh` |
| Modify | `docs/build/editor-index.md`, `docs/editors/checking-and-navigation.md`, `docs/editors/imports-and-completion.md` |
| Modify | `ARCHITECTURE.md`, `CLAUDE.md` |
| Modify | each file whose C23 citation step 10 corrects, outside `research/`, with the tests' expected texts and `docs/api/` it changes |
| Modify | `.agents/ssot/README.md`, `.agents/ssot/editor-index.md`, `.agents/ssot/editor-completion.md`, `.agents/ssot/agent-queries.md`, `.agents/ssot/supported-c.md`, `.agents/ssot/docs-writing.md` |

---

## Expected Behaviour

The index, for `source/main.cove` of a project (line numbers on the left are not part of the file):

```cove
 1 import std::io as out;
 2 import c "math.h" link "m";
 3 export c "math.h"; // struct in a comment
 4 [[__nodiscard__, gnu::cold]] static int count(void) {
 5     return (int)sizeof("int");
 6 }
 7
 8 [[gnu::const]] int twice(int x) {
 9     return x * 2;
10 }
11
12 [[gnu::aligned(alignof(long))]] static int slot = 0;
13
14 int main() {
15 #if 0
16     int skipped = 0;
17 #endif
18     return count() + twice(slot) - 4;
19 }
```

`cove check --index | tr '\t' '|' | grep '^word|'` prints exactly, in this order (unit-testable):

```text
word|source/main.cove|1|1|6|import
word|source/main.cove|1|16|2|as
word|source/main.cove|2|1|6|import
word|source/main.cove|2|8|1|c
word|source/main.cove|2|19|4|link
word|source/main.cove|3|1|6|export
word|source/main.cove|3|8|1|c
word|source/main.cove|4|3|13|[[nodiscard]]
word|source/main.cove|4|18|3|[[gnu::cold]]
word|source/main.cove|4|23|4|[[gnu::cold]]
word|source/main.cove|4|30|6|static
word|source/main.cove|4|37|3|int
word|source/main.cove|4|47|4|void
word|source/main.cove|5|5|6|return
word|source/main.cove|5|13|3|int
word|source/main.cove|5|17|6|sizeof
word|source/main.cove|8|3|3|[[gnu::const]]
word|source/main.cove|8|8|5|[[gnu::const]]
word|source/main.cove|8|16|3|int
word|source/main.cove|8|26|3|int
word|source/main.cove|9|5|6|return
word|source/main.cove|12|3|3|[[gnu::aligned]]
word|source/main.cove|12|8|7|[[gnu::aligned]]
word|source/main.cove|12|16|7|alignof
word|source/main.cove|12|24|4|long
word|source/main.cove|12|33|6|static
word|source/main.cove|12|40|3|int
word|source/main.cove|14|1|3|int
word|source/main.cove|18|5|6|return
```

Nothing for the comment on line 3, for `"int"` on line 5 (a literal), or on line 16 (skipped). Only `source/main.cove`'s lines are shown; std's files have their own.

`worddoc` lines (unit-testable): `worddoc|[[gnu::cold]]|…`, `worddoc|[[gnu::const]]|…` and `worddoc|[[gnu::aligned]]|…` each hold the shared entry's paragraphs; `worddoc|[[nodiscard]]|…` holds its own; `c`, `as`, `pkg` and `link` have their own; every `keyword|<w>` line has `worddoc|<w>|…` lines; each key's last `worddoc` line starts with `See: `.

Hover (test_vscode.sh against a real index, unit-testable there):

| Cursor on | Hover |
|---|---|
| `struct` in `struct Point {` | `` ```cove\nstruct\n``` ``, then the `struct` text |
| `const` in `[[gnu::const]]`; `gnu` in it | `` ```cove\n[[gnu::const]]\n``` ``, then the shared text |
| `int` in a `//` comment; `struct` in a string literal | no hover |
| `alignof` inside `[[gnu::aligned(alignof(long))]]` | the `alignof` text |
| `c` in `import c "math.h" link "m";`; `as` in `import std::io as out;`; `link` there | the `c`, `as` or `link` text |
| a local `int c = 0;` or `int as = 1;`, at the name | the variable's hover only, no word text |
| `self` in a method body | the record's hover as today, then the `self` text |
| a keyword on a line typed since the last check | none until the next check, as for names |

Completion (unit-testable): the resolved `return` item's documentation is the `return` text; the `self` item's is the `self` text; the `*` item of an import list has none.

`pkg` goes through the same `parse_name_strings` call as `link`, so the fixture, which must not need a pkg-config package, has no `pkg` clause; its `worddoc` lines are checked like the others.

Build (manual): deleting the `defer` entry, or adding `"_Foo"` to `KEYWORDS` without an entry, fails `make` with the `static_assert`'s message.

---

## Verification

- `make`, `make PROFILE=release` and `make lint` pass.
- **Size**, measured before step 10, whose citation fixes are not counted: `git diff main -- src ':!src/lex/words.h' | grep '^+' | grep -v '^+++' | grep -v '^+\s*$' | grep -v '^+\s*//' | grep -v '^+\s*/\?\*'` plus the code lines of `src/lex/words.h` outside `WORDS` (`awk '/^inline constexpr auto WORDS/,/^}\);/{next} {print}' src/lex/words.h | grep -v '^\s*$' | grep -v '^\s*//' | grep -v '^\s*/\?\*' | wc -l`) is at most 130; the same two without the comment and blank filters at most 200. `git diff main -- editors | grep '^+' | grep -v '^+++' | wc -l` at most 45.
- **`tests/project/test_index.sh`:** its `index` helper ([tests/project/test_index.sh:18](tests/project/test_index.sh#L18)) also drops `word|` and `worddoc|` lines. A new part after the `keyword` checks ([tests/project/test_index.sh:678](tests/project/test_index.sh#L678)) writes the Expected Behaviour file in a project `words` and compares its `word|source/main.cove|` lines with the listing exactly, then checks the `worddoc` rows of Expected Behaviour. It also adds `int c = 0;` and `int as = 1;` to a body of a second file and checks that no `word` line stands at either name.
- **`tests/project/test_vscode.sh`:** in the real-index hover part (the `docs` project, about line 1240), append to its `main.cove` a function with `[[gnu::const]]`, a `//` comment holding `int` and a string literal holding `"struct"`, change its `import std::list;` to `import std::list as list;`, which binds the same name on the same line, and add a local `int c = 0;` at the end of its appended function; assert the hover rows of Expected Behaviour (`c` of `import c "kit.h";`, `as` of the changed line, the local `c`), finding each line by its text so existing line numbers stay. In the completion part, assert the `return` and `self` items' documentation. In the `everything` part (about line 1562): every `keyword` of `all.keywords` and every key of every file's `words` has `all.wordDocs` text ending in a `See: ` paragraph, and every `https://covelang.org/spec/<page>/` link in that text names an existing `docs/spec/<page>.md`.
- **Index size:** the test build's index of `tests/std` grows by about 15,000 `word` lines and 1 MB on about 16 MB; record the measured sizes before and after in Implementation Notes.
- `make test` through the guard, and `make docs` (the website builds with `--strict`).
- **Manual (VS Code):** `make vscode`, install `build/cove.vsix`, open `tests/std/source/list_test.cove`, hover `defer`, `[[test]]`, `self` and an `int` in a comment.

---

## Documentation Impact

- **`docs/build/editor-index.md`:** a `word` line section (six fields: `word`, the file, line and column, the length, the key; one per keyword token, attribute name token and import-line word (`c`, `as`, `pkg`, `link` where the import grammar takes them), after each file's `argument` lines; the key rules and two example lines from Expected Behaviour); a `worddoc` section (three fields; one per paragraph, after the `keyword` lines, every entry's and each unlisted prefixed key's); the order paragraph ("and last the `keyword` lines" becomes "then the `keyword` lines, and last the `worddoc` lines"); "What the index leaves out": attribute names now have `word` lines, their arguments still name nothing.
- **`docs/editors/checking-and-navigation.md`:** the Hover row adds a keyword's, attribute's or import-line word's explanation, from cove, after a name's hover for `self` and `Self`; none in comments, literals or skipped lines.
- **`docs/editors/imports-and-completion.md`** (line 30): "`self`, `Self` and a keyword have none" becomes "a keyword, `self` and `Self` show their explanation".
- **`ARCHITECTURE.md`:** item 1, the import pre-pass records `ImportSection::words` for the index; item 2, the passage on `Parser::parse_attribute` (attributes without a prefix accepted by `WORDS`' `Attribute` and `CoveAttribute` entries, `canonical_attribute_name`) and the lexer's `KEYWORDS` checked against `WORDS`; the `write_index` passage ending "`keyword` lines, the lexer's `keywords()`, come last" gains `Indexer::words` and `word_docs`; item 9, `hoverAt`'s words and `resolveCompletionItem`'s word text.
- **`CLAUDE.md`** (approved by the user, 2026-12-15): the keyword rule gains "and its entry in `WORDS` (`src/lex/words.h`), which the build checks". The root file is split on `feature/claude-md-split` (commit 603cda9d, not merged at the time of writing): target the root file's `make vscode` bullet, the sentence "A change to the lexer's keywords updates `KEYWORD_CLASSES` in `tools/vscode/gen_grammar.py` and the grammar in the same change, …", and leave `editors/CLAUDE.md`'s longer `make vscode` text as it is. If the split is not on `main` when this plan is implemented, edit the same sentence where the unsplit root file has it ("A change to the lexer's keywords updates `KEYWORD_CLASSES` and the grammar in the same change").
- **`.agents/ssot/editor-index.md`:** Decisions gains "Keyword and attribute help (user decisions, 2026-12-15)": every keyword and the accepted attributes, and the import-line words `c`, `pkg`, `as` and `link`; `mock` stays out, as std::test's function with its own doc comment; text in a compiler table reaching the editor through `cove check --index`; the doc-comment standard and WRITING.md; Clang builtins out of scope for now; two sibling plans on documenting C names follow; a keyword change also updates its `WORDS` entry. A "Plan choices of keyword-hover-docs" paragraph: places from tokens, import-line words from `ImportSection::words`, `word` and `worddoc` lines, the attribute walk by C23's `[[` rule, entries only for spec-ruled prefixed attributes with one shared text, `WORDS` as the accepted attribute list, hover combining record and word. Known gaps: delete "attributes have no record" and "completion items of `self`, `Self` and keywords get no documentation"; add that a keyword on a skipped line has no help, as names there have no records, and that a word typed since the last check has none until the next.
- **`.agents/ssot/editor-completion.md`:** a plan choice: keyword, `self` and `Self` items documented by their `worddoc` text.
- **`.agents/ssot/agent-queries.md`:** a known gap: `cove query` gives no keyword or attribute text.
- **`.agents/ssot/supported-c.md`:** a plan choice: the attributes accepted without a prefix are `WORDS`' `Attribute` and `CoveAttribute` entries.
- **`.agents/ssot/docs-writing.md`:** a decision, "C23 citations (user decisions, 2026-12-15)": every C23 clause the repository cites is numbered as N3220 numbers it, checked against its text, and the existing wrong citations were corrected by this plan's change. And a plan choice: WRITING.md covers `WORDS`' text, which hover shows; `prose_check.py` does not read it.
- **`.agents/ssot/README.md`:** the Editor index line ends "; keywords and attributes explained from the compiler's `WORDS` table by `word` and `worddoc` lines".
- `docs/spec/` states no editor behaviour, and no language rule changes, so the spec is unchanged; `docs/conventions.md` already holds the prose rule the texts follow.

---

## Potential Challenges

- **The texts' accuracy.** A wrong sentence in hover is a defect; write each from the spec section and C23 clause, not from memory, and keep a contract claim out where the spec does not state it.
- **The unknown-attribute message** lists the accepted attributes by hand; an entry added to `WORDS` with kind `Attribute` or `CoveAttribute` needs that message and spec 7.1's list updated in the same change.
- **`self` and `Self`** have a record and a `word` line at one place; hover must append, not replace, or the type of `self` is lost.
- **`test_index.sh`'s expected blocks** compare whole indexes; without the helper's new filter, every block fails.
- **`Module::tokens` ends with one `Eof` token,** which makes `tokens[i + 1]` safe; `tokens[i + 2]` is read only after `tokens[i + 1]` is `::`, which is not `Eof`.

---

## Critical Files

- [src/sema/index.cpp](src/sema/index.cpp): `Indexer::module` (line 167), `record` (line 1714), `write_index` (line 1762), the precedent for per-file lines and end-of-index lines.
- [src/lex/lexer.cpp](src/lex/lexer.cpp) and [src/lex/lexer.h](src/lex/lexer.h): `KEYWORDS`, `Lexer`, `Token`.
- [src/parse/parser.cpp](src/parse/parser.cpp): `parse_attributes` and `parse_attribute` (lines 945 to 1060), whose grammar the walk mirrors.
- [src/modules/imports.cpp](src/modules/imports.cpp): `ImportScanner`, where the import-line words are recognised and recorded.
- [editors/vscode/index.js](editors/vscode/index.js): `FIELDS`, `recordAt`, `hoverAt`, `parseIndex`.
- [editors/vscode/completion.js](editors/vscode/completion.js): `itemsFrom`, `item`, `resolve`, `scopeNames`' keyword, `self` and `Self` items (lines 584 to 604).
- [docs/conventions.md](docs/conventions.md), Doc comments, and [WRITING.md](WRITING.md): the texts' rules.
- [docs/build/editor-index.md](docs/build/editor-index.md): the index format the new lines join.

---

## Non-Goals

- Clang builtins such as `__builtin_expect` (user decision, 2026-12-15).
- The sibling plans: a statement by which a module documents the C names it imports, and its use in `lib/std/libc/`.
- `mock` and `unmock`, std::test's functions, documented by their own doc comments (user decision, 2026-12-15); the preprocessor's directive names.
- Help in skipped `#if` lines, which have no tokens in `Module::tokens`, as names there have no records.
- `cove query` and `cove-mcp`: agents know C's keywords, and a query by place would need its own lookup of `word` lines; the gap is recorded.
- Document highlights on a keyword, which stay the word's text occurrences.
- Attribute completion after `[[`.
- Its own entry for each prefixed attribute std uses, such as `gnu::target` or `gnu::noinline`; they show the shared text.

---

## Implementation Notes

- **No `word_text`.** `word_docs` writes each entry's paragraphs from `WORDS` directly, and the extension joins them, so nothing else asks for an entry's text by key; the function the plan listed in `words.h` would have had no caller.
- **No `note()` in `ImportScanner`.** Each of the six places pushes `_tok` onto `_words` itself, a line each as the call was; the three lines of the helper were cut to fit the budget. The `export` of an `export import` line is not kept: that form is an error (`'export import' is no longer Cove`), and a check with an error writes no index.
- **Completion marks its word items.** The plan gave a text to any item "without a file that is not a module" whose name `wordDocs` holds; that condition also covers a folder item of an import path and a C name of a header that happens to be spelled like a keyword's key. `scopeNames` now sets `word: true` on its keyword items and on `self` and `Self`, and only those look up `wordDocs`.
- **`See:` lines.** A spec link names the section's anchor where the section is a heading inside a page (`spec/2-modules/#22-visibility`), and the page where the section is a page of its own (`spec/7-12-deferred-statements/`); `test_vscode.sh` checks each anchor against the page's headings as MkDocs makes them. `_BitInt` and `_Complex` also cite spec 7.10, which gives Cove's rules for them; `self` cites spec 4 beside 3.1, for auto-deref of `self`.
- **The table's C23 numbers (step 8).** N3220 was downloaded from open-std.org and its text extracted with a Python PDF text extractor over the PDF's content streams; the body's clause headings were mapped to their numbers and checked against the table of contents. The table's provisional numbers were N3096's; the entries cite: storage-class specifiers 6.7.2, type specifiers 6.7.3, structure and union specifiers 6.7.3.2, enumeration specifiers 6.7.3.3, atomic type specifiers 6.7.3.5, typeof specifiers 6.7.3.6, type qualifiers 6.7.4, formal definition of restrict 6.7.4.2, function specifiers 6.7.5, alignment specifier 6.7.6, type definitions 6.7.9, type inference 6.7.10, static assertions 6.7.12, attributes 6.7.13 (nodiscard 6.7.13.3, maybe_unused 6.7.13.4, deprecated 6.7.13.5, fallthrough 6.7.13.6, noreturn 6.7.13.7, reproducible 6.7.13.8.2, unsequenced 6.7.13.8.3), the sizeof and alignof operators 6.5.4.4, predefined constants 6.4.4.6, labeled statements 6.8.2, if 6.8.5.2, switch 6.8.5.3, while 6.8.6.2, do 6.8.6.3, for 6.8.6.4, goto 6.8.7.2, continue 6.8.7.3, break 6.8.7.4, return 6.8.7.5, linkages 6.2.2, types 6.2.5.
- **The attribute grammar is C23 6.7.13.2.** The plan's snippets cite 6.7.13.1 for "a name after `[[` or a `,`"; in N3220 6.7.13.1 is the introduction (its paragraph 4 makes `__name__` the same attribute, which `canonical_attribute_name` cites), and the grammar is 6.7.13.2, which `index.cpp` and ARCHITECTURE.md cite. The footnote [^walk]'s rule that two `[` tokens start only an attribute specifier is C++'s; C23 has no such sentence, and needs none: no C expression starts with `[`, so outside an attribute's own arguments `[[` can only open an attribute specifier, and the walk stays exact.
- **The repository's citations (step 10)**, found by the plan's grep, by its continuations (`C23 6.2.5, 6.5.2.3`, also across a comment's line break), and by the citations whose number stands apart from `C23` (after a line break, in a split string, or as `C23's rules for those (6.7.4)`), outside `research/` and `docs/api/`, each read against N3220's clause. The repository mixed N3096's numbering with N3220's. Kept as they are: 5.1.1.2, 6.2.1, 6.2.2, 6.2.3, 6.2.5, 6.2.6.2, 6.2.7, 6.3.1.1, 6.3.1.2, 6.3.1.3, 6.3.1.8, 6.3.2.1, 6.3.2.3, 6.4.1, 6.4.2.2, 6.4.3, 6.4.4, 6.4.4.5, 6.4.5, 6.4.8, 6.5, 6.6, 6.7 for the Declarations clause as a whole (an attribute declaration), 6.7.3.1, 6.7.4, 6.7.3.2p15, 6.7.10 where type inference is meant (`c_printer.cpp`'s brace list, `emit_c.cpp`'s `static` declaration, spec 7.4's `auto` temporary), 6.7.13, 6.7.13.1 for the `__name__` spelling, 6.7.13.2, 6.10.5, 6.10.5p11, 6.10.5.3, 7.1.3, 7.1.4, 7.5, 7.16, 7.16.1, 7.16.1.4 and 7.23.5.3. Corrected, by old and new number, with each file and line (before the change):

    - 5.1.2.2.3 → 5.1.2.3.4: `src/backend/c_statements.cpp` 582; `src/sema/symbols.h` 52.
    - 6.4.4.1 → 6.4.4.2: `.agents/ssot/bit-precise-and-complex-types.md` 13; `.agents/ssot/exact-parameters.md` 13; `ARCHITECTURE.md` 8; `docs/spec/2-modules.md` 123; `docs/spec/7-13-exact-parameters.md` 20; `src/lex/lexer.cpp` 541, 555, 576; `src/sema/check_expr.cpp` 815, 826, 862; `src/sema/types.cpp` 393; `tests/diagnostics/default_arguments/expected.txt` 18, 19; `tests/diagnostics/expression_types/main.cove` 42; `tests/diagnostics/unknown_reasons/expected.txt` 12; `tests/diagnostics/unknown_reasons/main.cove` 70.
    - 6.4.4.2 → 6.4.4.3: `src/lex/lexer.cpp` 593.
    - 6.5.1.1 → 6.5.2.1: `docs/spec/4-member-access-and-auto-deref.md` 26; `src/sema/c_headers.cpp` 1432.
    - 6.5.2.1 → 6.5.3.2: `docs/spec/7-14-arrays-as-slices.md` 72; `src/sema/index.cpp` 1233.
    - 6.5.2.2 → 6.5.3.3: `docs/spec/7-13-exact-parameters.md` 3; `docs/spec/7-6-named-variadic-parameters.md` 61.
    - 6.5.2.3 → 6.5.3.4: `docs/spec/7-14-arrays-as-slices.md` 72; `lib/std/string.cove` 817; `src/backend/c_printer.cpp` 67; `src/backend/c_printer.h` 146; `src/sema/check_impl.cpp` 86.
    - 6.5.2.5 → 6.5.3.6: `docs/spec/7-4-lowering.md` 36, 39; `src/backend/c_statements.cpp` 390; `tests/run/null_safe/main.cove` 128.
    - 6.5.3 → 6.5.4: `src/parse/parse_expr.cpp` 222.
    - 6.5.3.2 → 6.5.4.2: `docs/spec/3-impl-blocks-and-traits.md` 72; `src/sema/c_headers.cpp` 1826; `src/sema/index.cpp` 1233.
    - 6.5.3.3 → 6.5.4.3: `src/sema/check_constant.cpp` 543, 551; `src/sema/check_expr.cpp` 921; `tests/diagnostics/incompatible_conversions/expected.txt` 29.
    - 6.5.3.4 → 6.5.4.4: `docs/spec/7-14-arrays-as-slices.md` 72; `docs/spec/7-7-string-literals-as-str.md` 55; `src/sema/c_headers.cpp` 1433; `src/sema/index.cpp` 1502.
    - 6.5.4 → 6.5.5: `.agents/ssot/README.md` 20; `.agents/ssot/conversions.md` 3, 9; `ARCHITECTURE.md` 8; `docs/spec/7-1-supported-c.md` 56; `src/sema/check_expr.cpp` 2183, 2215; `tests/diagnostics/incompatible_conversions/expected.txt` 32, 33, 34, 35, 36, 37, 38, 39, 41, 44, 45; `tests/diagnostics/incompatible_conversions/main.cove` 1; `tests/diagnostics/record_casts_c_types/expected.txt` 1, 2, 3; `tests/diagnostics/record_casts_c_types/main.cove` 3.
    - 6.5.5 → 6.5.6: `src/sema/check_constant.cpp` 155, 600.
    - 6.5.6 → 6.5.7: `docs/spec/7-14-arrays-as-slices.md` 72.
    - 6.5.7 → 6.5.8: `src/sema/check_constant.cpp` 81.
    - 6.5.13 → 6.5.14: `src/sema/check_constant.cpp` 576; `src/sema/check_expr.cpp` 1033, 1034; `tests/diagnostics/incompatible_conversions/expected.txt` 30.
    - 6.5.14 → 6.5.15: `src/sema/check_constant.cpp` 576, 600; `src/sema/check_expr.cpp` 1033, 1034; `tests/diagnostics/incompatible_conversions/expected.txt` 31.
    - 6.5.15 → 6.5.16: `.agents/ssot/array-slices.md` 15, 17; `.agents/ssot/auto-deref.md` 9; `ARCHITECTURE.md` 8; `docs/spec/4-member-access-and-auto-deref.md` 26; `docs/spec/7-13-exact-parameters.md` 9; `docs/spec/7-14-arrays-as-slices.md` 46; `docs/spec/7-7-string-literals-as-str.md` 32; `src/sema/check_exact.cpp` 149; `src/sema/check_expr.cpp` 1071, 1099, 1113, 1137, 1170, 1210, 1218, 1241, 1260, 1599; `src/sema/types.h` 301; `tests/diagnostics/conditional_branch_types/expected.txt` 1, 3; `tests/diagnostics/conditional_branch_types/main.cove` 2; `tests/diagnostics/incompatible_conversions/expected.txt` 28; `tests/diagnostics/slice_conversions/expected.txt` 45, 58, 59, 63; `tests/diagnostics/unknown_reasons/expected.txt` 17, 18, 20, 32, 38, 39, 48, 49, 50; `tests/diagnostics/unknown_reasons/main.cove` 36; `tests/run/c_expression_types/main.cove` 1.
    - 6.5.16.1 → 6.5.17.2: `.agents/ssot/README.md` 20; `.agents/ssot/array-slices.md` 21; `.agents/ssot/conversions.md` 3; `ARCHITECTURE.md` 8; `docs/spec/7-1-supported-c.md` 54; `docs/spec/7-14-arrays-as-slices.md` 42; `src/sema/check_expr.cpp` 293, 295, 317; `src/sema/types.h` 293; `tests/diagnostics/incompatible_conversions/expected.txt` 1, 3, 4, 5, 7, 8, 10, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21; `tests/diagnostics/incompatible_conversions/main.cove` 1; `tests/diagnostics/slice_conversions/expected.txt` 1, 3, 5, 7, 9, 11, 13, 15, 17, 19, 25, 27, 31, 33, 35, 37, 39, 41, 43, 48, 50, 52, 54, 56, 57, 60, 61, 62, 64, 65, 67, 69, 71, 78, 80, 82, 84, 86, 88, 90; `tests/diagnostics/str_note_out_of_scope/expected.txt` 1; `tests/diagnostics/sub_slices/expected.txt` 9; `tests/run/multiple_returns_conversions/main.cove` 2; `tests/run/struct_conversions/main.cove` 1.
    - 6.7.2.1 → 6.7.3.2: `src/sema/check_compose.cpp` 254, 480; `src/sema/index.cpp` 801; `tests/project/test_index.sh` 1405.
    - 6.7.2.2 → 6.7.3.3: `.agents/ssot/enum-types.md` 8, 18, 19; `.agents/ssot/exact-parameters.md` 13; `.agents/ssot/parsing.md` 9; `.agents/ssot/tests.md` 45; `ARCHITECTURE.md` 6, 8, 10; `docs/spec/7-13-exact-parameters.md` 23; `docs/spec/7-4-lowering.md` 65; `src/backend/c_probe.cpp` 285; `src/parse/parse_decl.cpp` 1042; `src/sema/c_headers.cpp` 1150, 1273; `src/sema/check.cpp` 418, 430; `src/sema/check_constant.cpp` 700, 742, 835; `src/sema/check_internal.h` 487; `src/sema/types.cpp` 1043; `src/sema/types.h` 281; `tests/diagnostics/declaration_shapes/main.cove` 3; `tests/diagnostics/enum_types/expected.txt` 1, 2, 12, 13; `tests/diagnostics/enum_types/main.cove` 1; `tests/diagnostics/expression_types/main.cove` 46.
    - 6.7.4 → 6.7.5: `docs/spec/7-5-inlining.md` 37.
    - 6.7.4.1 → 6.7.7.4: `src/backend/c_printer.cpp` 933.
    - 6.7.5 → 6.7.6: `src/parse/parse_decl.cpp` 900, 904; `src/sema/check.cpp` 132; `tests/diagnostics/unsupported_declarations/expected.txt` 13; `tests/errors/alignas_parameter/expect` 1.
    - 6.7.6.3 → 6.7.7.4: `src/sema/extract.cpp` 361; `src/sema/types.cpp` 559.
    - 6.7.7.3 → 6.7.7.4: `docs/spec/2-modules.md` 104; `src/parse/parse_decl.cpp` 359; `tests/diagnostics/declaration_shapes/main.cove` 3.
    - 6.7.8 → 6.7.9: `.agents/ssot/editor-index.md` 53.
    - 6.7.10 → 6.7.11: `.agents/ssot/brace-lists.md` 7; `ARCHITECTURE.md` 8; `docs/spec/5-composition.md` 87, 88; `docs/spec/7-11-vector-types.md` 75; `docs/spec/7-12-deferred-statements.md` 45; `docs/spec/7-14-arrays-as-slices.md` 72; `docs/spec/7-4-lowering.md` 36; `docs/spec/7-7-string-literals-as-str.md` 55; `src/backend/c_printer.cpp` 1102; `src/backend/c_statements.cpp` 90, 238; `src/sema/check_compose.cpp` 24, 52, 106, 280, 328, 370, 378, 420, 451, 538, 554; `src/sema/check_internal.h` 184, 194; `src/sema/check_type.cpp` 362; `tests/diagnostics/brace_list_places/expected.txt` 8; `tests/diagnostics/inner_braces/expected.txt` 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16.
    - 6.7.12.1 → 6.7.13.1: `src/sema/tests.cpp` 231.
    - 6.7.13.1 → 6.7.13.2: `ARCHITECTURE.md` 11; `src/sema/index.cpp` 430.
    - 6.8.1 → 6.8.2: `docs/spec/7-12-deferred-statements.md` 45.
    - 6.8.4 → 6.8.5: `docs/spec/7-1-supported-c.md` 56; `docs/spec/7-4-lowering.md` 36, 51; `src/sema/check_results.cpp` 65, 73; `tests/diagnostics/incompatible_conversions/expected.txt` 23, 24, 25, 26, 27.
    - 6.8.5 → 6.8.6: `docs/spec/7-1-supported-c.md` 56; `docs/spec/7-4-lowering.md` 36, 51; `src/sema/check_results.cpp` 65, 73; `tests/diagnostics/incompatible_conversions/expected.txt` 23, 24, 25, 26, 27.
    - 6.8.5.3 → 6.8.6.4: `src/parse/parser_internal.h` 36.
    - 6.8.6.4 → 6.8.7.5: `docs/spec/6-return-values.md` 41; `docs/spec/7-12-deferred-statements.md` 45; `src/backend/c_statements.cpp` 91, 238.
    - 6.10.4.2 → 6.10.5.2: `src/parse/parser.cpp` 164.
    - 6.10.6 → 6.10.8: `src/sema/unused_imports.cpp` 445.
    - p17 → p18: `src/sema/check_compose.cpp` 24, 328, 420; `src/sema/check_internal.h` 184.
    - p17-20 → p18-21: `src/sema/check_internal.h` 194.
    - p18 → p19: `src/sema/check_compose.cpp` 451, 538.
    - p20 → p21: `src/sema/check_compose.cpp` 52, 378.
    - p22 → p23: `src/sema/check_type.cpp` 362.

    The corrected diagnostics change the expected texts of `tests/diagnostics/*/expected.txt` and `tests/errors/*/expect` with them. `lib/std/string.cove`'s citation is a `//` comment, so `docs/api/` does not change.
- **Attributes Cove rejects, in an index written beside errors (audit round 1).** A check whose bodies have errors still writes its index, and the walk keyed every attribute name: `[[gnu::cleanup(f)]]`, which spec 7.1 rejects, got the shared text saying Cove passes it on, and an unknown `[[fallthrugh]]` got a `word` line with no text. The invariant restored: every key a `word` line names has a `worddoc` text, and that text is true of the attribute. Its readers are `word_docs`, which writes the texts, the extension's `wordAt` and hover, and the tests' check that every key has a text ending in `See:`. `Indexer::words` now writes no line for an unprefixed name that is neither a C23 attribute nor Cove's (by its spelling, as `is_cove_attribute` reads it), which the parser reports, and keeps a prefixed key without an entry for the shared text itself, `word` only writing the line; the shared text gains a paragraph naming the prefixed attributes Cove rejects (`gnu::mode`, `gnu::transparent_union`, `gnu::cleanup`, and `gnu::vector_size` but after a typedef's name), so it holds for every prefixed key. `test_index.sh` checks both with a file of its own; docs/build/editor-index.md and ARCHITECTURE.md say the unknown name has no line.
- **Manual checks.** Both form checks were tried on a copy of `words.h`: without the `defer` entry the build stops with "every keyword needs its entry in WORDS (src/lex/words.h)", and with a text whose last paragraph does not start with `See: ` with "every text of WORDS needs the form well_formed checks". The VS Code check by hand (hover of `defer`, `[[test]]`, `self` and an `int` in a comment in the installed `.vsix`) was not done, as this run has no editor; `test_vscode.sh` drives the same hover and completion providers against a real index for each of those cases but the `[[test]]` one, which only the check that every key of a real index has its text covers.
- **Size**, against the start point f04e0c29 rather than `main`, with the citation fixes left out (each changed line compared with its number normalised): `src/` code 92 lines plus `words.h` outside `WORDS` 41, 133 of 130; in all 135 plus 72, 207 of 200; `editors/` 44 of 45. Before the audit's fix the implementation measured 128 and 200, after dropping `note()`, `word_text` and lines of two doc comments (the first measure was 131 and 210); the fix of round 1 adds the condition for an unknown attribute and moves the shared key to a branch of its own, 3 code lines and 5 in all, and `make lint` adds 2: the Clang Static Analyzer took `word_docs`' `std::ranges::for_each` over `_unlisted`, whose lambda calls the `write` lambda it captures by reference, for a call with an uninitialised argument (`clang-analyzer-core.CallAndMessage`), a false report that a plain range-`for` does not draw. Pending user review: the overrun of 3 code lines and 7 lines in all (9 and 14 after the `[[gnu::]]` fixes below) — chose to keep it, as the added lines are the fix's own condition, the lint gate's loop and the convention's blocks on lines of their own, and the fix restores an invariant the docs state.
- **User decision 2026-12-15: the redeclaration citation is C23 6.7.1** (the implementation had kept "C23 6.7" for two declarations of one name in one block, the Declarations clause, and asked; the user decided 6.7.1). In N3220 the constraint is 6.7.1 (General) paragraph 4, read in its text. The diagnostic of `declare_local` and `redeclares`' doc comment in `src/sema/resolve.cpp`, `tests/diagnostics/redeclared_local` (its expected lines and its first comment), `test_vscode.sh`'s rename refusal, `docs/editors/refactoring.md`, `ARCHITECTURE.md` and `.agents/ssot/editor-refactoring.md` now cite 6.7.1, and `.agents/ssot/docs-writing.md` records the rule. Citations of 6.7 for the Declarations clause as a whole stay: spec 2.8's attribute declaration and the `doc` attribute's text in `WORDS`. Earlier plans in `plans/implemented/` keep their text, as records.
- **User decision 2026-12-15: a malformed `[[gnu::]]` is fixed** (found later, now fixed). In a function body, `[[gnu::]]` wrote two `word` lines keyed `[[gnu::]]]`, one at the `]`, and the walk's skip of the list's closing `]` then ate the `int` after it, which lost its line. `Indexer::words` now takes a name as prefixed only when an identifier or keyword follows its `::`, so `gnu` is read without a prefix and, having no entry, gets no line, while the parser reports the missing name after `::`, and `int` keeps its line. `test_index.sh` checks `[[gnu::]] int z = 3;`: no line but `int`'s and `return`'s. One code line more. The fold's audit found two more forms the parser rejects whose lines were wrong, and the user decided to fix them too (2026-12-15): a list closed by one `]`, as `[[maybe_unused] int a = 1;`, skipped the token after it, so `int` lost its line, and a name after a token that is no name, as `[[::maybe_unused]]`, or one no `(`, `,` or `]` follows, as `gnu::int` in an unclosed `[[gnu:: int c = 3;`, got an attribute's line. The walk now skips a second `]` only when there is one, takes a name, with its `:: name`, as an attribute's only when a `(`, `,` or `]` follows it, and ends a list at the first token its grammar does not allow there, as the parser stops, so the tokens after it are read as outside any list; `test_index.sh` checks the three forms in one file. With these fixes `src/` code is 139 of 130 and 214 of 200 in all, `editors/` still 44.
- **Index size:** `cove check --tests --index` of `tests/std` (debug build) writes 160,691 lines and 20,218,057 bytes, of which 12,931 `word` lines (958,440 bytes) and 225 `worddoc` lines (33,809 bytes) are new: 147,535 lines and 19,225,808 bytes without them, so the index grows by 5 percent, less than the plan's estimate of 15,000 lines and 1 MB on 16 MB.
- **Tests placed differently.** `test_index.sh` checks `names.cove` (`int c = 0;`, `int as = 1;`) as a file of its own, `cove check --index names.cove`, since a source file the program does not import is not loaded and has no lines in the project's index. In `test_vscode.sh` the method whose `self` is hovered is on a struct `Pair` of its own, as a method on `Point` would join the field completion `p.` the part already checks.
- **Rebased onto the chain's new tip 1fcd5041** (doc-cost-section, lexer-constant-scanning, c-name-doc-statement, default-source, std-cli), from f04e0c29. Conflicts: `src/parse/ast.cpp` and `src/parse/parser.cpp`, where c-name-doc-statement's doc statement had replaced `C23_ATTRIBUTES` and `is_cove_attribute`'s list too, resolved with `WORDS` as the one list and its errors for `doc` and `optional` outside a doc statement kept; `editors/vscode/index.js` (`FIELDS`, hover's doc comment, `parseIndex`'s maps, now `cdocs` and `wordDocs` both), `completion.js`, `test_vscode.sh`, `docs/build/editor-index.md` (the order of lines now names both `cdocentry` and `cdoc`, and `word` and `worddoc`), `docs/editors/checking-and-navigation.md`'s Hover row, `ARCHITECTURE.md` and `.agents/ssot/README.md`, each keeping both sides' text, merged sentence by sentence. The doc statement's `[[doc(…), optional]];` (spec 2.8) adds two `CoveAttribute` entries to `WORDS`, `doc` and `optional`, each saying what it does and that it stands only in a doc statement, so hover on them explains them and `is_cove_attribute` finds them; `test_vscode.sh` checks `doc`'s hover in the doc statement and `optional`'s text. The entries are inside `WORDS`, so the size stays 133 and 207 against 1fcd5041, and 44 for `editors/`. The citations the three branches added are N3220's already: C23 6.2.1, 6.4.4, 6.7, 7.5, 7.12.4.6 (`sin`), 7.26.2.1 (`memcpy`) and 7.29.1 (`struct tm`), each read against N3220; none needed a change, and the one older number on a line they touched, `at_enum_body_after_base`'s C23 6.7.2.2 in `ARCHITECTURE.md`, the rebased architecture commit renumbers to 6.7.3.3 as before.

---

## Notes

[^budget]: Code lines planned: `words.h` outside the table about 42 (the enum and struct 13, `find_word` 5, `word_text` 11, `word_key` 3, the two checks 10); `lexer.cpp` 2; `ast.h` and `ast.cpp` 5; `parser.cpp` 2 (the formula counts added lines only, so the deleted list does not offset them); `imports.h` and `imports.cpp` about 13 (the field, the member, `note` 3, eight calls, the move); `index.cpp` about 49 (`words` 32, `word` 8, `word_docs` 9, two calls and a member). About 113. Under `editors/`: `index.js` about 35 (two readers 7, `entryFor` 2, `wordAt` 7, `hoverAt` about 12 changed lines, doc comments 6), `completion.js` about 5.

[^tokens]: Every keyword is a token the lexer made, so a place from a token is exact by construction: a comment or a literal is no token, and the lexer decides keywords by `KEYWORDS` itself. The extension cannot do the same from the text: VS Code gives extensions no access to the grammar's scopes, and telling comments, literals and numbers apart again in JavaScript would be a second lexer. Writing comment and literal ranges for the extension to subtract was considered and rejected for that reason. Lexing the import section again in the indexer was the first design for `import` and `export`; the pre-pass's record replaces it, since `c`, `as`, `pkg` and `link` need the pre-pass's grammar anyway. Skipped lines are left out because `drop_skipped_lines` removed their tokens; including `Module::skipped_tokens` would also need the attribute walk there, where no record exists to compare with.

[^walk]: Recording attributes in the parser was considered: `parse_attribute` is the authority, but a body with a syntax error is parsed only up to the error, so a `[[inline]]` after it would get the keyword `inline`'s text, from an index the extension may still use for that body's unedited lines. C23 6.7.13.1 makes two consecutive `[` tokens appear only to start an attribute specifier, or inside an attribute's argument clause, so the token walk is exact wherever the tokens are, broken bodies included. The walk mirrors `parse_attribute`'s name grammar (a name, an optional `:: name`, an optional argument clause) and nothing more.

[^single-list]: Keeping `C23_ATTRIBUTES` and `is_cove_attribute`'s list beside `WORDS` would need two more completeness checks, or a test with a fixture of every attribute; making `WORDS` the list leaves nothing to check. `KEYWORDS` stays where it is because the lexer's hot path and `gen_grammar.py` read it; a `static_assert` costs two lines, while deriving `KEYWORDS` from `WORDS` would move the grammar generator's source and the rules CLAUDE.md states about it.

[^text-lines]: One `worddoc` line per paragraph needs no escaping: a text holds no tab and no newline inside a paragraph, which the form check enforces, so a paragraph is a field. Escaping `\n` inside one field was rejected, as a text about `char` may well hold a literal `'\n'`. Writing every entry, about 50 KB, rather than only the keys used keeps completion's keyword items documented and the writer simple; it is small beside an index of std (16 MB). A `word` line carries its key rather than a number into the table, so the extension needs no copy of the table's order.

[^c23]: The repository's citations disagree with each other: attributes as 6.7.13 and declarators as both 6.7.6 and 6.7.7, while cppreference cites attributes as 6.7.12 from an earlier draft. N3220 is the public text closest to the published standard, so it settles them. The PDF's text has to be extracted with a tool, as a web fetch of it returns compressed streams.

[^import-words]: A word scan would give `c` and `as` help where they are names, as in `int c = 0;` or `import c;` of a module named `c`, and `link` where it is a variable. Only the scanner knows that `c` stands before a header string, that `as` stands before an alias, and that `link` and `pkg` stand before their strings, so it is where the places are exact. The `importstmt` and `importentry` lines were considered as the source, but they hold no place for these words, and adding fields to them would change two line kinds that readers already count, for words that need only a place and a key.

[^compiler-attributes]: Cove accepts any prefixed attribute but `gnu::mode`, `gnu::transparent_union` and `gnu::cleanup`, and `gnu::vector_size` other than after a typedef's name (spec 7.1), so their set is open and only a shared text can cover it. Spec 7.9's attributes that prevent mocking apply "with any prefix", so entries keyed by `gnu::` would miss `clang::pure`; the shared text states the rule for all of them instead. Entries exist only where Cove itself reads or rewrites the attribute, which is where its hover has something to add beyond the C compiler's documentation.
