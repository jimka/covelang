# Enum types

Each enum's underlying type is recorded once, on its tag, and every rule reads it: a fixed type as written, any other the one clang chooses with the build's flags, which Cove asks libclang; an enumeration constant's own type is C23's. Rules: [spec 7.4](../../docs/spec/7-4-lowering.md), [7.13](../../docs/spec/7-13-exact-parameters.md).

## Decisions

- One integer model (2026-12-01, the user's decision): each enum's underlying type is recorded once, on its `TagInfo`, and integer promotion, the usual arithmetic conversions, the constant evaluator and `[[exact]]` all read it. A fixed type is the one written; for any other, Cove asks the C compiler that the build uses, the only exact source, as gcc and clang differ (beyond 64 bits) and flags change the choice (`-fshort-enums`). Where Cove cannot ask, it says that it cannot tell. Since clang-only (2026-12-04): libclang is the C compiler's own implementation, so it answers (c-compiler.md).
- Under the cornerstones (2026-12-02, the coordinator's revisions of the plan): a C compiler that cannot be asked gives one warning, not an error, since every other check stays exact and only what depends on the enums' types cannot tell; an enumeration constant's own type follows the configured compiler, asked in the same question, since clang before 20 types a constant that fits `int` as `int` where C23 6.7.2.2 and gcc give it the enum's type. Since clang-only (2026-12-04): libclang is the C compiler's own implementation, so it answers, and a constant's type follows C23 6.7.2.2, which clang 20 follows too.

## Plan choices

Plan choices, not the user's and open to change (`plans/implemented/clang-only.md`, which replaced those of `plans/implemented/enum-integer-model.md`):

- A header enum's underlying type is read with its declaration, by `clang_getEnumDeclIntegerType` while the headers are read, and kept in the header cache; one declared and never defined has none.
- A Cove enum without a fixed type is asked of libclang when its type is first needed: `TypeTable::tag_type` calls the checker's `decide_enum` hook, which asks `CReader::ask` after the module's C file a typedef of the enum's values and attributes and a `_Generic` over pointers to the integer types from `bool` to `unsigned __int128`; the answer goes into `cove-c-macros.cache`. Every Cove enum with a body is decided in module order before the modules are checked, so no type is computed with an enum still open, and nothing is forgotten.
- An enum is taken from the open ones before it is asked, so an enum whose fixed type or values need its own type sees the unknown, and is reported where it is used.
- A Cove enum with a value Cove does not evaluate, or one libclang rejects, has a type Cove cannot tell, with the reason; so has one whose values the answer does not hold, as clang truncates values beyond every integer type, and a header enum that libclang warns of for that (`-Wenum-too-large`, c-compiler.md).
- Constants follow C23 6.7.2.2: with a fixed type, or a value outside `int`, a constant has the enum's type, else `int`; libclang's cursor type of a constant, other than `int` exactly then, tells the second, and a `:` token before `{` tells a fixed type, for which libclang has no API.
- An enumerator its fixed type does not hold is a Cove error (C23 6.7.2.2).
- The index shows each enumerator's value as spec 7.13 gives it, kept by `Checker::keep_enum_values` once the enum's type is decided, and "value unknown" with the reason where the checker does not evaluate one (`unknown_value`), the reason a `decide_enum` error gives too (`plans/implemented/module-and-trait-docs.md`, 2026-12-12).

## Known gaps

- None the spec does not decide; the cases Cove cannot tell are rules of spec 7.4.
