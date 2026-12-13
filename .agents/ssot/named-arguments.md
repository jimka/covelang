# Named arguments

A call may name its arguments, `.name = value`, after the positional ones and in the parameters' order, and so leave out the defaults before a named one (spec 7.16).

## Decisions

Named arguments (user decisions, 2026-12-13, [research/default-and-named-arguments.md](../../research/default-and-named-arguments.md), its Decisions section, and decision 5 on the plan's first draft):

1. Named arguments are spelled `.name = value`, kept knowing that C3 moved from it to `name: value`. Not `name = value`, which is C's assignment.
2. Named arguments come in the order the parameters are declared; positional arguments first, then named ones; each parameter is given at most once.
3. A named argument to a trait's function uses the trait's parameter names, also where the call resolves to an impl's function on a concrete type.
4. Two plans: default arguments first ([default-arguments.md](default-arguments.md)), named arguments second.
5. Completion offers parameter names after `.` at the start of a call argument: the callee's parameters not yet given, in the order they are declared. Narrowed 2026-12-14, when the user had the review's advisories fixed: only those a name can take there without an error, up to the first parameter without a default.

## Plan choices

From plan named-arguments, not the user's and open to change:

- Only calls with a declaration take names: Cove functions called by name, as for defaults; not C functions, calls through pointers or function-like macros, whose arguments stay C's.
- Every parameter can be named; no positional-only mark such as Python's `/`. `self` is a keyword and never named.
- A named argument skips only defaulted parameters; a parameter left out without a default is default-arguments' error.
- A name no parameter has is noted at the declaration (`'indent' is declared here`) rather than listing the parameters.
- A trait impl's function is called by its trait's declaration (`declaration_of`) for names, `[[exact]]` and defaults alike; a function the trait does not declare, or declares with or without `self` or with another number of parameters, which trait conformance reports, keeps its own, so a call names, counts and offers the parameters its function has.
- A named argument without a declaration is an error, except where the callee's own error left it untyped (the unknown type without a reason or spelling), which gets no second error.
- An `[[exact]]` parameter's error names a named argument as written, `argument '.b' of 'same'`; a positional one keeps its number.
- Default-arguments' `place_arguments` is extended by `name_arguments`; the conversion loop and `called_functions` read each argument's position through `Expr::argument_position`. A call with names that passes too few is not counted but placed, so it gets the error naming the parameter it leaves out, as a call with defaults does; a call with too many is counted, and a miscounted call with names is not converted. Each error among a call's names is reported, the names after it going on from the last good one.
- A named argument not finished, no name or no `=` before `)` or `,`, is reported (`report_missing`) and kept with an empty `MacroTokens` value; its call is neither counted nor placed.
- Completion offers the parameters after the previous argument's, up to the first without a default, and before the next name's, from the checker's `ArgName::offered` through the index's `argument` lines at the `.`, each with the parameter's type in the function called, `Self` substituted; a name in error before it does not stop it.
- The index records a named argument as a `use` of its parameter with access `write`, so rename edits it, with the type the parameter has at the call (`ArgName::type`), `Self` substituted.
- Change Signature writes every argument after a named one named, and still refuses functions with defaults.
- `sort_stable_with`'s `alloc`, before its comparator, defaults to `nullptr`, left out by naming `compare`.
