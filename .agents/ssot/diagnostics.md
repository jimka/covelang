# Diagnostics

An error with the same file, offset and message is reported once, its notes and fixes with it. Where Cove knows the correction, `cove check --index` prints it as an exact fix, which the editor offers.

## Decisions

Diagnostics (user decision, 2026-11-22): an error with the same file, offset and message as an earlier one is printed and counted once, and the notes after it are dropped with it (`g_reported` in `src/support/diag.cpp`), so a name several lookups reach, such as one a typedef lacks, is reported once.

Quick fixes (user decision, 2026-12-24): the editor offers a fix for seven kinds of diagnostics: an unknown module in `m::name`, an undeclared name that an imported module declares, `x[a:b]` or `s[i]` without `std::slice`, missing braces, a trait impl's missing functions, an unused result, and an impl whose module the file does not import. Where several modules match an unknown one, all are listed and none is preferred.

Names that are not imported (user decisions, 2026-12-24): an undeclared name's error says which modules declare it, with an import as a fix for each, and completion offers such names (editor-scope-completion.md). A module is listed for a name that it declares or that its own `import c` headers do and it passes on, or if it declares nothing of its own and only passes names on, so `std::list` is not listed for `size_t`. std's internal modules, such as `std::map::group`, get no marker for now and are listed. A module that cannot be read is not left out silently: where its text may declare the name, a note names it and says why.

Spelling suggestions (user decision, 2026-12-24): the error for a name that does not exist asks whether a similar name was meant, with a fix that writes it. A name that cannot stand in the place is not suggested, though this took more code than the plan's limit (user decision, 2026-12-24): a variable for a called `m::lines(3)`, a function for the type or trait of `m` in `impl m::T`, `m::T::f`, `impl m::Tr for T` and `T: m::Tr`, and a file-scope variable in its own initializer.

## Plan choices

From the spelling-suggestions plan (`plans/implemented/spelling-suggestions.md`, 2026-12-24), not the user's and open to change; the first three are pending the user's review:

