# Editor refactoring

Refactorings only on project declarations, editing project files; rename from index records by group and spelling, refused when a check of the proposed text finds a new error or a moved binding.

## Decisions

Project only (user decision, 2026-11-29): refactorings (rename and the rest of the editor plan series) are refused on symbols declared outside the local project (std, `COVE_PATH` and system-directory modules, C headers) and edit only project files, while navigation (definition, references, hover) keeps working on library symbols.

Unsaved buffers (user decision, 2026-11-29): editor features should work on unsaved buffers too, where possible, for faster feedback; rename works on unsaved buffers through `cove check --unsaved` ([editor-index.md](editor-index.md)) and leaves the files it edits unsaved.

Preprocessor lines (user decision, 2026-11-29, accepted the recommendation): a whole-word occurrence of the old name in a preprocessor line is offered as an edit that needs confirmation in VS Code's rename preview, since cove does not read those lines and cannot tell the renamed name from a macro parameter spelled alike.

Not checked (user decision, 2026-11-29, accepted the recommendation): when cove cannot check the proposed text (it cannot start, or rejects the command line as an older cove does), the edit opens in the preview with every entry needing confirmation, rather than being refused.

Struct and typedef (user decision, 2026-11-29, accepted the recommendation): renaming a struct does not rename a typedef of the same name (`typedef struct Point Point;`): they are two declarations, each renamed on its own.

## Plan choices

Plan choices of the editor-rename plan (2026-11-29), not the user's: rename edits the records of both builds whose target is in the declaration's group (a trait function and its impl functions, `recordsOf`) and whose text is the old name, so an alias and `Self` keep their names; F2 on an import alias renames it in its own file only; `prepareRename` refuses with a message a position with no record, a keyword, a module name, a record with no target, a group with a member outside the local root (a `.cove` file under `<project>/source`, or under a single file's directory), `main` as a function and a target with no declaration record; a new name must be an identifier as the lexer reads one, not a keyword of the index and without `__`; the proposed text is checked before editing, with `cove check --index --unsaved` in each build, and the rename refused when a check prints no index, reports an error that no current diagnostic of its file has, as it is or with the new name written back as the old (a whole word inside a message's quoted names), leaves an edited place without a record naming the group, or gives a record spelled like the new name, which no edit made, the group as target; a refactoring is refused in a workspace not trusted, where no check runs; the indexes must first have read every local file they hold as it is now, else both builds are checked through `checkNow`, and a refusal follows when they still have not; the shared pieces (`localRoot`, `isLocal`, `nameError`, `isExact`, `currentIndexes`, `proposedTexts`, `checkProposed`, `newErrors`, `workspaceEdit`) live in `refactor.js` for the later refactorings; no compiler support for renaming.

## Known gaps

- Rename: only files that the indexes of the cursor file's targets hold are edited, so a file under `source/` that nothing imports, and a single file's sibling that imports it, which only its own check holds, keep the old name; a same-scope clash that `cove check` does not report and that moves no binding (a second local of one name in one block) is left to the C compiler; C code using a renamed declaration's generated C name (`geo__twice`) breaks, which `[[export("c")]]` avoids; attribute arguments, comments, doc comments and strings are not edited; a rename waits for the checks of both builds, about twice the time of one check; an error that only the build checked last does not report counts as new, as VS Code keeps one build's diagnostics per file, so such a rename is refused until the next check of that build; a message with a possessive apostrophe before a quoted name (`a vector's lanes … '…'`) pairs its quotes wrongly, so that name is not written back, and such an error that quotes the renamed name can count as new.
