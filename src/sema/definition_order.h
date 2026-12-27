// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#pragma once

#include <vector>

#include "sema/symbols.h"

// The order C needs the program's definitions and declarations in (spec 7.4). Cove needs none (spec 2.3), so it is found
// once the bodies are checked and the copies listed, and an error where there is none.

namespace cove {

struct Program;

/** What a types header defines: a type group of `module`, or an instance of a generic struct (spec 8.5). */
struct TypeDefinition {
    const DeclGroup *group = nullptr;
    TagInfo *instance = nullptr;
    const Module *module = nullptr;  // null for an instance
};

/** A declaration of a module's header or `.c`, in the order of what each names (order_definitions). */
struct OrderedDeclaration {
    const Symbol *sym = nullptr;

    /** Whether it comes after the header's includes, as it names another module's function or variable. */
    bool after_includes = false;
};

/**
 * True for top-level groups the types header defines: those that only define types, and the constants that need
 * nothing else, which any declaration may then use wherever it stands (spec 2.3, 7.4).
 */
bool in_types_header(const DeclGroup *group);

/**
 * The number of typedef names between `sym` and the struct or union it names, as itself or through pointers, if `sym`
 * is a typedef C can declare while that struct is incomplete: 0 for `typedef struct Item Alias;`, `typedef Item
 * *ItemPtr;` and `typedef struct { Me2 *next; } Me;`, 1 for `typedef Me Me2;`, 2 for `typedef Me2 *Me3;`. Its types
 * header declares such a typedef after the tags, before any definition, after the typedef it names, and a use of it
 * through a pointer needs no order (spec 7.4). Else -1: for a tag, an enum, any other type, and a loop of typedefs,
 * which TypeOrder reports.
 */
int ahead_depth(const Symbol &sym);

/** The definition of the function or variable `sym`, or its declaration where it has none. */
const Decl *primary_decl(const Symbol &sym);

/**
 * True for a file-scope declaration that its module's `.c`, for `statics`, or header defines among its declarations,
 * not in its place, as C has no declaration ahead for it (spec 2.3, 7.4): a constant defined in place, in the header
 * if a test file names it (spec 7.9), and in the `.c` a variable of a type has_unrepeatable_type gives, whose header
 * declaration, if it is exported, lacks the length.
 */
bool defined_with_declarations(const Symbol &sym, bool statics);

/** A module's symbols and impl functions ordered by source position, so output does not depend on hash-map order. */
std::vector<const Symbol *> sorted_symbols(const Module &module);

/**
 * Order the program's type definitions (Program::type_definitions) and each module's declarations
 * (Module::declarations), once find_copies has listed the instances. Report the definitions and declarations C can put
 * in no order, and a type definition that names a function or a variable, which come after every type (spec 7.4).
 */
void order_definitions(Program &program);

} // namespace cove
