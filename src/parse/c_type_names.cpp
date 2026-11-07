#include "parse/c_type_names.h"

#include <algorithm>
#include <array>

namespace cove {

namespace {

/** Typedef names from the C23 standard headers plus the most common POSIX ones. */
constexpr auto C_TYPE_NAMES = std::to_array<std::string_view>({
    "size_t",               "ssize_t",              "ptrdiff_t",            "intptr_t",             "uintptr_t",
    "intmax_t",             "uintmax_t",            "int8_t",               "int16_t",              "int32_t",
    "int64_t",              "uint8_t",              "uint16_t",             "uint32_t",             "uint64_t",
    "int_least8_t",         "int_least16_t",        "int_least32_t",        "int_least64_t",        "uint_least8_t",
    "uint_least16_t",       "uint_least32_t",       "uint_least64_t",       "int_fast8_t",          "int_fast16_t",
    "int_fast32_t",         "int_fast64_t",         "uint_fast8_t",         "uint_fast16_t",        "uint_fast32_t",
    "uint_fast64_t",        "wchar_t",              "wint_t",               "char8_t",              "char16_t",
    "char32_t",             "max_align_t",          "nullptr_t",            "FILE",                 "fpos_t",
    "va_list",              "jmp_buf",              "sig_atomic_t",         "time_t",               "clock_t",
    "off_t",                "pid_t",                "mbstate_t",            "div_t",                "ldiv_t",
    "lldiv_t",              "imaxdiv_t",            "float_t",              "double_t",             "fenv_t",
    "fexcept_t",            "thrd_t",               "thrd_start_t",         "mtx_t",                "cnd_t",
    "tss_t",                "tss_dtor_t",           "once_flag",            "memory_order",         "atomic_flag",
    "atomic_bool",          "atomic_int",           "atomic_uint",          "atomic_long",          "atomic_ulong",
    "atomic_size_t",        "errno_t",              "rsize_t",              "constraint_handler_t",
});

} // namespace

bool is_known_c_type_name(std::string_view name) {
    return std::find(C_TYPE_NAMES.begin(), C_TYPE_NAMES.end(), name) != C_TYPE_NAMES.end();
}

} // namespace cove
