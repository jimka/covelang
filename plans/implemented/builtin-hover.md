# Hover Help for Clang Builtins — Implementation Plan

## Overview

Hovering a clang builtin in a `.cove` file, such as `__builtin_shufflevector` in `Vec8f32 b = __builtin_shufflevector(a, a, 0, 1, 2, 3, 0, 1, 2, 3);`, shows nothing today. A clang builtin is a function or pseudo-function that only the C compiler knows: no header declares it. Resolution reports such a name as `NameProblem::Unknown` ([src/sema/resolve.cpp:887](src/sema/resolve.cpp#L887)), libclang answers `CAnswer::Known` for it ([src/backend/c_probe.cpp:217](src/backend/c_probe.cpp#L217)), and `cove check --index` writes no record at its place, since it has no declaration ([src/sema/index.cpp:1937](src/sema/index.cpp#L1937)). After this plan, hover shows the builtin's name, the compiler's text for it when it has one, and in every case that only the C compiler knows it and that Cove cannot tell the type of a call.

The design reuses the keyword and attribute help path unchanged in the editor. libclang's answer tells a builtin apart (`CAnswer::Builtin`). The indexer writes a `word` line at each use of such a name, keyed by the name. The texts live in the compiler's `WORDS` table ([src/lex/words.h:32](src/lex/words.h#L32)) as a new kind, `WordKind::Builtin`, with one shared entry for every builtin the table lacks, as prefixed attributes already have. The VS Code extension needs no change: `hoverAt` already shows a `word` line's key and text where no record is ([editors/vscode/index.js:361](editors/vscode/index.js#L361)). Making builtins exact also fixes a gap: a C library function that clang knows as a builtin, such as `memcpy`, passes `cove check` without its header although the C compiler rejects the call. It now gets the error spec 2.4 already states. `make test` checks that every builtin std calls has its own text.

**Budget (hard): at most 40 added lines of code in `src/` and at most 65 added lines in all, comments and blank lines included, the `WordKind::Builtin` entries of `WORDS` not counted; `editors/` gains no line.** About 33 code lines are planned.[^budget] The builtin texts are data, counted apart: 22 entries, about 230 lines. If the implementation passes a limit, stop and report instead of trimming by special cases.

---

## Architecture Decisions

### libclang tells a builtin apart, in the one question Cove already asks

`probe_c_names` keeps asking one question per unknown name, `name_question` ([src/backend/c_probe.cpp:210](src/backend/c_probe.cpp#L210)), reshaped so that its answer has a third outcome. A builtin answers with libclang's own error for a builtin used without a call, `builtin functions must be directly called`, a new constant `BUILTIN_NOT_CALLED` beside `ENUM_TOO_LARGE` ([src/sema/c_headers.h:279](src/sema/c_headers.h#L279)), which becomes `CAnswer::Builtin`. Matching a fixed text of libclang 20 follows the precedent of `ENUM_TOO_LARGE` and `FALLS_OFF`, which `read_answer` matches the same way.[^probe-text]

The new question, for a name `N`:

```c
#if !defined(N) && __is_identifier(N)
void __cove_name__(void) { __typeof__(N) *__cove_use__; }
#elif !defined(N) && __has_builtin(N)
#error builtin functions must be directly called
#endif
```

| Name | What the question meets | Problem | Answer |
|---|---|---|---|
| `__builtin_popcountll`, `__atomic_signal_fence` | an identifier builtin under `__typeof__` | `builtin functions must be directly called` | `Builtin` |
| `__builtin_offsetof`, `__builtin_convertvector` | a keyword clang knows as a builtin: the `#error` | the same text | `Builtin` |
| `memcpy`, `printf` with no header | a library function under `__typeof__` | `call to undeclared library function 'memcpy' …` | `Unknown` (was `Known`) |
| `twise` | an undeclared identifier | `use of undeclared identifier 'twise'` | `Unknown` |
| `__LINE__`, `__func__`, `_Generic` | a macro or a keyword that is no builtin: nothing | none | `Known` |
| any name, the C file unreadable | no unit | `UNPARSED_FLAGS` | `CannotTell` |

The `memcpy` row is the gap's fix. The old question skipped every name `__has_builtin` is true for, and clang counts the C library's functions among its builtins, though C23 needs their declaration before a call.[^library-builtins] The question is asked with the build's flags, so a build whose flags allow implicit declarations still gets `Known`.

`CAnswer::Builtin` means what `Known` means everywhere but in the index. `Checker::c_name_type` ([src/sema/check_expr.cpp:940](src/sema/check_expr.cpp#L940)) and `report_untold` ([src/sema/names.cpp:218](src/sema/names.cpp#L218)) treat it as `Known`, so every diagnostic keeps its text.[^reason-text]

### A `word` line at each use, as for keywords

The indexer writes a `word` line at each identifier token that a builtin's `Unknown` finding names, keyed by the token's text, in `Indexer::words` ([src/sema/index.cpp:483](src/sema/index.cpp#L483)), in token order among the keywords. The precedent is the keyword-hover-docs plan's `word` and `worddoc` lines (`plans/implemented/keyword-hover-docs.md`), which hover already shows without a record.[^word-path]

Which tokens are builtins comes from the findings, not from the spelling: `Indexer::builtin_names` collects the offset of each `NameProblem::Unknown` finding of the module whose name `Program::c_name_answers` answers `CAnswer::Builtin`. A token in a comment, a literal or a line the build skips has no finding, so it gets no `word` line.

### The texts: a `WordKind::Builtin` entry each, one shared note

Each builtin `lib/` calls gets a `WordKind::Builtin` entry in `WORDS`, in the layout of a function's doc comment (`docs/conventions.md`, A function's doc comment): description, `Parameters:`, `Returns:`, `Cost:`, `See:`. An entry with an empty name holds the shared text, two paragraphs: a note that only the C compiler knows the builtin and that Cove cannot tell a call's type, then a `See:`.

`Indexer::word_docs` ([src/sema/index.cpp:251](src/sema/index.cpp#L251)) writes each builtin entry's text with the shared note inserted before its `See:` paragraph. It writes the whole shared text under each builtin key without an entry that a `word` line named, through `_unlisted`, as for prefixed attributes.[^note-place]

| Key | `worddoc` text |
|---|---|
| `__builtin_expect` (has an entry) | its description, `Parameters:` …, `Cost:` …, the shared note, its own `See:` |
| `__builtin_trap` (no entry) | the shared note, the shared `See:` |
| `[[gnu::cold]]` (no entry) | the shared compiler-attribute text, as today |

The table holds the 20 builtins of the brief, and `__atomic_signal_fence`, which `lib/std/bench.cove:269` calls. Without it, the coverage check below fails.[^which-builtins]

### Coverage checked by `make test`, in the std doc-comment check

`tests/project/test_vscode.sh` already builds the index of a project that imports every std module, to check std's doc comments ([tests/project/test_vscode.sh:1697](tests/project/test_vscode.sh#L1697)). Its program now also calls `__builtin_trap`, a builtin the table lacks, so the index holds the shared text under that key. The check fails, naming the file, line and builtin, when a `word` line in a std file has that text.[^coverage]

### Doc statements keep rejecting builtins

`[[doc(__builtin_expect)]];` stays the error `'__builtin_expect' is not a C name of this module's own headers` (spec 2.8). The table is where a builtin's text lives. Spec 2.8's table gains a row that shows it.

---

## Public API

```cpp
// src/program.h
/** What libclang says of a name the frontend could not find (probe_c_names): Builtin for a clang builtin. */
enum class CAnswer : uint8_t { Known, Unknown, CannotTell, Builtin };

// src/sema/c_headers.h
/** clang 20's error for a builtin used without a call, the problem of the C-name question for a builtin (spec 2.4). */
inline constexpr const char *BUILTIN_NOT_CALLED = "builtin functions must be directly called";

// src/lex/words.h
enum class WordKind : uint8_t {
    Keyword, ImportWord, Attribute, CoveAttribute, CompilerAttribute,
    Builtin,  // a clang builtin, by its name; the empty name stands for every other
};
```

`word_key` gives a `Builtin` entry its bare name, as for a keyword. `BUILTIN_NOT_CALLED` is a `const char *`, like `UNPARSED_FLAGS`, so that it concatenates with `std::string` in `name_question`.

The index gains no line kind. A `word` line may now carry a builtin's name as its key, and a `worddoc` key may be one (documented in `docs/build/editor-index.md`).

---

## Internal Structure

`name_question` and the answer, in `src/backend/c_probe.cpp`:

```cpp
std::string name_question(const std::string &name) {
    std::string unnamed = "!defined(" + name + ")";

    return "#if " + unnamed + " && __is_identifier(" + name + ")\n" +
           "void __cove_name__(void) { __typeof__(" + name + ") *__cove_use__; }\n" + "#elif " + unnamed +
           " && __has_builtin(" + name + ")\n#error " + BUILTIN_NOT_CALLED + "\n#endif\n";
}

// in probe_c_names
CAnswer answer = problem.empty()                  ? CAnswer::Known
                 : problem == BUILTIN_NOT_CALLED ? CAnswer::Builtin
                 : problem == UNPARSED_FLAGS     ? CAnswer::CannotTell
                                                 : CAnswer::Unknown;
```

The builtins of a module, and their `word` lines, in `src/sema/index.cpp`:

```cpp
/** The offsets of the names of `_module` that libclang answered are clang builtins (CAnswer::Builtin, spec 2.4). */
std::set<uint32_t> builtin_names() const {
    auto index = static_cast<size_t>(_module->index);
    const auto &answers = _program.c_name_answers;
    std::set<uint32_t> offsets;

    if (index >= answers.size()) {  // no name of the program was asked
        return offsets;
    }

    for (const NameFinding &finding : _module->name_findings) {
        const Ident *name = finding.problem == NameProblem::Unknown ? &finding.path->segments[0] : nullptr;
        auto found = name != nullptr ? answers[index].find(name->name) : answers[index].end();

        if (found != answers[index].end() && found->second == CAnswer::Builtin) {
            offsets.insert(name->loc.offset);
        }
    }

    return offsets;
}

// in words(), before the token loop: std::set<uint32_t> builtins = builtin_names();
// and in the loop's last branch:
if (t.kind == TokenKind::Keyword) {
    word(t, std::string(t.text));
} else if (builtins.contains(t.loc.offset)) {
    word(t, std::string(t.text));

    if (find_word(WordKind::Builtin, t.text) == nullptr) {
        _unlisted.emplace(t.text, find_word(WordKind::Builtin, ""));
    }
}
```

`_unlisted` becomes `std::map<std::string, const Word *>`, from a key to the shared entry whose text it takes; the attribute branch's `_unlisted.insert(key)` becomes `_unlisted.emplace(key, find_word(WordKind::CompilerAttribute, ""))`. `word_docs`:

```cpp
std::string_view note = find_word(WordKind::Builtin, "")->text;
note = note.substr(0, note.find('\n') + 1);  // the shared builtin text's first paragraph, with its '\n'

for (const Word &entry : WORDS) {
    std::string text(entry.text);

    if (entry.kind == WordKind::Builtin) {
        text.insert(text.rfind('\n') + 1, note);  // before its See: paragraph
    }

    if (!entry.name.empty()) {  // the shared entries go out under _unlisted's keys
        write(word_key(entry), text);
    }
}

for (const auto &[key, shared] : _unlisted) {
    write(key, shared->text);
}
```

`write` takes a `std::string_view`, so it takes `text` as it is. The `!entry.name.empty()` test replaces the comparison with the shared compiler-attribute entry, as the two shared entries are the only ones without a name.

---

## Ordered Implementation Steps

1. **`src/program.h`**: add `Builtin` to `CAnswer` ([src/program.h:40](src/program.h#L40)) and update its comment as in Public API. Check: `grep -n 'CannotTell, Builtin' src/program.h` — one match.
2. **`src/sema/c_headers.h`**: add `BUILTIN_NOT_CALLED` after `ENUM_TOO_LARGE` ([src/sema/c_headers.h:279](src/sema/c_headers.h#L279)), as in Public API.
3. **`src/backend/c_probe.cpp`**: rewrite `name_question` as in Internal Structure. Rewrite its doc comment: an identifier that no macro names is used in `__typeof__`, which takes a value or a type; clang rejects a builtin there with `BUILTIN_NOT_CALLED`, and a library function no header declares, as `memcpy`, as an undeclared call; a keyword clang knows as a builtin, as `__builtin_offsetof`, gets the same problem from an `#error`; a macro or another keyword asks nothing. Map the problem to the answer in `probe_c_names` as shown. Check: `grep -n 'BUILTIN_NOT_CALLED' src/backend/c_probe.cpp` — two matches.
4. **`src/sema/check_expr.cpp`**: in `Checker::c_name_type` ([src/sema/check_expr.cpp:943](src/sema/check_expr.cpp#L943)), make the first test `(answer == CAnswer::Known || answer == CAnswer::Builtin)`. Leave the reason's text as it is.
5. **`src/sema/names.cpp`**: in `report_untold` ([src/sema/names.cpp:221](src/sema/names.cpp#L221)), make `known` true for `Known` and for `Builtin`; update its doc comment's "the C compiler knows" to say "knows, a builtin among them". Check: `make` builds, and `cove check` of a file calling `__builtin_offsetof(struct Pair, b)` still reports nothing.
6. **`src/lex/words.h`**: add `WordKind::Builtin` with its comment; make `word_key` bare for it and update its doc comment ("its name for a keyword, an import-line word or a builtin"); say "keyword, attribute or clang builtin" in `Word`'s and `WORDS`' doc comments. Append the 22 entries of [Addendum: Builtin Texts](#addendum-builtin-texts) after the last `CompilerAttribute` entry, in the addendum's order, the shared entry last. Each addendum line is one paragraph: join them with `\n` in the C++ string, as the keyword entries do, wrap at 120 columns, and escape `"` as `\"`. Check: `make` builds, so `well_formed`'s `static_assert` holds.
7. **`src/sema/index.cpp`**: add `builtin_names`, the branch in `words`, the `_unlisted` map and the new `word_docs` as in Internal Structure; update the doc comments of `words` (a `word` line also at each identifier token that names a clang builtin), `word_docs` (a builtin's text with the shared note before its `See:`, the shared text under `_unlisted`'s builtin keys) and `_unlisted` (keys of prefixed attributes and of builtins without an entry, each with its shared entry). Check: `build/debug_checked/cove check --index` on the program of Expected Behaviour prints its four `word` lines.
8. **`tests/project/test_index.sh`**: add the builtins section of Expected Behaviour after the `forms` check, before `# The names the first index left` ([tests/project/test_index.sh:786](tests/project/test_index.sh#L786)).
9. **`tests/errors/library_function_undeclared/`**: add `main.cove` and `expect` as in Expected Behaviour.
10. **`tests/project/test_vscode.sh`**: (a) in the `everything` program ([tests/project/test_vscode.sh:1714](tests/project/test_vscode.sh#L1714)), replace `'int main() {\n    return 0;\n}\n'` with `'int main() {\n    if (false) {\n        __builtin_trap();\n    }\n\n    return 0;\n}\n'`, and add the coverage check after `assert.deepStrictEqual([...new Set(undocumented)], []);` ([tests/project/test_vscode.sh:1723](tests/project/test_vscode.sh#L1723)); (b) append `'int bits(unsigned long long v) {\n    return __builtin_popcountll(v);\n}\n'` as the last item of the `docs` program's array ([tests/project/test_vscode.sh:1285](tests/project/test_vscode.sh#L1285)), so that no earlier line moves, and add the hover assertions after [tests/project/test_vscode.sh:1326](tests/project/test_vscode.sh#L1326).
11. **Documents**, per Documentation Impact.
12. Run `make lint` and `make test` (through the guarded wrapper the project uses for heavy runs), and check the size per Verification.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `src/program.h` |
| Modify | `src/sema/c_headers.h` |
| Modify | `src/backend/c_probe.cpp` |
| Modify | `src/sema/check_expr.cpp` |
| Modify | `src/sema/names.cpp` |
| Modify | `src/lex/words.h` |
| Modify | `src/sema/index.cpp` |
| Modify | `tests/project/test_index.sh` |
| Modify | `tests/project/test_vscode.sh` |
| Create | `tests/errors/library_function_undeclared/main.cove` |
| Create | `tests/errors/library_function_undeclared/expect` |
| Modify | `docs/spec/2-modules.md` |
| Modify | `docs/build/editor-index.md` |
| Modify | `docs/editors/checking-and-navigation.md` |
| Modify | `docs/rationale/checked-names-and-calls.md` |
| Modify | `ARCHITECTURE.md` |
| Modify | `.agents/ssot/editor-index.md` |
| Modify | `.agents/ssot/checked-names.md` |
| Modify | `.agents/ssot/README.md` |

---

## Expected Behaviour

The index cases use this project, `builtins/source/main.cove` (a test of `test_index.sh`, unit-testable):

```cove
typedef float Vec4 [[gnu::vector_size(16)]];

struct Pair {
    int a;
    int b;
}

int main() {
    Vec4 v = { 1, 2, 3, 4 };
    Vec4 w = __builtin_shufflevector(v, v, 3, 2, 1, 0); // __builtin_expect
    const char *text = "__builtin_expect";
#if 0
    __builtin_unreachable();
#endif

    if (__builtin_expect(w[0] > 5, 0)) {
        __builtin_trap();
    }

    return (int)__builtin_offsetof(struct Pair, b) - 4 + (int)sizeof(text) - 8;
}
```

| Case | Result |
|---|---|
| A builtin with an entry, called | `word\|source/main.cove\|10\|14\|23\|__builtin_shufflevector` |
| A builtin with an entry, in a condition | `word\|source/main.cove\|16\|9\|16\|__builtin_expect` |
| A builtin without an entry | `word\|source/main.cove\|17\|9\|14\|__builtin_trap` |
| A keyword clang knows as a builtin | `word\|source/main.cove\|20\|17\|18\|__builtin_offsetof` |
| The same names in a comment (line 10), a literal (line 11) and a skipped line (line 13) | no `word` line |
| `worddoc` of `__builtin_trap` and of `__builtin_offsetof` | the same two lines, the shared text: the note, holding `only the C compiler knows`, then `See: …` |
| `worddoc` of `__builtin_shufflevector` and of `__builtin_expect` | their last line starts with `See: `; the line before it is the shared text's first line |
| The program's check | succeeds, as it does today |

The test, in `test_index.sh` style (`$builtins` holds the index with `|` for tabs):

```sh
[[ $(awk -F'|' '$1 == "word" && $6 ~ /^__/ { print $3 ":" $4 ":" $5 " " $6 }' <<<"$builtins" | tr '\n' ' ') == \
    '10:14:23 __builtin_shufflevector 16:9:16 __builtin_expect 17:9:14 __builtin_trap 20:17:18 __builtin_offsetof ' ]]
builtin_text() {
    awk -F'|' -v key="$1" '$1 == "worddoc" && $2 == key' <<<"$builtins" | cut -d'|' -f3-
}
unlisted=$(builtin_text __builtin_trap)
[[ $(builtin_text __builtin_offsetof) == "$unlisted" && $(wc -l <<<"$unlisted") == 2 ]]
grep -q 'only the C compiler knows' <<<"$unlisted"
for key in __builtin_shufflevector __builtin_expect; do
    [[ $(builtin_text "$key" | tail -n 2 | head -n 1) == "$(head -n 1 <<<"$unlisted")" ]]
    builtin_text "$key" | tail -n 1 | grep -q '^See: '
done
```

Other cases:

| Case | Input | Result | Tested by |
|---|---|---|---|
| A library function without its header | `tests/errors/library_function_undeclared/main.cove`, below | fails with `main.cove:6:5: error: 'memcpy' is not declared (spec 2.4)` | `tests/errors` |
| A library function with its header | `import c "string.h";` then `memcpy(…)` | bound to the header's declaration, as today | existing tests |
| A builtin in a doc statement | `[[doc(__builtin_expect)]];` | the error of today, `'__builtin_expect' is not a C name of this module's own headers: …` | existing behaviour, spec 2.8's new row |
| Diagnostics about a builtin's type | `tests/diagnostics/record_casts_c_types` and the others naming `__builtin_bswap32` | unchanged text: `only the C compiler knows '__builtin_bswap32', which Cove passes to it as written` | `tests/diagnostics` |
| Hover through the extension | `return __builtin_popcountll(v);` in the `docs` program | a `cove` code block `__builtin_popcountll`, then `wordDocs.get('__builtin_popcountll')`, which holds `only the C compiler knows` | `test_vscode.sh` |
| Coverage | every `word` line in a std file of the `everything` index | none has `__builtin_trap`'s text; a builtin added to std without an entry fails, listed as `<file>:<line>: <name>` | `test_vscode.sh` |
| Hover in VS Code | hover `__builtin_shufflevector` in `lib/std/math.cove` | its name, its text, the note, its `See:` links | manual |

`tests/errors/library_function_undeclared/main.cove`:

```cove
// A C library function that clang knows as a builtin needs its header, as C23 requires a declaration before a call:
// without one, it is not declared (spec 2.4).
int main() {
    char copy[4];

    memcpy(copy, "abc", 4);

    return copy[0] - 'a';
}
```

and `expect`: `main.cove:6:5: error: 'memcpy' is not declared (spec 2.4)`.

The coverage check and the hover assertions, in `test_vscode.sh`:

```js
// Every clang builtin that a std file calls has its own text in the compiler's table (WORDS): one it lacks has the text
// that every such builtin shares, which the program above gives `__builtin_trap`.
const sharedBuiltin = all.wordDocs.get('__builtin_trap');
const undescribed = [...all].filter(([file]) => !file.startsWith(everything)).flatMap(([file, entry]) => entry.words
    .filter(w => all.wordDocs.get(w.key) === sharedBuiltin).map(w => `${file}:${w.line + 1}: ${w.key}`));
assert.ok(sharedBuiltin?.includes('only the C compiler knows'));
assert.deepStrictEqual([...new Set(undescribed)], []);

// A clang builtin shows its name and its text, which says that only the C compiler knows it.
const bits = docsLineOf('__builtin_popcountll');
assert.ok(order(hovered(bits, '__builtin_popcountll'), '```cove\n__builtin_popcountll\n```',
    wordDocs.get('__builtin_popcountll')));
assert.ok(wordDocs.get('__builtin_popcountll').includes('only the C compiler knows'));
```

---

## Verification

- `make` and `make lint` pass; `make` proves `well_formed` holds for the new entries.
- `make test`, through the guarded wrapper, passes: `test_index.sh`, `test_vscode.sh`, the new `tests/errors` case, and every existing `tests/diagnostics` expectation unchanged.
- `grep -rn 'CAnswer::Known' src` — each match also accepts `CAnswer::Builtin` where it decides that C knows the name (`check_expr.cpp`, `names.cpp`), and `c_probe.cpp` maps the problem.
- Size: `git diff main -- src/ ':!src/lex/words.h' | grep '^+[^+]' | grep -cvE '^\+\s*($|//|/\*|\*)'`, plus the code lines `words.h` gains outside the `WordKind::Builtin` entries (the enum value and `word_key`), at most 40; the same without the `grep -v`, at most 65. `git diff --stat main -- editors/` prints nothing.
- Manual: `make vscode`, install `build/cove.vsix`, open `lib/std/math.cove`, hover a `__builtin_shufflevector`: its name, its text, the note and its links. Hover `__builtin_trap` typed in a test file and saved: its name, the note and the shared `See:`.

---

## Documentation Impact

No declaration of `lib/` changes, so `make api-docs` is not needed.

- `docs/spec/2-modules.md:135` (2.4, item 4): after "A name it knows, as a macro, a builtin, a keyword, a value or a type, is passed to it as written…", add: "clang counts the C library's functions among its builtins, but C23 requires a declaration before a call, so such a name with no declaration, as `memcpy` in a module whose C file has no `string.h`, is a name it does not know."
- `docs/spec/2-modules.md` (2.8): add a row to the table after the `[[doc(memcpy)]];` rows. Module: `import c "string.h";`. Statement: `[[doc(__builtin_expect)]];`. Result: "error: not a C name of this module's own headers; the compiler explains clang's builtins itself".
- `docs/build/editor-index.md:140` (`word` lines): add that there is also one at each use of a clang builtin, a name that nothing Cove reads declares and that libclang knows as a builtin, keyed by its name, none in a comment, a literal or a skipped line; add the example `word|source/main.cove|10|14|23|__builtin_shufflevector`.
- `docs/build/editor-index.md:315` (`worddoc` lines): every key includes each clang builtin the compiler explains; each other builtin that a `word` line names shares one text; a builtin's text, its own or the shared one, holds the paragraph saying that only the C compiler knows it, before its `See:`.
- `docs/build/editor-index.md:323`: remove "and compiler built-ins such as `__builtin_expect`" from what the index leaves out.
- `docs/editors/checking-and-navigation.md:27` (Hover row): add "for a clang builtin, as `__builtin_expect`, its name and cove's explanation, which says that only the C compiler knows it and that Cove cannot tell a call's type".
- `docs/rationale/checked-names-and-calls.md:27`: after "and a typo is an error", add "A function of the C library, which clang counts among its builtins, is an error without its header, as the C compiler would make it." At line 33, after "each release adds some", add "(the editor's texts for the builtins std calls explain them on hover and decide nothing)".
- `ARCHITECTURE.md`: item 2 (`WORDS` described as "the table of every keyword's, import line word's and attribute's explanation") adds "and of the clang builtins std calls"; item 5's sentence on `probe_c_names` describes the new question and the answers: no problem `Known`, `BUILTIN_NOT_CALLED` `Builtin`, `UNPARSED_FLAGS` `CannotTell`, any other `Unknown`, a library function with no declaration among them; item 7's `Indexer::words` sentence adds the `word` line at each identifier token that names a builtin (`Indexer::builtin_names`), and its `Indexer::word_docs` sentence the builtin entries' note and `_unlisted`'s builtin keys.
- `.agents/ssot/editor-index.md`: in "Keyword and attribute help", replace "Clang's builtins are out of scope for now." with "Clang's builtins were out of scope until the decisions of 2026-12-20." Add a decision paragraph: "Builtin help (user decisions, 2026-12-20): the compiler records every use of a clang builtin, a name only the C compiler knows, in `cove check --index`, and hover says that it is a clang builtin that only the C compiler knows and that Cove cannot tell its type. The texts for the builtins std uses live in a table in the compiler, like the keyword table, as builtins belong to no header, and follow the doc-comment standard." Add a section "Plan choices of builtin-hover" (not the user's; open to change; `plans/builtin-hover.md`): builtins told apart by the C-name question's answer, `CAnswer::Builtin`; `word` lines keyed by the name at the findings' places; `WordKind::Builtin` entries with the shared note inserted before each `See:`; one shared text for builtins without an entry; `__atomic_signal_fence` in the table; coverage checked in `test_vscode.sh` on the host's build; doc statements still reject builtins; the extension unchanged. In Known gaps, extend "a keyword on a line the build skips has no help … and a keyword or attribute typed since the last check has none until the next" to builtins, and add: a builtin that only another architecture's target file or a line the host build skips calls is checked for a text only where the suite runs on that build.
- `.agents/ssot/checked-names.md`: rewrite the plan-choice bullet "The question": the new question; a builtin answers `CAnswer::Builtin` by libclang's text, which a keyword builtin's `#error` repeats; a library function with no declaration is not known (`plans/builtin-hover.md`).
- `.agents/ssot/README.md`: the Editor index line adds "clang builtins explained the same way, from `WordKind::Builtin` entries and one shared text (2026-12-20)"; the Checked names line adds "a library function clang knows still needs its declaration".

---

## Potential Challenges

- **The `#error` text.** libclang reports `#error`'s message as the diagnostic's spelling; the `__builtin_offsetof` row of the test pins that a keyword builtin answers `Builtin`.
- **A test that relied on the gap.** A `tests/diagnostics` program, whose C is not compiled, might call a library function without its header. Give it the header's `import c` line; do not loosen the question.
- **Old answers in a cache.** The C-name answers are cached by question text, so the new question is asked afresh and no old answer is reused.
- **Rendering of list items.** Each paragraph of a `worddoc` text becomes a Markdown paragraph, so `Parameters:` items show as a loose list. That is acceptable and needs no extension change.
- **Columns in the test.** The expected columns come from the program as written; if the editor converts tabs or the heredoc changes, recompute them with `awk` rather than editing the program to fit.

---

## Critical Files

- `plans/implemented/keyword-hover-docs.md`: the precedent, the `word` and `worddoc` lines and the shared text of prefixed attributes.
- [src/sema/index.cpp:251](src/sema/index.cpp#L251) `word_docs`, [src/sema/index.cpp:483](src/sema/index.cpp#L483) `words`, [src/sema/index.cpp:2166](src/sema/index.cpp#L2166) `_unlisted`.
- [src/lex/words.h](src/lex/words.h): `WordKind`, `WORDS`, `find_word`, `word_key`, `well_formed`.
- [src/backend/c_probe.cpp:210](src/backend/c_probe.cpp#L210) `name_question` and `probe_c_names`.
- [src/sema/c_headers.cpp:3832](src/sema/c_headers.cpp#L3832) `read_answer`: which errors become a question's problem.
- [src/sema/names.cpp:240](src/sema/names.cpp#L240) `unknown_names`, `report_untold`; [src/sema/check_expr.cpp:822](src/sema/check_expr.cpp#L822) `c_answer`, `c_name_type`.
- [editors/vscode/index.js:220](editors/vscode/index.js#L220) `wordAt` and [editors/vscode/index.js:361](editors/vscode/index.js#L361) `hoverAt`: read only, to see why no change is needed.
- `docs/conventions.md`, Doc comments, and `WRITING.md`: the texts' layout and prose.

---

## Non-Goals

- **Any change to `editors/`.** The `word` path already shows the text, and the sibling plan vector-typedef-hover edits `hoverAt`.
- **Completion, semantic colours, go to definition or references for builtins.** None was asked for; a builtin has no declaration to go to.
- **`cove query show` for a builtin.** It answers for declarations and documented C names, not keywords; builtins join keywords there.
- **Builtins inside a macro's expansion,** such as `__builtin_ia32_pcmpestri128` behind `_mm_cmpestri`: they are no tokens of the file, so they get no `word` line.
- **Texts for builtins std does not call.** They show the shared text, which is accurate.
- **A new reason text in diagnostics** that names a builtin: the present text is accurate.[^reason-text]
- **Documenting builtins by doc statements.** They stay an error; the table is their home.

---

## Addendum: Builtin Texts

One block per entry, in this order; each line is one paragraph of the entry's text. Every entry is `{WordKind::Builtin, "<name>", "<text>"}`. Code sizes and instruction names were checked against clang 20's output at `-O2` for x86-64 (baseline and `-march=x86-64-v2`) and AArch64.[^facts]

`__atomic_signal_fence`

```text
`__atomic_signal_fence(order)` keeps the C compiler from moving memory accesses across it, in the order `order` names, as C's `atomic_signal_fence` does: it orders a thread against a signal handler that runs on the same thread.
Parameters:
- `order`: a memory order constant, such as `__ATOMIC_SEQ_CST`.
Cost:
No instruction: it limits only how the C compiler arranges the code around it.
See: [spec 2.4](https://covelang.org/spec/2-modules/#24-c-headers-and-the-preprocessor); [GCC's `__atomic` builtins](https://gcc.gnu.org/onlinedocs/gcc/_005f_005fatomic-Builtins.html).
```

`__builtin_assume`

```text
`__builtin_assume(e)` tells the C compiler that `e` is true here, so it may drop tests that `e` decides: after `__builtin_assume(p != nullptr)`, a test of `p` for null folds away.
`e` is never evaluated, so its side effects never happen. If `e` is false when control gets here, the behaviour is undefined.
Parameters:
- `e`: the condition.
Cost:
Nothing at run time; the tests it lets the C compiler drop are saved.
See: [spec 2.4](https://covelang.org/spec/2-modules/#24-c-headers-and-the-preprocessor); [Clang Language Extensions](https://clang.llvm.org/docs/LanguageExtensions.html#builtin-assume).
```

`__builtin_bswap64`

```text
`__builtin_bswap64(x)` reverses the order of the 8 bytes of `x`, which converts between little-endian and big-endian.
Parameters:
- `x`: the value, a `uint64_t`.
Returns:
- `uint64_t`: the bytes of `x` in reverse order.
Cost:
One instruction: `bswap` on x86-64, `rev` on AArch64.
See: [spec 2.4](https://covelang.org/spec/2-modules/#24-c-headers-and-the-preprocessor); [GCC Byte-Swapping Builtins](https://gcc.gnu.org/onlinedocs/gcc/Byte-Swapping-Builtins.html).
```

`__builtin_clzll`

```text
`__builtin_clzll(x)` counts the zero bits of `x` above its highest set bit.
Parameters:
- `x`: an `unsigned long long`, not 0: for 0 the result is undefined.
Returns:
- `int`: the count, from 0 to 63.
Cost:
One or two instructions: `bsr` and `xor` on x86-64, `lzcnt` with `-mlzcnt`, part of `-march=x86-64-v3`, and `clz` on AArch64.
See: [spec 2.4](https://covelang.org/spec/2-modules/#24-c-headers-and-the-preprocessor); [GCC Bit Operation Builtins](https://gcc.gnu.org/onlinedocs/gcc/Bit-Operation-Builtins.html).
```

`__builtin_convertvector`

```text
`__builtin_convertvector(v, T)` converts each lane of the vector `v` to the lane type of the vector type `T`, as C converts one value: it turns a `float<2>` into a `double<2>` of the same values.
A cast between vector types differs: it keeps the bits.
Parameters:
- `v`: the vector to convert.
- `T`: a vector type with as many lanes as `v`.
Returns:
- `T`: the converted lanes.
Cost:
One or a few conversion instructions per vector register, which the C compiler picks for the target.
See: [spec 2.4](https://covelang.org/spec/2-modules/#24-c-headers-and-the-preprocessor); [spec 7.11](https://covelang.org/spec/7-11-vector-types/); [Clang Language Extensions](https://clang.llvm.org/docs/LanguageExtensions.html#builtin-convertvector).
```

`__builtin_cpu_supports`

```text
`__builtin_cpu_supports("avx2")` tells whether the CPU the program runs on has a feature, so that code can pick a faster path at run time.
Feature names depend on the target. On AArch64, `+` joins several, as in `"sve2+bf16"`. clang warns about a name it does not know.
Parameters:
- `features`: a string literal naming the feature.
Returns:
- `int`: positive when the CPU has every feature named, else 0.
Cost:
A load of a word that the compiler's runtime library fills once at startup, and a test of its bits.
See: [spec 2.4](https://covelang.org/spec/2-modules/#24-c-headers-and-the-preprocessor); [Clang Language Extensions](https://clang.llvm.org/docs/LanguageExtensions.html#builtin-cpu-supports).
```

`__builtin_ctz`

```text
`__builtin_ctz(x)` counts the zero bits of `x` below its lowest set bit.
Parameters:
- `x`: an `unsigned int`, not 0: for 0 the result is undefined.
Returns:
- `int`: the count, from 0 to 31.
Cost:
One or two instructions: `bsf`, or `tzcnt` with `-mbmi`, on x86-64, and `rbit` and `clz` on AArch64.
See: [spec 2.4](https://covelang.org/spec/2-modules/#24-c-headers-and-the-preprocessor); [GCC Bit Operation Builtins](https://gcc.gnu.org/onlinedocs/gcc/Bit-Operation-Builtins.html).
```

`__builtin_ctzll`

```text
`__builtin_ctzll(x)` counts the zero bits of `x` below its lowest set bit.
Parameters:
- `x`: an `unsigned long long`, not 0: for 0 the result is undefined.
Returns:
- `int`: the count, from 0 to 63.
Cost:
One or two instructions: `bsf`, or `tzcnt` with `-mbmi`, on x86-64, and `rbit` and `clz` on AArch64.
See: [spec 2.4](https://covelang.org/spec/2-modules/#24-c-headers-and-the-preprocessor); [GCC Bit Operation Builtins](https://gcc.gnu.org/onlinedocs/gcc/Bit-Operation-Builtins.html).
```

`__builtin_elementwise_abs`

```text
`__builtin_elementwise_abs(x)` is the absolute value of each lane of `x`, or of `x` itself when it is a scalar. The most negative integer stays as it is.
Parameters:
- `x`: a vector of signed integer or floating-point lanes, or such a scalar.
Returns:
- `T`, the type of `x`: the absolute values.
Cost:
For floating-point lanes, one instruction per vector register, which clears the sign bits. For integer lanes, one on AArch64 and on x86-64 from SSSE3 on, part of `-march=x86-64-v2`, else a few.
See: [spec 2.4](https://covelang.org/spec/2-modules/#24-c-headers-and-the-preprocessor); [Clang Language Extensions](https://clang.llvm.org/docs/LanguageExtensions.html#vector-builtins).
```

`__builtin_elementwise_ceil`

```text
`__builtin_elementwise_ceil(x)` rounds each lane of `x` up to an integer value, or `x` itself when it is a scalar.
Parameters:
- `x`: a vector of `float` or `double` lanes, or a `float` or `double`.
Returns:
- `T`, the type of `x`: the rounded values, still floating-point.
Cost:
One instruction per vector register on AArch64 (`frintp`) and on x86-64 from SSE4.1 on (`roundps`), part of `-march=x86-64-v2`. On baseline x86-64, a call of the C library's `ceil` per lane.
See: [spec 2.4](https://covelang.org/spec/2-modules/#24-c-headers-and-the-preprocessor); [Clang Language Extensions](https://clang.llvm.org/docs/LanguageExtensions.html#vector-builtins).
```

`__builtin_elementwise_floor`

```text
`__builtin_elementwise_floor(x)` rounds each lane of `x` down to an integer value, or `x` itself when it is a scalar.
Parameters:
- `x`: a vector of `float` or `double` lanes, or a `float` or `double`.
Returns:
- `T`, the type of `x`: the rounded values, still floating-point.
Cost:
One instruction per vector register on AArch64 (`frintm`) and on x86-64 from SSE4.1 on (`roundps`), part of `-march=x86-64-v2`. On baseline x86-64, a call of the C library's `floor` per lane.
See: [spec 2.4](https://covelang.org/spec/2-modules/#24-c-headers-and-the-preprocessor); [Clang Language Extensions](https://clang.llvm.org/docs/LanguageExtensions.html#vector-builtins).
```

`__builtin_elementwise_max`

```text
`__builtin_elementwise_max(x, y)` is the larger of each pair of lanes of `x` and `y`, or of `x` and `y` themselves when they are scalars. For floating-point lanes, a NaN loses: the other lane is the result.
Parameters:
- `x`, `y`: vectors of the same type, of integer or floating-point lanes, or two scalars of one type.
Returns:
- `T`, the type of `x`: the larger lanes.
Cost:
One instruction per vector register on AArch64. On x86-64, a few for floating-point lanes, to apply the NaN rule, and one or a few for integer lanes, by the instruction set.
See: [spec 2.4](https://covelang.org/spec/2-modules/#24-c-headers-and-the-preprocessor); [Clang Language Extensions](https://clang.llvm.org/docs/LanguageExtensions.html#vector-builtins).
```

`__builtin_elementwise_min`

```text
`__builtin_elementwise_min(x, y)` is the smaller of each pair of lanes of `x` and `y`, or of `x` and `y` themselves when they are scalars. For floating-point lanes, a NaN loses: the other lane is the result.
Parameters:
- `x`, `y`: vectors of the same type, of integer or floating-point lanes, or two scalars of one type.
Returns:
- `T`, the type of `x`: the smaller lanes.
Cost:
One instruction per vector register on AArch64. On x86-64, a few for floating-point lanes, to apply the NaN rule, and one or a few for integer lanes, by the instruction set.
See: [spec 2.4](https://covelang.org/spec/2-modules/#24-c-headers-and-the-preprocessor); [Clang Language Extensions](https://clang.llvm.org/docs/LanguageExtensions.html#vector-builtins).
```

`__builtin_elementwise_round`

```text
`__builtin_elementwise_round(x)` rounds each lane of `x` to the nearest integer value, halfway cases away from zero, as C's `round` does, whatever the rounding mode; a scalar `x` itself likewise.
Parameters:
- `x`: a vector of `float` or `double` lanes, or a `float` or `double`.
Returns:
- `T`, the type of `x`: the rounded values, still floating-point.
Cost:
One instruction per vector register on AArch64 (`frinta`). Four on x86-64 from SSE4.1 on, part of `-march=x86-64-v2`, and a call of the C library's `round` per lane on baseline x86-64.
See: [spec 2.4](https://covelang.org/spec/2-modules/#24-c-headers-and-the-preprocessor); [Clang Language Extensions](https://clang.llvm.org/docs/LanguageExtensions.html#vector-builtins).
```

`__builtin_elementwise_sqrt`

```text
`__builtin_elementwise_sqrt(x)` is the square root of each lane of `x`, or of `x` itself when it is a scalar.
Parameters:
- `x`: a vector of `float` or `double` lanes, or a `float` or `double`.
Returns:
- `T`, the type of `x`: the square roots.
Cost:
One square-root instruction per vector register: `sqrtps` or `sqrtpd` on x86-64, `fsqrt` on AArch64.
See: [spec 2.4](https://covelang.org/spec/2-modules/#24-c-headers-and-the-preprocessor); [Clang Language Extensions](https://clang.llvm.org/docs/LanguageExtensions.html#vector-builtins).
```

`__builtin_expect`

```text
`__builtin_expect(e, c)` is `e`, and tells the C compiler that `e` most likely equals `c`. The compiler lays out the likely path as the straight one: `if (__builtin_expect(n == 0, 0))` marks the branch as rare.
Parameters:
- `e`: the value, converted to `long`.
- `c`: the expected value, a constant converted to `long`.
Returns:
- `long`: `e`.
Cost:
Nothing beyond evaluating `e`; it changes only how the C compiler arranges the code.
See: [spec 2.4](https://covelang.org/spec/2-modules/#24-c-headers-and-the-preprocessor); [Clang Language Extensions](https://clang.llvm.org/docs/LanguageExtensions.html#builtin-expect).
```

`__builtin_nan`

```text
`__builtin_nan("")` is a quiet NaN of type `double`. Unlike C's `nan`, it is a constant expression.
Parameters:
- `s`: a string literal: `""` for the default NaN, else digits that set its payload bits, as for C's `nan`.
Returns:
- `double`: the NaN.
Cost:
Nothing at run time: it is a constant.
See: [spec 2.4](https://covelang.org/spec/2-modules/#24-c-headers-and-the-preprocessor); [GCC Floating-Point Format Builtins](https://gcc.gnu.org/onlinedocs/gcc/Floating-Point-Format-Builtins.html).
```

`__builtin_popcountll`

```text
`__builtin_popcountll(x)` counts the bits of `x` that are set.
Parameters:
- `x`: an `unsigned long long`.
Returns:
- `int`: the count, from 0 to 64.
Cost:
One `popcnt` instruction on x86-64 with `-mpopcnt`, part of `-march=x86-64-v2`, else about a dozen shifts, masks and adds. Four instructions on AArch64.
See: [spec 2.4](https://covelang.org/spec/2-modules/#24-c-headers-and-the-preprocessor); [GCC Bit Operation Builtins](https://gcc.gnu.org/onlinedocs/gcc/Bit-Operation-Builtins.html).
```

`__builtin_shufflevector`

```text
`__builtin_shufflevector(a, b, i...)` builds a vector from lanes of `a` and `b` that the constant indices pick: `__builtin_shufflevector(v, v, 3, 2, 1, 0)` reverses the lanes of a 4-lane `v`.
On a vector of up to 4 lanes, a swizzle such as `v.wzyx` picks lanes the same way.
Parameters:
- `a`, `b`: vectors of the same type; `b` may be `a` again.
- `i...`: integer constants, one per lane of the result. An index below the lane count of `a` picks that lane of `a`, and the next indices pick the lanes of `b`, in order. `-1` leaves the lane unspecified.
Returns:
- a vector of the lane type of `a`, with one lane per index.
Cost:
One shuffle instruction for most patterns and a few for the others, which the C compiler picks for the target.
See: [spec 2.4](https://covelang.org/spec/2-modules/#24-c-headers-and-the-preprocessor); [spec 7.11](https://covelang.org/spec/7-11-vector-types/); [Clang Language Extensions](https://clang.llvm.org/docs/LanguageExtensions.html#builtin-shufflevector).
```

`__builtin_unpredictable`

```text
`__builtin_unpredictable(e)` is `e`, and tells the C compiler that a branch on it is hard to predict. The compiler then prefers code without a branch, such as a conditional move: `if (__builtin_unpredictable(x < pivot))`.
Parameters:
- `e`: the condition, converted to `long`.
Returns:
- `long`: `e`.
Cost:
Nothing beyond evaluating `e`; it changes only the code the C compiler picks.
See: [spec 2.4](https://covelang.org/spec/2-modules/#24-c-headers-and-the-preprocessor); [Clang Language Extensions](https://clang.llvm.org/docs/LanguageExtensions.html#builtin-unpredictable).
```

`__builtin_unreachable`

```text
`__builtin_unreachable()` tells the C compiler that control never gets here, as after a `switch` whose cases cover every value. The compiler may drop the code that leads here.
If control does get here, the behaviour is undefined. C23's `unreachable()` of `<stddef.h>` says the same.
Cost:
Nothing at run time.
See: [spec 2.4](https://covelang.org/spec/2-modules/#24-c-headers-and-the-preprocessor); [Clang Language Extensions](https://clang.llvm.org/docs/LanguageExtensions.html#builtin-unreachable).
```

The shared entry, `{WordKind::Builtin, "", …}`:

```text
A clang builtin: only the C compiler knows it. Cove sees no declaration of it, so Cove cannot tell the type of a call, and only the C compiler checks the arguments.
See: [spec 2.4](https://covelang.org/spec/2-modules/#24-c-headers-and-the-preprocessor); [Clang Language Extensions](https://clang.llvm.org/docs/LanguageExtensions.html).
```

So hover on `__builtin_bswap64` reads: its description, `Parameters:`, `Returns:`, `Cost:`, then "A clang builtin: only the C compiler knows it. …", then its own `See:`.

---

## Notes

[^budget]: Code lines planned: `c_probe.cpp` about 4 (the question's two extra lines, the answer's), `c_headers.h` 1, `check_expr.cpp` and `names.cpp` 1 each, `words.h` 2 (the enum value, `word_key`), `index.cpp` about 24 (`builtin_names` 16, the branch in `words` 6, `word_docs` 2 net). `program.h` only changes a line. About 33 in all, and about 50 with their doc comments and blank lines.

[^probe-text]: Three other ways to tell a builtin were weighed. A second question per known name doubles libclang's parses for every builtin std uses. A `typedef int __cove_type__;` marker for the keyword branch would need the identifier branch to answer by a different signal, two rules for one answer. Telling builtins by their spelling, `__builtin_` first, guesses: `__atomic_signal_fence` and `__sync_fetch_and_add` are builtins too, and a header could declare a `__builtin_`-named function. The `#error` repeats libclang's text so that both branches give one problem and `probe_c_names` keeps one comparison per answer. `read_answer` counts an `#error` in the question as the question's error, as it counts every error of `QUESTION_FILE` (src/sema/c_headers.cpp:3854).

[^library-builtins]: Checked with this checkout's debug build on 2026-12-20: a file whose only statement is `printf("x");`, with no imports, passes `cove check`, and `cove build` then fails in the C compiler with `call to undeclared library function 'printf' with type 'int (const char *, ...)'`. Spec 2.4 already names "`printf` in a module whose C file has no `stdio.h`" as a name libclang does not know. With clang 20, `__has_builtin` is 1 for `memcpy`, `abs` and `printf`, and `__typeof__(memcpy)` with no declaration gives the undeclared-library-function error even under `-w`. Without the fix, the hover on `memcpy` in such a file would call it a clang builtin that only the C compiler knows, while the C compiler rejects the call.

[^reason-text]: The reason `Checker::c_name_type` gives, "only the C compiler knows '__builtin_bswap32', which Cove passes to it as written", stays true of a builtin. Naming the builtin in it would change three `tests/diagnostics` expectations and the documents that quote the text, for no gain in accuracy; hover carries the builtin's name and text.

[^word-path]: A `use` record with a new kind and no target was the alternative. It would need `hoverAt` and the other providers to learn the kind, and `editors/vscode/index.js` is where the sibling plan vector-typedef-hover adds its hover section. `hoverAt` already falls back to `wordAt` where no record is, showing a `cove` code block with the key and the `worddoc` text (editors/vscode/index.js:362-363, 409-411). Nothing else in the extension reads `word` lines, so builtin `word` lines change no other feature.

[^note-place]: `docs/conventions.md` puts notes after the sections and `See:` last, so the note goes between `Cost:` and `See:`. Inserting it at write time keeps the note's text in one place, the shared entry, instead of 21 copies that could drift apart. The unlisted builtins take the shared entry whole, note and `See:`.

[^which-builtins]: The brief's list came from `grep -rhoE --include=*.cove "__builtin_[a-z_0-9]+" lib`, which misses `__atomic_signal_fence`, a builtin by `__has_builtin`, and counts `__builtin_nan`, which `lib/` names only in a comment (lib/std/fmt.cove:2174). `__builtin_nan` keeps its entry as the user listed it.

[^coverage]: The `everything` program imports every std module but the target files, which each module loads for the host's architecture, so the check covers every builtin that a std file the host build reads calls. Builtins in `lib/std/map/group.aarch64.cove` and `lib/std/math/simd.aarch64.cove` are checked where the suite runs on Arm, as CI does. `__builtin_trap` stands for every builtin the table lacks; if a later change gives it an entry, the check fails at its own uses instead of passing, since std does not call it. A grep of `lib/` for builtin names was rejected: it counts comments and misses builtins without the `__builtin_` prefix.

[^facts]: The costs come from compiling a probe file with `clang-20 -O2 -S`: on baseline x86-64, `__builtin_elementwise_round` and `_floor` of a `float` vector call `roundf` and `floorf` once per lane, and `__builtin_popcountll` is 14 instructions; at `-march=x86-64-v2` they are `andps`, `orps`, `addps` and `roundps`, one `roundps`, and one `popcnt`; on AArch64 they are `frinta`, `frintm` and four instructions (`fmov`, `cnt`, `addv`, `fmov`). The parameter and result types follow clang's Language Extensions page and GCC's builtin pages, which the `See:` links name; `__builtin_expect`'s and `__builtin_unpredictable`'s `long` come from clang's documented syntax, and the most negative integer's absolute value from the table of `__builtin_elementwise_abs`.

---

## Implementation Notes

### Size: the Verification measure counts changed lines, the estimate did not

The code is the plan's Internal Structure as written. Verification's measure, `git diff main -- src/ ':!src/lex/words.h' | grep '^+[^+]'`, counts every changed line as added, so it gives 49 code lines, plus 2 in `words.h` (the enum value and `word_key`'s changed line), 51 against the budget of 40, and 73 lines in all against 65. The estimate of footnote [^budget] counted net lines ("`word_docs` 2 net"): the same diff removes 17 code lines and 30 lines in all, so it adds 34 code lines and 43 lines in all, net. The largest gross parts are `index.cpp`, 34 (7 removed), and `c_probe.cpp`, 8 (4 removed), where the plan's rewritten `name_question` and answer replace their old lines. `editors/` gains no line. No special case was added to reach the size, and none was trimmed.

### `report_untold` reads the answer once

Step 5 makes `known` true for `Known` and `Builtin`. The answer is read into a local, `answer`, `Unknown` when none was asked, and `known` compares it with both, so the map is not searched twice per comparison: 3 lines where the plan counted 1.

### Spec 2.8's row stands last in the table

Documentation Impact puts the `[[doc(__builtin_expect)]];` row "after the `[[doc(memcpy)]];` rows". Those rows are the first two and the last two of the table, so the new row is its last one.

### One code commit for the builtin answer and the library-function fix

The `memcpy` fix and the `Builtin` answer come from the one reshaped question, so neither works without the other: the old question skipped every name `__has_builtin` is true for. They are one code commit.

### A test that relied on the gap: `test_empty_modules.sh`

As Potential Challenges foresaw, one test called a library function without its header: `tests/project/test_empty_modules.sh` overwrites `source/empty.cove` with a constructor that calls `printf` and no `import c "stdio.h";`, and only emits it, so the C compiler never saw the undeclared call. It now fails with `'printf' is not declared (spec 2.4)`, as spec 2.4 says. The test's file gets the header's `import c` line; the question is not loosened. The invariant: a module that calls a C library function imports the header that declares it, as every other program of the suite already does.

### `builtin_names` tests the finding's path, as `make lint` requires

Internal Structure's `builtin_names` sets `name` to null for a finding that is not `Unknown` and guards the lookup with it, but uses `name` again after testing only the lookup's result. The Clang Static Analyzer, which `make lint` runs as an error gate, cannot see that a found entry implies a name, and reports `Forming reference to null pointer`. The loop now keeps the finding's `NamePath` (null for any other finding, as `MacroReplacesName` has no path) and tests it again in the `if`, at the same line count. The invariant: only a `NameProblem::Unknown` finding is looked up, and its path is non-null; nothing else reads the loop's locals.

### Two entries added at the rebase onto main (2026-12-21)

Main gained `std::math`'s whole-array functions, whose `arrays/portable.cove` calls `__builtin_sqrtf` and `__builtin_sqrt`; the coverage check of `test_vscode.sh` named them, as it should. `WORDS` now has entries for both, 24 in all, in the addendum's layout; their `Cost:` says what clang 20 emits under C's default `errno` handling, the instruction and a comparison that calls the C library for a negative argument.
