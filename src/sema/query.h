// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#pragma once

#include <array>
#include <ostream>
#include <string>
#include <string_view>

namespace cove {

/** The kinds `cove query` answers, in the order `cove help` names them. */
inline constexpr std::array<std::string_view, 7> QUERY_KINDS = {"def",     "show",  "refs",   "callers",
                                                                 "callees", "impls", "outline"};

/** A `cove query` request: one of QUERY_KINDS, a name or place, and the directory a relative file is taken from. */
struct Query {
    std::string kind;
    std::string subject;
    std::string base_dir;
};

/**
 * Answer `query` (docs/build.md, Queries) from `index`, the text of `cove check --index` of each build, the program's
 * first, writing grep-like lines to `out`.
 *
 * @returns false after reporting a subject that names nothing.
 */
bool answer_query(const Query &query, const std::string &index, std::ostream &out);

} // namespace cove
