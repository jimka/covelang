// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include "sema/c_reader.h"

#include <algorithm>
#include <iterator>

namespace cove {

namespace {

/** The in-memory file parse_for_target parses: c_target's is empty, number_limits' declares its probes. */
constexpr const char *TARGET_FILE = "cove-target.c";

/** Parse the C `text` with `cflags` and give `read` the unit; not called for flags libclang rejects. */
void parse_for_target(const std::vector<std::string> &cflags, const std::string &text,
                      const std::function<void(CXTranslationUnit)> &read) {
    std::vector<const char *> args;
    std::ranges::transform(cflags, std::back_inserter(args), [](const std::string &flag) { return flag.c_str(); });
    CXUnsavedFile file{TARGET_FILE, text.data(), text.size()};
    CXIndex index = clang_createIndex(0, 0);
    CXTranslationUnit unit = nullptr;

    if (clang_parseTranslationUnit2(index, TARGET_FILE, args.data(), static_cast<int>(args.size()), &file, 1, 0,
                                    &unit) == CXError_Success) {
        read(unit);
        clang_disposeTranslationUnit(unit);
    }

    clang_disposeIndex(index);
}

/** The number types, in BuiltinKind's order; the last ones are the floating types. */
constexpr size_t FIRST_NUMBER = static_cast<size_t>(BuiltinKind::Bool);
constexpr size_t NUMBERS = static_cast<size_t>(BuiltinKind::LongDouble) - FIRST_NUMBER + 1;
constexpr std::array<const char *, 3> FLOATING_PREFIXES = {"FLT", "DBL", "LDBL"};  // of clang's macros for them

/** The C number_limits parses: a variable of each number type, then a string of each floating type's limits. */
std::string number_probes() {
    std::string text = "#define bool _Bool\ntypedef __int128 int128_t;\ntypedef unsigned __int128 uint128_t;\n"
                       "#define __cove_written(x) #x\n#define __cove_text(x) __cove_written(x)\n";
    std::string prefix(PROBE_PREFIX);

    for (size_t i = 0; i < NUMBERS; i++) {
        std::string type(builtin_spelling(static_cast<BuiltinKind>(FIRST_NUMBER + i), Spelling::C));
        text += "extern " + type + " " + prefix + std::to_string(i) + ";\n";
    }

    for (const std::string floating : FLOATING_PREFIXES) {
        text += "const char *const " + prefix + floating + " = \", largest value \" __cove_text(__" + floating +
                "_MAX__) \", smallest normal value \" __cove_text(__" + floating + "_MIN__) \", \" __cove_text(__" +
                floating + "_DIG__) \" reliable decimal digits\";\n";
    }

    return text;
}

/** `value` in decimal with a `,` between groups of three digits. */
std::string grouped_digits(WideMagnitude value) {
    constexpr int GROUP = 1000;  // three digits
    std::string last = std::to_string(static_cast<int>(value % GROUP));

    return value < GROUP ? last : grouped_digits(value / GROUP) + "," + std::string(3 - last.size(), '0') + last;
}

/** The limits of the integer type `type` of `bytes` bytes, `, 0 to 255`: two's complement, as C23 requires. */
std::string integer_limits(CXType type, long long bytes) {
    constexpr int WIDE_BITS = 128;  // of WideMagnitude, the widest number type
    bool is_unsigned = is_unsigned_kind(type.kind);
    int value_bits = type.kind == CXType_Bool ? 1 : static_cast<int>(bytes) * CHAR_BIT - (is_unsigned ? 0 : 1);
    WideMagnitude max = ~WideMagnitude{0} >> (WIDE_BITS - value_bits);

    return ", " + (is_unsigned ? "0" : "-" + grouped_digits(max + 1)) + " to " + grouped_digits(max);
}

/** The limits that a string of number_probes holds; "" where libclang does not evaluate it. */
std::string floating_limits(CXCursor probe) {
    CXEvalResult result = clang_Cursor_Evaluate(probe);
    bool text = result != nullptr && clang_EvalResult_getKind(result) == CXEval_StrLiteral;
    std::string value = text ? clang_EvalResult_getAsStr(result) : "";

    if (result != nullptr) {
        clang_EvalResult_dispose(result);
    }

    // The suffixes of the constants of `float` and `long double`; the text around them has no capitals.
    std::erase_if(value, [](char c) { return c == 'F' || c == 'L'; });

    return value;
}

} // namespace

std::vector<std::pair<BuiltinKind, std::string>> number_limits(const std::vector<std::string> &cflags) {
    constexpr size_t FLOATING = FLOATING_PREFIXES.size();
    std::vector<std::pair<BuiltinKind, std::string>> limits;

    parse_for_target(cflags, number_probes(), [&limits](CXTranslationUnit unit) {
        std::vector<CXCursor> probes;
        clang_visitChildren(clang_getTranslationUnitCursor(unit), visit_probe, &probes);

        for (size_t i = 0; probes.size() == NUMBERS + FLOATING && i < NUMBERS; i++) {
            CXType type = clang_getCanonicalType(clang_getCursorType(probes[i]));
            long long bytes = clang_isInvalidDeclaration(probes[i]) == 0 ? clang_Type_getSizeOf(type) : 0;
            std::string range = i >= NUMBERS - FLOATING ? floating_limits(probes[i + FLOATING])
                                : bytes > 0             ? integer_limits(type, bytes)
                                                        : "";

            if (bytes > 0 && !range.empty()) {
                limits.emplace_back(static_cast<BuiltinKind>(FIRST_NUMBER + i),
                                    std::to_string(bytes) + (bytes == 1 ? " byte" : " bytes") + range);
            }
        }
    });

    return limits;
}

std::string c_target(const std::vector<std::string> &cflags, std::string &problem) {
    std::string triple;

    parse_for_target(cflags, "", [&triple](CXTranslationUnit unit) {
        CXTargetInfo target = clang_getTranslationUnitTargetInfo(unit);
        triple = take(clang_TargetInfo_getTriple(target));
        clang_TargetInfo_dispose(target);
    });

    problem = triple.empty() ? UNPARSED_FLAGS : "";

    return triple;
}

} // namespace cove
