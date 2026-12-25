// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#pragma once

#include <cstddef>
#include <span>

#include "program.h"

// Module-level name lookup (spec 2.5), shared by declaration collection (impl targets and traits) and name
// resolution, and C structs named through C or Cove typedefs (spec 3.7). Block scopes are the resolver's own business.

namespace cove {

/**
 * Number of leading segments that name one module-level declaration: 2 for `m::name` when `m` is a module bound in
 * this file, else 1 (spec 2.5).
 */
size_t reference_length(const Module &module, std::span<const Ident> segments);

/** The module's own symbol called `name`, else the one a selective import brought in, else null (spec 2.5). */
Symbol *find_unqualified(const ModuleScope &scope, const std::string &name);

/**
 * What `m::name` can name for the module `target` bound as `m` (spec 2.5): target's own declaration, static or not,
 * alone; else the non-static declarations at the shallowest depth of target's re-exports that has any, each once; a
 * re-export with a list is searched only for the names it lists (spec 2.2). Empty if there is none; two or more make
 * `m::name` ambiguous.
 */
std::vector<Symbol *> exported_declarations(const Module &target, const std::string &name);

/**
 * The function or variable whose C symbol is `name` and which the generated C declares for `module` through the header
 * of `target` or of a module target re-exports, as the backend includes them (spec 2.4 rule 4, 3.6): not generic, whose
 * copies have names of their own (8.5), and not static unless `target` is `module`, whose C file declares its statics;
 * null if there is none. Its `[[export]]` name, or else its mangled name, which holds `__`.
 */
Symbol *exported_c_symbol(const Module &module, const Module &target, const std::string &name);

/** The one the generated C declares by the C symbol `name` for `module`, its own or an import's, or null. */
Symbol *exported_c_symbol(const Module &module, const std::string &name);

/** A Cove type the generated C defines under a C tag (spec 2.4): its tag, and the symbol whose C name the tag is. */
struct PrintedTag {
    TagInfo *tag = nullptr;
    Symbol *owner = nullptr;
};

/**
 * The Cove type that `module`'s generated C defines under the C tag `kind name` where `module`'s C file has no
 * definition of it (spec 2.4, 3.6, 7.4): a tag symbol of
 * `kind`, not generic, whose own or `[[export]]` C name is `name`, or a typedef whose C name is `name` and that names a
 * tag of `kind` without a name (TagDecl::typedef_sym), declared in a module `module`'s imports reach at any depth,
 * whose import cycles' types headers its generated C includes (Program::includes_types_of); else empty.
 */
PrintedTag printed_c_tag(const Module &module, TypeTable &types, TagKind kind, const std::string &name);

/** `module` and every module its imports reach, at any depth, each once, the nearest first. */
std::vector<const Module *> reached_modules(const Module &module);

/**
 * True if `name` is a generated C name of the program (spec 3.6, 8.5): it starts with the C name, own or `[[export]]`,
 * of a generic or of a function with several results, then `__`, and no Cove type has it as its C name.
 */
bool generated_c_name(const Program &program, std::string_view name);

/** Whether `sym` can stand where `use` is. */
bool can_stand(NameUse use, const Symbol &sym);

/** Whether `name` alone, in `module`, names something that can stand where `use` is. */
bool names_use(const Module &module, const std::string &name, NameUse use);

/** Whether `m::name`, `m` naming `target` in `from`, names something `from` may use where `use` is. */
bool exports_use(const Module &from, const Module &target, const std::string &name, NameUse use);

/**
 * The one declaration `m::name` names (spec 2.5), or null after reporting at `loc` that there is none, that two
 * re-exported modules at one depth declare it, or that target's own declaration is static and `from`, the module that
 * names it, is no test file of a test build. A test file reaches it (spec 7.9), and with a static generic every static
 * of target, since the generic's copy in the test file names them. What is suggested fits `use`.
 */
Symbol *lookup_exported(const Module &from, const Module &target, const std::string &name, const Loc &loc,
                        NameUse use);

/**
 * Look up a one- or two-segment module-level reference in `module`'s file scope (spec 2.5). One segment: the module's
 * own symbols, then selective imports; null without an error if neither has it (a name from C). Two segments: the
 * declaration `m::name` names through module m and its re-exports; reports an error and returns null if it is
 * missing, with a suggestion that fits `use`, ambiguous or static.
 */
Symbol *lookup_module_level(const Module &module, std::span<const Ident> reference, NameUse use);

/**
 * Look up the trait a one- or two-segment reference names (spec 3.3). Returns null after reporting an error at `loc`
 * if the reference is an unknown unqualified name, with the modules of `program` and beyond that declare it
 * (note_declaring_modules), or names something that is not a trait; a bad qualified name is
 * reported by the module-level lookup.
 */
Symbol *lookup_trait(const Program &program, const Module &module, std::span<const Ident> reference, const Loc &loc);

/** The trait `path` names, for `impl Tr for T` and a bound (spec 3.3, 8.7); reports and returns null if none. */
Symbol *lookup_trait_path(const Program &program, const Module &module, const NamePath &path);

/**
 * The Cove struct a type symbol denotes exactly, or null (spec 3; a scaffold choice the spec does not cover). A struct
 * tag denotes itself. A typedef denotes the struct its declared type names when that type is a plain base type (no
 * declarator parts, no qualifiers, no attributes) that is a struct reference or a type name, looked up from the
 * typedef's own module and followed through typedef chains. Anything else is null: unions, enums, pointers, qualified
 * or C types, names that do not resolve, and typedef cycles.
 */
Symbol *struct_behind(Symbol &sym);

/**
 * The C typedef a one- or two-segment reference names when no Cove declaration takes the name (spec 2.4, 2.5):
 * unqualified, a typedef the module sees; `m::name`, one module m's headers export, when m declares no `name`. Null if
 * there is none.
 */
const CName *c_typedef_name(const Module &module, std::span<const Ident> reference);

/** The type of the C typedef c_typedef_name finds, or null. */
const SemType *c_typedef_type(const Module &module, std::span<const Ident> reference);

/** The C struct c_typedef_type names (spec 3.7), or null unless the typedef denotes an unqualified struct. */
TagInfo *c_typedef_struct(const Module &module, std::span<const Ident> reference);

/**
 * Why impl_head_type read no type: where, and a clause after what was read, "names 'uint32', which is not a declared
 * type" (spec 8.2, 8.6); empty when the cause has been reported already.
 */
struct HeadProblem {
    Loc loc;
    std::string why;
};

/**
 * The type an impl head or one of its type arguments names, built as the checker would lower it (spec 8.6): built-in
 * types, Cove and C structs, C typedefs, pointers, instances and Cove typedefs of any of them; null for anything else,
 * a type parameter included, with the cause in `problem` if given.
 */
const SemType *impl_head_type(const Module &module, const Type &type, TypeTable &types,
                              HeadProblem *problem = nullptr);

/** impl_head_type for a named type, with its type arguments; `path.sym`, if set, is what it names. */
const SemType *impl_head_type(const Module &module, const NamePath &path, TypeTable &types,
                              HeadProblem *problem = nullptr);

/**
 * The type `head` names, the part of a name before `::`, its type arguments included, once resolution has bound it
 * (spec 3.4): any type but `typeof` of an expression. Null with the cause in `problem`.
 */
const SemType *bound_type(const Module &module, const NamePath &head, TypeTable &types, HeadProblem &problem);

/**
 * The type a Cove typedef declares, read in its own module as impl heads read types (impl_head_type), its vector
 * attribute applied (spec 7.11); null when it names no type an impl head can take.
 */
const SemType *typedef_head_type(const Symbol &typedef_sym, TypeTable &types);

/**
 * The default of type parameter `param` of the generic `generic` of `module`, read once there as an impl head's type
 * argument is (impl_head_type, spec 8.2), the defaults it takes too; null if it cannot be, reported by its cause when
 * first read: what it names, a default it takes that cannot be read, or a cycle through defaults and typedefs.
 */
const SemType *type_default(const Module &module, TypeParam &param, const std::string &generic, TypeTable &types);

/**
 * Append to `args`, the type arguments of the generic struct or function `generic` (its own, never its impl's), the
 * defaults of the parameters they leave out (spec 8.2).
 *
 * @returns true if `args` then fits the parameters, each of them lowered.
 */
bool fill_type_defaults(const Symbol &generic, std::vector<const SemType *> &args, TypeTable &types);

/** The number of type arguments `params` needs at least: those before the first with a default (spec 8.3). */
size_t required_type_args(const std::vector<TypeParam> &params);

/** How many type arguments `params` takes, as messages say it: "1 type argument", "1 to 2 type arguments". */
std::string expected_type_args(const std::vector<TypeParam> &params);

/**
 * The C struct a Cove typedef denotes (spec 3.7): its chain of plain typedefs, as struct_behind follows it, ends at a
 * C typedef of an unqualified struct or at `struct X` for a struct tag a header declares. Null otherwise, also when
 * the chain ends at a Cove struct.
 */
TagInfo *c_struct_behind(Symbol &sym, const TypeTable &types);

} // namespace cove
