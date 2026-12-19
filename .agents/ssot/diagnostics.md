# Diagnostics

An error with the same file, offset and message is reported once, its notes with it.

## Decisions

Diagnostics (user decision, 2026-11-22): an error with the same file, offset and message as an earlier one is printed and counted once, and the notes after it are dropped with it (`g_reported` in `src/support/diag.cpp`), so a name several lookups reach, such as one a typedef lacks, is reported once.

## Plan choices

From the driver-process-facts plan (2026-12-02), not the user's and open to change: the file is told by its path, not by its `SourceFile`, so two loads of one file, as `cove test`'s scan of the files it does not test makes, report an error once; an error at a path and line, as the C compiler's `-E` run reports them, is reported once too.

## Known gaps

- A message spells an array whose length Cove does not compute (`SemType::untold_length`) as `[]`, as it spells one written with `[]`, so the two read alike (`describe_type`, which shows every other length, an array of arrays' in declared order, `'int[2][3]'`).
