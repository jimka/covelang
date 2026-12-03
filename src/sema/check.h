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

/** An enum whose underlying type the C compiler decides (spec 7.4): a header's by its name, a Cove one's by its values. */
struct EnumQuestion {
    TagInfo *tag = nullptr;
    std::vector<WideInt> values;         // a Cove enum's enumerator values, in order; empty for a header's
    std::vector<std::string> constants;  // the constants whose own type to ask, by name (spec 7.4)

    /**
     * A header enum's type as C names it: its TagInfo::name, or for one without a name `__typeof__` of a constant
     * outside `int`, which has the enum's type, or its underlying one, on every compiler; empty where no C names it.
     */
    std::string spelling;
};

/** The C compiler's answer to one question. */
struct EnumAnswer {
    const SemType *underlying = nullptr;          // an integer builtin, or an unknown type with why it cannot tell
    std::vector<const SemType *> constant_types;  // per asked constant: `int`, the enum's type, or such an unknown
};

/** Per question, in order, the C compiler's answer. */
using EnumTypeAnswers = std::function<std::vector<EnumAnswer>(const std::vector<EnumQuestion> &)>;

/**
 * Type checking (architecture stage 4): give every expression in every module its semantic type.
 *
 * Records auto-deref on `.` for the emitter (spec 4.1), warns about ignored results of Cove functions (spec 6), and
 * checks multiple return values: where a call returning several values may appear, `return` lists and destructuring
 * (spec 6.2–6.4).
 * Names the frontend cannot see, such as function-like macros, have unknown type, which spreads and turns off
 * auto-deref and diagnostics.
 *
 * @param underlying_types - the C compiler's answers about the enums whose underlying type it decides (spec 7.4).
 * @returns false if any error was reported (warnings count only under -Werror).
 */
bool check_types(Program &program, const EnumTypeAnswers &underlying_types);

} // namespace cove
