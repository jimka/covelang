# Architecture

How the Cove compiler works, stage by stage, with the functions and fields each stage uses. [CLAUDE.md](CLAUDE.md) has the summary, [docs/spec.md](docs/spec.md) the language, and [.agents/ssot/](.agents/ssot/README.md) the decisions and known gaps, by area. This page is the index: each stage has a page in `architecture/`, and the type checker has three. A change to a stage updates its paragraph there in the same change.

1. [Import pre-pass](architecture/1-import-pre-pass.md) (`src/modules/`): reads only the import and export lines of each file, finds the modules they name, and builds the module graph and the build order.
2. [Parser](architecture/2-parser.md) (`src/lex/`, `src/parse/`): lexes every module, then parses it in two passes, the top-level declarations before the function bodies. The page also covers the errors that stop no parse and what the parser records for the editor and the formatter.
3. [Declaration collection and name resolution](architecture/3-declaration-collection.md) (`src/sema/collect*.cpp`, `src/sema/resolve.cpp`, `src/sema/lookup.cpp`, `src/sema/names.cpp`, `src/sema/fixes.cpp`, `src/sema/impls.cpp`): gathers every module's declarations and impls, then binds each name, or reports it with a suggestion or an import that fixes it.
4. Type checker (`src/sema/check*.cpp`, `src/sema/types.h`): gives every expression a type and checks the rules that need one. It has three pages:
    - [Expressions, calls, conversions and statements](architecture/4-type-checker.md), with the order of the checks.
    - [Constants, macros and C names](architecture/4-type-checker-constants-and-c-names.md): constant values, enums, array lengths, macro calls, types Cove cannot tell, clashes with C declarations and unused imports.
    - [Generics, bounds, vectors and matrices](architecture/4-type-checker-generics-and-vectors.md): type arguments and their inference, generic impls, trait conformance and operator traits.
5. [Backend](architecture/5-backend.md) (`src/backend/`): prints each module as C, with the generic copies and instances it uses, then runs the C compiler, incrementally.
6. [C headers](architecture/6-c-headers.md) (`src/sema/c_*.cpp`): reads the headers that `import c` names through libclang, and asks libclang the questions of the other stages. The page also covers the caches of both.
7. [Driver](architecture/7-driver.md) (`src/main.cpp`, `src/project/`): the command line, the projects and the order of the stages. The page also covers `--watch`, `cove check` with its `--extract` and `--index`, `cove query` and `cove-mcp`.
8. [Tests](architecture/8-tests.md) (`src/sema/tests.cpp`, `src/project/test_runner.cpp`, `src/backend/mocks.cpp`): `cove test`, from the marks it finds to the verdict of each test, with mocks and benchmarks.
9. [Editor support](architecture/9-editor-support.md) (`editors/vscode/`, `tools/vscode/`, `tools/docs/gen_api.py`): the VS Code extension, file by file, and the generator of the API reference, which reads the same index.
10. [Formatter](architecture/10-formatter.md) (`src/format/`): `cove fmt`, which puts each item on a line of its own, adds blank lines and lays out the whitespace between tokens.