- Names of modules that are not imported are not suggested: of 57 common names for variables and functions, 21 are one letter from a name of std or of the C library, so an undeclared `head` would mostly get a wrong suggestion, `read`.
- A misspelled path in an import gets no suggestion.
- One mistake only: a letter added, missing or replaced, or two neighbours swapped. Two mistakes gave wrong names in cove's own tests, `FD_CLOEXEC` for `O_CLOEXEC`.
- A digit is no misspelling, the written name has at least three letters, and more than three similar names give no suggestion.
- A suggested name is one that the failed lookup finds (`suggest_spelling`'s `fits`), so there is no list of candidates per kind of error. One value, `NameUse`, tells every lookup what the name is used as. A variable is not suggested in its own initializer, where it has no value yet, but in a `sizeof` there, nor a file-scope name that a local hides.
- `cap` is not taken for `_cap`: a leading `_` marks a name internal to its library, so only a written name with one gets one. `main` is never suggested, as `min` is one letter from it.
- After `m::`, a type is suggested only where a type is wanted, and what can be called where it is called, so `error::error("a")` gets no `Error`; an import or export list takes any declaration.
- In a call, only what can be called is suggested: functions, function-like macros, methods, and variables and fields of a function pointer type. A function-like macro is suggested nowhere else.
- A method is suggested for a misspelled member that is read, `xs.lne` for `len`: the name is right, and the next error says to call it.
- A named argument's suggestion is a parameter that no other argument is for, given by position or by name.
- The suggestion is a note at the name, after the notes that name declaring modules, as cove cannot tell which was meant.
- A C name that is not visible offers an imported module's declaration of that name before the import of the module that exposes the C name.

From the unimported-names plan (`plans/implemented/unimported-names.md`, 2026-12-24), not the user's and open to change:

- The names come from the compiler's own reading of the modules up to declaration collection, in a child process and only at the first unknown name, not from a scanner of its own, which could not tell C names.
- The list is kept beside the C header cache with stamps, a file's by its size and modification time, a package's by the flags or the error pkg-config gives; the libraries' list has no directory in its key, so all projects with the same flags share it. The lookups of the modules' C headers, with those that find nothing, are stamped by what they find, as the header cache checks them, also in `/usr/local/include` and `/usr/include`, so that a header installed later is noticed.
- One note names all modules, by number of segments, then path; at most one note per check is about modules whose text does not tell their names.
- An import whose name is taken binds the path's last two segments, `libc_io`.
- A module that passes a C header on whole and cannot be read gives no note by itself, as it would follow every unknown name on a machine without simdutf; `cove check --names` lists it. This is the coordinator's choice of 2026-12-24, pending the user's review.

From the diagnostic-fixes plan (`plans/implemented/diagnostic-fixes.md`, 2026-12-24), not the user's and open to change:

- Fixes are `fix` lines on stderr, after the diagnostic they belong to, and only for `cove check --index`, so that a check that stops before its index gives them too; each is the title and byte-offset edits, dropped or postponed with its diagnostic as a note is. The index's `hidden` lines, for the import of a C name that is not visible, became such a fix.
- A fix is offered only if applying it removes its diagnostic, only in a module of the source root (`offer`), and by the editor only while the document is the text the check read.
- An import goes above the file's last import, else above the first token or the comment directly on it. A file is never given a second import of a module, nor one whose name another import has taken (`reach_module`).
- The modules offered for an unknown one are those whose path ends with the most segments of the written path; each import that declares an undeclared name has its own note and fixes.
- A missing function's body is `__builtin_trap();`, which compiles for every return type and stops the program when called. There is no fix when a name of the trait's declaration cannot be written in the impl's file: a type argument that is a pointer, an instance of a generic or qualified, a static of the trait's module, `struct X` with its keyword, a macro or `typeof`.
- `(void)` is offered only where the call, parentheses and `?.` chains aside, is a whole expression statement: not in a branch of `?:` or `??`, a comma, a `for`'s third clause or for an operator.
- An impl's missing functions are reported before the errors about the functions it defines, so that the fix follows the last missing one's error.


From the driver-process-facts plan (2026-12-02), not the user's and open to change: the file is told by its path, not by its `SourceFile`, so two loads of one file, as `cove test`'s scan of the files it does not test makes, report an error once; an error at a path and line, as the C compiler's `-E` run reports them, is reported once too.

## Known gaps

- Spelling suggestions: none for a keyword that starts or ends a statement (`retrun x;` reads as a declaration), a missing suffix (`uint32`), a name in other case throughout, a type that starts a statement, `Ndoe *n = nullptr;`, which reads as a multiplication, or follows a qualifier or `static` in a function body, a type keyword in `sizeof(flaot)`, `Self`, a type parameter before `::`, an entry of an export line without `m::`, a module in one, a tag after `struct`, a type argument of an impl's head, a label, an attribute, a swizzle, a trait's function in `T::Tr::f`, a method that `mock` names, a C struct's field reached through `compose`, a called C variable of a function pointer type, a called `m::name` whose variable is declared with `auto`, `typeof`, a qualified typedef (`const Callback`), a C typedef or a pointer to a typedef's function type, as the error comes before the types are checked, or a macro that names a function; the errors themselves are exact. Where such a variable's typedef names an unknown type, that error comes between the error at `m::name` and its note, and the note is lost at a second such use.
- A wrong spelling suggestion for a declared name: `Ndoe *node = nodes;` in a function body reads as a multiplication, so `node` too is reported as not declared, there and at each use, and a similar name in scope is suggested for it, `nodes`. The same happens where the type is only not imported, `FILE *file` beside `files`. The mistake is the type, which gets no suggestion.
- Spelling suggestions whose fix is not the end: an import or export list suggests a name it already holds, `import m { line, lin };`, and a designator a field that the list already gives, `{ .width = 1, .widht = 2 }`, which C takes without an error; `sizeof Pont` without parentheses suggests a type; where a constant is needed, a variable is suggested, `char s[limt]`, and a parameter in the default of a later one; a C typedef of a union is suggested in an impl head; for `T::f` with an unknown `T`, a struct, typedef or trait is suggested without looking for `f` in it; and a generic is suggested without its type arguments, which the next error asks for.
- Fixes: none for the other lines a C name's message can name, `import c "h";` and `export c "h";`, for the `import c` line a note on a C library function suggests, for an unused operator's result, in files outside the source root or over several files, and no command applies every fix at once; the messages still say what to write.
- Names that are not imported: no note for a C name that only a header passed on whole would declare when the header or its package is missing (`simdutf_validate_utf8`); none for a method whose impl is in a module that is not loaded (`xs.sum()`), as the list holds names, not impls; beside a single file, modules in directories below its own are not searched. A header newly made for a lookup that c-headers.md's gap of the header cache leaves out is not noticed, but one in `/usr/local/include` or `/usr/include` is. Where a header's text does not tell what it looks up, the directories searched and its own are stamped by the names of their files, which tell a new file directly in them, not one in a directory below (`__has_include(NAME)` with `NAME` as `"sub/x.h"`). A module whose `#if __has_include(…)` lines would now find a header where none was keeps its old names, as the `#if` cache does not check its lookups (preprocessor.md). `cove check --watch` does not check again when only such a module changes. A list that a module file dated in the future is part of is never valid, so each check with an unknown name reads the modules again.
- The first reading, once per cove and set of C flags, takes some seconds; each directory with an `-I` directory of its own keeps its own list, of 2 MB.
- A message spells an array whose length Cove does not compute (`SemType::untold_length`) as `[]`, as it spells one written with `[]`, so the two read alike (`describe_type`, which shows every other length, an array of arrays' in declared order, `'int[2][3]'`).
