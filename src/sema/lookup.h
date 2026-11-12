#pragma once

#include <cstddef>
#include <span>

#include "program.h"

// Module-level name lookup (spec 2.5), shared by declaration collection (impl targets and traits) and name
// resolution. Block scopes are the resolver's own business.

namespace cove {

/**
 * Number of leading segments that name one module-level declaration: 2 for `m::name` when `m` is a module bound in
 * this file, else 1 (spec 2.5).
 */
size_t reference_length(const Module &module, std::span<const Ident> segments);

/** The module's own symbol called `name`, else the one a selective import brought in, else null (spec 2.5). */
Symbol *find_unqualified(const ModuleScope &scope, const std::string &name);

/**
 * Look up a one- or two-segment module-level reference in `module`'s file scope (spec 2.5). One segment: the module's
 * own symbols, then selective imports; null without an error if neither has it (a name from C). Two segments: the
 * declaration in the module bound as the first; reports an error and returns null if it is missing or static.
 */
Symbol *lookup_module_level(const Module &module, std::span<const Ident> reference);

/**
 * Look up the trait a one- or two-segment reference names (spec 3.3). Returns null after reporting an error at `loc`
 * if the reference is an unknown unqualified name or names something that is not a trait; a bad qualified name is
 * reported by the module-level lookup.
 */
Symbol *lookup_trait(const Module &module, std::span<const Ident> reference, const Loc &loc);

/**
 * The Cove struct a type symbol denotes exactly, or null (spec 3; a scaffold choice the spec does not cover). A struct
 * tag denotes itself. A typedef denotes the struct its declared type names when that type is a plain base type (no
 * declarator parts, no qualifiers, no attributes) that is a struct reference or a type name, looked up from the
 * typedef's own module and followed through typedef chains. Anything else is null: unions, enums, pointers, qualified
 * or C types, names that do not resolve, and typedef cycles.
 */
Symbol *struct_behind(Symbol &sym);

} // namespace cove
