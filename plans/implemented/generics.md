# Generics, Part 1 — Implementation Plan

## Overview

Cove gets generic functions and generic structs with explicit type arguments, lowered by monomorphization: one C copy per list of type arguments.

```
T max<T>(T a, T b, bool (*less)(T, T)) { return less(a, b) ? b : a; }
struct Stack<T> { T items[4]; size_t count; }

Stack<int> s = {};
int m = max<int>(3, 5, less_int);
```

This is part 1 of 2. Part 2 adds trait bounds, operator traits (`Eq`, `Ord`, `Add`, …), impls on built-in types and impls on generic structs. This plan builds the shared machinery: type parameters, type arguments, semantic substitution, generic bodies checked once against an opaque `T`, and copies found while the C is printed.

The work touches the parser (`src/parse/`), collection, resolution and the type checker (`src/sema/`), and the C backend (`src/backend/`, with one new file pair `src/backend/instances.{h,cpp}`). The spec gets a new section 8, "Generics"; "Open questions" becomes section 9.

**Size budget (hard).** About 690 lines of code in `src/`, about 1,050 with this repo's doc comments and blank lines (per-file estimate in [Addendum: Size estimate](#addendum-size-estimate)). Limits for `git diff --shortstat main -- src/`: **at most 1,150 insertions and at most 1,100 lines of net growth.** If the implementation passes either limit, stop and report instead of trimming by special cases.[^budget]

---

## Decisions

### Made by the user

- **Monomorphization** (2026-11-12): one C copy per list of type arguments, never type erasure or `void *`. Performance is the priority for Cove and its standard library: a caller pays only for what they use.
- **Scope of generics** (2026-11-12): generic functions and generic structs, explicit type arguments, trait bounds (bounds are part 2). Type inference, integer parameters (`Array<T, 16>`), specialisation and default type arguments are deferred, and must stay addable later without breaking code.
- **Call syntax `f<int>(x)`** (2026-11-21), not `f::<int>(x)`. The parser therefore knows which names are generic functions, and `List<List<int>>` splits its `>>`.
- **Bodies checked once** (2026-11-21), against their bounds as in Rust, not per copy as in C++. With no bounds in part 1, a body may only do with a `T` what works for every type: copy it, assign it, take its address, `sizeof`, pass it and return it. Operators on a `T` come with part 2's operator traits.
- **Impls on built-in types are allowed** (2026-11-21), in part 2.
- **A `static` copy in each module that uses it** (2026-11-21), so the C compiler can inline without LTO and adding a use recompiles only that module. A generic function may not have `static` locals (as `[[inline]]` copies already reject them), and the spec says that the address of a copy can differ between modules.

The user accepted each of the following defaults on 2026-11-21:

1. **Generic impls move to part 2** (`impl<T> List<T> { … }`, `List<int>::new()`, impls on instances).[^impls-part2] Part 1 rejects an impl on a generic struct with an error that suggests a generic function taking a `List<T> *`.
2. **Typedefs are transparent in type arguments:** `Stack<size_t>` is `Stack<unsigned long>` on LP64, and `Stack<Index>` with `typedef int Index;` is `Stack<int>`. Qualifiers count: `Stack<const int>` is a different type.
3. **A conversion between a `T` and any other type is an error in a generic body** (`T x = 0;`, `int n = t;`), as part of checking once.
4. **Spec numbering:** generics become section 8 and "Open questions" becomes section 9.
5. **A new instance struct changes `cove_types.h`**, so every module recompiles, as for any new Cove type. A new function copy changes only its module's `.c`.
6. **An inline copy that calls a generic stays an error in this plan, to be lifted in part 2** (2026-11-21). In part 2, a header that holds an exported `inline` function's copy, or an `[[inline]]` callee's, also holds the generic copies it calls, so thin std wrappers over generic containers can be inlined.

**Ordering note (a proposal, not a user decision):** plans/documentation-set.md is proposed to be implemented first. If it is, it moves the tour's cheat sheet into `docs/from-c.md` and adds `docs/rationale.md`, and [Documentation Impact](#documentation-impact) applies to the documents as that plan leaves them: the cheat-sheet rows below go to `docs/from-c.md`'s table, generics also get a `## Generics` section in `docs/rationale.md` and a README bullet, and the tour's section numbers follow the new layout.

---

## Architecture Decisions

### Type parameters are a new semantic kind, `SemKind::Param`

