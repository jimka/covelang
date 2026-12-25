# Documented Parameter Names — Implementation Plan

## Overview

Hover on a documented C function shows a declaration and a text that use the same parameter names. Today the declaration is the header's line, with glibc's `__dest` and `__src`, while Cove's text below it speaks of `s1` and `s2`.

| Hover on `memcpy` | First line |
|---|---|
| today | `extern void *memcpy (void *__restrict __dest, const void *__restrict __src,` … `__THROW __nonnull ((1, 2));` |
| after | `void *memcpy(void *restrict dest, const void *restrict src, size_t n);` |

The change has three parts:

- **The compiler** writes each C function's declaration, with a place for each parameter's name, into the `cdoc` line of the editor index ([src/sema/index.cpp:2733](../src/sema/index.cpp#L2733)). A `cdoc` line says which doc statement documents a C declaration.
- **The extension** puts the doc comment's names into that declaration, for hover ([editors/vscode/index.js:374](../editors/vscode/index.js#L374)) and for the parameter hints popup ([editors/vscode/hints.js:109](../editors/vscode/hints.js#L109)).
- **std's texts** of 23 functions get clearer names than the standard's, such as `dest` and `src` in place of `s1` and `s2`.

**Size budget (hard), added lines**, a changed line counting as one, by the commands in Verification:

| | Code | With comments and blank lines |
|---|---|---|
| `src/` | **40** | **60** |
| `editors/` | **32** | **48** |
| `lib/` | **0** | **100** |

A working prototype has 34 and 47 lines in `src/`, 28 and 39 in `editors/`, and 92 changed comment lines in `lib/`. If a count passes its limit, stop and report.[^prototype]

---

## Architecture Decisions

The user decided two things on 2026-12-25: hover shows the declaration with the doc statement's names, matched by position, and unclear standard names in std's texts are renamed, with `dest` and `src` for `memcpy` as the example. Everything else below is a choice of this plan.

### The compiler writes the declaration from clang's types

The declaration shown is built from the types clang gives, not from the header's text. It keeps typedef names, `const` and `restrict`. It leaves out `extern` and attributes such as `__THROW` and `__nonnull`.[^header-text]

| The header writes | Hover shows |
|---|---|
| `__MATHCALL_VEC (sin,, (_Mdouble_ __x));`, one line for `sin`, `sinf` and `sinl` | `double sin(double x);`, and `float sinf(float x);` on `sinf` |
| `extern int pipe (int __pipedes[2]) __THROW __wur;` | `int pipe(int fildes[2]);` |
| `extern int atexit (void (*__func) (void)) __THROW __nonnull ((1));` | `int atexit(void (*func)(void));` |
| `__MATHCALL_VEC (erf,, (_Mdouble_));`, no name | `double erf(double x);` |
| `extern int getchar (void);` | `int getchar(void);` |

The precedent is the `call` index line. For a callee that is no Cove function, the compiler writes the signature and the extension only shows it (`signature_fields`, [src/sema/index.cpp:2147](../src/sema/index.cpp#L2147)). That signature is built from Cove's own types, which do not keep typedef names, so it cannot be reused here.

### The index marks where the names go

A `cdoc` line gets an eleventh field, the function's prototype. Each parameter stands in braces, with an `@` where its name goes. Neither character occurs in a C parameter's type.

| Function | Field |
|---|---|
| `memcpy` | `void *memcpy({void *restrict @}, {const void *restrict @}, {size_t @})` |
| `printf` | `int printf({const char *restrict @}, {...})` |
| `getchar` | `int getchar(void)` |
| a typedef, a macro, a tag, a member, a variable | empty |

The compiler does not read doc comments' sections. The extension does, as it already does for the hints.

### Names are matched by position, and only when the counts agree

The extension uses the prototype only when the doc comment has exactly as many items under `Parameters:` as the prototype has parameters, `...` counting as one. Otherwise hover shows the header's lines and the popup shows types, both as today. This is the rule the hints already use for their text.

Of the 997 documented functions of `std::libc` and `std::posix`, 933 pass and 64 do not. Each of the 64 shares its doc statement with a function that takes other parameters, as `printf` with `vprintf`.[^counts]

### Parameter hints use the same declaration

One function, `documentedSignature`, gives the text and the place of each parameter in it. Hover and the popup both call it, so the popup changes from `void * memcpy(void *, const void *, unsigned long)` to the declaration above. The user has not decided this part; it needs no code of its own beyond the call.

### A type that may name a parameter gives no prototype

In `void f(int n, int a[n])`, the type of `a` holds the header's name `n`. Renaming only the parameter would show a wrong declaration. So the compiler writes an empty field when any type in the function holds `typeof` or an identifier that is also one of the header's parameter names. Hover then shows the header's lines. No function of std is affected.

### The rule for std's names

> An item under `Parameters:` has C23's name, or POSIX's where C23 has none. The exception: where the standard tells parameters **with different jobs** apart **only by a number**, each is named for its job.

Names that std's texts already use for the same job in a sibling function come first: `mempcpy` has `dest` and `src`, `strcasestr` has `haystack` and `needle`, `strsep` has `delim`, and `rename` and `renameat` have `old`, `new`, `oldfd` and `newfd`.

These 23 functions change:

| Functions | From | To |
|---|---|---|
| `memcpy`, `memccpy`, `memmove`, `strcpy`, `strncpy`, `strcat`, `strncat`, `strxfrm`, `strxfrm_l`, `stpcpy`, `stpncpy` | `s1`, `s2` | `dest`, `src` |
| `strstr` | `s1`, `s2` | `haystack`, `needle` |
| `strspn`, `strpbrk` | `s1`, `s2` | `s`, `accept` |
| `strcspn` | `s1`, `s2` | `s`, `reject` |
| `strtok`, `strtok_r` | `s1`, `s2` | `s`, `delim` |
| `dup2`, `dup3` | `fildes2` | `newfildes` |
| `link` | `path1`, `path2` | `old`, `new` |
| `linkat` | `fd1`, `path1`, `fd2`, `path2` | `oldfd`, `old`, `newfd`, `new` |
| `symlink`, `symlinkat` | `path1`, `path2` | `target`, `path` |

These keep their numbers, since the numbered parameters have the same job: `strcmp`, `strncmp`, `memcmp`, `bcmp`, `strcoll`, `strcoll_l`, `strcasecmp`, `strncasecmp` and their `_l` forms, and `alphasort`. `difftime` keeps `time1` and `time0`, which say which time is the later one. `execl`'s `arg0` stays too: it is the zeroth argument.[^other-names]

### `cove query show` does not change

It prints source lines with their file and line numbers, so its C lines stay the header's. Its doc text follows the renames.

---

## Internal Structure

### `src/sema/c_headers.cpp`

Two functions in the file's anonymous namespace, after `type_place_of` ([src/sema/c_headers.cpp:184](../src/sema/c_headers.cpp#L184)):

```cpp
/** The C declaration of `name` with a type as clang spells it: `int (*)(void)` and `f` give `int (*f)(void)`. */
std::string declare(const std::string &type, const std::string &name) {
    size_t inner = type.find("(*");  // a pointer to a function or an array, whose name goes inside the parentheses
    size_t at = inner == std::string::npos ? type.find('[') : type.find_first_of(")[", inner);
    at = std::min(at, type.size());

    return type.substr(0, at) + (type[at - 1] == '*' ? "" : " ") + name + type.substr(at);
}

std::string prototype_of(CXCursor cursor, const std::string &name);
```

`prototype_of` does this:

1. Spell the result type and each argument's type with `clang_getTypeSpelling`. Take the arguments from `clang_Cursor_getArgument`, whose type keeps `[2]` where the function's own type has a pointer.
2. Write each argument as `"{" + declare(spelling, "@") + "}"`, joined by `, `.
3. Return `""` if `c_identifiers` ([src/support/source.h:152](../src/support/source.h#L152)) finds `typeof` or a header parameter's name in the spelled types.
4. Add `{...}` for a variadic function, after a `, ` if there are parameters; write `void` for a function with none.
5. Return `declare(result, name + '(' + params + ')')`. This also places a result that is a function pointer correctly.

`HeaderReader::record` stores the text in `CName::definition`, which only macros use today. The header cache already saves that field for every name, and its key holds cove's build ID, so the cache format needs no change. Every reader of the field today asks for macros only.

### `editors/vscode/index.js`

```js
/** `{ label, ranges, items }`, `ranges` each parameter's `[start, end]` in `label`; null when the names do not fit. */
function documentedSignature(cdoc, linesOf)
```

`cdoc.prototype.split(/[{}]/)` gives the parameters at the odd positions. Replace each one's `@` with the item's name without its backticks. Pass the replacement as a function, since `$` in a C name has a meaning in a replacement string.

---

## Ordered Implementation Steps

1. **`src/sema/c_headers.cpp`:** add `declare` and `prototype_of`. In `HeaderReader::record`, beside `c->type_place = …` at line 1597, set `c->definition = function ? prototype_of(cursor, name) : "";`.
2. **`src/sema/c_headers.h:101`:** extend the comment of `CName::definition`: for a function, its prototype as `prototype_of` writes it.
3. **`src/sema/index.cpp:2691`, `write_index`:** end the shared part of the `cdoc` line with a tab. Then add `entry.c_name->definition` when `entry.c_name` is set and its kind is `CKind::Function`, else nothing, then the newline. A macro's definition must not get in.
4. **`src/sema/query.cpp:48`:** `{"cdoc", 11}`, and "ten" to "eleven" for `cdoc` in the comment above. The query ignores the new field.
   Check: `make PROFILE=release`, then `cove check --index` on a file with `import std::libc;` gives `memcpy`'s field as in the table above.
5. **`editors/vscode/index.js`:**
    1. `FIELDS`: `cdoc: 11`. In `parseIndex`, keep `prototype: f[10]` in the `cdocs` entry, and name it in `parseIndex`'s comment.
    2. Add `documentedSignature` after `cdocOf` and export it.
    3. In `hoverAt`, compute `cdocOf(…)` once. For a target that is no namespace, show `documentedSignature(cdoc, linesOf)`'s label with a `;` after it, else `declarationOf(…)` as today. Update `hover`'s comment.
6. **`editors/vscode/hints.js:109`, `typedSignature`:** return `documentedSignature`'s label and ranges with each item's text. When it gives null, return the `call` line's signature with no text. Remove the imports this leaves unused, `commentLines` and `docItems`.
7. **`lib/std/libc/string.cove`** (17 statements) **and `lib/std/posix/unistd.cove`** (6 statements): rename by the table. In each statement's comment, change every code span that holds an old name: the description, `Parameters:`, `Returns:` and `Cost:`. The examples use none of the old names. Five lines of `string.cove` pass 120 columns afterwards and are wrapped again: in `strcpy`, `strcat`, `strxfrm`, `strxfrm_l` and `strstr`.
   Check: `grep -nE '\b(path1|path2|fd1|fd2|fildes2)\b' lib/std/posix/unistd.cove` gives nothing, and `` grep -n '`s1`' lib/std/libc/string.cove `` only the comparison functions.
8. **`make PROFILE=release api-docs`.**
9. **Tests:** the cases of Expected Behaviour.
10. **Documents:** the list of Documentation Impact.
11. **Checks:** the commands of Verification.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `src/sema/c_headers.cpp`, `src/sema/c_headers.h`, `src/sema/index.cpp`, `src/sema/query.cpp` |
| Modify | `editors/vscode/index.js`, `editors/vscode/hints.js` |
| Modify | `lib/std/libc/string.cove`, `lib/std/posix/unistd.cove` |
| Modify | `tests/project/test_index.sh`, `tests/project/test_vscode.sh` |
| Modify | `docs/build/editor-index.md`, `docs/editors/checking-and-navigation.md`, `docs/editors/imports-and-completion.md`, `docs/editors/limits.md`, `docs/spec/2-modules.md`, `docs/rationale/documenting-c-names.md`, `docs/conventions.md`, `ARCHITECTURE.md` |
| Modify | `.agents/ssot/c-name-docs.md`, `.agents/ssot/c-standard-library.md`, `.agents/ssot/editor-completion.md`, `.agents/ssot/README.md` |
| Generated | `docs/api/` (`make api-docs`) |

---

## Expected Behaviour

All cases are automated.

**The field of the `cdoc` line** (`test_index.sh`): one header with these declarations, all documented by one statement. The existing expected `cdoc` lines of the file get their field too, which is empty but for functions.

| Header | Field |
|---|---|
| `int twice(int x);` | `int twice({int @})` |
| `int log_to(const char *format, ...);` | `int log_to({const char *@}, {...})` |
| `void reset(void);` | `void reset(void)` |
| `int any(...);` | `int any({...})` |
| `void arrays(int [4], char *const argv[], int (*m)[4], void (*fns[])(int));` | `void arrays({int @[4]}, {char *const @[]}, {int (*@)[4]}, {void (*@[])(int)})` |
| `int (*pick(int (*cmp)(const void *), int (*(*f)(int))(char)))(char);` | `int (*pick({int (*@)(const void *)}, {int (*(*@)(int))(char)}))(char)` |
| `DECL(double, wave, (double __x));` with `#define DECL(r, n, a) extern r n a` | `double wave({double @})` |
| `typedef int F(int); F named;` | `int named({int @})` |
| `void vla(int n, int a[n]);`, `void vlap(int n, int (*a)[n]);` | empty |
| `int same(int x, __typeof__(x) y);` | empty |

**Hover and the popup** (`test_vscode.sh`), one row per kind of function, one column per way to reach it:

| Function | Hover's declaration | Popup's signature | Popup's text |
|---|---|---|---|
| as many items as parameters: `memcpy` | `void *memcpy(void *restrict dest, const void *restrict src, size_t n);` | the same without `;`, `void *restrict dest` highlighted for the first argument | the item of `dest` |
| a function pointer parameter | the name inside the parentheses | the whole parameter highlighted, its inner commas included | its item |
| variadic with an item for `...` | `{...}` as `...` | `...` highlighted from its first argument on | the item of `...` |
| no parameters, no items | clang's form, `int none(void);` | the same without `;` | none |
| other counts: `printf` | the header's lines | by types, `int printf(const char *, ...)` | none |
| documented without `Parameters:`, but takes some: the fixture's `twice` | the header's lines, `int twice(int x);` | by types | none |
| not documented: the fixture's `two`, `own` | the header's lines | by types | none |
| a documented function-like macro | its `#define` line | no popup | none |

`test_vscode.sh`'s existing `memcpy` rows of the popup change to the new signature and to `` `dest` `` and `` `src` ``. In the `libchover` project, `memcpy`'s hover gets a check of its whole first code block.

`cove query show memcpy` still prints the header's numbered lines; the existing tests of `test_query.sh` cover its form.

---

## Verification

- `make PROFILE=release`, then `make PROFILE=release lint`.
- `make test ONLY='project/test_index project/test_query project/test_vscode project/test_c_header_cache api/*'` while working. `make test` once at the end, and `make test-checked` once on the stack's tip.
- **Size**, for `src`, `editors` and `lib`:

  ```sh
  git diff --unified=0 main -- src | grep '^+' | grep -vc '^+++'                                          # all
  git diff --unified=0 main -- src | grep '^+' | grep -v '^+++' | grep -vcE '^\+\s*($|//|/\*|\*)'         # code
  ```

- **By hand in VS Code**, after `make vscode`: hover `memcpy`, `sin`, `qsort` and `printf`, then type `memcpy(buf, src, 4);` key by key. Look at how a long declaration such as `posix_spawn`'s, 201 characters on one line, wraps in the hover.

---

## Documentation Impact

- **`docs/build/editor-index.md:267`:** the `cdoc` line has eleven fields; say what the last holds, its braces and `@`, and when it is empty. Add the field to the example at line 273: `…|3|1|3|16|int twice({int @})`.
- **`docs/editors/checking-and-navigation.md:117`:** hover on a documented C function shows its declaration with the doc comment's names.
- **`docs/editors/imports-and-completion.md:71`:** the table's row for a C function that std documents: "its declaration, with the names of its doc comment". Rows for functions whose counts differ stay by type.
- **`docs/editors/limits.md:14`:** hover too keeps the header's names for `printf` and the others that share a statement.
- **`docs/spec/2-modules.md:255`:** one sentence: editors show a documented function's declaration with the parameter names of the comment, by position, when it has an item for each.
- **`docs/rationale/documenting-c-names.md`:** the same under "What", and the cost: one line of text per C function in the header cache. Under "Not chosen": replacing the names in the header's text.
- **`docs/conventions.md:590`:** the naming rule above in place of "Name the parameters as C23 does, or as the header's documentation does", and that hover shows these names by position, so items stand in the parameters' order.
- **`ARCHITECTURE.md`:** `prototype_of` in stage 6, the field in stage 7's `cdoc` sentence, `documentedSignature` in stage 9.
- **`.agents/ssot/c-name-docs.md`:**
    - Decisions: the two of the user's, dated 2026-12-25.
    - Plan choices: "hover keeps the header's declaration lines" goes; the choices of this plan come in.
    - Known gaps: the line about `__dest` and `__THROW` becomes: hover keeps the header's lines for a function whose doc comment has another number of items than it has parameters, 64 of std's 997, all sharing a statement (the `printf` and `scanf` families, `getline`, `gmtime`, `localtime`, `select`, `mkstemp`, `setstate`, `strcasecmp`, `strncasecmp`, the `rand48` functions and `random_r`'s family, and the `*64` functions); for one whose types may name a parameter, as `int a[n]`; and for a macro, which shows its `#define` line. Attributes such as `__nonnull` do not show in the new form.
- **`.agents/ssot/c-standard-library.md`:** the two choices on `Parameters:` names (`libc-hover-docs` and `posix-hover-docs`) get the exception for numbered names.
- **`.agents/ssot/editor-completion.md:25,29`:** the popup's signature for a C function; a function that shares its statement shows types and no text.
- **`.agents/ssot/README.md:102`:** add the names in the declaration.

---

## Potential Challenges

- **Other plans change the same places.** `type-limits-hover` also changes `FIELDS` and `hoverAt`. Expect small text conflicts when the branches are stacked; the changes do not depend on each other.
- **Line numbers in `string.cove` and `unistd.cove` move** where a line is wrapped again. `make api-docs` follows; run it after the last edit under `lib/`.
- **A `cdoc` line's last field is often empty,** so its line ends in a tab. Tests that compare whole lines need the trailing separator.
- **clang drops `restrict` inside brackets:** `char *const argv[restrict]` shows as `char *const argv[]`. This happens in `posix_spawn` and changes nothing for a caller.

---

## Critical Files

- [src/sema/index.cpp:2147](../src/sema/index.cpp#L2147), `signature_fields`: the precedent.
- [src/sema/c_headers.cpp:1597](../src/sema/c_headers.cpp#L1597), `HeaderReader::record`.
- [editors/vscode/index.js:863](../editors/vscode/index.js#L863), `cdocOf`, and `docItems` at line 963.
- [editors/vscode/hints.js](../editors/vscode/hints.js): `helpFor` and `typedSignature`.
- [tests/project/test_index.sh:2855](../tests/project/test_index.sh#L2855) and [tests/project/test_vscode.sh:1763](../tests/project/test_vscode.sh#L1763): the fixtures to extend.
- [.agents/ssot/c-name-docs.md](../.agents/ssot/c-name-docs.md).

---

## Non-Goals

- **Splitting the doc statements that functions with different parameters share.** The user put this off on 2026-12-25. Once a statement is split, its functions show their names with no further change.
- **Renaming a macro's parameters.** Hover shows the macro's definition, whose body uses them.
- **Names in the API reference's headings.** It lists the doc statement as written, never a declaration.
- **Checking the names against the standard.** `--doc-format` keeps counting a C function's items.

---

## Notes

[^prototype]: Built in a worktree at 0beb03dc on 2026-12-25 with steps 1 to 7, before the comments of steps 2, 4 and 5 were extended.
    `test_index`, `test_query`, `test_vscode`, `api/examples`, `api/posix-gnu` and `lint` passed with the expected lines updated; `test_c_header_cache` passed on the build before the renames. The full `make test` was not run.
    For a program that imports `std::libc` and all of `std::posix`, the field adds 44 KB to an index of about 3 MB, and the header cache grows from 4.56 to 4.72 MB. Reading the headers without a cache took the same time as before within the noise, 1.0 to 1.7 s in both builds.

[^header-text]: The other choice was the header's own text with only the names replaced, by the places libclang gives for each parameter.
    It would keep `__THROW` and `__nonnull`. But `sin` would show `__MATHCALL_VEC (sin,, (_Mdouble_ x));`, which tells a reader neither the type nor that `sinf` takes a `float`, and most of glibc's lines would keep their macros.
    What gets lost is said in Cove's texts where it matters to a caller: `exit`'s says that it does not return.

[^counts]: Counted with the prototype's own index and `documentedSignature`, on glibc 2.39, over the names declared under Cove's default flags or `-D_GNU_SOURCE`. Under the default flags alone, 846 of 888 pass.
    No item list stands in another order than the header's names, so matching by position gives no function a wrong name.
    All 64 share a statement. No statement that documents one function fails.

[^other-names]: Other short or old names were considered and kept, since their text explains them and a reader can look them up in the standard: `fildes` (40 functions; `fd` in newer ones), `nmemb`, `j` in `abs`, `p` in `frexp` and `ldexp`, `wc`, `dst` in `strlcpy`, and `cmask` in `umask`.
    A rule such as "rename what is unclear" would need a judgement for each of them. The number rule needs none, beyond whether the jobs differ.

## Implementation Notes

- **When a type may name a parameter.** The plan gives no prototype when any identifier of the types is also a parameter's name. That would also have caught `void f(struct foo *foo);`, whose `foo` is a tag, a common way to write C. The compiler looks for the names only from a parameter type's first `[` on, where alone, besides `typeof`, a type can name a parameter.
- **A parameter declared as a function.** The plan's `declare` put the name of `int g(int)` behind the whole type, `int (int) g`. clang gives such a parameter its written type, so the name goes where the function's result has it: `int g (int)`. `declare` takes the place, which `name_place` finds.
- **`...` only for `...`.** Equal counts are not enough where one statement documents `logs(format, ...)` and `vlogs(format, va_list)`: `vlogs` would show `va_list ...`. `documentedSignature` also asks that the item `...` and the parameter `...` stand at the same position. No function of std changes by it: 933 of 997 still pass.
- **`_Atomic` types** (first audit). The name's place is found in the type's text, where the parentheses of `_Atomic(int (*)(void))` read as a declarator's, so a function with a type written with `_Atomic` gets no prototype and keeps the header's lines. An array's size may hold a `(*` too, as `int a[(*(&count))]`; a declarator's stands before any `[`, which `name_place` now asks.
  Invariant: in the types of every prototype written, the text holds a `(*` before its first `[` only for a declarator.
