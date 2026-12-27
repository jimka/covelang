# Documenting C names

A module that imports a C header can give the header's names Cove's own text: a doc comment, then `[[doc(name)]];`. Hover, completion, `cove query show` and the API reference show that text in place of the header's comment. Rules: [spec 2.8](../spec/2-modules.md#28-documenting-c-names).

```cove
// string.cove: a binding module that passes on string.h
import c "string.h";

export c "string.h";

/**
 * Copies `n` bytes from `src` to `dest`. The two ranges must not overlap; `memmove` allows that.
 *
 * Parameters:
 * - `dest`: where the bytes go; at least `n` bytes.
 * - `src`: where they come from; at least `n` bytes.
 * - `n`: how many bytes.
 *
 * Returns:
 * - `void *`: `dest`.
 *
 * Cost:
 * O(n), vectorized by the C library.
 *
 * See: C23 7.26.2.1.
 */
[[doc(memcpy)]];
```
```c
// generated C, abridged: string.c holds nothing for the statement
#include <string.h>
```

**What.** The statement names C names, tags such as `struct tm`, and members such as `struct tm.tm_year`. One statement documents a family under one comment: `[[doc(sin, sinf, sinl)]];`. A name that a target lacks goes in a statement marked `optional`, which documents it where the build declares it. Hover and the parameter hints show a documented function's declaration with the comment's names, `void *memcpy(void *restrict dest, const void *restrict src, size_t n);`, where glibc's line has `__dest` and `__src`. The items are matched to the parameters by position, and only when there is one for each.

One comment can also document a group whose names each have a meaning, such as the codes of `errno`. A paragraph that starts with a name and a `:` belongs to that name, as `` `ENOENT`: no file or directory has that path. `` Hover, completion and `cove query show` show a name the text for the whole group and its own paragraph, and leave out those of the other names. Hover then links the whole comment, and the API reference shows all of it.

**Why.** Hover on a C name shows the header's comment, which glibc mostly leaves out, or writes for its own maintainers. A binding module, such as `std::libc::string`, is where a reader looks for what a name does, so the text lives there. A statement of its own keeps the text apart from the import and export lines, which stay short. The form is C23's attribute declaration, which declares nothing, so Cove adds no keyword and no identifier `doc` changes meaning. Cove prints no C for it, as for its other attributes.

The text is checked like std's own doc comments: a function's layout with `Parameters:`, `Returns:` and `Cost:`, a constant's or a type's prose, and a closing `See:` reference. A typo in a plain statement is an error. A name documented twice is an error too, since a name has one meaning.

A group's comment says once what holds for every name. Shown whole, it buried the answer: `ENOENT` had 55 lines for the one that a reader wants. The compiler decides which paragraphs belong to which names, from the statement and its comment alone. So the rule is the same in every build, and the editor and `cove query` read one answer.

**Cost.** None at run time: the statement prints no C. `cove check --index` looks each documented name up in each parse of the program's C files, a hash lookup per name and parse, and writes a line for each place it finds. The header cache holds one more line of text per C function, its declaration. The lines that belong to other names add about 25 KB to the 11.1 MB index of std's tests.

**Not chosen.**

- Doc comments on import or export lines: an import line would carry a long list, and a name a module only uses could not be documented.
- A keyword, `doc memcpy;`: it would break every identifier `doc`, such as libxml2's `xmlNode.doc` member.
- `extern memcpy;`: `extern struct X;` would change meaning, and `extern` means something else already.
- The header's own declaration with only the names replaced: it would keep attributes such as `__nonnull`, but glibc declares `sin` through a macro, whose line tells neither its type nor that `sinf` takes a `float`.
- Restating the prototype: it cannot cover macros, platform typedefs, tags or members, and it repeats the header.
- `#ifdef` around a statement for a name a target lacks: the API pages would then differ between x86-64 and AArch64, and `FP_FAST_FMAL`, which no target defines, could not be documented.
- A statement for each name of a group: it would repeat the common text for every name, and the API reference would hold an entry for each.
- Showing a name without a paragraph only the common text: the reader could not tell that the comment says nothing about that name.
- Showing both texts when two modules document one name: it costs every reader code for a case only a mistake creates.
