// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#pragma once

#include <functional>
#include <string>
#include <vector>

#include "program.h"
#include "sema/types.h"

namespace cove {

/** A Cove enum without a fixed type, asked with its definition once its type is first needed (spec 7.4). */
struct EnumQuestion {
    TagInfo *tag = nullptr;
    const Module *module = nullptr;  // the enum's own module, in whose C file it is asked
    std::string head;                // the C its values need first: Cove tags and stand-ins (Checker::written_constant)
    std::vector<std::string> values; // each enumerator's value as C, empty for one C computes as the previous plus 1
    std::vector<TagInfo *> tags;     // the Cove tags `head` declares, as CReader::ask takes them
};

/** libclang's answer for an EnumQuestion (spec 7.4). */
struct EnumAnswer {
    const SemType *underlying = nullptr;  // an integer builtin, or an unknown type with the reason
    bool enum_typed_constants = false;    // its constants have the enum's type rather than `int` (C23 6.7.3.3)
};

using EnumTypeAnswers = std::function<EnumAnswer(const EnumQuestion &)>;

/**
 * Type checking (architecture stage 4): give every expression in every module its semantic type.
 *
 * Records auto-deref on `.` for the emitter (spec 4.1), warns about ignored results of Cove functions (spec 6), and
 * checks multiple return values: where a call returning several values may appear, `return` lists and destructuring
 * (spec 6.2–6.4).
 * Names the frontend cannot see, such as function-like macros, have unknown type, which spreads and turns off
 * auto-deref and diagnostics.
 *
 * @param underlying_type - libclang's answer for each Cove enum without a fixed underlying type (spec 7.4).
 * @returns false if any error was reported (warnings count only under -Werror).
 */
bool check_types(Program &program, const EnumTypeAnswers &underlying_type);

/**
 * The qualifiers of the object `expr` designates, with those of each object it is a member, element or column of,
 * which C gives the member or element too (C23 6.5.3.4, 6.7.4); the object a pointer points to is its pointee.
 */
uint8_t object_quals(const Expr *expr);

} // namespace cove
