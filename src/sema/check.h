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

/** A Cove enum whose every value is known, asked once its type is first needed (spec 7.4). */
struct EnumQuestion {
    TagInfo *tag = nullptr;
    const Module *module = nullptr;  // the enum's own module, in whose C file it is asked
    std::vector<WideInt> values;     // its enumerators' values, in order
};

/** The underlying type of a question's enum: an integer builtin, or an unknown type with the reason. */
using EnumTypeAnswers = std::function<const SemType *(const EnumQuestion &)>;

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

} // namespace cove
