# Enum types

Each enum's underlying type is recorded once, on its tag, and every rule reads it: a fixed type as written, any other the one that the C compiler the build uses chooses, which Cove asks; an enumeration constant's own type is the compiler's too. Rules: [spec 7.4](../../docs/spec.md#74-lowering), [7.13](../../docs/spec.md#713-exact-parameters).

## Decisions

- One integer model (2026-12-01, the user's decision): each enum's underlying type is recorded once, on its `TagInfo`, and integer promotion, the usual arithmetic conversions, the constant evaluator and `[[exact]]` all read it. A fixed type is the one written; for any other, Cove asks the C compiler that the build uses, the only exact source, as gcc and clang differ (beyond 64 bits) and flags change the choice (`-fshort-enums`). Where Cove cannot ask, it says that it cannot tell.
- Under the cornerstones (2026-12-02, the coordinator's revisions of the plan): a C compiler that cannot be asked gives one warning, not an error, since every other check stays exact and only what depends on the enums' types cannot tell; an enumeration constant's own type follows the configured compiler, asked in the same question, since clang before 20 types a constant that fits `int` as `int` where C23 6.7.2.2 and gcc give it the enum's type.

## Plan choices

Plan choices, not the user's and open to change (`plans/implemented/enum-integer-model.md`): the compiler is asked about every enum without a fixed type and every header enum, a fixed one included, in one `-fsyntax-only` run per round before type checking, kept in `cove-c-enums.cache`; a header enum by its name in the C of the first module that read its file, a Cove enum by its values and attributes after the prelude alone; the question is a typedef and one `_Static_assert` per candidate integer type through a pointer, and one per constant that fits `int` in an enum with a value outside `int`, the only constants whose type can differ from C23's; rounds, since a Cove enum's value may need another enum's type; a header enum without a name asked through `__typeof__` of a constant outside `int`, whose type is the enum's or, in clang 18, its underlying type; answers without a type kept as well; Cove cannot tell the type of a header enum without a name, a typedef or a constant outside `int`, of a Cove enum with a value it does not evaluate, and of an enum the compiler rejects; a constant the compiler could not be asked about has the unknown type; a header enum's constant outside `int` has the enum's type, C23's, where libclang gives the enum's underlying type, as clang 18 does, which C cannot tell from it; what a round computes with the types still open, values, declared types and expressions' types, is forgotten at its end, and fixed types written through `typeof` are lowered again each round until they are known; an enumerator its fixed type does not hold is a Cove error (C23 6.7.2.2).

## Known gaps

None of this plan's own; the cases Cove cannot tell are rules of spec 7.4.
