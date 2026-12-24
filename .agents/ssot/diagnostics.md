# Diagnostics

An error with the same file, offset and message is reported once, its notes and fixes with it. Where Cove knows the correction, `cove check --index` prints it as an exact fix, which the editor offers.

## Decisions

Diagnostics (user decision, 2026-11-22): an error with the same file, offset and message as an earlier one is printed and counted once, and the notes after it are dropped with it (`g_reported` in `src/support/diag.cpp`), so a name several lookups reach, such as one a typedef lacks, is reported once.

Quick fixes (user decision, 2026-12-24): the editor offers a fix for seven kinds of diagnostics: an unknown module in `m::name`, an undeclared name that an imported module declares, `x[a:b]` or `s[i]` without `std::slice`, missing braces, a trait impl's missing functions, an unused result, and an impl whose module the file does not import. Where several modules match an unknown one, all are listed and none is preferred.

## Plan choices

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

- Fixes: none for the other lines a C name's message can name, `import c "h";` and `export c "h";`, for the import a note on an undeclared name suggests for a C name, for a type an imported module declares when it stands before `::`, as `Str::new()`, whose error names an unknown module, for a trait in an impl's head or a bound whose module is not imported (`impl ops::Add for P` without `import std::ops;`) or not in the import's list, whose errors do not name the import either, for an unused operator's result, in files outside the source root or over several files, and no command applies every fix at once; the messages still say what to write.
- A message spells an array whose length Cove does not compute (`SemType::untold_length`) as `[]`, as it spells one written with `[]`, so the two read alike (`describe_type`, which shows every other length, an array of arrays' in declared order, `'int[2][3]'`).
