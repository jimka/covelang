# Default arguments

Any parameter of a function at file scope or in an inherent impl may have a constant default; a call by name that leaves the parameter out passes it, filled in where the call is compiled (spec 7.15).

## Decisions

Default arguments (user decisions, 2026-12-13, [research/default-and-named-arguments.md](../../research/default-and-named-arguments.md), its Decisions section):

1. A default is a constant, not an expression evaluated at each call.
2. std's 18 public functions whose last parameter is `const Allocator *alloc` default it to `nullptr`, and ROADMAP.md's principle 5 reads "null and left out meaning the heap" ([memory.md](memory.md)).
3. Two plans: default arguments first, named arguments second.
4. Any parameter may have a default, not only trailing ones. A call by position fills the parameters in order, and every parameter it leaves out must have a default, else it is an error naming that parameter; named arguments can then leave out a defaulted parameter before one without a default by naming a later one.

## Plan choices

From plan default-arguments, not the user's and open to change:

- Where: functions declared at file scope and in inherent impls, generic ones included, without `...` or `...args`; none in traits, trait impls, function pointers, typedefs, type names or block-scope declarations.
- `least`, the count a call must reach, counts the parameters without a default, so the count error admits a call by position that the left-out error then rejects (`gap(5)` with `int gap(int a = 1, int b)`); one count serves both plans.
- One placing step, `place_arguments`, which the named-arguments plan extends; it records the parameters left out in `CallDetails::filled`, one slot per parameter after `self`, null for the next written argument; the printer reads each default's `Param::default_arg` when it prints, after every module is checked.
- `sort_stable_with`'s allocator defaults to `nullptr`, left out by naming `compare` (plan named-arguments).
- The constant forms: a literal under parentheses and unary `+` and `-`, a string literal without macro names, `nullptr`, or an integer constant expression `constant_value` knows.
- A default is checked by spec 7.13's rule whether or not its parameter is `[[exact]]`, the messages taking their names from `ExactNames`, `the default` where an argument's say `the argument`; no rule of its own for type parameters.
- A default without a value: one that holds a name nothing declares, which `report_names` reports as not declared (`holds_undeclared`: a name for which `c_name_answer` gives `CAnswer::Unknown`), gets that error only, under any operator of an expression and in a compound literal's initializer (a name in a type operand, as in `alignof(nosuch_t)`, also gets `no constant whose value Cove knows`, as `holds_undeclared` walks no types); one C gives none (`constant_value`'s `Undefined` or `Implementation`) gets 7.13's message from `report_no_value`, which `fits_as_constant` calls too; any other that `passed_default` leaves null (`None`, or `Unevaluated`, whose value Cove cannot pass) is `no constant whose value Cove knows`, with the reason in parentheses where Cove cannot tell the constant's type (`untold_constant_type`), as for an enum whose underlying type it cannot tell. So every null `default_arg` gets exactly one error, and the printer, which runs only after an error-free check, never meets one.
- A literal prints as written and any other integer constant as its value (`c_integer_text`, the least `long` as `(-9223372036854775807 - 1)`, as C's `LONG_MIN`), so a caller's C names nothing it cannot see; a printed default carries no line mark.
- A string literal is a default only for `Str` or a pointer to const.
- No `{}` default.
- `parse_int` and `parse_uint` default their base to 10.
- VS Code's Change Signature refuses a function with defaults (`changeSignature` in `signature.js`).

## Known gaps

- Hover on a parameter shows its declaration without its default; the function's hover shows it.
- A block-scope declaration of a function hides its file-scope defaults, as C's would (`gap:block-declaration-hides-defaults`).
