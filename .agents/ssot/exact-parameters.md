# Exact parameters

`[[exact]]` on a parameter: its argument has its type, a constant fits by value; `std::test`'s three value checks use it; calls through pointers are unchecked.

## Decisions

Checked test conversions (2026-11-30, user decisions): `std::test`'s checks must not silently convert their arguments, so that comparing an `int` with a `uint8_t`, or a value that changes on conversion, cannot pass by accident; the rule moves from the C compiler's warning pragmas into Cove's own type checker, as a Cove error at the argument, for every case, and the pragmas are dropped. The accuracy series (2026-11-30) decides every open point: accurate information, missing information made available by restructuring, simple holistic code.

- No slice conversion for an exact argument (2026-12-11, user decision): an array or a `Slice<T>` passed for an `[[exact]]` slice parameter is an error unless it has the parameter's type; the conversion of a string literal to `Str` stays, as `equal_text` relies on it (spec 7.13).
- An `[[exact]]` `Str` parameter takes a string type's view, as it takes a literal (user decision, 2026-12-23, plan `str-argument-conversion`).
- A constant of the parameter's own type passes (2026-12-17, user decision, "keep the `[[exact]]` own-type pass"): a constant whose value Cove does not evaluate passes when it has the parameter's own type, which converts to nothing whatever its value (rule 3), as `SIZE = sizeof(struct Hidden)` with a `struct Hidden` whose layout Cove cannot tell for an `int` parameter; of another type it stays a cannot-tell error, since a type-only error would be wrong for an enum-typed constant whose value the parameter's type holds (`plans/implemented/enum-underlying-from-libclang.md`).
- The index and `[[exact]]` use the value libclang gives for an enumerator Cove does not evaluate, as 4 for `sizeof(int)` (2026-12-26, user decision, "Sure, for now", so open to change; `plans/implemented/told-enumerator-values.md`). Every reader of an enumerator's value takes it, as one place gives it. It is refused where the question is inexact (`MacroQuestion::told_exactly`) or clang takes the value for no constant. A Cove struct's size is told too, as the question writes the struct with its layout (2026-12-26, user decision, "Go with recommended answers"; plan `cove-sizes-in-enums`).

## Plan choices

Plan choices, not the user's and open to change (`plans/implemented/checked-test-conversions.md`): a general attribute `[[exact]]` rather than a rule for `std::test` only or for every generic parameter; no conversion is allowed, not even one that keeps every value; constants judged by value, by one evaluator of C23's integer constant expressions (`Checker::constant_value`) that is Known, None, or why a constant has no value (undefined, the implementation's, not evaluated by Cove), each with its own error, which also serves index designators and vector lanes; `char` holding 0 to 127 and `long double` what `double` holds, so a test compiles alike on every 64-bit target; an enum computing as its underlying type ([enum-types.md](enum-types.md)); object-like macros and header enumeration constants valued by libclang's `clang_Cursor_Evaluate` on the type probe; `sizeof` and a pointer difference typed as LP64's `size_t` and `ptrdiff_t`; integer literals typed by C23 6.4.4.2 and enumerators by 6.7.3.3; a string literal converting to `Str` where each argument meets its parameter (`check_call_arguments`); a trait and its impls marking the same parameters; a cannot-tell error, not silence, for an argument whose type or value Cove does not know.

From plan default-arguments: a parameter's default is checked by the same rule; the messages take their names from `ExactNames`.

From plan named-arguments: a call of a trait impl's function reads the trait's declaration (`declaration_of`), which marks the same parameters.

## Known gaps

- An enumerator only libclang evaluates has clang's value, the program's, also where C leaves a step in it to the implementation or, for a shift into the sign bit, undefined: `(int)(sizeof(int) * 1000000000u)`, `sizeof(int) == 4 ? -8 >> 1 : 0`, `(int)sizeof(int) << 29`. The same step in a constant Cove evaluates is an error.
- Exact parameters: a header's object-like macro whose expansion overflows, `#define BAD (INT_MAX + 1)`, has the value clang's evaluator gives it, the wrapped one, while the same expression written in Cove has no value; the C compiler warns about the overflow where the macro is used.
- The limits that are rules of spec 7.13, not gaps: calls through function pointers are not checked, `(*f)(x)` included; constants outside the evaluator, such as `sizeof`, are judged by their type, and a cast of one Cove does not evaluate decides by its type, so `(int)N` passes an `int` parameter; `char` holds 0 to 127 and `long double` what `double` holds; an argument whose type or value Cove does not know is a cannot-tell error that a cast answers, except a constant without a value Cove evaluates that has the parameter's own type, which passes by rule 3 (a user decision above); qualifiers below the top level are left to the C compiler.
