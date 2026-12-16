# Hand-written scanning of constants in the lexer — Implementation Plan

## Overview

The lexer checks number and character constants with four `std::regex` patterns: `INTEGER_CONSTANT`, `FLOATING_CONSTANT`, `ONE_CHARACTER` and `BEYOND_ASCII` ([src/lex/lexer.cpp:522](../src/lex/lexer.cpp#L522) to [:554](../src/lex/lexer.cpp#L554)). `literal_error` ([src/lex/lexer.cpp:557](../src/lex/lexer.cpp#L557)) and `several_characters` ([:545](../src/lex/lexer.cpp#L545)) use them. This plan replaces the four patterns with small hand-written functions in the same file. Afterwards no `<regex>` remains under `src/`. The compiler will be ported to Cove, and std gets no regex module for the port (user decision, 2026-12-15), so the port should meet plain code here.[^port]

The swap does not change behaviour: the same tokens are accepted and rejected, with the same messages at the same positions. A new diagnostics test pins the accepted and rejected forms that `tests/diagnostics/unsupported_lexical` does not cover. It is written and passes **before** the swap, then passes unchanged after it. A throwaway comparison program checks the new functions against the old patterns on about 20 million inputs.

Once the swap has passed both checks, a small last step fixes three faults the old patterns had (user decision, 2026-12-15): a hexadecimal floating constant without a digit, as `0xp1`, gets the floating-constant error; a `\u` or `\U` with too few hexadecimal digits in a character constant, as `u8'\u'`, gets an error of its own; and a backslash-newline inside a character constant no longer brings a second, wrong "holds several characters" error. The new test grows rows that pin each fix, and spec 7.1 and `.agents/ssot/supported-c.md` follow.

**Budget: at most 120 lines of C++ code added in `src/`** (lines that are not blank and not comments): about 100 for the swap and 20 for the fixes. That is about 195 lines with doc comments and blank lines, while about 25 lines go. Only `src/lex/lexer.cpp` changes in `src/`.

---

## Architecture Decisions

### One function per pattern, in the same place

Each pattern becomes a function of the same name in lower case, at the pattern's place in the second anonymous namespace of `lexer.cpp`: `integer_constant`, `floating_constant`, `one_character` and `beyond_ascii`. `literal_error` and `several_characters` keep their shape and call them. The checks stay a separate pass over the tokens (`report_unsupported_tokens`, called by `lex_module` at [src/parse/parser.cpp:107](../src/parse/parser.cpp#L107)); `lex_number` and `lex_quoted` stay as they are.[^separate-pass]

The precedent is `next_character` ([src/sema/check_constant.cpp:218](../src/sema/check_constant.cpp#L218)), which already reads escape sequences by hand, with named constants for the digit counts such as `OCTAL_ESCAPE_DIGITS` ([:207](../src/sema/check_constant.cpp#L207)). The new code follows its style but does not call it, because it accepts and rejects other bodies.[^no-reuse]

### Digits through one helper

Integer and floating constants read their digits through one helper, `digits_end(text, at, digit)`. It takes the digit predicate of the base: `is_digit` (already at [src/lex/lexer.cpp:89](../src/lex/lexer.cpp#L89)) and three new ones beside it, `is_octal_digit`, `is_binary_digit` and `is_hex_digit`. A `'` counts only between two digits, as in C23 6.4.4.1. Reading greedily gives the same answer as the patterns' backtracking, because no suffix and no exponent letter can continue a digit run.[^greedy]

`Lexer::next` ([src/lex/lexer.cpp:139](../src/lex/lexer.cpp#L139)) calls `std::isxdigit(peek())` directly. It switches to `is_hex_digit(peek())`, so the file has one hexadecimal test. That call passes a byte above 127 as a negative `int` today; `is_hex_digit` casts it to `unsigned char` first, and the result for every byte stays the same.[^isxdigit]

### The swap first, exactly; the fixes after it

Steps 1 to 7 give every input the answer the patterns gave, including three faulty ones. Step 8 then fixes those three, in a separate commit, so the comparison program proves the swap alone changed nothing.[^swap-first]

| Input | Before step 8 | After step 8 |
|---|---|---|
| `0xp1`, `0x.p1` | accepted; `cove check` says nothing, and `cove build` fails with clang's error on the generated C line | the floating-constant error |
| `u8'\u'` | "needs several UTF-8 code units" | the new universal-name error |
| `'\` then a newline, then `'` | the backslash-newline error, then "holds several characters" | the backslash-newline error only |

The swap keeps the patterns' `.`, which matches any byte but a newline or carriage return. The new code checks for the newline only; a carriage return cannot reach the lexer.[^carriage-return]

### A hexadecimal floating constant needs a digit

C23 6.4.4.2 requires at least one hexadecimal digit before or after the `.`. `floating_constant` requires `significand` for both bases, so `0xp1` and `0x.p1` get the existing floating-constant message, whose "hexadecimal ones with a 'p' exponent" already names the missing digits.

### A universal character name of too few digits is Cove's error

In a character constant, a `\u` takes exactly 4 hexadecimal digits and a `\U` 8 (C23 6.4.3). A new function, `short_universal_name`, finds one with fewer, and `literal_error` reports it before the `u8` and several-characters checks, with a message of its own:

`'<text>' has a universal character name of too few digits: write 4 hexadecimal digits after '\u' and 8 after '\U' (spec 7.1)`

Cove reports this itself rather than dropping its wrong message and leaving the fault to clang. Clang's error comes only from `cove build`, never from `cove check` or the editor, and it shows the generated C line rather than the Cove one.[^own-error] The rule holds for every character constant, not only `u8` ones, so `'\u'` (accepted today) and `'\u12'` ("holds several characters" today) get the same error. Other escapes stay as they are: `'\q'`, `'\8'` and `'\x'` are still left to clang.

### A character constant is judged with its lines joined

`literal_error` first removes every backslash-newline from the token's text, as C does before anything else (C23 5.1.1.2), and judges and quotes the joined text. `lex_quoted` has already reported the backslash-newline. So `'\`, a newline, `'` gets no second error, while `'a\`, a newline, `b'` still gets "holds several characters" for `'ab'`, which is what the developer meets after joining the lines.[^joined] A joined text holds no newline, so `one_character` drops its newline test.

---

## Internal Structure

The functions below were checked against the four patterns (see `## Verification`). Doc comments and the project's blank-line rules are left out here; add them as `~/.claude/CODE_CONVENTIONS.md` and the file's neighbours write them (`/** … */`, `@param name - …`, `@returns …`).

**Digit runs.** Returns `at` when no digit stands there:

```cpp
size_t digits_end(std::string_view text, size_t at, bool (*digit)(char)) {
    auto digit_at = [&](size_t i) { return i < text.size() && digit(text[i]); };

    while (digit_at(at)) {
        at += text.substr(at + 1, 1) == "'" && digit_at(at + 2) ? 2 : 1;  // a `'` only between two digits
    }

    return at;
}
```

**Integer suffixes.** `u` in either case, a size (`ll`, `l` or `wb`, all of one case), or both in either order:

```cpp
bool integer_suffix(std::string_view suffix) {
    constexpr auto SIZES = std::to_array<std::string_view>({"ll", "LL", "wb", "WB", "l", "L"});  // `ll` before `l`
    auto is_unsigned = [](std::string_view s) { return s == "u" || s == "U"; };
    bool unsigned_first = is_unsigned(suffix.substr(0, 1));
    std::string_view rest = suffix.substr(unsigned_first ? 1 : 0);

    for (std::string_view size : SIZES) {
        if (rest.starts_with(size)) {
            std::string_view after = rest.substr(size.size());

            return after.empty() || (!unsigned_first && is_unsigned(after));
        }
    }

    return rest.empty();
}
```

**Integer constants.** The prefix picks the base. A leading `0` without `x` or `b` makes the constant octal, the `0` being its first digit:

```cpp
bool integer_constant(std::string_view text) {
    bool binary = text.size() > 1 && text[0] == '0' && (text[1] == 'b' || text[1] == 'B');
    size_t start = hexadecimal(text) || binary ? 2 : 0;
    bool (*digit)(char) = hexadecimal(text) ? is_hex_digit
                          : binary          ? is_binary_digit
                          : text[0] == '0'  ? is_octal_digit
                                            : is_digit;
    size_t end = digits_end(text, start, digit);

    return end > start && integer_suffix(text.substr(end));
}
```

**Floating constants.** Digits, an optional `.` and more digits, an exponent (`e` for decimal, `p` for hexadecimal, with an optional sign and decimal digits), then at most one of `f`, `F`, `l`, `L`. A decimal constant needs a digit and either a `.` or an exponent. A hexadecimal one needs the exponent and, as the pattern did, no digit (step 8 adds the digit):

```cpp
bool floating_constant(std::string_view text) {
    bool hex = hexadecimal(text);
    bool (*digit)(char) = hex ? is_hex_digit : is_digit;
    size_t start = hex ? 2 : 0;
    size_t whole = digits_end(text, start, digit);
    bool point = text.substr(whole, 1) == ".";
    size_t fraction = whole + (point ? 1 : 0);
    size_t end = digits_end(text, fraction, digit);
    bool significand = whole > start || end > fraction;
    bool exponent = text.substr(end, 1).find_first_of(hex ? "pP" : "eE") == 0;

    if (exponent) {
        size_t sign = text.substr(end + 1, 1).find_first_of("+-") == 0 ? end + 2 : end + 1;
        end = digits_end(text, sign, is_digit);

        if (end == sign) {
            return false;
        }
    }

    std::string_view suffix = text.substr(end);
    bool form = hex ? exponent : significand && (point || exponent);

    return form && (suffix.empty() || (suffix.size() == 1 && suffix.find_first_of("fFlL") == 0));
}
```

`literal_error` calls `floating ? floating_constant(text) : integer_constant(text)` where it called `std::regex_match` ([src/lex/lexer.cpp:563](../src/lex/lexer.cpp#L563)). `is_floating_constant` still picks which one.

**One character.** `body` is the text between the quotes, never empty. It is one character other than `\`, or `\` and one of: octal digits (at most `OCTAL_ESCAPE_DIGITS`, 3), `x` and hexadecimal digits, `u` and `SHORT_NAME_DIGITS` (4) hexadecimal digits, `U` and `LONG_NAME_DIGITS` (8), or one byte that is not a newline:

```cpp
bool one_character(std::string_view body) {
    if (body[0] != '\\') {
        return body.size() == 1;
    }

    std::string_view escape = body.substr(1);  // after the backslash

    if (escape.size() <= 1) {
        return escape.size() == 1 && escape[0] != '\n';
    }

    std::string_view digits = escape.substr(1);

    if (escape[0] == 'x') {
        return std::ranges::all_of(digits, is_hex_digit);
    }

    if (escape[0] == 'u' || escape[0] == 'U') {
        size_t count = escape[0] == 'u' ? SHORT_NAME_DIGITS : LONG_NAME_DIGITS;

        return digits.size() == count && std::ranges::all_of(digits, is_hex_digit);
    }

    return escape.size() <= OCTAL_ESCAPE_DIGITS && std::ranges::all_of(escape, is_octal_digit);
}
```

The three constants go above `one_character` with comments that say what each counts and cite C23 6.4.3 and 6.4.4.5, as at [src/sema/check_constant.cpp:207](../src/sema/check_constant.cpp#L207).

`several_characters` keeps its first lines, which drop UTF-8 continuation bytes. It ends with:

```cpp
    size_t open = text.find('\'');
    std::string_view body = std::string_view(text).substr(open + 1, text.size() - open - 2);

    return !body.empty() && !one_character(body);
```

**Beyond ASCII.** True for a `\u` not followed by `00` and an octal digit, or a `\U` not followed by `000000` and an octal digit, at any backslash of the text. Those two prefixes spell the universal character names below U+0080, so no number appears in the code:

```cpp
bool beyond_ascii(std::string_view text) {
    for (size_t at = text.find('\\'); at != std::string_view::npos; at = text.find('\\', at + 1)) {
        std::string_view rest = text.substr(at + 1);

        for (std::string_view ascii : {"u00", "U000000"}) {  // below U+0080: these and an octal digit
            bool below = rest.starts_with(ascii) && rest.size() > ascii.size() && is_octal_digit(rest[ascii.size()]);

            if (rest.starts_with(ascii[0]) && !below) {
                return true;
            }
        }
    }

    return false;
}
```

`literal_error` calls `beyond_ascii(text)` where it called `std::regex_search(text, BEYOND_ASCII)` ([src/lex/lexer.cpp:577](../src/lex/lexer.cpp#L577)).

### The fixes (step 8)

**Floating constants.** One line of `floating_constant` changes. Its doc comment says that a hexadecimal constant needs a digit too:

```cpp
    bool form = significand && (hex ? exponent : point || exponent);  // was: hex ? exponent : significand && (…)
```

**One character.** With joined text no newline reaches `one_character`, so its short-escape line becomes:

```cpp
        return escape.size() == 1;
```

**Universal character names of too few digits.** `text` is the whole token; its prefix holds no backslash. The search goes on two bytes past each backslash, so the escaped byte of `\\` is skipped and `'\\u'` stays a constant of two characters. `digits` reaches the closing `'` when the name is short, which is not a hexadecimal digit:

```cpp
bool short_universal_name(std::string_view text) {
    for (size_t at = text.find('\\'); at != std::string_view::npos; at = text.find('\\', at + 2)) {
        char letter = text[at + 1];  // a token never ends in a backslash: the closing `'` follows
        size_t count = letter == 'u' ? SHORT_NAME_DIGITS : letter == 'U' ? LONG_NAME_DIGITS : 0;
        std::string_view digits = text.substr(at + 2, count);

        if (digits.size() < count || !std::ranges::all_of(digits, is_hex_digit)) {
            return true;
        }
    }

    return false;
}
```

It goes after `beyond_ascii`, with a doc comment citing C23 6.4.3.

**`literal_error`.** The joining comes right after `std::string text(token.text);`, before the number checks, and the new check comes before the `u8` one:

```cpp
    // C joins a backslash-newline's lines before anything else (C23 5.1.1.2); `lex_quoted` has reported it.
    for (size_t at = text.find("\\\n"); at != std::string::npos; at = text.find("\\\n", at)) {
        text.erase(at, 2);
    }

    // … the number checks, unchanged …

    if (token.kind == TokenKind::CharLiteral && short_universal_name(text)) {
        return "'" + text + "' has a universal character name of too few digits: write 4 hexadecimal digits after "
                            "'\\u' and 8 after '\\U' (spec 7.1)";
    }
```

---

## Ordered Implementation Steps

1. **Build the unchanged compiler.** In the worktree, run `make` (debug_checked). Steps 2 and 3 need a build of the old patterns.

2. **Add the test `tests/diagnostics/constant_forms/`.** Write `main.cove` as the first file in `## Expected Behaviour`, 62 lines; the lines of `### After the fixes` come in step 10. Generate `expected.txt` with the build of step 1, from inside the test's directory:

    ```sh
    ../../../build/debug_checked/cove emit main.cove -d "$(mktemp -d)" 2>&1 >/dev/null |
        grep -E '^[^ ]+:[0-9]+:[0-9]+: (error|warning|note): ' > expected.txt
    ```

    Check it against the table in `## Expected Behaviour`: exactly 27 lines, one per rejected row, each at the line and column given and with that row's message, and no line for an accepted row. Stop and report if it differs: the table, not the output, is the contract.

3. **Write the comparison program in the scratchpad** (not committed), as `## Verification` describes. Copy the four patterns, `hexadecimal`, `is_floating_constant` and the old `several_characters` into it now, while they still exist.

4. **Replace the patterns in [src/lex/lexer.cpp](../src/lex/lexer.cpp).**

    - Beside `is_digit` (line 89), add `is_octal_digit`, `is_binary_digit` and `is_hex_digit`, each with a one-line doc comment. `is_hex_digit` returns `std::isxdigit(static_cast<unsigned char>(c)) != 0`.
    - In `Lexer::next` (line 139), replace `std::isxdigit(peek()) != 0` with `is_hex_digit(peek())`.
    - Replace `INTEGER_CONSTANT` and `FLOATING_CONSTANT` (lines 522–536) with `digits_end`, `integer_suffix`, `integer_constant` and `floating_constant`, from `## Internal Structure`. Keep the old patterns' doc comments as the start of the new functions' doc comments, adapted.
    - Replace `ONE_CHARACTER` (lines 538–539) with the constants `OCTAL_ESCAPE_DIGITS`, `SHORT_NAME_DIGITS`, `LONG_NAME_DIGITS` and the function `one_character`. Change the last line of `several_characters` as shown.
    - Replace `BEYOND_ASCII` (lines 553–554) with `beyond_ascii`.
    - In `literal_error`, call `integer_constant`, `floating_constant` and `beyond_ascii` in place of `std::regex_match` and `std::regex_search`.
    - Remove `#include <regex>` (line 10).

    Check: `grep -rn 'regex' src/` prints nothing. `make` builds without warnings.

5. **Run the comparison program** against the new functions, copied from the edited `lexer.cpp`. Expect 0 differences.

6. **Update [ARCHITECTURE.md](../ARCHITECTURE.md) line 6**, the lexer's part of the parser paragraph. It names `INTEGER_CONSTANT`, `FLOATING_CONSTANT`, `ONE_CHARACTER` and `BEYOND_ASCII`. Write `integer_constant` and `floating_constant` (`by is_floating_constant` stays), and `one_character` and `beyond_ascii`, with the rest of the sentence unchanged. Check: `grep -c 'INTEGER_CONSTANT\|FLOATING_CONSTANT\|ONE_CHARACTER\|BEYOND_ASCII' ARCHITECTURE.md` prints 0.

7. **Check the swap** with the swap checks of `## Verification`: `grep`, `make`, `make lint`, and the tests `diagnostics/unsupported_lexical` and `diagnostics/constant_forms` passing unchanged. The swap is its own code commit, made before step 8.

8. **Fix the three faults in [src/lex/lexer.cpp](../src/lex/lexer.cpp)**, as `### The fixes (step 8)` shows:

    - In `floating_constant`, require `significand` for both bases, and update its doc comment.
    - In `one_character`, drop `&& escape[0] != '\n'`.
    - After `beyond_ascii`, add `short_universal_name` with its doc comment.
    - In `literal_error`, join the lines of every backslash-newline in `text` first, and add the universal-name check before the `u8` check.

    Check: `make` builds without warnings. `grep -c "escape\[0\] != '\\\\n'" src/lex/lexer.cpp` prints 0.

9. **Run the comparison program again** on the functions copied from the edited `lexer.cpp`. It must now report differences of two kinds only, and some of each: number tokens that start with `0x` or `0X` and have no hexadecimal digit before the `p`, where the new `floating_constant` says false; and the character body of a backslash and a newline alone, where the new `several_characters` says false. Any other difference is a fault of step 8.

10. **Extend `tests/diagnostics/constant_forms`.** Append the lines of `### After the fixes` in `## Expected Behaviour` to `main.cove`, as lines 63 to 74; lines 1 to 62 stay. Generate `expected.txt` again with the command of step 2 and the build of step 8. Check it against the table there: exactly 37 lines, the three backslash-newline errors first, then the others in line order. Line 55's message changes; every other line of the old file stays. Stop and report if it differs.

11. **Update the documents.**

    - [docs/spec/7-1-supported-c.md](../docs/spec/7-1-supported-c.md): in the table of forms and what to write instead, add `0xp1` to the examples of line 94, after `0x1.0`. After the row of `'ab'` (line 93), add the row `` | a universal character name of too few digits, as `'\u12'` | 4 hexadecimal digits after `\u`, 8 after `\U` | ``.
    - [.agents/ssot/supported-c.md](../.agents/ssot/supported-c.md): delete the known gap of line 42 (`0xp3`). Under `## Decisions`, add a bullet: the user decided (2026-12-15) that a hexadecimal floating constant without a digit, a `\u` or `\U` of too few digits in a character constant, and a second error after a backslash-newline in a character constant are fixed after the regex swap. Under `## Plan choices`, add a bullet naming this plan (`plans/implemented/lexer-constant-scanning.md`, 2026-12-15): a universal character name of too few digits in any character constant is Cove's own error, checked before the `u8` and several-characters checks, while other invalid escapes stay the C compiler's; a literal is judged, and quoted, with its backslash-newlines joined.
    - [ARCHITECTURE.md](../ARCHITECTURE.md) line 6: the clause step 6 wrote for character constants becomes `a character constant, judged with its backslash-newlines joined, with a universal character name of too few digits (short_universal_name) or of several characters (several_characters, one_character, a u8 one counted by its bytes, which also must not hold a universal character name beyond ASCII, beyond_ascii)`, each name in backticks.

    Check: `grep -c '0xp3' .agents/ssot/supported-c.md` prints 0; `grep -c 'short_universal_name' ARCHITECTURE.md` prints 1.

12. **Run the checks** in `## Verification`.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `src/lex/lexer.cpp` |
| Modify | `ARCHITECTURE.md` |
| Modify | `docs/spec/7-1-supported-c.md` |
| Modify | `.agents/ssot/supported-c.md` |
| Create | `tests/diagnostics/constant_forms/main.cove` |
| Create | `tests/diagnostics/constant_forms/expected.txt` |

---

## Expected Behaviour

The test file, `tests/diagnostics/constant_forms/main.cove` (no license header: it is a test program). Its line numbers are the table's. The build stops after lexing, so only the constants' errors are reported:

```cove
// Integer, floating and character constants a Cove file takes, and those it rejects (spec 7.1): only the rejected
// ones are errors, each at its token, and the build stops after lexing.
long long i1 = 0;
long long i2 = 0'7;
long long i3 = 0x1'F;
long long i4 = 0B1'0;
long long i5 = 0wb;
long long i6 = 1lu;
long long i7 = 1uLL;
long long i8 = 1LLU;
long long i9 = 1WBu;
long long i10 = 0xFFul;
long long i11 = 0x;
long long i12 = 0b2;
long long i13 = 08'1;
long long i14 = 1'a;
long long i15 = 1lL;
long long i16 = 1uu;
long long i17 = 1ulu;
long long i18 = 1Wb;
long long i19 = 1lll;
double f1 = .5;
double f2 = 1.;
double f3 = 1.e5;
double f4 = 1e5;
double f5 = 1E-5L;
double f6 = 1'0.0'1e1'0;
double f7 = 08.5;
double f8 = 0x.8p1;
double f9 = 0x1.p1;
double f10 = 0X1P+3f;
double f11 = 0x1'0.8p-1'0;
double f12 = 1e;
double f13 = 1e+;
double f14 = 1.e;
double f15 = 0x1.8;
double f16 = 0x1p;
double f17 = 1.0ff;
double f18 = 1.5'e3;
double f19 = 1e+5u;
double f20 = 0b1.0;
int c1 = '\'';
int c2 = '\\';
int c3 = '\0';
int c4 = '\12';
int c5 = '\x4142';
int c6 = '\a';
int c7 = L'é';
int c8 = U'😀';
int c9 = u8'\'';
int c10 = u8'\x41';
int c11 = u8'\u007F';
int c12 = u8'\U00000041';
int c13 = '\1234';
int c14 = '\u12';
int c15 = '\x41g';
int c16 = U'ab';
int c17 = u'éx';
int c18 = 'é';
int c19 = u8'\u0080';
int c20 = u8'\U00000080';
int c21 = u8'ab';
```

The messages, by kind:

- **integer**: `'<text>' is not an integer constant Cove reads: the digits of its base, then a suffix 'u', 'l', 'll', 'wb' or 'uwb' in either case (spec 7.1)`
- **floating**: `'<text>' is not a floating constant Cove reads: decimal digits with an optional 'e' exponent, or hexadecimal ones with a 'p' exponent, then 'f' or 'l' in either case; for '_Float16', '__float128' or a complex value write a cast, as '(_Float16)1.0' (spec 7.1)`
- **several**: `'<text>' holds several characters, whose value C leaves to the implementation: write one character, a string, or 'U'é'' for a character beyond ASCII (spec 7.1)`
- **u8**: `'<text>' needs several UTF-8 code units, and a 'u8' character constant holds one: write 'U'é'', or a string for its UTF-8 (spec 7.1)`
- **universal** (new in step 8): `'<text>' has a universal character name of too few digits: write 4 hexadecimal digits after '\u' and 8 after '\U' (spec 7.1)`
- **backslash-newline** (the lexer's own, at the backslash): `a backslash-newline is only for a preprocessor line: join the lines (spec 7.1)`

The tables below give the results of steps 2 to 7. Step 8 changes only line 55, as `### After the fixes` shows.

Integer constants:

| Line | Input | Result | Why |
|---|---|---|---|
| 3–6 | `0`, `0'7`, `0x1'F`, `0B1'0` | accepted | `0` alone is octal; `'` between two digits of the base |
| 7–12 | `0wb`, `1lu`, `1uLL`, `1LLU`, `1WBu`, `0xFFul` | accepted | a size, `u` before or after it |
| 13:17 | `0x` | integer | no hexadecimal digit |
| 14:17 | `0b2` | integer | `2` is no binary digit |
| 15:17 | `08'1` | integer | `8` is no octal digit |
| 16:17 | `1'a` | integer | `'` not before a digit |
| 17:17 | `1lL` | integer | a size of mixed case |
| 18:17, 19:17 | `1uu`, `1ulu` | integer | two `u`s |
| 20:17 | `1Wb` | integer | `wb` of mixed case |
| 21:17 | `1lll` | integer | no such size |

Floating constants:

| Line | Input | Result | Why |
|---|---|---|---|
| 22–28 | `.5`, `1.`, `1.e5`, `1e5`, `1E-5L`, `1'0.0'1e1'0`, `08.5` | accepted | a digit, then `.` or an exponent; a decimal float may start with `0` and hold `8` |
| 29–32 | `0x.8p1`, `0x1.p1`, `0X1P+3f`, `0x1'0.8p-1'0` | accepted | hexadecimal digits with a `p` exponent of decimal digits |
| 33:14, 34:14, 35:14 | `1e`, `1e+`, `1.e` | floating | an exponent without digits |
| 36:14 | `0x1.8` | floating | hexadecimal without `p` |
| 37:14 | `0x1p` | floating | `p` without digits |
| 38:14 | `1.0ff` | floating | two suffix letters |
| 39:14 | `1.5'e3` | floating | `'` not between two digits |
| 40:14 | `1e+5u` | floating | `u` is no floating suffix |
| 41:14 | `0b1.0` | floating | `b` stops the decimal digits |

Character constants:

| Line | Input | Result | Why |
|---|---|---|---|
| 42–47 | `'\''`, `'\\'`, `'\0'`, `'\12'`, `'\x4142'`, `'\a'` | accepted | one escape: a byte after `\`, up to 3 octal digits, any number of hexadecimal ones |
| 48, 49 | `L'é'`, `U'😀'` | accepted | a prefixed constant counts a UTF-8 sequence once |
| 50–53 | `u8'\''`, `u8'\x41'`, `u8'\u007F'`, `u8'\U00000041'` | accepted | one escape, at most U+007F |
| 54:11 | `'\1234'` | several | an octal escape ends after 3 digits |
| 55:11 | `'\u12'` | several | `\u` needs 4 digits |
| 56:11 | `'\x41g'` | several | `g` follows the escape |
| 57:11, 58:11 | `U'ab'`, `u'éx'` | several | two characters |
| 59:11 | `'é'` | several | a plain constant counts bytes |
| 60:11, 61:11 | `u8'\u0080'`, `u8'\U00000080'` | u8 | beyond U+007F |
| 62:11 | `u8'ab'` | u8 | two characters |

All of these are checked by `make test` through the new test.

### After the fixes

Step 10 appends these lines to `main.cove`. The "Before" column is what the build of step 7 reports, checked with the current compiler (2026-12-15); the "After" column is the contract for step 10's `expected.txt`:

```cove
double f21 = 0xp1;
double f22 = 0x.p1;
int c22 = u8'\u';
int c23 = '\u';
int c24 = u8'\U12';
int c25 = '\\u';
int c26 = '\
';
int c27 = 'a\
';
int c28 = 'a\
b';
```

| Line | Input | Before | After | Why |
|---|---|---|---|---|
| 55:11 | `'\u12'` (already in the file) | several | universal | `\u` needs 4 digits |
| 63:14, 64:14 | `0xp1`, `0x.p1` | accepted | floating | no hexadecimal digit |
| 65:11 | `u8'\u'` | u8 | universal | `\u` without digits |
| 66:11 | `'\u'` | accepted (clang's error at `cove build`) | universal | the same rule for every constant |
| 67:11 | `u8'\U12'` | u8 | universal | `\U` needs 8 digits |
| 68:11 | `'\\u'` | several | several | `\\` is one escape, then `u`: no universal character name |
| 69:12, then 69:11 | `'\`, newline, `'` | backslash-newline, then several | backslash-newline only | joined, `''` holds no character to count |
| 71:13, then 71:11 | `'a\`, newline, `'` | backslash-newline, then several | backslash-newline only | joined, `'a'` is one character |
| 73:13, then 73:11 | `'a\`, newline, `b'` | backslash-newline, then several | backslash-newline, then several of `'ab'` | joined, `'ab'` holds two |

After step 10, `expected.txt` has 37 lines. It starts with the backslash-newline errors at 69:12, 71:13 and 73:13, which the lexer reports before the token checks. The other 34 follow in line order: the 27 of steps 2 to 7, with line 55's message now the universal one; 63:14 and 64:14; 65:11, 66:11, 67:11 and 68:11; and 73:11, which quotes the joined text, `''ab'' holds several characters, …`. The "Before" messages of lines 69 to 73 quoted the text with its newline, so they ran over two lines of the output.

---

## Verification

- **Before the swap:** `tests/diagnostics/constant_forms` passes with the old patterns (step 2), and its `expected.txt` matches the tables above, before `### After the fixes`.
- **Comparison program** (scratchpad, not committed), run in step 5. It holds the old patterns and the old `several_characters`, and the new functions copied from `lexer.cpp`, and compares them:
    - number tokens: every string of up to 6 bytes that starts with one of `0 1 9 .`, followed by bytes from `018abeflpuwxLPUWX'.+`, and 2 million random strings of up to 14 bytes over `0-9 a-f A-F x X b B l L u U w W p P ' . + -`. It compares `std::regex_match(t, is_floating_constant(t) ? FLOATING_CONSTANT : INTEGER_CONSTANT)` with `is_floating_constant(t) ? floating_constant(t) : integer_constant(t)`.
    - character constants: the prefixes `""`, `u8`, `u`, `U`, `L`, each with every body of up to 5 bytes from `\ x u U 0 7 8 a A f F '`, a newline and the bytes `0xC3 0xA9`, and 2 million random bodies of up to 13 bytes, half starting with `\x`, `\u`, `\U` or `\0`. It keeps only texts the lexer can produce: no unescaped `'` inside, and a closing `'` that no backslash escapes. It compares the old and new `several_characters`, and `std::regex_search(t, BEYOND_ASCII)` with `beyond_ascii(t)`.
    - Expected: about 19.9 million inputs, 0 differences. Then break the new code on purpose once, for example by dropping `&& escape[0] != '\n'` or by requiring `significand` for a hexadecimal float: the program must report differences. A draft of this program passed on the functions in `## Internal Structure` (2026-12-15).
    - Run again in step 9, after the fixes: differences of the two kinds step 9 names, some of each, and no other.
- **The swap** (step 7):
    - `grep -rn 'regex' src/` prints nothing.
    - `make` builds without warnings, and `make lint` passes for `src/lex/lexer.cpp`.
    - `tests/diagnostics/unsupported_lexical` and `tests/diagnostics/constant_forms` pass unchanged.
- **The fixes** (step 12):
    - `make` builds without warnings, and `make lint` passes for `src/lex/lexer.cpp`.
    - `tests/diagnostics/constant_forms` passes with the 37-line `expected.txt` of step 10, which matches `### After the fixes`. `tests/diagnostics/unsupported_lexical` passes unchanged: none of its constants has a short universal character name or a backslash-newline.
    - By hand, in a scratch file: `cove check` on `double d = 0xp1;` and on `int c = u8'\u';` each prints its one error, at the token, where it printed nothing and the `u8` error before.
    - `make test`, through the guarded wrapper, passes; it also builds the website, which reads the edited spec page.
- **Size:** `git diff main -- src/ | grep '^+[^+]' | grep -v -E '^\+\s*($|//|/\*\*|\*)' | wc -l` prints at most 120. `git diff --numstat main -- src/` shows at most 195 lines added.

---

## Potential Challenges

- **`std::isxdigit` with a `char`.** It is undefined for negative values other than `EOF`; `is_hex_digit` casts to `unsigned char` first, as `check_constant.cpp` does at line 259.
- **`text[0]` in `integer_constant`.** A number token is never empty and starts with a digit or `.`, and one starting with `.` goes to `floating_constant`, so `text[0]` is safe.
- **Ordering of `SIZES`.** `ll` must come before `l`, or `1llu` would read `l` and fail on `lu`.
- **`expected.txt` written by hand.** Generate it with the old build (step 2), never after step 4, or the test proves nothing. Generate it again only in step 10, after the comparison of step 9, and check it against `### After the fixes`.
- **`\u` in the message's C++ string.** A C++ string literal holding `\u'` is ill-formed, since C++ reads it as a universal character name; write `'\\u'` and `'\\U'`, as `### The fixes (step 8)` does.
- **Joining before the number checks.** A number token never holds a backslash, as `lex_number` stops at one, so the joining loop changes nothing for numbers; keep it at the top so one `text` serves every check.

---

## Critical Files

- [src/lex/lexer.cpp](../src/lex/lexer.cpp): the patterns (lines 522–554), `several_characters` (545), `literal_error` (557), `is_digit` (89), `Lexer::next` (127).
- [src/sema/check_constant.cpp](../src/sema/check_constant.cpp): `next_character` (218) and its constants (203–210), the precedent for hand-written escape reading.
- [tests/diagnostics/unsupported_lexical/main.cove](../tests/diagnostics/unsupported_lexical/main.cove): the existing test of these messages and the layout of a diagnostics test.
- [tests/run.sh](../tests/run.sh): `check_diagnostic` (line 400), how `expected.txt` is compared.
- [ARCHITECTURE.md](../ARCHITECTURE.md): line 6, the lexer's checks.
- [docs/spec/7-1-supported-c.md](../docs/spec/7-1-supported-c.md): line 11, the character constants Cove takes, and lines 93–94, the table rows of constants.
- [.agents/ssot/supported-c.md](../.agents/ssot/supported-c.md): the area's decisions, plan choices and the `0xp3` gap (line 42) that step 11 deletes.

---

## Non-Goals

- **Checking other escape sequences.** `'\q'`, `'\8'` and `'\x'` count as one character, and clang judges whether the escape is valid, as today. Of the escapes, only a `\u` or `\U` of too few digits gets Cove's own error, since Cove already reads their digits to size a `u8` constant.
- **Universal character names in string literals.** The lexer does not judge string literals; clang reports `"\u"` at `cove build`, as today.
- **An empty character constant.** `''`, and `'\`, a newline, `'` once its lines are joined, gets no error from Cove, as `''` does not today; clang reports it at `cove build`.
- **Sharing the escape reader with `check_constant.cpp`.** Its `next_character` decodes values and rejects other bodies; joining the two would change behaviour.
- **Other user documentation.** The swap changes nothing a user sees, and the decision to drop the patterns is already in `ROADMAP.md` on the roadmap branch. The fixes change diagnostics only: spec 7.1 is the only page that describes these forms (`grep -rn "several characters\|code units\|universal character" docs/ README.md`), and the tour, `docs/from-c.md` and the rationale do not mention them.

---

## Notes

[^port]: `ROADMAP.md` on branch `feature/roadmap-update` records the decision (2026-12-15): the lexer's four `std::regex` patterns are replaced by hand-written scanning in the C++ compiler before the port, and std gets no regex module for it.

[^separate-pass]: `lex_number` reads a preprocessing number (C23 6.4.8) and `lex_quoted` a quoted token. The checks run later, in `report_unsupported_tokens`, over the module's tokens, before the build stops (`lex_module`, [src/parse/parser.cpp:107](../src/parse/parser.cpp#L107)). Errors are printed in the order they are reported, so today every error of the lexer itself comes before every error of that pass: `tests/diagnostics/unsupported_lexical/expected.txt` lists the digraph and backslash-newline errors of lines 10 to 16 before the word and constant errors of line 3 on. Checking constants inside `lex_number` and `lex_quoted` would interleave the two and change that order. The pass also checks words and directives, so the constant checks stay with them.

[^no-reuse]: `next_character` in `check_constant.cpp` gives `std::nullopt` for `\q`, `\8` and `\x` without digits, which the lexer counts as one character today. Calling it from the lexer would turn those into "holds several characters" errors, a change of behaviour the swap must not make and that step 8 does not ask for.

[^swap-first]: The user decided (2026-12-15) to fix the three faults, in a small step after the identical swap has passed the comparison program. Fixing them inside the swap would make the comparison program report differences, and a real fault of the swap could hide among them. Step 9 runs the program again to show that the fixes change only what they mean to.

[^own-error]: Checked with the current compiler (2026-12-15). `cove build` on `int c3 = '\u';` prints clang's `\u used with no following hex digits` at `p.cove:1:14`, under the generated line `int p__c3 = '\u';`: the `#line` directive gives the Cove line, but the column and the shown text are the generated C's. `cove check` and the editor run no C compiler, so they say nothing. Clang says `incomplete universal character name` for `\u00` and `\U12`. No message in the code fits: `next_character` returns `std::nullopt` without a cause. The new check is about 15 lines; dropping the wrong message would have been 2.

[^joined]: Two smaller fixes were rejected. Dropping `&& escape[0] != '\n'` alone stops the second error for `'\`, newline, `'`, but still reports `'a\`, newline, `'` as several characters, though joined it is `'a'`. Skipping every check of a token that holds a backslash-newline hides a true error, such as `'ab'` after joining, until the next build. Judging the joined text is about 3 lines and gives the errors the developer meets once the lines are joined.

[^greedy]: A suffix starts with `u`, `U`, `l`, `L`, `w` or `W`, none of them a hexadecimal digit, and a floating suffix follows decimal exponent digits. So the longest digit run is the only one after which a match can succeed. In a hexadecimal float, the pattern's two optional digit runs without a `.` between them join into one run, which the greedy read takes whole. The comparison program confirms this on every input up to 6 bytes.

[^isxdigit]: glibc's `isxdigit` reads a table that also covers -128 to -1 and answers 0 for those bytes, as it does for their `unsigned char` values, so no answer changes. The cast removes undefined behaviour that the C standard leaves open.

[^carriage-return]: The pattern's `.` (ECMAScript, as libstdc++ implements it) does not match `\n` or `\r`. A module whose text holds a carriage return is rejected before it is lexed ([src/modules/module_graph.cpp:369](../src/modules/module_graph.cpp#L369)), so only the newline can occur. It does occur: `lex_quoted` reports a backslash-newline inside a constant and goes on.

---

## Implementation Notes

- **Test-first for the fixes.** Step 10 has `expected.txt` generated after step 8. To pin the contract first, the lines of `### After the fixes` were appended to `main.cove` and the 37-line `expected.txt` written from the tables, by message kind, before step 8; with the swap's build it failed exactly as the "Before" column says, and with step 8's build it passed. The output of step 2's command with step 8's build is identical to it.
- **Comparison program** (scratchpad, not committed). Step 5: 15,473,684 number tokens and 4,379,089 character constants, 19,852,773 inputs, 0 differences; with the two faults broken on purpose, 675 differences. Step 9: 675 differences, 524 hexadecimal floats without a digit and 151 bodies of a backslash and a newline, 0 others. Of those 151, 60 are prefixed constants whose body becomes a backslash and a newline only once `several_characters` drops UTF-8 continuation bytes, which the generator's lone `0xA9` bytes give; step 9's classifier judges the body as `several_characters` counts it, so these are the same kind.
- **Commit layout.** Step 6's ARCHITECTURE.md edit is in the tooling commit with step 11's, beside the ssot change, as the default-arguments branch laid out its architecture and decisions; the swap's code commit holds only `src/lex/lexer.cpp` and the test.
- **Doc comments** name their parameters in the prose, as the neighbours in `lexer.cpp` do, rather than with `@param` tags.
- **Size:** 117 code lines added in `src/` (budget 120), 186 lines added in all (about 195), 19 removed.
- **Audit round 1, test rows beyond the plan's.** The plan's rows reached only the `digits.size() < count` half of `short_universal_name`'s test, each short name running into the closing `'`. Lines 75 and 76 of `constant_forms`, `'\u00e'` and `u8'\U0000004'`, pin the `is_hex_digit` half: a name one digit short, whose fourth or eighth byte is the closing `'`. Invariant: a `\u` or `\U` is a short name unless exactly the next 4 or 8 bytes are hexadecimal digits; without the `is_hex_digit` half `'\u00e'` would fall back to "holds several characters" and `u8'\U0000004'` to "needs several UTF-8 code units", and the test would fail. No code changed; `expected.txt` has 39 lines.