A use of `T` lowers to one interned `SemType` per `TypeParam`, kind `SemKind::Param`. The closest precedent, the `Self` placeholder of trait declarations ([types.cpp:318](src/sema/types.cpp#L318)), is a placeholder `TagInfo`. A tag would make member lookup, auto-deref and `is_record` treat `T` as a struct, so `T` gets a kind of its own, which every existing helper already treats as "not arithmetic, not a record, not a pointer".[^param-kind]

### An instance struct is a `TagInfo` keyed by generic and arguments

`TypeTable::instance_tag(generic, args)` returns one `TagInfo` per generic struct symbol and list of argument types, as `TypeTable::c_tag` ([types.cpp:347](src/sema/types.cpp#L347)) interns C tags by kind and name. The instance's `def` is the generic's definition, its `sym` the generic's symbol, and `type_args` its arguments. Its fields are the generic's fields with the arguments substituted (`TypeTable::instance_fields`). Pointer identity stays type identity, so `same_type`, member lookup, `compose` and designated initializers work on instances unchanged.

### Bodies are checked once with `T` opaque

The checker checks a generic body once, with each `T` as its `Param` type, and rejects what does not work for every type (table in [Expected Behaviour](#a-generic-body-may-do-with-a-t)). Everything the checker records on the AST (`auto_derefs`, `composed_path`, `method`) then holds for every copy, because none of it can depend on `T`. This is the decision the user made; part 2 attaches bounds to `TypeParam` and replaces the rejection with a lookup in the bound (see [Extension points for part 2](#extension-points-for-part-2)).

### Copies are found while the C is printed

The backend finds what to copy by printing. A new `Instances` registry ([src/backend/instances.cpp](src/backend/instances.cpp)) is active during emission. When the printer prints a name with type arguments, it substitutes the type arguments of the copy being printed, registers the result, and prints its C name. Printing a function copy can register more copies, so each module's copies are printed in a loop until no new one appears. No separate instantiation pass and no per-declaration use lists are needed.[^discovery]

The printer is a set of free functions with no context parameter ([c_printer.cpp:21](src/backend/c_printer.cpp#L21)), so `Instances` is reached through one process-wide pointer that `emit_program` sets and clears. This is a new pattern: threading a context through the printer's thirty functions would cost far more lines.[^global-context]

### Function copies follow `[[inline]]` copies; instance structs go in `cove_types.h`

A function copy is `[[maybe_unused]] static`, in the `.c` of each module that uses it: the head is built like `inline_copy_head` ([c_printer.cpp:396](src/backend/c_printer.cpp#L396)), its prototype comes before the module's own code, and its definition after it. The copy rules reuse `copy_blocker` ([check_inline.cpp:29](src/sema/check_inline.cpp#L29)): no non-const `static` local, and an exported generic may not use a `static` name of its module. An instance struct is defined once in `cove_types.h`, ordered by `TypeOrder` ([emit_c.cpp:114](src/backend/emit_c.cpp#L114)) among the Cove type definitions by by-value dependency, like any type.

### C names append the mangled type arguments

A copy's C name is the generic's C name, then `__` and each argument's mangled form (table in [Expected Behaviour](#c-names-of-copies-and-instances)). This follows the `__` scheme of spec 3.6 and the per-function `__ret` struct precedent (spec 7.4). A clash between two instances is left to the C compiler, as a clash of a `__ret` tag already is (CLAUDE.md, known gaps).[^clash]

### Type arguments print through `typeof` unless they are a plain specifier

In a copy, `T` prints as its argument's C spelling, made from the argument's semantic type: bare for an unqualified builtin, struct, union or enum, else `typeof(<type name>)` (table in [Expected Behaviour](#how-t-prints-in-a-copy)). C23 `typeof` keeps declarator syntax right for a pointer or function-pointer `T` and for `const T`.

### Where a type argument may be written

The parser parses `<…>` after any type name in a type context, because `<` can never follow a type name in C. After a name in an expression, it parses `<…>` only when the name denotes a generic function (`TypeOracle::names_generic_function`) and no local hides it. Pass 1 knows the C headers only, so a file-scope declaration reads an unknown name before `<` as a type, as it already reads unknown names at the start of a declaration ([parser.h:28](src/parse/parser.h#L28)).

### Extension points for part 2

- **Bounds** attach to `TypeParam` (one struct in [ast.h](src/parse/ast.h)), parsed in `Parser::parse_type_params`.
- **A body is checked against its bounds** in `Checker::reject_type_parameter` and `Checker::check_type_parameter_conversion` ([check_expr.cpp](src/sema/check_expr.cpp)): part 2 looks the operator up in the parameter's bounds before rejecting it.
- **A type argument is checked against a bound** where `Checker::type_arguments` validates each argument ([check_type.cpp](src/sema/check_type.cpp)).
- **Impls on generic structs** remove the rejection in `collect_impls`; an instance's `sym` already points at the generic symbol, so `lookup_impl_member` finds the generic's impls. A method copy is registered through `Instances` like a function copy, keyed by the method's symbol and the receiver instance's arguments.
- **Impls on built-in types** need a symbol per built-in type; `SemType` and `Instances` do not assume a type argument is a struct.

---

## Public API

### Language (spec 8)

```
// 8.1 generic function: type parameters after the name, file scope, with a body
T max<T>(T a, T b, bool (*less)(T, T)) { … }
static T id<T>(T x) { return x; }

// 8.2 generic struct: type parameters after the tag, file scope, with a body
struct Pair<A, B> { A first; B second; }

// 8.3 uses: explicit type arguments everywhere
Pair<int, Pair<int, double>> p = box::pair_of<int, Pair<int, double>>(1, q);
typedef Stack<Vec2> Path;
int (*fp)(int, int, bool (*)(int, int)) = &max<int>;
```

### AST (`src/parse/ast.h`)

```cpp
/** A type parameter of a generic function or struct (spec 8.1, 8.2). Part 2 adds its bounds here. */
struct TypeParam {
    Ident name;
};

struct LocalRef {        // existing
    const TypeParam *type_param = nullptr;  // new: a type parameter of the enclosing generic declaration
};

struct NamePath {        // existing
    std::vector<Type *> type_args;                 // new, parser: `<int, Vec2>` after the name, empty if none
    std::vector<const SemType *> type_arg_types;   // new, type checking: the arguments lowered, Param types inside a generic
};

struct TagDecl {         // existing
    std::vector<TypeParam> type_params;  // new: a generic struct's parameters (spec 8.2)
};

struct Decl {            // existing
    std::vector<TypeParam> type_params;  // new: a generic function's parameters (spec 8.1)
    Ident generic_use;                   // new, type checking: the first generic function its body names
};
```

### Parser and oracle

```cpp
class TypeOracle {       // parser.h, existing
    /** True if `name` names a generic function at file scope: in `module` if that is not empty, else unqualified. */
    virtual bool names_generic_function(std::string_view module, std::string_view name) const = 0;
};

struct DeclaratorName { std::vector<TypeParam> type_params; };  // parser_internal.h, new field

// Parser, new private members
bool at_generic_function(size_t ahead) const;
std::vector<TypeParam> parse_type_params();
std::vector<Type *> parse_type_args();
void close_angle();
void check_generic_declaration(const Decl &decl, DeclContext ctx) const;
bool _split_greater = false;  // the `>>` at the cursor has had its first `>` consumed
```

### Symbols and semantic types

```cpp
// symbols.h, Symbol
const std::vector<TypeParam> *type_params() const;  // a generic function's or struct's parameters, else null
bool is_generic() const;

// types.h
enum class SemKind : uint8_t { Unknown, Builtin, Nullptr, Pointer, Array, Function, Tag, Results, Param };
struct SemType { const TypeParam *param = nullptr; };          // new field, for Param
struct TagInfo { std::vector<const SemType *> type_args; };    // new field: non-empty for an instance

/** Type arguments in place of type parameters (spec 8.5). */
using Substitution = std::unordered_map<const TypeParam *, const SemType *>;
Substitution bind_type_params(const std::vector<TypeParam> &params, const std::vector<const SemType *> &args);

class TypeTable {
    const SemType *type_param(const TypeParam &param);
    TagInfo &instance_tag(const Symbol &generic, std::vector<const SemType *> args);
    const SemType *substitute(const SemType *type, const Substitution &substitution);
    const std::vector<Field> *instance_fields(TagInfo &instance);  // null while the generic's fields are unbuilt
};
```

### Backend

```cpp
// emit_c.h: the program becomes mutable, since printing interns instance types
bool emit_program(Program &program, const std::string &out_dir, std::vector<std::string> &c_files);

// c_printer.h
std::string members_text(const TagDecl *tag, int indent);                     // was private
std::string generic_copy_head(const Decl &function, const std::string &name); // `[[maybe_unused]] static …`

// instances.h (new)
struct FunctionCopy {
    const Symbol *generic = nullptr;
    std::vector<const SemType *> args;
    std::string c_name;
};

class Instances {
public:
    explicit Instances(TypeTable &types);
    void start_module();
    std::string name_text(const NamePath &path, bool as_type);
    TagInfo &struct_instance(const NamePath &path);
    void note_struct_types(const SemType *type);
    std::string type_parameter_text(const TypeParam &param);
    std::string struct_name(const TagInfo &instance) const;
    const std::vector<FunctionCopy> &functions() const;
    const std::vector<TagInfo *> &structs() const;

    class Scope {  // the substitution of one copy or instance while it prints
    public:
        Scope(Instances &instances, Substitution substitution);
        ~Scope();
    };
};

void set_active_instances(Instances *instances);
Instances &active_instances();
```

---

## Internal Structure

### Substitution (`TypeTable::substitute`)

```cpp
// Param        -> the bound argument with the parameter's qualifiers added; unbound parameters stay
// Pointer      -> with_quals(pointer_to(substitute(base)), quals)
// Array        -> array_of(substitute(base))
// Function     -> function(substitute(result), each parameter substituted, variadic)
// Tag instance -> with_quals(tag_type(instance_tag(*tag->sym, each argument substituted)), quals)
// anything else stays
```

`instance_tag` names the tag for messages `struct Pair<int, double>`: `make_tag(TagKind::Struct, generic.name + "<" + described arguments joined by ", " + ">", generic.tag_def)`, then sets `sym` and `type_args`. `instance_fields` returns null until the generic's own `TagInfo` (`tag_for_symbol(generic)`) has built fields, then builds the instance's once: each generic field with `substitute(type, bind_type_params(def->type_params, type_args))`.

Rule for every later reader of `TagInfo::sym`: an instance's `sym` is the generic's symbol, so code that maps a tag back through `sym` checks `type_args` first. Part 1 has no such path, because generic structs have no impls.

### `Instances`

```cpp
TypeTable &_types;
Substitution _substitution;                     // the copy or instance being printed; empty for module code
std::vector<FunctionCopy> _functions;           // this module's, in the order found; cleared by start_module
std::set<std::pair<const Symbol *, std::vector<const SemType *>>> _function_keys;
std::vector<TagInfo *> _structs;                // the program's, in the order found
std::unordered_set<const TagInfo *> _struct_set;
```

- `name_text(path, as_type)`: substitute each of `path.type_arg_types` with `_substitution`. For a tag, register `instance_tag(*path.sym, args)` and return `struct <struct_name>` (or the bare name when `!as_type`). For a function, register the copy and return its C name.
- Registering a function copy or a struct instance also registers every instance inside its arguments (`note_struct_types`). It first checks the nesting depth of the arguments: more than `MAX_TYPE_ARGUMENT_DEPTH` (32) levels of pointers, function types and instances reports error E1 at the generic's name and registers nothing.[^depth]
- `type_parameter_text(param)`: the bound argument's spelling, bare or through `typeof` (see the table below).
- The private `spelled(type, inner)` builds a C type name from a `SemType` like `declarator_text` builds one from a `Type`. The private `mangled(type)` builds the C-name part. Both are in the tables of [Expected Behaviour](#expected-behaviour).
- `Scope` saves `_substitution`, installs its own, and restores the old one when destroyed.

### Emission order in `emit_program`

```
Instances instances(program.types); set_active_instances(&instances);
for each module: header text, then source text (both in memory)
order = TypeOrder(instances, program.types).compute(program)    // registers instances that type definitions name
types = emit_types_header(program, order, instances)
set_active_instances(nullptr)
if errors: return false; else create the directory and write every file as today
```

The types header is printed last because module code and headers register the instances it must define. `TypeOrder` registers every instance that a Cove type definition or an instance's fields name, behind a pointer or not, so printing `cove_types.h` registers nothing new.

### A module's `.c`

```
banner, own header, import_includes, copy includes   // head; printed last, since copies decide the includes
static declarations (emit_declarations, statics)
copy prototypes                                     // [[maybe_unused]] static <head>;  each under its Scope
module code                                         // printed first, into its own CWriter
copy definitions                                    // printed second, in a loop while _functions grows
```

Each part is printed into its own `CWriter` and the texts are joined. `CWriter::sync` emits a `#line` at its first call ([c_statements.cpp:281](src/backend/c_statements.cpp#L281)), so joined parts keep correct line mapping. The `.c` is empty, as today, when module code and copy definitions are both empty.

"Copy includes": for each copy, the header of the generic's module and of the modules it imports and their re-exports (what `import_includes` gives that module), each once and not already included. A copy can call any exported function of its generic's module, and a copy of a nested generic call comes from a module this one may not import.

### `TypeOrder` with instances

- Nodes are `const DeclGroup *` or `TagInfo *` (instances). `_state` is keyed by `const void *`; the result becomes `std::vector<TypeDefinition>`, `struct TypeDefinition { const DeclGroup *group = nullptr; TagInfo *instance = nullptr; };`.
- Dependencies become `struct TypeDeps { std::vector<const Symbol *> symbols; std::vector<TagInfo *> instances; };`, passed where `std::vector<const Symbol *> &deps` is passed today.
- In `collect_type_deps`, a `Named` type with `type_arg_types`: unless the walk is inside a generic definition (`_in_generic`), `instances.struct_instance(path)` registers it, and it is a dependency when not behind a pointer.
- `compute` visits the groups as today, then every registered instance, in a loop over `instances.structs()` by index, since visiting registers more.
- Visiting an instance: with `_in_generic` set, collect the symbol dependencies of its generic's members (`collect_tag_deps(def)`: Cove typedefs and tags they name, enum constants in array sizes). Then, for each of `types.instance_fields(tag)`, call `note_struct_types(field.type)` and add value dependencies from the type: a Cove tag (its symbol), an instance, or an array of either. A by-value cycle reaches a node in state `Visiting` and is reported as today.

---

## Ordered Implementation Steps

Each step names a cheap check. `make` (clang-tidy as an error gate) must pass after steps 4, 8, 12 and 16.

### Parser

1. **AST fields** in [src/parse/ast.h](src/parse/ast.h): add `TypeParam` (before `LocalRef`), `LocalRef::type_param`, `NamePath::type_args` and `NamePath::type_arg_types`, `TagDecl::type_params`, `Decl::type_params`, `Decl::generic_use`, each with a doc comment as in Public API. Check: `make` compiles.

2. **Oracle** in [src/parse/parser.h](src/parse/parser.h): add `TypeOracle::names_generic_function`. Implement `ModuleTypeOracle::names_generic_function` in [src/sema/collect.cpp](src/sema/collect.cpp) beside `names_type` ([collect.cpp:467](src/sema/collect.cpp#L467)): unqualified, `find_unqualified` gives a generic function; qualified, any of `exported_declarations` is a non-static generic function. Add `Symbol::type_params()` and `Symbol::is_generic()` beside `Symbol::is_type()` ([collect.cpp:11](src/sema/collect.cpp#L11)): a function's `decl->type_params`, a tag's `tag_def->type_params`, null when absent or empty. Make `Symbol::is_exported_inline()` ([collect.cpp:19](src/sema/collect.cpp#L19)) false for a generic. Check: `grep -n names_generic_function src -r` shows the declaration, the override and nothing else yet.

3. **Type parameters** in [src/parse/parse_decl.cpp](src/parse/parse_decl.cpp):
   - `parse_type_params()`: after `<`, one or more `expect_declared_name("a type parameter name")` separated by `,`, then `expect(">", "to close the type parameter list")`. A repeated name is fatal (P5).
   - `parse_declarator` ([parse_decl.cpp:918](src/parse/parse_decl.cpp#L918)): when `mode == DeclaratorMode::Named` and `<` follows the name, store `parse_type_params()` in `out.type_params`, push a scope declaring each as a type name, parse the suffix, pop the scope.
   - `parse_init_declarator` ([parse_decl.cpp:344](src/parse/parse_decl.cpp#L344)): move `name.type_params` into `decl->type_params`, and at the end call `check_generic_declaration(*decl, ctx)`. Its fatal errors, in order: not `DeclContext::TopLevel`, not a function, or a typedef → P1; `group->base->kind == TypeKind::Results` → P3; `decl->has_va_param()` → P4; no body → P2 (messages in [Expected Behaviour](#errors)).
   - `parse_tag_specifier` ([parse_decl.cpp:754](src/parse/parse_decl.cpp#L754)): when `<` follows the tag name, a union or enum is fatal (P6), else store `parse_type_params()` in `tag->type_params`; then `{` must follow, else fatal P7.
   - `parse_struct_body` ([parse_decl.cpp:796](src/parse/parse_decl.cpp#L796)): push a scope declaring `tag->type_params` as type names around the members.

   Check: `cove emit` on `T id<T>(T x) { return x; }` parses (it fails later in resolution until step 7).

4. **Type arguments** in [src/parse/parse_decl.cpp](src/parse/parse_decl.cpp), [src/parse/parser.cpp](src/parse/parser.cpp) and [src/parse/parse_expr.cpp](src/parse/parse_expr.cpp):
   - `parse_type_args()`: after `<`, one or more `parse_type_name(true)` separated by `,`, then `close_angle()`.
   - `close_angle()`: at `>`, advance. At `>>` with `_split_greater` false, set it and do not advance: the first `>` is consumed. At `>>` with `_split_greater` true, clear it and advance. Otherwise `expect(">", "to close the type argument list")`.
   - `parse_explicit_type_specifier` ([parse_decl.cpp:727](src/parse/parse_decl.cpp#L727)) and `parse_compose_member` ([parse_decl.cpp:809](src/parse/parse_decl.cpp#L809)): after the type's `parse_name_path()`, if `<` follows, `type->name.type_args = parse_type_args()`.
   - `at_generic_function(ahead)` in parser.cpp beside `path_names_type` ([parser.cpp:260](src/parse/parser.cpp#L260)): a qualified `m::f` asks the oracle; an unqualified name found in any local scope is not generic (a local hides it); otherwise ask the oracle with an empty module.
   - `parse_primary` ([parse_expr.cpp:306](src/parse/parse_expr.cpp#L306)): compute `at_generic_function(0)` before `parse_name_path()`, and if it is true and `<` follows, parse `name->name.type_args`.
   - `parse_function_body` ([parser.cpp:100](src/parse/parser.cpp#L100)): declare `function->type_params` as type names before the parameters.

   Check: `make`; then `cove emit` on a file with `Stack<Stack<int>> s;` in a body parses.

### Collection and resolution

5. **Collection** in [src/sema/collect.cpp](src/sema/collect.cpp) and [src/sema/collect_impls.cpp](src/sema/collect_impls.cpp): in `collect_decl`, a function declaration that merges with an existing symbol when either one is generic is a redefinition (`report_redefinition`). In `collect_impls` ([collect_impls.cpp:52](src/sema/collect_impls.cpp#L52)), a `target` that `is_generic()` reports C2 and is skipped; a typedef of an instance reaches the generic through `struct_behind`, so it is caught too. Check: an `impl Box { … }` on `struct Box<T>` fails with C2.

6. **Type-parameter scopes** in [src/sema/resolve.cpp](src/sema/resolve.cpp):
   - `is_local_type` ([resolve.cpp:14](src/sema/resolve.cpp#L14)) is also true for `ref.type_param`.
   - A helper `push_type_params(std::vector<TypeParam> &params)` pushes a scope and declares each as `LocalRef{.type_param = &param}`.
   - `resolve_definitions` ([resolve.cpp:78](src/sema/resolve.cpp#L78)): for a group whose one decl has type parameters, push them before `resolve_group` and pop after the body, so the return type, the parameters and the body see them.
   - `resolve_tag` ([resolve.cpp:233](src/sema/resolve.cpp#L233)): for a tag with type parameters, push them around its members. A generic tag that is not the definition its symbol collected (`tag->name.sym == nullptr || tag->name.sym->tag_def != tag`: block scope, or nested in a struct body) reports R4.

   Check: in `T id<T>(T x) { T y = x; return y; }` no "is not a type" error.

7. **Type-argument checks** in [src/sema/resolve.cpp](src/sema/resolve.cpp): add `resolve_type_args(NamePath &path)`. It resolves each of `path.type_args` with `resolve_type`, then compares them with `path.sym`'s `type_params()`: arguments on a name that is not generic → R1; a generic with no arguments → R2; a different count → R3. Call it after `resolve_type_name` in `resolve_base`'s `Named` case ([resolve.cpp:168](src/sema/resolve.cpp#L168)), and after `resolve_value_name` in `resolve_expr` ([resolve.cpp:676](src/sema/resolve.cpp#L676)). In `resolve_tag_reference` ([resolve.cpp:258](src/sema/resolve.cpp#L258)), a generic symbol named by `struct X` without a body reports R2. Check: `tests/diagnostics/generics_names` (step 18) passes once written.

### Semantic types and the checker

8. **Semantic types** in [src/sema/types.h](src/sema/types.h) and [src/sema/types.cpp](src/sema/types.cpp): add `SemKind::Param`, `SemType::param`, `TagInfo::type_args`, `Substitution`, `bind_type_params`, and the four `TypeTable` methods of Public API, with private maps `_type_params` (by `TypeParam *`) and `_instances` (by generic symbol and arguments). `describe_type` prints a `Param` as its qualifiers and name; `same_type` compares `param` for `Param`; `trait_types_match`'s switch ([types.cpp:114](src/sema/types.cpp#L114)) gets `case SemKind::Param: return a->param == b->param;`. Check: `make` (clang-tidy reports any switch over `SemKind` left without `Param`).

9. **Lowering** in [src/sema/check_type.cpp](src/sema/check_type.cpp) and [src/sema/check_internal.h](src/sema/check_internal.h):
   - Drop `const` from the parameters of `lower_type`, `lower_base`, `lower_named` and `name_type`, so lowering can record `type_arg_types`. AST fields are non-const pointers, so most call sites compile unchanged; make the rest (such as `check_composed_type(const Type &)`) take non-const.
   - `lower_named` ([check_type.cpp:73](src/sema/check_type.cpp#L73)): `path.local.type_param` lowers to `_types.type_param(*…)`, checked first. A `Tag` symbol that `is_generic()` lowers to `tag_type(instance_tag(*sym, args))` with `args = type_arguments(path)`, or to unknown when `args` is empty or its count differs from the parameters' (resolution has reported it).
   - `type_arguments(NamePath &path)`: lower each argument; the first one for which `unusable_type_argument` gives a reason reports K3 and returns empty; otherwise store the list in `path.type_arg_types` and return it.
   - `unusable_type_argument(const SemType *)` returns a reason or empty. It walks pointers, function results and parameters, and instance arguments, and rejects: an unknown type anywhere; a tag with `def != nullptr && sym == nullptr` anywhere (a block-scope or tagless struct, which no other module can spell); `_BitInt`, whose width `SemType` does not keep. At the top level only, it also rejects `void`, an array, a function, and an incomplete struct (`def == nullptr` and fields not built, or a Cove tag never defined).
   - `fields_of` ([check_type.cpp:170](src/sema/check_type.cpp#L170)): for an instance, build the generic's fields first (`fields_of(_types.tag_for_symbol(*tag.sym))`), then return `_types.instance_fields(tag)`.
   - `init_members` ([check_compose.cpp:246](src/sema/check_compose.cpp#L246)): substitute each member type for an instance (`bind_type_params(tag.def->type_params, tag.type_args)`).

   Check: `make`.

10. **Traversal** in [src/sema/check.cpp](src/sema/check.cpp):
    - `check_base_exprs` ([check.cpp:107](src/sema/check.cpp#L107)), `Named` case: when `type->name.type_args` is not empty, `check_type_exprs` each argument, then `lower_base(type)`, so every written instance records its `type_arg_types`, also where nothing else lowers the type (`sizeof(List<int>)`, an unused struct member).
    - `check_tag` ([check.cpp:142](src/sema/check.cpp#L142)): for a generic definition, `fields_of(_types.tag_for_symbol(*tag->name.sym))`, so the backend finds the generic's fields built.
    - `check_definitions` ([check.cpp:35](src/sema/check.cpp#L35)): after the body of a generic function, `check_generic_function(*decl)`.

    Check: `make`.

11. **Generic function names** in [src/sema/check_expr.cpp](src/sema/check_expr.cpp): in `name_type` ([check_expr.cpp:124](src/sema/check_expr.cpp#L124)), a generic `Function` symbol gives `generic_function_type(path)`: `type_arguments(path)`, unknown on error or a count mismatch, else `_types.substitute(decl_type(sym->decl), bind_type_params(*sym->type_params(), args))`. `name_type` also calls `note_generic_use(path)`, which sets `_function->generic_use` to the first generic function a body names. Check: `int m = id<int>(3);` checks with type `int`.

12. **Rejections in generic bodies** in [src/sema/check_expr.cpp](src/sema/check_expr.cpp), [src/sema/check.cpp](src/sema/check.cpp), [src/sema/check_results.cpp](src/sema/check_results.cpp) and [src/sema/check_impl.cpp](src/sema/check_impl.cpp):
    - `reject_type_parameter(operand, loc, what)`: when `operand` is a `Param`, report K1 and return true.
    - Call it for: `unary_type` unless the operator is `&`; `PostIncDec` (give it its own `compute_type` case); `binary_type`, both operands; `assign_type` when the operator is not `=`, both operands; `conditional_type`, the condition; `cast_type` for `ExprKind::Cast` unless the target is `void`, the operand and the target; `index_type`, both operands; `call_type`, the callee's type; `find_member` ([check_expr.cpp:419](src/sema/check_expr.cpp#L419)), when the target after auto-deref (or `->`) is a `Param`, which then returns Incomplete; and in `check_statement_expr` ([check_results.cpp:31](src/sema/check_results.cpp#L31)) the expression of an `if`, `while`, `do`, `for` or `switch`, as "a condition".
    - `check_type_parameter_conversion(target, value, loc)`: when either type is a `Param`, neither is unknown and `!same_type(target, value)`, report K2.
    - Call it for: a non-list initializer in `check_initializer` ([check.cpp:160](src/sema/check.cpp#L160)) against its target; `=` in `assign_type`; both branches of `?:` against each other; a `return` value against `_function`'s result type, in `check_statement_expr`; and each argument against its parameter through `check_argument_conversions(function_type, args, skipped)`, called from `call_type` (skipped 0) and `method_call_type` ([check_impl.cpp:182](src/sema/check_impl.cpp#L182), skipped 1 for `self`), for the parameters a known function type declares.

    Check: `make`; `tests/diagnostics/generics_bodies` (step 18) passes once written.

13. **Copy rules** in [src/sema/check_inline.cpp](src/sema/check_inline.cpp):
    - `copy_blocker(function, exported, in_header)` ([check_inline.cpp:29](src/sema/check_inline.cpp#L29)) gets a third parameter: when it is true and `generic_use` is set, the reason is "it uses the generic function 'max', whose copies are static in each module" (K6). `check_inline_function` passes `(f, true, true)`; `check_inline_calls` passes `(body, !static, !static)`.
    - `check_generic_function(const Decl &function)`: `copy_blocker(function, !function.sym->is_static, false)`; a blocker reports K4.
    - `inline_refusal` ([check_inline.cpp:42](src/sema/check_inline.cpp#L42)): a generic callee is refused first, with the reason in K5.

    Check: `grep -n 'copy_blocker(' src/sema/check_inline.cpp` shows three call sites with three arguments each.

### Backend

14. **Instances** in new [src/backend/instances.h](src/backend/instances.h) and [src/backend/instances.cpp](src/backend/instances.cpp), as Public API and Internal Structure describe, with the tables of [Expected Behaviour](#expected-behaviour) as the rules for `mangled` and `spelled`. `MAX_TYPE_ARGUMENT_DEPTH` is a named constant with a comment on why 32.[^depth] Check: `make` compiles the new file.

15. **Printer hooks** in [src/backend/c_printer.cpp](src/backend/c_printer.cpp) and [src/backend/c_printer.h](src/backend/c_printer.h): `name_text` ([c_printer.cpp:21](src/backend/c_printer.cpp#L21)) returns `active_instances().type_parameter_text(*path.local.type_param)` for a type parameter and `active_instances().name_text(path, as_type)` when `path.type_arg_types` is not empty, both before its existing logic. Make `members_text` public. Add `generic_copy_head(function, name)`: `"[[maybe_unused]] " + function_head(function, "static ", name)`. Check: `make`.

16. **Emitter** in [src/backend/emit_c.cpp](src/backend/emit_c.cpp) and [src/backend/emit_c.h](src/backend/emit_c.h) (`main.cpp` already passes a non-const `Program`, so its call compiles unchanged):
    - Generic declarations emit nothing themselves: `is_type_group` ([emit_c.cpp:64](src/backend/emit_c.cpp#L64)) is false for a generic struct definition; the forward-declaration loop in `emit_types_header` and `emit_declarations` ([emit_c.cpp:412](src/backend/emit_c.cpp#L412)) skip generic symbols; `emit_top_level_group` ([emit_c.cpp:567](src/backend/emit_c.cpp#L567)) skips a definition with type parameters.
    - `TypeOrder` with instances, as Internal Structure describes; it takes `Instances &` and `TypeTable &`.
    - `emit_types_header` takes the order and `Instances`: forward-declare each `instances.structs()` entry after the Cove tags (`struct <name>;`), and print an instance entry as `struct <name> {` + `members_text(def, 1)` + `};` under a `Scope` binding the definition's parameters, after `out.sync(def->loc)`.
    - `emit_module_source` ([emit_c.cpp:611](src/backend/emit_c.cpp#L611)) as Internal Structure describes, with `instances.start_module()` first. Split `import_includes` ([emit_c.cpp:457](src/backend/emit_c.cpp#L457)) into a list of modules and its formatting, so the copy includes reuse it.
    - `emit_program` ([emit_c.cpp:657](src/backend/emit_c.cpp#L657)) takes `Program &` and follows the emission order of Internal Structure.

    Check: `make`; `make test` passes the existing suite unchanged (no generic code yet, so the output of every existing test is the same).

### Tests and documents

17. **Run test** `tests/run/generics/` with `main.cove`, `box.cove`, `pick.cove`, `other.cove` and `expected.txt`, covering the run cases of [Expected Behaviour](#run-test-testsrungenerics). Check: `make test` passes it, and its C compiles under `-pedantic-errors -Werror`.

18. **Diagnostics tests** `tests/diagnostics/generics_names/` (resolution errors) and `tests/diagnostics/generics_bodies/` (checker errors and one warning), and **error tests** `tests/errors/generic_needs_body`, `generic_return_list`, `generic_not_file_scope`, `generic_duplicate_param`, `generic_impl`, `generic_endless`, each with the message of [Errors](#errors) in `expect`. Check: `make test`.

19. **Project test** `tests/project/test_generics.sh`, the cases of [Generated C](#generated-c). Check: `make test`.

20. **Spec** [docs/spec.md](docs/spec.md): add section 8 and renumber "Open questions" to 9, as [Documentation Impact](#documentation-impact) lists, including the `(spec 5.1, 8)` message in [parse_decl.cpp:832](src/parse/parse_decl.cpp#L832) and [tests/errors/compose_pointer/expect](tests/errors/compose_pointer/expect). Check: `grep -rn 'section 8\|spec 8\|, 8)' docs CLAUDE.md NOTES.md src tests` shows only references meant for the new section 8.

21. **Tour, CLAUDE.md, NOTES.md** as [Documentation Impact](#documentation-impact) lists. Check: the tour's generics example is the one `tests/run/generics/box.cove` compiles.

22. **Budget check**: `git diff --shortstat main -- src/` within the limits of the Overview.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `src/parse/ast.h` |
| Modify | `src/parse/parser.h` |
| Modify | `src/parse/parser_internal.h` |
| Modify | `src/parse/parser.cpp` |
| Modify | `src/parse/parse_decl.cpp` |
| Modify | `src/parse/parse_expr.cpp` |
| Modify | `src/sema/symbols.h` |
| Modify | `src/sema/collect.h` |
| Modify | `src/sema/collect.cpp` |
| Modify | `src/sema/collect_impls.cpp` |
| Modify | `src/sema/resolve.cpp` |
| Modify | `src/sema/types.h` |
| Modify | `src/sema/types.cpp` |
| Modify | `src/sema/check_internal.h` |
| Modify | `src/sema/check.cpp` |
| Modify | `src/sema/check_type.cpp` |
| Modify | `src/sema/check_expr.cpp` |
| Modify | `src/sema/check_results.cpp` |
| Modify | `src/sema/check_impl.cpp` |
| Modify | `src/sema/check_compose.cpp` |
| Modify | `src/sema/check_inline.cpp` |
| Create | `src/backend/instances.h` |
| Create | `src/backend/instances.cpp` |
| Modify | `src/backend/c_printer.h` |
| Modify | `src/backend/c_printer.cpp` |
| Modify | `src/backend/emit_c.h` |
| Modify | `src/backend/emit_c.cpp` |
| Create | `tests/run/generics/{main.cove,box.cove,pick.cove,other.cove,expected.txt}` |
| Create | `tests/diagnostics/generics_names/{main.cove,expected.txt}` |
| Create | `tests/diagnostics/generics_bodies/{main.cove,expected.txt}` |
| Create | `tests/errors/generic_needs_body/{main.cove,expect}` |
| Create | `tests/errors/generic_return_list/{main.cove,expect}` |
| Create | `tests/errors/generic_not_file_scope/{main.cove,expect}` |
| Create | `tests/errors/generic_duplicate_param/{main.cove,expect}` |
| Create | `tests/errors/generic_impl/{main.cove,expect}` |
| Create | `tests/errors/generic_endless/{main.cove,expect}` |
| Create | `tests/project/test_generics.sh` |
| Modify | `tests/errors/compose_pointer/expect` |
| Modify | `docs/spec.md` |
| Modify | `docs/tour.md` |
| Modify | `CLAUDE.md` |
| Modify | `NOTES.md` |

---

## Expected Behaviour

All of this is testable with `make test`; none needs manual verification.

### Parsing `<` and `>>`

`<` after a type name in a type context always starts type arguments. After a name in an expression, it does only when the name denotes a generic function that no local hides.

| Source at block scope | Parsed as |
|---|---|
| `Stack<Stack<int>> s = {};` | a declaration; `>>` closes both lists |
| `Pair<int, Pair<int, double>> p;` | a declaration; `>>` closes both lists |
| `int m = max<int>(a, b, less);` | a call of the copy `max<int>` |
| `int max = 1; bool b = max < n;` | a comparison: the local hides the generic |
| `x = n >> 2;` | a shift, as in C |
| `bool c = a < b && b > d;` (variables) | comparisons, as in C |

### C names of copies and instances

The C name is the generic's C name, `__`, and each argument's mangled form, joined by `__`. Mangled forms: a builtin's spelling with spaces as `_`; a Cove struct, union or enum by its C name; an instance by its C name; a C tag by its tag name, or its typedef name for a tagless one; a pointer as its pointee's form plus `_ptr` and then `_const`, `_volatile` or `_restrict` for its own qualifiers; any other qualified type with `const_`, `volatile_`, `restrict_` or `atomic_` before its form; a function as `fn_`, its parameters' forms joined by `_` (`void` for none, `_va` after them if variadic), `_to_` and its result's form.

| Use in module `box`, `Vec2` from module `main` | C name |
|---|---|
| `max<int>` | `box__max__int` |
| `max<size_t>` or `max<unsigned long>` (LP64) | `box__max__unsigned_long` |
| `max<const char *>` | `box__max__const_char_ptr` |
| `max<char *const>` | `box__max__char_ptr_const` |
| `Stack<Vec2>` | `struct box__Stack__main__Vec2` |
| `Pair<int, Pair<int, double>>` | `struct box__Pair__int__box__Pair__int__double` |
| `Stack<FILE *>` (glibc) | `struct box__Stack___IO_FILE_ptr` |
| `Stack<int (*)(int)>` | `struct box__Stack__fn_int_to_int_ptr` |

### How `T` prints in a copy

An unqualified builtin or tag prints bare; anything else prints as `typeof(<type name>)`. The type name is made from the argument's semantic type, so a C typedef prints as what it names.

| `T` is | `T x;` | `T x[4];` | `const T x;` |
|---|---|---|---|
| `int` | `int x;` | `int x[4];` | `const int x;` |
| `Vec2` (module `main`) | `struct main__Vec2 x;` | `struct main__Vec2 x[4];` | `const struct main__Vec2 x;` |
| `size_t` (LP64) | `unsigned long x;` | `unsigned long x[4];` | `const unsigned long x;` |
| `const char *` | `typeof(const char *) x;` | `typeof(const char *) x[4];` | `const typeof(const char *) x;` |
| `int (*)(int)` | `typeof(int (*)(int)) x;` | `typeof(int (*)(int)) x[4];` | `const typeof(int (*)(int)) x;` |
| `const int` | `typeof(const int) x;` | `typeof(const int) x[4];` | `const typeof(const int) x;` |

### Which types may be type arguments

| Type argument | Result |
|---|---|
| `int`, `const char *`, `size_t`, `FILE *`, `Vec2`, `geo::Vec2`, `Stack<int>`, `int (*)(int)`, a parameter `T` of the enclosing generic | accepted |
| `Stack<size_t>` and `Stack<unsigned long>` (LP64); `Stack<Index>` with `typedef int Index;` and `Stack<int>` | the same type |
| `Stack<const int>` and `Stack<int>` | different types |
| `void` | K3: it is `void` |
| `int[4]` | K3: an array type cannot be copied |
| `int (int)` | K3: a function type; use a pointer to one |
| `struct Fwd` never defined, an opaque C struct | K3: an incomplete struct; use a pointer to it |
| a block-scope struct, a struct with no tag (`typedef struct { … } P;`) | K3: a struct declared without a tag or at block scope |
| `_BitInt(8)`, a C type Cove cannot see | K3 |

### A generic body may do with a `T`

With `T a, b` and `T *p`:

| Allowed | Rejected (K1 or K2) |
|---|---|
| `T c = a;` `c = b;` `T *q = &a;` | `a + b`, `a < b`, `a == b`, `a && b` (K1) |
| `sizeof(T)`, `sizeof a`, `alignof(T)` | `!a`, `-a`, `~a`, `*a`, `a++`, `++a` (K1) |
| `f(a)` for a parameter of type `T`, `return a;` | `a += b` (K1) |
| `(void)a;` `(T){0}` `*p` `p[1]` `p + 1` `p == q` | `a[0]`, `a()`, `(int)a`, `a.x`, `p->x`, `p.x` (K1) |
| `c ? a : b` with a non-`T` condition | `if (a)`, `while (a)`, `a ? x : y`, `switch (a)` (K1) |
| `max<T>(a, b, less)`, `Stack<T> s;`, `push<T>(&s, a)` | `T z = 0;`, `int n = a;`, `return 0;` in a `T` function, `c ? a : 0` (K2) |

Operations on a pointer to `T` are allowed, since they work for every complete `T`. Only an operand whose own type is `T` is checked.

### Generated C

- Each module that uses `max<int>` gets `[[maybe_unused]] static int box__max__int(int a, int b, bool (*less)(int, int))`: its prototype before the module's own code, its definition after it.
- `struct box__Stack__int { int items[4]; size_t count; };` appears once, in `cove_types.h`, after the definitions it uses by value (`struct box__Stack__main__Vec2` after `struct main__Vec2`; `struct main__Bag`, which holds a `Stack<int>`, after `struct box__Stack__int`). Every instance is also forward-declared there.
- A module that declares only generics has no `.c` file.
- A copy that calls a function of its generic's module includes that module's header, also in a module that does not import it (`other` uses `pick::larger<double>`, whose body calls `box::max<T>`, whose body calls `box::note_compare()`).
- Editing a generic function's body recompiles each module that uses it. A new use of a new function copy recompiles only the module that uses it.

### Run test (`tests/run/generics`)

`box.cove` imports `stddef.h` and defines `struct Pair<A, B>`, `struct Stack<T> { T items[4]; size_t count; }`, `int compares;`, `void note_compare()` (adds one to `compares`), and these generic functions: `max<T>(a, b, less)`, which calls `note_compare()` and returns `less(a, b) ? b : a`; `swap<T>(T *, T *)`; `push<T>(Stack<T> *, T)`; `top<T>(const Stack<T> *)`; `fill<T>(Stack<T> *, T, size_t n)`, which pushes `n` times by calling itself and `push<T>`; `pair_of<A, B>(A, B)`. It also has `static T id<T>(T)` and `int answer()`, which returns `id<int>(42)`. `pick.cove` imports `box` and defines `T larger<T>(a, b, less)`, which returns `box::max<T>(a, b, less)`. `other.cove` imports `pick` only and defines `double best()`, which returns `pick::larger<double>(1.5, 2.5, less_double)` with a `static` comparator. `main.cove` imports `box { Pair, Stack }`, `pick`, `other`, `stdio.h`, `string.h` and `stddef.h`, and declares `struct Vec2 { float x; float y; }`, `struct Bag { Stack<int> ints; compose Pair<int, int> p; }` and `typedef Stack<Vec2> Path;`.

`main` prints, in this order:

| # | Case | Prints |
|---|---|---|
| 1 | `box::swap<int>(&a, &b)` with `a = 3`, `b = 5`, then `a b` | `5 3` |
| 2 | `pick::larger<int>(a, b, less_int)` | `5` |
| 3 | `box::max<const char *>("pear", "apple", less_str)` | `pear` |
| 4 | two `box::push<Vec2>` onto a `Path`, then `box::top<Vec2>(&path).y` and `path.count` | `4 2` |
| 5 | `Stack<size_t> sizes`, `box::push<unsigned long>(&sizes, 7)`, then `sizes.items[0]` | `7` |
| 6 | push `9` onto a `Stack<int>`, push that onto a `Stack<Stack<int>>`, then `box::top<Stack<int>>(&nested).items[0]` | `9` |
| 7 | `box::pair_of<int, Pair<int, double>>(1, box::pair_of<int, double>(2, 2.5))`, all three values | `1 2 2.5` |
| 8 | `Bag bag = { .first = 1, .second = 2 };`, push `bag.first + bag.second` onto `bag.ints`, then its top | `3` |
| 9 | `box::push<int (*)(int)>(&fns, twice)`, then `box::top<int (*)(int)>(&fns)(21)` | `42` |
| 10 | `int (*fp)(int, int, bool (*)(int, int)) = &box::max<int>;` then `fp(1, 2, less_int)` | `2` |
| 11 | `other::best()` with `%.1f` | `2.5` |
| 12 | `box::answer()` | `42` |
| 13 | `box::fill<int>(&filled, 7, 3)`, then `filled.count` | `3` |
| 14 | `box::push<FILE *>(&files, stdout)`, then `fprintf(box::top<FILE *>(&files), "file\n")` | `file` |
| 15 | `box::compares` (cases 2, 3, 10 and 11 each called `max` once) | `4` |

### Errors

| ID | Where | Message (test text in bold) |
|---|---|---|
| P1 | parser | **type parameters are only allowed on a function defined at file scope or on a struct (spec 8.1)** |
| P2 | parser | **generic function 'id' needs a body here (spec 8.1)** |
| P3 | parser | **a generic function cannot return several values yet (spec 8.1)** |
| P4 | parser | a generic function cannot have a named variadic parameter yet (spec 8.1) |
| P5 | parser | **duplicate type parameter 'T'** |
| P6 | parser | only a struct can have type parameters (spec 8.2) |
| P7 | parser | a generic struct is declared with its body, as in 'struct List<T> { … }' (spec 8.2) |
| C2 | collection | **impls on generic structs are not supported yet; write a generic function that takes a 'Box<T> *' (spec 8.2)** |
| R1 | resolution | 'Vec2' is not generic, so it takes no type arguments (spec 8.3) |
| R2 | resolution | 'id' is generic; write its type arguments, as in 'id<int>' (spec 8.3) |
| R3 | resolution | 'Pair' takes 2 type arguments, but 1 was given (spec 8.3) |
| R4 | resolution | a generic struct must be defined at file scope (spec 8.2) |
| K1 | checker | '+' needs a bound on type parameter 'T'; a generic body can only copy, assign, take the address of and take the size of a 'T' (spec 8.4) |
| K2 | checker | cannot convert 'int' to 'T': a type parameter converts only to and from itself (spec 8.4) |
| K3 | checker | 'void' cannot be a type argument: it is void (spec 8.3) |
| K4 | checker | generic function 'counter' is copied into each module that uses it, but it defines the static local 'calls' (spec 8.4) |
| K5 | checker | cannot inline 'id()': it is generic, and each module already has its own copy (spec 7.5) |
| K6 | checker | 'inline' function 'twice' is copied into the modules that call it, but it uses the generic function 'id', whose copies are static in each module (spec 7.5) |
| E1 | emission | **instantiating 'grow' does not end: its type arguments nest more than 32 levels deep (spec 8.5)** |

In K1 the operation is `'+'`, `'++'`, `'[]'`, `'.x'`, `'->x'`, `a call`, `a cast` or `a condition`. In K4 the second reason is "but it uses 'helper', which is static in its module".

Test programs:

- `generic_needs_body`: `T id<T>(T x);` → P2.
- `generic_return_list`: `(T, int) pair<T>(T x) { return x, 1; }` → P3.
- `generic_not_file_scope`: `int f<T>(T x);` inside `main` → P1.
- `generic_duplicate_param`: `struct Pair<T, T> { T a; }` → P5.
- `generic_impl`: `struct Box<T> { T v; }` and `impl Box { int zero() { return 0; } }` → C2.
- `generic_endless`: `void grow<T>(T x, int n) { if (n > 0) { grow<T *>(&x, n - 1); } }`, called as `grow<int>(1, 3)` → E1.
- `generics_names`: one line each for R2 (`id(1)`, `Pair q;`, `struct Pair r;`), R3 (`id<int, int>(1)`, `Pair<int> p;`), R1 (`Vec2<int> v;`) and R4 (`struct Local<T> { T x; }` in a body).
- `generics_bodies`: in one generic function, one line per K1 operation of the table and two K2 lines (`int i = a;`, `T z = 0;`), beside allowed lines (`T c = a;`, `c = b;`, `T *q = &c;`, `sizeof(T)`) that report nothing. Also: K4 for a static local and for an exported generic calling a `static` function; K3 for `Box<void>`, `Box<int[4]>`, `Box<int (int)>` and `Box<struct Fwd>`; K5 for `[[inline]] int e = id<int>(1);`; K6 for `inline int twice(int x) { return id<int>(x) * 2; }`; and the existing unused-result warning for `id<int>(2);`.

---

## Verification

- `make` builds with clang-tidy as an error gate, after steps 4, 8, 12 and 16.
- `make test`: every existing test still passes (`compose_pointer` with its renumbered message), plus the ten new ones: one run, two diagnostics, six errors and one project test. The run test's C compiles under `-pedantic-errors -Werror`.
- With gcc 13 and clang 18: `cove run tests/run/generics/main.cove --cc gcc` and `--cc clang`, each with `--cflag -pedantic-errors --cflag -Werror`, print `expected.txt`.
- `tests/project/test_generics.sh` checks the generated C: with `util` holding `T max<T>(…)` and `struct Box<T>` only, and `main` and `other` both using `util::max<int>` and `Box<int>`:
  - `grep -c '^\[\[maybe_unused\]\] static int util__max__int(.*) {' build/debug/c/main.c` is 1, and the same for `other.c`;
  - `grep -c '^struct util__Box__int {' build/debug/c/cove_types.h` is 1, and no `.c` file contains `struct util__Box__int {`;
  - `build/debug/c/util.c` does not exist;
  - after editing `max`'s body, `rebuilt "$COVE" build` prints `main.o` and `other.o`;
  - after adding `util::max<long>` to `other.cove`, `rebuilt "$COVE" build` prints `other.o` only.
- Budget: `git diff --shortstat main -- src/` within 1,150 insertions and 1,100 net.

---

## Documentation Impact

- **[docs/spec.md](docs/spec.md):**
  - Section 1: "six additions" becomes seven, adding generic functions and structs; remove "generics" from the v0 non-goals.
  - 3.6: rows for a function copy (`a__b__f__<arguments>`) and an instance struct (`a__b__S__<arguments>`), pointing at 8.5.
  - 7.4: one bullet pointing at 8.5 for copies and instance structs.
  - New **section 8, Generics**: 8.1 generic functions (syntax, file scope, a body, `static`, no return type list, no `...args`, no non-const `static` local, an exported one uses no `static` name of its module); 8.2 generic structs (syntax, file scope, no impls yet, `compose` and designated initializers work on instances); 8.3 type arguments (always explicit, where `<` starts them and how `>>` splits, the acceptance table, typedefs transparent, qualifiers count); 8.4 checking (once, with the allowed/rejected table); 8.5 lowering (a `static` copy per using module, the address of a copy differs between modules, instance structs in the shared types header, the name and spelling tables, the depth limit, a name clash reported by the C compiler). The intro of 8 lists what is not part of Cove yet: trait bounds, impls on generic structs, type inference, integer parameters, specialisation and default type arguments.
  - "Open questions" becomes section 9; update every "section 8" and "(spec 8)" reference to it (spec lines 356, 389, 430, 552, 622), the message at [parse_decl.cpp:832](src/parse/parse_decl.cpp#L832) and [tests/errors/compose_pointer/expect](tests/errors/compose_pointer/expect).
- **[docs/tour.md](docs/tour.md):** a new section 8, "Generics", with `Stack<T>`, `push<T>`, `max<T>` and their use, the same code as `tests/run/generics/box.cove`. It notes that methods on generic structs and bounds come later. "Putting it together" becomes 9 and the cheat sheet 10; update the scaffold note on line 7 and the note on line 195 ("trait objects and generics are open questions"). Add cheat-sheet rows: a macro-generated container (`DEFINE_STACK(int)`) becomes `struct Stack<T> { … }` with `Stack<int>`; `void *` with a size and a compare callback becomes `T max<T>(…)`.
- **[CLAUDE.md](CLAUDE.md):** architecture items 2 to 5 (type parameters and arguments in the parser and `names_generic_function`; `Symbol::is_generic` and `LocalRef::type_param`; `SemKind::Param`, `instance_tag`, `substitute`, `type_arg_types` and the rejections; `Instances` and the emission order); known gaps (below); a "Decisions already made" bullet on generics; "spec section 8" becomes 9 (lines 35, 49, 51).
- **[NOTES.md](NOTES.md):** the status paragraph (test count, generics); a feature-table row for this plan; "What is left": part 2 (bounds, operator traits, impls on built-in types, generic impls); a decisions section "Generics (decided 2026-11-12 and 2026-11-21)" with the user's decisions and the defaults of this plan; "section 8" becomes 9 (lines 7, 33, 54, 63, 133).
- **Known gaps** to add to CLAUDE.md: a generic function cannot be named in a file-scope initializer, and a file-scope `(List<int>){…}` of a struct declared later or in another module is read as an expression (pass 1); a copy does not see the macros its generic's `.cove` file defines, as `[[inline]]` copies do not; a conversion through a pointer (`T *p = &n;` with `int n`) is left to the C compiler; two instances whose names clash are reported by the C compiler; a new instance struct changes `cove_types.h` and recompiles every module; `[[inline]]` cannot force a generic's copy.

---

## Potential Challenges

- **The split `>>`.** `_split_greater` only matters to `close_angle`. Any other code that meets a half-consumed `>>` is in an error path anyway; keep the flag out of `at` and `peek`.
- **Removing `const` from the lowering functions** may ripple into a few callers that hold a `const Type *`; change those to non-const rather than adding casts.
- **Exhaustive switches.** clang-tidy rejects a switch over `SemKind` that misses `Param`; add the case wherever `make` reports one.
- **Iterating a growing registry.** Loop over `instances.functions()` and `instances.structs()` by index, and copy the `FunctionCopy` before printing it, since printing appends.
- **`TagInfo::sym` of an instance is the generic's.** `tag_for_symbol(*tag.sym)` returns the generic, not the instance; check `type_args` first wherever a tag is mapped back through `sym`.
- **Joining `CWriter` texts.** Each part must start with a fresh `CWriter`, so its first `sync` emits a `#line`.
- **Pass 1 forced type names.** `T max<T>(…)` reads `T` as a type before it sees `<T>`, which is what the forced-type rule already does at the start of a file-scope declaration; do not add lookahead for it.
- **`TypeOrder` errors now come after module printing.** Keep every file write after the last error check, so a failed emission writes nothing.

---

## Critical Files

- [docs/spec.md](docs/spec.md) sections 3.6, 6.2, 7.4, 7.5, 8: mangling, the `__ret` precedent and inline copies.
- [src/sema/check_inline.cpp](src/sema/check_inline.cpp): `copy_blocker`, `note_static_use`, `note_static_local`, `inline_refusal`; the precedent for copy rules.
- [src/backend/emit_c.cpp](src/backend/emit_c.cpp): `TypeOrder`, `emit_types_header`, `emit_declarations`, `import_includes`, `emit_header_copies`, `emit_module_source`, `emit_program`.
- [src/backend/c_printer.cpp](src/backend/c_printer.cpp): `name_text`, `members_text`, `function_head`, `inline_copy_head`.
- [src/sema/types.cpp](src/sema/types.cpp): `make_tag`, `tag_for_symbol`, `trait_self`, `c_tag`, `same_type`, `describe_type`, `trait_types_match`.
- [src/sema/check_type.cpp](src/sema/check_type.cpp): `lower_named`, `fields_of`, `collect_fields`.
- [src/sema/resolve.cpp](src/sema/resolve.cpp): scopes, `resolve_type_name`, `resolve_value_name`, `resolve_tag`.
- [src/parse/parser.cpp](src/parse/parser.cpp) and [src/parse/parse_decl.cpp](src/parse/parse_decl.cpp): `path_names_type`, `parse_declarator`, `parse_init_declarator`, `parse_tag_specifier`, `parse_explicit_type_specifier`.
- [tests/run.sh](tests/run.sh), [tests/project/lib.sh](tests/project/lib.sh) and [tests/project/test_inlining.sh](tests/project/test_inlining.sh): test layout and the `rebuilt` helper.

---

## Non-Goals

- **Trait bounds, operator traits and impls on built-in types:** part 2.
- **Impls on generic structs** (`impl<T> List<T>`, `List<int>::new()`, an impl on one instance), and type parameters on impl functions: part 2.[^impls-part2]
- **Type inference, integer parameters, specialisation, default type arguments:** deferred by the user; nothing here blocks them, since every use writes its arguments explicitly.
- **A return type list or `...args` on a generic function:** rejected; they can come later through the same copy path.
- **`[[inline]]` forcing a generic's copy:** rejected (K5); the copy is already `static` in the module.
- **Generic unions and enums:** rejected (P6).
- **Checking conversions through pointers and in brace lists against `T`:** left to the C compiler (known gap).
- **A whole-program check of instance names:** left to the C compiler.[^clash]

---

## Addendum: Size estimate

Code lines (no comments or blank lines), then the total with this repo's doc comments and blank lines.

| File | Code | Total | What |
|---|---|---|---|
| `src/parse/ast.h` | 14 | 30 | `TypeParam`, five fields |
| `src/parse/parser.h`, `parser_internal.h` | 7 | 14 | oracle method, parser members |
| `src/parse/parser.cpp` | 15 | 25 | `at_generic_function`, body type parameters |
| `src/parse/parse_decl.cpp` | 62 | 95 | type parameters and arguments, `close_angle`, checks, tag and struct body |
| `src/parse/parse_expr.cpp` | 3 | 4 | generic call |
| `src/sema/symbols.h`, `collect.h` | 3 | 8 | `type_params`, `is_generic`, oracle |
| `src/sema/collect.cpp`, `collect_impls.cpp` | 35 | 51 | symbols, oracle, merge, impl rejection |
| `src/sema/resolve.cpp` | 36 | 55 | scopes, `resolve_type_args` |
| `src/sema/types.h`, `types.cpp` | 80 | 125 | `Param`, instances, substitution, fields |
| `src/sema/check_internal.h` | 8 | 12 | declarations |
| `src/sema/check_type.cpp` | 46 | 68 | lowering, argument validation, fields |
| `src/sema/check_expr.cpp` | 50 | 72 | generic names, rejections, conversions |
| `src/sema/check.cpp`, `check_results.cpp`, `check_impl.cpp`, `check_compose.cpp` | 22 | 30 | traversal and call sites |
| `src/sema/check_inline.cpp` | 16 | 26 | copy rules |
| `src/backend/instances.h`, `instances.cpp` | 170 | 260 | registry, mangling, spelling, scope |
| `src/backend/c_printer.h`, `c_printer.cpp` | 9 | 16 | hooks, copy head |
| `src/backend/emit_c.h`, `emit_c.cpp` | 112 | 160 | `TypeOrder`, types header, module source, includes, order |
| **Total** | **~690** | **~1,050** | |

---

## Notes

[^budget]: Earlier features in this repo set the rule: a design that grows past its budget is re-thought, not patched. The total of about 1,050 lines is above the user's rough 1,000+ for both parts together. Part 1 still holds both generic functions and generic structs, which the user put in scope, while every edge that C already reports (instance name clashes, conversions through pointers, return lists and `...args` on generics) is left out. The largest single piece is `instances.cpp` (mangling, C spelling and the registry), which no existing code can serve, since the backend prints only syntactic types today.

[^impls-part2]: Generic impls would add, on top of this plan: impl-level type parameters, `Self` as an instance, a method call's copy keyed by the receiver instance, `List<int>::new()` with type arguments on a middle path segment, and the orphan and scope rules for them. That is roughly 150 to 200 more lines, and every piece belongs with part 2's bounds (`impl<T: Ord> List<T>`) and impls on built-in types, which reuse the same method-lookup changes. Part 1 users write `push<int>(&s, x)`; methods, which can take `T` from the receiver, come with part 2.

[^param-kind]: The rejected alternative is a placeholder `TagInfo` per type parameter, mirroring `trait_self`. `is_record` would then be true for `T`, so `a.x` would reach member lookup and `p.x` would auto-deref, both silently, and every rejection would need a flag check. With `SemKind::Param`, `is_record`, `is_arithmetic` and `is_integer` are false for `T`, so `.` on a `T` already reports "needs a struct or union", and arithmetic already gives unknown; part 1 only turns those into clear errors.

[^discovery]: The alternative is an instantiation pass in sema that walks every generic body with each substitution. It needs either a full AST walker (none exists; the resolver and the checker each have their own traversal) or per-declaration use lists recorded in the resolver for names and in the checker for calls, and then precomputed names per copy for the printer. Finding copies while printing reuses the traversal the printer already does, and the substitution needed to name a copy is the same one needed to print it.

[^global-context]: The printer's functions (`name_text`, `type_text`, `declarator_text`, `expr_text`, `group_text`, `emit_compound` and the rest) call each other without any context argument. Passing an `Instances &` through all of them would touch about thirty signatures and every call. The global is set once per `emit_program` and is null outside it.

[^clash]: Cove declarations cannot contain `__`, and every Cove name in a mangled argument carries its module prefix, so two instances can only clash through a C tag whose name looks like a mangled form, such as `struct char_ptr` against `char *`. The C compiler then reports a redefinition of the static copy or of the struct. CLAUDE.md already lists the same treatment for a `__ret` tag clash, and a check of its own would cost a registry of names and a test fixture with a header.

[^depth]: A generic that calls itself with a growing type argument (`grow<T>` calling `grow<T *>`) would otherwise make the printing loop run forever. 32 levels is far beyond any type a program writes by hand (a `char ****` is 5 levels, `List<List<Pair<int, int>>>` is 3), and it ends a runaway expansion after 32 copies. The limit counts pointers and function types too, because `grow<T *>` grows only by pointers.

---

## Implementation Notes

- **Size budget (user decision, 2026-11-21).** The first complete implementation measured 1,458 inserted and 1,347 net lines in `src/`, against the plan's 1,150 and 1,100. The user chose "cut, then raise": first the behaviour-preserving simplifications (structural interning makes `TypeTable::substitute` a copy with its parts substituted; `Checker::type_arguments` returns the arguments only when they fit, which removed a separate instance helper; one `unusable_type_argument` walk; shared `parts`, `joined` and `copy_name` helpers in `instances.cpp`, with the mangled form of a tag taken from its spelling; one `TypeOrder::enter` for groups and instances; plain scope pushes for type parameters in the parser and the resolver), keeping every behaviour, the mangling table and the K1, K2 and E1 checks, and no comment trimmed. Then the limits became what remained: **1,371 inserted and 1,252 net** (`git diff --shortstat main -- src/`: 27 files changed, 1,371 insertions, 119 deletions).
- **Array type arguments.** The plan rejects an array only as the type argument itself (K3, "an array type cannot be copied"). The implementation also rejects an array anywhere inside one, such as `int (*)[4]` or a function type with an array parameter, with "Cove does not keep array sizes in type arguments": `SemType` keeps no array size, so the argument could not be spelled in C in a copy or an instance name.
- **Semantic types are interned by structure.** The plan keys instances by their argument types; `with_quals` and `function` made a new `SemType` on every call, so equal types were not one pointer. `TypeTable::make` now interns every type by its fields, which replaces the old pointer and array map (`_derived`).
- **Expected Behaviour, R3:** the count message says "1 type argument" in the singular.
- **Audit round 1 fixes.** Each restores one rule:
  - *Every instance the types header names is registered, and only registered instances are ordered.* `TypeOrder::visit_instance` walked the generic's members with type registration switched off and followed by-value instances outside the registry, so an instance named only in a member's array size was never defined, and a struct that nests itself ever deeper (`struct G<T> { G<T *> inner; }`) recursed until the stack overflowed. It now walks the members under an `Instances::Scope` binding the instance's arguments, so they register like any other use, and `Instances::register_instance` reports whether an instance is registered (one that nests past 32 levels is reported once and not), which is all `TypeOrder` follows. The readers of the registry, the types header's forward declarations and definitions, see only registered instances, as before. New tests: `tests/errors/generic_endless_struct` and `Padded<T>` in `tests/run/generics`.
  - *A mangled form of builtin and pointer types identifies its type.* With `_ptr` a suffix, `int *(*)(int)` and `int (**)(int)` both mangled to `fn_int_to_int_ptr_ptr`. A function's form now ends in `_end`, so the plan's `fn_int_to_int_ptr` row is `fn_int_to_int_end_ptr` (spec 8.5). Only `mangled` reads the form. (Round 2 found that this alone was not enough; see below.)
  - *A C struct is spelled as its header names it.* `tag_spelling` used the symbol an impl gives a C struct, so `Box<struct tm>` became `…__Tm` after `impl Tm` and printed a Cove typedef that `TypeOrder` does not order before the instance. It now uses `TagInfo::name` for every C tag, as the plan's table says.
  - *`typeof(nullptr)` cannot be a type argument;* it was accepted and printed as `int`.
  - *An instance substitutes all its members.* Instance fields substitute only the top-level field types, so a struct defined inside a generic struct body kept `T` and a named one was printed once per instance. A generic struct body may now define no struct, union or enum other than an anonymous member (spec 8.2).
  - *Copies take the macros of the module they are printed in.* A copy's definition follows the module's own code, so that module's `#define`s apply to it. This is recorded as a known gap in CLAUDE.md and spec 8.5, not changed; printing copies before the code would instead hide later preprocessor lines of a `static` generic's own module. It is left for the user to decide.
  - The project test now asserts the C names of the spec 8.5 table, the clash pair and a C struct with an impl, and the diagnostics tests cover K2 for call and method arguments, the remaining K3 rows and the nested-definition error. With these, `src/` measured 1,402 inserted and 1,283 net lines.
- **Audit round 2 fixes.**
  - *A mangled form identifies its type, for any types not named like part of a form.* Parameter forms were joined by `_`, which builtin forms contain, so `int (*)(long, long)` and `int (*)(long long)` mangled alike; they are now joined by `_and_`. And a parameter's top-level qualifiers, which C23 6.7.6.3 leaves out of a function type, made `void (*)(int *const, int)` a different argument from `void (*)(int *, const int)` with the same name: `TypeTable::function` now drops them, so the two intern as one type. Readers of function types: `same_type` and trait matching already ignored those qualifiers, messages now print the type as C does, and a parameter's own variable keeps its qualifiers through `Checker::param_type`, which is not a function type. The remaining clashes need a type or module named like part of a form (`int_ptr`, `and_x`), as spec 8.5 and CLAUDE.md now say.
  - *A generic struct's body defines no type except anonymous struct and union members, at any depth.* The round 1 check looked only at direct members and exempted an untagged enum; `reject_nested_definitions` now recurses into anonymous struct and union members and exempts no enum.
  - The project test asserts the `(long, long)` / `(long long)` names and that the two qualified parameter lists give one instance; `tests/diagnostics/generics_names` covers a definition inside an anonymous member and a bare enum.
- **Audit round 3 fix, made after the audit's three-round cap and checked by the extra review the user asked for (round 4, below).** Round 3 found the qualifier half of the round 2 fix incomplete: `TypeTable::substitute` rebuilt function types without `TypeTable::function`, so a parameter bound to `char *const` stayed qualified, and a function's result kept its qualifiers, which C23 6.7.6.3 also leaves out. The rule restored: *every function type is built by `TypeTable::function`, which drops the result's and the parameters' own qualifiers.* `substitute` now calls it, and the project test covers a substituted parameter (`Holder<char *const>` beside `Box<void (*)(char *)>`) and a result pair (`const int (*)(void)` and `int (*)(void)`). The readers are those of the round 2 fix; a return statement's conversion check reads the function's result, which now has no top-level qualifiers, as C's own check does.
- **User decisions after the audit (2026-11-21).**
  - *Tidy, then approve the size.* `Instances::struct_instance` no longer registers the instance it returns, so its two callers, `name_text` and `TypeOrder::note_instance`, each register once, as `add_value_deps` already did, where `note_instance` used to register twice (a deviation from the plan's Internal Structure, which has `struct_instance` register). And the round 3 FOUND LATER item is fixed: *a type definition's alignment is walked like the rest of it*, since `TypeOrder::collect_group_deps` skipped `DeclGroup::align_type` and `align_expr`, so an instance named only in `alignas(Node<T>)`, in a generic or not, was never registered or ordered and the C compiler reported `alignof` of an incomplete struct. The run test covers both forms, `alignas(Pair<T, long>)` in `Aligned<T>` and `alignas(alignof(Cell<double>))` in `Raw`, written first.
  - *Extra review (round 4).* One fresh reviewer checked the round 3 fix and these two: both CLOSED. Its BLOCKING findings were these notes, which still called the alignment gap unfixed, and the untested `align_expr` half, which `Raw` now covers. It found that `TypeOrder::collect_expr_deps` does not walk compound-literal items or `_Generic` associations either, so an instance named only there in a type definition is never made; that is left unfixed, for the user to request.
  - **The approved `src/` size is the final one: 1,428 inserted and 1,307 net lines** (`git diff --shortstat main -- src/`: 27 files changed, 1,428 insertions, 121 deletions).
  - *The macro gap stays a documented known gap:* the `#define`s of the module a copy is printed in apply to the copy, as CLAUDE.md and spec 8.5 say.
