// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include "sema/types.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <limits>
#include <ranges>
#include <set>
#include <string_view>

#include "modules/imports.h"
#include "program.h"
#include "sema/impls.h"

namespace cove {

namespace {

/** The most bytes a vector may hold (spec 7.11): an AVX-512 register's 64, the widest SIMD register gcc targets. */
constexpr long long MAX_VECTOR_BYTES = 64;

/** The most digits decimal_count reads: 18 decimal digits always fit a `long long`, so std::stoll cannot throw. */
constexpr size_t MAX_COUNT_DIGITS = 18;

/** Integer conversion ranks, low to high. A signed type and its unsigned partner share a rank. */
enum class IntegerRank : uint8_t { Bool, Char, Short, Int, Long, LongLong, Int128, NotInteger };

/** Real floating types, low to high. */
enum class FloatRank : uint8_t { Float, Double, LongDouble, NotFloating };

/** The conversion rank of an integer builtin, or NotInteger. */
IntegerRank integer_rank(BuiltinKind kind) {
    if (kind == BuiltinKind::Bool) {
        return IntegerRank::Bool;
    }

    if (kind == BuiltinKind::Char || kind == BuiltinKind::SignedChar || kind == BuiltinKind::UnsignedChar) {
        return IntegerRank::Char;
    }

    if (kind == BuiltinKind::Short || kind == BuiltinKind::UnsignedShort) {
        return IntegerRank::Short;
    }

    if (kind == BuiltinKind::Int || kind == BuiltinKind::UnsignedInt) {
        return IntegerRank::Int;
    }

    if (kind == BuiltinKind::Long || kind == BuiltinKind::UnsignedLong) {
        return IntegerRank::Long;
    }

    if (kind == BuiltinKind::LongLong || kind == BuiltinKind::UnsignedLongLong) {
        return IntegerRank::LongLong;
    }

    if (kind == BuiltinKind::Int128 || kind == BuiltinKind::UnsignedInt128) {
        return IntegerRank::Int128;
    }

    return IntegerRank::NotInteger;
}

/** The rank of a real floating builtin, or NotFloating. */
FloatRank float_rank(BuiltinKind kind) {
    if (kind == BuiltinKind::Float) {
        return FloatRank::Float;
    }

    if (kind == BuiltinKind::Double) {
        return FloatRank::Double;
    }

    return kind == BuiltinKind::LongDouble ? FloatRank::LongDouble : FloatRank::NotFloating;
}

/**
 * An integer type's conversion rank as a key that compares as C23 6.3.1.1 orders ranks: by width first, and at one
 * width a standard type above a bit-precise one, and `long long` above `long`.
 */
std::tuple<uint32_t, bool, IntegerRank> integer_order(const SemType *type) {
    bool bit_int = is_bit_int(type);

    return {integer_width(type), !bit_int, bit_int ? IntegerRank::Bool : integer_rank(type->builtin)};
}

/** The real floating kinds, then the complex ones, each by FloatRank, for the usual arithmetic conversions. */
constexpr std::array<std::array<BuiltinKind, 3>, 2> FLOATING_KINDS = {{
    {BuiltinKind::Float, BuiltinKind::Double, BuiltinKind::LongDouble},
    {BuiltinKind::FloatComplex, BuiltinKind::DoubleComplex, BuiltinKind::LongDoubleComplex},
}};

/** The rank of the real type of a real or complex floating type, as an index into FLOATING_KINDS' rows; else -1. */
int real_floating_rank(const SemType *type) {
    for (const auto &row : FLOATING_KINDS) {
        if (auto found = std::ranges::find(row, type->builtin); type->kind == SemKind::Builtin && found != row.end()) {
            return static_cast<int>(found - row.begin());
        }
    }

    return -1;
}

/** True for enum types. */
bool is_enum(const SemType *type) {
    return type->kind == SemKind::Tag && type->tag->kind == TagKind::Enum;
}

/** True for real floating builtins and a type parameter bounded by std::ops' `Float` (spec 8.8). */
bool is_floating(const SemType *type) {
    return (type->kind == SemKind::Builtin && float_rank(type->builtin) != FloatRank::NotFloating) ||
           is_float_param(type);
}

/** A builtin type as `spelling` writes it, with its width: `bitint(24)` in Cove, `_BitInt(24)` in C. */
std::string builtin_text(const SemType *type, Spelling spelling) {
    std::string width = is_bit_int(type) ? "(" + std::to_string(type->bits) + ")" : "";

    return std::string(builtin_spelling(type->builtin, spelling)) + width;
}

std::string describe(const SemType *type, const WithModule &with_module, bool inside);

/** Describe a return type list as `(int, struct Error)`, as describe would (describe_type). */
std::string describe_results(const SemType *type, const WithModule &with_module, bool inside) {
    std::string out = "(";

    for (size_t i = 0; i < type->results.size(); i++) {
        out += (i > 0 ? ", " : "") + describe(type->results[i], with_module, inside);
    }

    return out + ")";
}

/** Describe a function type as `result (params)`, as describe would (describe_type). */
std::string describe_function(const SemType *type, const WithModule &with_module, bool inside) {
    std::string out = describe(type->base, with_module, inside) + " (";

    for (size_t i = 0; i < type->params.size(); i++) {
        out += (i > 0 ? ", " : "") + describe(type->params[i], with_module, inside);
    }

    if (type->variadic) {
        out += type->params.empty() ? "..." : ", ...";
    } else if (type->params.empty()) {
        out += "void";
    }

    return out + ")";
}

} // namespace

bool is_unsigned_builtin(BuiltinKind kind) {
    return kind == BuiltinKind::Bool || kind == BuiltinKind::UnsignedChar || kind == BuiltinKind::UnsignedShort ||
           kind == BuiltinKind::UnsignedInt || kind == BuiltinKind::UnsignedLong ||
           kind == BuiltinKind::UnsignedLongLong || kind == BuiltinKind::UnsignedInt128 ||
           kind == BuiltinKind::UnsignedBitInt;
}

uint32_t integer_width(const SemType *type) {
    // By IntegerRank: LP64's sizes, the C ABI of every 64-bit platform Cove targets (spec 2.7), as lane_size's.
    constexpr std::array<uint32_t, 7> WIDTHS = {1, 8, 16, 32, 64, 64, 128};

    return is_bit_int(type) ? type->bits : WIDTHS.at(static_cast<size_t>(integer_rank(type->builtin)));
}

namespace {

/**
 * The bytes of one lane of builtin `kind`, or 0 if it is no lane type (spec 7.11). The sizes are LP64's, the C ABI of
 * every 64-bit platform Cove targets; the frontend needs them only to count `vector_size`'s lanes and apply the limit.
 */
size_t lane_size(BuiltinKind kind) {
    constexpr std::array<std::pair<BuiltinKind, size_t>, 13> SIZES = {{
        {BuiltinKind::Char, 1}, {BuiltinKind::SignedChar, 1}, {BuiltinKind::UnsignedChar, 1},
        {BuiltinKind::Short, 2}, {BuiltinKind::UnsignedShort, 2}, {BuiltinKind::Int, 4},
        {BuiltinKind::UnsignedInt, 4}, {BuiltinKind::Float, 4}, {BuiltinKind::Long, 8},
        {BuiltinKind::UnsignedLong, 8}, {BuiltinKind::LongLong, 8}, {BuiltinKind::UnsignedLongLong, 8},
        {BuiltinKind::Double, 8},
    }};
    const auto *row = std::ranges::find(SIZES, kind, &std::pair<BuiltinKind, size_t>::first);

    return row != SIZES.end() ? row->second : 0;
}

/** The largest `char` every 64-bit target holds: CHAR_MAX where `char` is signed, the smaller of the two (spec 7.13). */
constexpr WideInt PORTABLE_CHAR_MAX = 127;

/** FLT_MANT_DIG of IEEE binary32, the `float` of every target Cove has. */
constexpr int FLOAT_SIGNIFICAND_BITS = 24;

/**
 * DBL_MANT_DIG of IEEE binary64, and the least significand a 64-bit target's `long double` has (64 bits on x86-64, 113
 * on AArch64 Linux, 53 on Apple), so it serves both.
 */
constexpr int DOUBLE_SIGNIFICAND_BITS = 53;

/** The bits `value` needs, as std::bit_width counts them, which takes no 128-bit type. */
int wide_bit_width(WideMagnitude value) {
    int bits = 0;

    for (; value != 0; value >>= 1) {
        bits++;
    }

    return bits;
}

} // namespace

bool is_float_param(const SemType *type) {
    auto is_float = [](const NamePath &bound) { return bound.to.sym() != nullptr && is_float_trait(*bound.to.sym()); };

    return type->kind == SemKind::Param && std::ranges::any_of(type->param->bounds, is_float);
}

bool is_float_or_double(const SemType *type) {
    bool real = type->kind == SemKind::Builtin &&
                (type->builtin == BuiltinKind::Float || type->builtin == BuiltinKind::Double);

    return real || is_float_param(type);
}

size_t lane_bytes(const SemType *lane) {
    // A `T` may be `double`, the wider of the two (spec 7.11).
    return is_float_param(lane) ? lane_size(BuiltinKind::Double)
           : lane->kind == SemKind::Builtin ? lane_size(lane->builtin)
                                             : 0;
}

bool holds_integer(const SemType *type, WideInt value) {
    if (type->kind != SemKind::Builtin && !is_float_param(type)) {
        return false;
    }

    // The value's significant bits, its trailing zeros dropped, fit a significand when every bit up to the lowest set
    // one does; even a 128-bit magnitude is below FLT_MAX, so the exponent always fits.
    if (is_floating(type)) {
        WideMagnitude magnitude = value < 0 ? -static_cast<WideMagnitude>(value) : static_cast<WideMagnitude>(value);

        while (magnitude != 0 && (magnitude & 1) == 0) {
            magnitude >>= 1;
        }

        // A `T` may be `float` (spec 8.4).
        bool narrow = is_float_param(type) || type->builtin == BuiltinKind::Float;
        int significand = narrow ? FLOAT_SIGNIFICAND_BITS : DOUBLE_SIGNIFICAND_BITS;

        return wide_bit_width(magnitude) <= significand;
    }

    if (type->builtin == BuiltinKind::Char) {
        return value >= 0 && value <= PORTABLE_CHAR_MAX;
    }

    bool is_unsigned = is_unsigned_builtin(type->builtin);

    if (!is_integer(type) || (value < 0 && is_unsigned)) {
        return false;
    }

    // A negative value -m needs the bits of m - 1, `~value`, beside the sign bit.
    WideMagnitude bits = static_cast<WideMagnitude>(value < 0 ? ~value : value);

    return static_cast<uint32_t>(wide_bit_width(bits)) <= integer_width(type) - (is_unsigned ? 0 : 1);
}

bool holds_every_value(const SemType *to, const SemType *from) {
    bool builtins = to->kind == SemKind::Builtin && from->kind == SemKind::Builtin;
    bool floating =
        builtins && is_floating(to) && is_floating(from) && float_rank(from->builtin) <= float_rank(to->builtin);

    if (same_type(to, from) || floating) {
        return true;
    }

    // The widest range computed here, that of a 126-bit unsigned type, keeps its maximum below WideInt's.
    constexpr uint32_t WIDEST_RANGE = 126;
    bool is_unsigned = from->kind == SemKind::Builtin && is_unsigned_builtin(from->builtin);

    if (!is_integer(from) || from->kind != SemKind::Builtin || integer_width(from) > WIDEST_RANGE) {
        return false;
    }

    WideInt max = (WideInt{1} << (integer_width(from) - (is_unsigned ? 0 : 1))) - 1;
    WideInt min = is_unsigned ? 0 : -max - 1;

    if (from->builtin == BuiltinKind::Char) {
        min = INT8_MIN;
        max = UINT8_MAX;
    }

    return holds_integer(to, min) && holds_integer(to, max);
}

std::string decimal_text(WideInt value) {
    constexpr int DECIMAL = 10;
    std::string digits;

    for (WideInt rest = value; rest != 0 || digits.empty(); rest /= DECIMAL) {
        WideInt digit = rest % DECIMAL;
        digits.insert(digits.begin(), static_cast<char>('0' + (digit < 0 ? -digit : digit)));
    }

    return (value < 0 ? "-" : "") + digits;
}

std::string c_integer_text(WideInt v) {
    constexpr WideInt LONG_GREATEST = std::numeric_limits<int64_t>::max();
    constexpr WideInt ULONG_GREATEST = std::numeric_limits<uint64_t>::max();
    constexpr int LONG_BITS = 64;

    if (v >= -LONG_GREATEST && v <= ULONG_GREATEST) {
        return decimal_text(v) + (v > LONG_GREATEST ? "u" : "");
    }

    // The least `long`, which no literal spells, as C's `LONG_MIN` does.
    if (v == -LONG_GREATEST - 1) {
        return "(-" + decimal_text(LONG_GREATEST) + " - 1)";
    }

    // 2 to the 64 as two factors of 2 to the 32, each of which a `long` holds.
    return "((int128_t)" + c_integer_text(v >> LONG_BITS) + " * 4294967296 * 4294967296 + " +
           decimal_text(v & ULONG_GREATEST) + "u)";
}

std::string attributes_text(const Attributes &attrs) {
    std::string out;

    for (const Attribute &attr : attrs) {
        if (is_cove_attribute(attr)) {
            continue;
        }

        out += out.empty() ? "" : ", ";
        out += attr.spelling + (attr.has_args ? "(" + join_path(attr.args, ", ") + ")" : "");
    }

    return out.empty() ? "" : "[[" + out + "]]";
}

std::optional<uint64_t> integer_literal_value(std::string_view written) {
    std::string digits(written);
    std::erase(digits, '\'');  // C23's digit separators
    std::string_view text = digits;
    auto strip_suffix = [&] {
        while (!text.empty() && std::string_view("uUlL").find(text.back()) != std::string_view::npos) {
            text.remove_suffix(1);
        }
    };

    // A suffix of `u`, `l` and `ll` letters, or `wb` with a `u` either side of it.
    strip_suffix();

    if (text.ends_with("wb") || text.ends_with("WB")) {
        text.remove_suffix(2);
        strip_suffix();
    }

    // C's integer literal prefixes (C23 6.4.4.2): `0x` hexadecimal, `0b` binary, a leading `0` octal.
    constexpr size_t PREFIX_LENGTH = 2;  // `0x` and `0b` are two characters
    constexpr int DECIMAL = 10;
    constexpr int HEXADECIMAL = 16;
    constexpr int BINARY = 2;
    constexpr int OCTAL = 8;

    int base = DECIMAL;
    bool has_letter_prefix = text.size() > PREFIX_LENGTH && text[0] == '0' &&
                             std::string_view("xXbB").find(text[1]) != std::string_view::npos;

    if (has_letter_prefix) {
        base = text[1] == 'x' || text[1] == 'X' ? HEXADECIMAL : BINARY;
        text.remove_prefix(PREFIX_LENGTH);
    } else if (text.size() > 1 && text[0] == '0') {
        base = OCTAL;
    }

    uint64_t value = 0;
    auto [end, status] = std::from_chars(text.data(), text.data() + text.size(), value, base);
    bool parsed = status == std::errc{} && end == text.data() + text.size() && !text.empty();

    return parsed ? std::optional<uint64_t>(value) : std::nullopt;
}

size_t TypeTable::Structure::operator()(const SemType *type) const {
    constexpr size_t GOLDEN_RATIO = 0x9E3779B97F4A7C15U;  // 2^64 over the golden ratio, which spreads a product's bits
    constexpr int HALF = 32;
    size_t hash = static_cast<size_t>(type->kind) << 8 | type->quals;
    auto add = [&hash](size_t part) {
        hash = (hash ^ part) * GOLDEN_RATIO;
        hash ^= hash >> HALF;
    };
    auto add_type = [&add](const SemType *part) { add(std::hash<const SemType *>{}(part)); };

    add(static_cast<size_t>(type->builtin) << HALF | type->bits);
    add(type->length.value_or(0) << 8 | type->lanes);
    add(std::hash<const void *>{}(type->tag) ^ std::hash<const void *>{}(type->param));
    add_type(type->base);
    std::ranges::for_each(type->params, add_type);
    std::ranges::for_each(type->results, add_type);

    if (type->kind == SemKind::Unknown) {
        add(std::hash<std::string>{}(type->spelling) ^ std::hash<std::string>{}(type->reason));
    }

    return hash;
}

bool TypeTable::Structure::operator()(const SemType *a, const SemType *b) const {
    auto fields = [](const SemType *type) {
        return std::tie(type->kind, type->quals, type->builtin, type->base, type->tag, type->param, type->lanes,
                        type->ext, type->bits, type->variadic, type->length, type->untold_length, type->scalar,
                        type->reported, type->params, type->results, type->spelling, type->reason);
    };

    return fields(a) == fields(b);
}

/** Store a type in the arena, once per structure, so equal types are the same pointer (instances are keyed by it). */
const SemType *TypeTable::make(SemType type) {
    type.quals = type.kind == SemKind::Array ? type.base->quals : type.quals;  // C23 6.7.4.1: as its element's

    if (auto found = _interned.find(&type); found != _interned.end()) {
        return *found;
    }

    bool instance = type.kind == SemKind::Tag && !type.tag->type_args.empty();
    bool ext_part = false;
    type.nesting = 0;
    type.c_tag = type.kind == SemKind::Tag && type.tag->def == nullptr;
    type.declared_tag = type.kind == SemKind::Tag && type.tag->c_declared_only;

    for (const SemType *part : type_parts(&type)) {
        type.nesting = std::max(type.nesting, part->nesting);
        type.c_tag |= part->c_tag;
        type.declared_tag |= part->declared_tag;
        ext_part |= part->plain != part->unqualified;
    }

    type.nesting += type.kind == SemKind::Pointer || type.kind == SemKind::Function || instance ? 1 : 0;
    SemType &made = _types.emplace_back(std::move(type));
    _interned.insert(&made);
    made.unqualified = &made;

    if (made.kind == SemKind::Array) {
        made.unqualified = array_of(made.base->unqualified, made.length, made.untold_length);
    } else if (made.quals != 0) {
        SemType unqualified = made;
        unqualified.quals = 0;
        made.unqualified = make(std::move(unqualified));
    }

    made.plain = made.unqualified != &made ? made.unqualified->plain
                 : made.ext                ? vector(made.base, made.lanes)
                 : ext_part ? with_parts(&made, [this](const SemType *part) { return type_argument(part); })
                            : &made;

    return &made;
}

/** Store a new TagInfo in the arena, named in messages as `struct name`, or `struct <anonymous>` if `name` is empty. */
TagInfo &TypeTable::make_tag(TagKind kind, const std::string &name, const TagDecl *def) {
    TagInfo info;
    info.kind = kind;
    info.own_name = std::string(tag_keyword(kind)) + " " + (name.empty() ? "<anonymous>" : name);
    info.def = def;
    info.underlying = kind == TagKind::Enum ? unknown() : nullptr;  // until tag_of or decide_enum tells it
    _tags.push_back(std::move(info));

    return _tags.back();
}

/** The unknown type of `spelling`, made on first use, whose reason names the C type. */
const SemType *TypeTable::unknown(const std::string &spelling, bool scalar) {
    if (spelling.empty()) {
        return _silent;
    }

    SemType type;
    type.spelling = spelling;
    type.scalar = scalar;
    type.reason = "the C type '" + spelling + "' is one Cove does not model";

    return make(std::move(type));
}

/** The unknown type of `reason`, made on first use. */
const SemType *TypeTable::untold(const std::string &reason) {
    SemType type;
    type.reason = reason;

    return make(std::move(type));
}

const SemType *TypeTable::too_large_enum(const std::string &name) {
    return untold("clang has no integer type that holds every value of '" + name + "'");
}

const SemType *TypeTable::reported(const SemType *type) {
    if (type->kind != SemKind::Unknown || type->reason.empty() || type->reported) {
        return type;
    }

    SemType copy = *type;
    copy.reported = true;

    return make(std::move(copy));
}

/** The unqualified type of a builtin, made on first use. */
const SemType *TypeTable::builtin(BuiltinKind kind) {
    auto it = _builtins.find(kind);

    if (it != _builtins.end()) {
        return it->second;
    }

    SemType type;
    type.kind = SemKind::Builtin;
    type.builtin = kind;

    return _builtins[kind] = make(std::move(type));
}

/** The type of `nullptr`, made on first use. */
const SemType *TypeTable::bit_int(bool is_unsigned, uint32_t bits) {
    SemType type;
    type.kind = SemKind::Builtin;
    type.builtin = is_unsigned ? BuiltinKind::UnsignedBitInt : BuiltinKind::BitInt;
    type.bits = bits;

    return make(std::move(type));
}

const SemType *TypeTable::nullptr_type() {
    if (_nullptr == nullptr) {
        SemType type;
        type.kind = SemKind::Nullptr;
        _nullptr = make(std::move(type));
    }

    return _nullptr;
}

/** `type` with `quals` added, an array's to its element (C23 6.7.4.1); unknown stays unqualified. */
const SemType *TypeTable::with_quals(const SemType *type, uint8_t quals) {
    if (quals == 0 || type->kind == SemKind::Unknown) {
        return type;
    }

    if (type->kind == SemKind::Array) {
        return array_of(with_quals(type->base, quals), type->length, type->untold_length);
    }

    SemType copy = *type;
    copy.quals = static_cast<uint8_t>(copy.quals | quals);

    return make(std::move(copy));
}

const SemType *TypeTable::derived(SemKind kind, const SemType *base, std::optional<uint64_t> length, bool untold) {
    SemType type;
    type.kind = kind;
    type.base = base;
    type.length = length;
    type.untold_length = untold && !length.has_value();

    return make(std::move(type));
}

/** A pointer to `pointee`. */
const SemType *TypeTable::pointer_to(const SemType *pointee) {
    return derived(SemKind::Pointer, pointee, std::nullopt, false);
}

const SemType *TypeTable::array_of(const SemType *element, std::optional<uint64_t> length, bool untold) {
    return derived(SemKind::Array, element, length, untold);
}

/**
 * A function type. Each parameter is adjusted as C does, an array to a pointer, and neither its qualifiers nor the
 * result's are part of the type (C23 6.7.7.4), so equal types intern as one.
 */
const SemType *TypeTable::function(const SemType *result, std::vector<const SemType *> params, bool variadic) {
    for (const SemType *&param : params) {
        param = without_quals(decayed(param));
    }

    SemType type;
    type.kind = SemKind::Function;
    type.base = without_quals(result);
    type.params = std::move(params);
    type.variadic = variadic;

    return make(std::move(type));
}

/** A return type list's result type (spec 6.2). */
const SemType *TypeTable::results(std::vector<const SemType *> elements) {
    SemType type;
    type.kind = SemKind::Results;
    type.results = std::move(elements);

    return make(std::move(type));
}

const SemType *TypeTable::vector(const SemType *lane, uint8_t lanes, bool ext) {
    SemType type;
    type.kind = SemKind::Vector;
    type.base = lane;
    type.lanes = lanes;
    type.ext = ext;

    return make(std::move(type));
}

const SemType *TypeTable::matrix(const SemType *column, uint8_t columns) {
    SemType type;
    type.kind = SemKind::Matrix;
    type.base = column;
    type.lanes = columns;

    return make(std::move(type));
}

/** gcc's mask of a comparison of 8-byte lanes has `long` lanes, and of 1-byte lanes `signed char` ones (spec 7.11). */
const SemType *TypeTable::lane_mask(const SemType *vector) {
    size_t size = lane_bytes(vector->base);
    BuiltinKind kind = size == 8   ? BuiltinKind::Long
                       : size == 4 ? BuiltinKind::Int
                       : size == 2 ? BuiltinKind::Short
                                   : BuiltinKind::SignedChar;

    return this->vector(builtin(kind), vector->lanes, vector->ext);
}

/** The type of a tag, one per TagInfo; a Cove enum's underlying type decided first while decide_enum is set. */
const SemType *TypeTable::tag_type(TagInfo &tag) {
    if (decide_enum && tag.kind == TagKind::Enum && tag.def != nullptr) {
        decide_enum(tag);
    }

    if (tag.type == nullptr) {
        SemType type;
        type.kind = SemKind::Tag;
        type.tag = &tag;
        tag.type = make(std::move(type));
    }

    return tag.type;
}

/** The TagInfo of a module-level tag symbol. */
TagInfo &TypeTable::tag_for_symbol(const Symbol &sym) {
    auto it = _symbol_tags.find(&sym);

    if (it != _symbol_tags.end()) {
        return *it->second;
    }

    TagInfo &tag = make_tag(sym.tag_kind, sym.name, sym.tag_def);
    tag.sym = &sym;
    _symbol_tags[&sym] = &tag;

    return tag;
}

/** The type of a type parameter, one per parameter. */
const SemType *TypeTable::type_param(const TypeParam &param) {
    SemType type;
    type.kind = SemKind::Param;
    type.param = &param;

    return make(std::move(type));
}

/** The instance of a generic struct, named in messages as `struct Pair<int, double>`. */
TagInfo &TypeTable::instance_tag(const Symbol &generic, std::vector<const SemType *> args) {
    std::ranges::transform(args, args.begin(), [this](const SemType *arg) { return type_argument(arg); });
    TagInfo *&instance = _instances[{&generic, args}];

    if (instance == nullptr) {
        instance = &make_tag(TagKind::Struct, generic.name, generic.tag_def);
        instance->own_name.clear();  // spelled by name() on first use (spec 8.5)
        instance->sym = &generic;
        instance->type_args = std::move(args);
    }

    return *instance;
}

const std::string &TagInfo::name() const {
    // Only an instance's is empty: spelled now, as messages ask, since it may double with each level (spec 8.5).
    if (own_name.empty() && sym != nullptr) {
        std::string described;

        for (const SemType *arg : type_args) {
            described += (described.empty() ? "" : ", ") + describe_type(arg);
        }

        own_name = "struct " + sym->name + "<" + described + ">";
    }

    return own_name;
}

std::vector<const SemType *> TypeTable::substitute_all(const std::vector<const SemType *> &types,
                                                     const Substitution &substitution) {
    std::vector<const SemType *> result;

    for (const SemType *type : types) {
        result.push_back(substitute(type, substitution));
    }

    return result;
}

const SemType *TypeTable::substitute(const SemType *type, const Substitution &substitution) {
    if (type->kind == SemKind::Param) {
        auto bound = substitution.find(type->param);

        return bound == substitution.end() ? type : with_quals(bound->second, type->quals);
    }

    return with_parts(type, [&](const SemType *part) { return substitute(part, substitution); });
}

const SemType *TypeTable::with_parts(const SemType *type, const std::function<const SemType *(const SemType *)> &part) {
    bool instance = type->kind == SemKind::Tag && !type->tag->type_args.empty();
    auto replace = [&part](std::vector<const SemType *> &types) { std::ranges::transform(types, types.begin(), part); };

    if (type->base == nullptr && type->params.empty() && type->results.empty() && !instance) {
        return type;
    }

    SemType copy = *type;
    copy.base = type->base != nullptr ? part(type->base) : nullptr;
    replace(copy.params);
    replace(copy.results);

    if (type->kind == SemKind::Function) {
        return function(copy.base, std::move(copy.params), copy.variadic);
    }

    if (instance) {
        std::vector<const SemType *> args = type->tag->type_args;
        replace(args);
        copy.tag = &instance_tag(*type->tag->sym, std::move(args));
    }

    return make(std::move(copy));
}

const std::vector<Field> *TypeTable::instance_fields(TagInfo &instance) {
    if (instance.fields_state != FieldsState::Built) {
        const TagInfo &generic = tag_for_symbol(*instance.sym);

        if (generic.fields_state != FieldsState::Built) {
            return nullptr;
        }

        Substitution substitution = bind_type_params(instance.def->type_params, instance.type_args);

        for (const Field &field : generic.fields) {
            instance.fields.push_back(field);
            instance.fields.back().type = substitute(field.type, substitution);
        }

        instance.fields_state = FieldsState::Built;
    }

    return &instance.fields;
}

/**
 * The TagInfo of a block-scope or anonymous tag definition, an anonymous one with its C spelling (TagInfo::c_spelling).
 */
TagInfo &TypeTable::tag_for_definition(const TagDecl &def) {
    auto it = _definition_tags.find(&def);

    if (it != _definition_tags.end()) {
        return *it->second;
    }

    TagInfo &tag = make_tag(def.kind, def.name.spelling(), &def);
    _definition_tags[&def] = &tag;

    // C knows a tag without a name by the file-scope typedef that declares it as itself, and by the tag the generated C
    // gives it, that typedef's C name, where the typedef declares it through pointers (spec 7.4); any other only a
    // question names, as it names its stand-ins (spec 2.4).
    if (!def.has_name()) {
        const Symbol *named_by = def.typedef_sym;
        bool itself = named_by != nullptr && named_by->decl->type == named_by->decl->group->base;
        tag.c_spelling = itself                ? named_by->c_name
                         : named_by != nullptr ? c_tag_spelling(tag)
                                               : "__cove_anonymous_" + std::to_string(_tags.size());
    }

    return tag;
}

/** The TagInfo of a tag no Cove module declares, shared by kind and name. */
TagInfo &TypeTable::c_tag(TagKind kind, const std::string &name) {
    auto key = std::make_pair(kind, name);
    auto it = _c_tags.find(key);

    if (it != _c_tags.end()) {
        return *it->second;
    }

    TagInfo &tag = make_tag(kind, name, nullptr);
    _c_tags[key] = &tag;

    return tag;
}

/** A new C tag with no name of its own; each call makes a distinct tag. */
TagInfo &TypeTable::anonymous_c_tag(TagKind kind, const std::string &typedef_name) {
    TagInfo &tag = make_tag(kind, "", nullptr);
    tag.own_name = typedef_name.empty() ? tag.own_name : typedef_name;

    return tag;
}

/** A C tag of another definition: a new tag each call. */
TagInfo &TypeTable::distinct_c_tag(TagKind kind, const std::string &name) {
    return make_tag(kind, name, nullptr);
}

/** A C tag declared only: a new tag each call, without members. */
TagInfo &TypeTable::declared_c_tag(TagKind kind, const std::string &name) {
    TagInfo &tag = make_tag(kind, name, nullptr);
    tag.c_declared_only = true;

    return tag;
}

TagInfo *TypeTable::find_c_tag(TagKind kind, const std::string &name) const {
    auto it = _c_tags.find(std::make_pair(kind, name));

    return it == _c_tags.end() ? nullptr : it->second;
}

void TypeTable::attach_symbol(TagInfo &tag, const Symbol &sym) {
    tag.sym = &sym;
    _symbol_tags[&sym] = &tag;
}

/** Array-to-pointer and function-to-pointer decay. */
const SemType *TypeTable::decayed(const SemType *type) {
    if (type->kind == SemKind::Array || type->kind == SemKind::Function) {
        return pointer_to(type->kind == SemKind::Array ? type->base : type);
    }

    return type;
}

/** Integer promotion of an arithmetic type, an enum by its underlying type; unknown for anything else. */
const SemType *TypeTable::promoted(const SemType *type) {
    if (type->kind == SemKind::Unknown) {
        return type;
    }

    if (is_enum(type)) {
        return promoted(integer_type_of(type));
    }

    // Bit-precise types are not promoted (C23 6.3.1.1).
    if (is_floating(type) || is_complex(type) || is_bit_int(type)) {
        return without_quals(type);
    }

    if (type->kind != SemKind::Builtin) {
        return unknown();
    }

    IntegerRank rank = integer_rank(type->builtin);

    if (rank == IntegerRank::NotInteger) {
        return unknown();
    }

    return rank < IntegerRank::Int ? builtin(BuiltinKind::Int) : builtin(type->builtin);
}

/** The usual arithmetic conversions; unknown if either side is not arithmetic. */
const SemType *TypeTable::common_arithmetic(const SemType *a, const SemType *b) {
    for (auto [side, other] : {std::pair{a, b}, std::pair{b, a}}) {
        // Every floating type Cove models ranks higher than `_Float16`.
        if (side->kind == SemKind::Unknown) {
            return is_half(side) && (is_floating(other) || is_complex(other)) ? other : side;
        }
    }

    if (!is_arithmetic(a) || !is_arithmetic(b)) {
        return unknown();
    }

    // The checker has converted the operand beside a `T` bounded by ops::Float to it, or reported it (spec 8.4).
    for (const SemType *side : {a, b}) {
        if (is_float_param(side)) {
            return without_quals(side);
        }
    }

    // A floating operand: the higher real rank of the two, complex when either is (C23 6.3.1.8).
    if (!is_integer(a) || !is_integer(b)) {
        int rank = std::max(real_floating_rank(a), real_floating_rank(b));

        return builtin(FLOATING_KINDS.at(is_complex(a) || is_complex(b) ? 1 : 0).at(static_cast<size_t>(rank)));
    }

    const SemType *left = promoted(a);
    const SemType *right = promoted(b);

    // An enum whose underlying type Cove cannot tell (spec 7.4).
    if (left->kind == SemKind::Unknown || right->kind == SemKind::Unknown) {
        return left->kind == SemKind::Unknown ? left : right;
    }

    const SemType *higher = integer_order(left) > integer_order(right) ? left : right;
    const SemType *lower = higher == left ? right : left;

    if (left == right || is_unsigned_builtin(left->builtin) == is_unsigned_builtin(right->builtin) ||
        is_unsigned_builtin(higher->builtin)) {
        return higher;
    }

    // The signed type ranks higher: it holds every value of the other when it is wider, else both convert to its
    // unsigned counterpart.
    if (integer_width(higher) > integer_width(lower)) {
        return higher;
    }

    constexpr auto UNSIGNED_OF = std::to_array<std::pair<BuiltinKind, BuiltinKind>>({
        {BuiltinKind::Int, BuiltinKind::UnsignedInt}, {BuiltinKind::Long, BuiltinKind::UnsignedLong},
        {BuiltinKind::LongLong, BuiltinKind::UnsignedLongLong}, {BuiltinKind::Int128, BuiltinKind::UnsignedInt128},
    });
    const auto *row = std::ranges::find(UNSIGNED_OF, higher->builtin, &std::pair<BuiltinKind, BuiltinKind>::first);

    return is_bit_int(higher) ? bit_int(true, higher->bits) : builtin(row->second);
}

namespace {

/**
 * A struct, union or enum as describe_type names it: as messages do, but with `with_module` an instance by its
 * generic's name and its arguments, and inside an instance's spelling one a module declares with that module's path
 * where `with_module` takes its symbol, `struct geo::P`.
 */
std::string tag_spelling(const TagInfo &tag, const WithModule &with_module, bool inside) {
    const Symbol *sym = tag.sym;
    bool instance = !tag.type_args.empty();

    if (!with_module || (!instance && !inside) || sym == nullptr || sym->module == nullptr) {
        return tag.name();
    }

    std::string path = with_module(*sym) ? sym->module->name + "::" : "";
    std::string name = std::string(tag_keyword(tag.kind)) + " " + path + sym->name;
    std::string args;

    for (const SemType *arg : tag.type_args) {
        args += (args.empty() ? "" : ", ") + describe(arg, with_module, true);
    }

    return instance ? name + "<" + args + ">" : name;
}

/** describe_type, `inside` an instance's spelling or not (tag_spelling). */
std::string describe(const SemType *type, const WithModule &with_module, bool inside) {
    std::string quals = qualifiers_text(type->quals, Spelling::Cove);

    switch (type->kind) {
    case SemKind::Unknown:
        return type->spelling.empty() ? "<unknown>" : quals + type->spelling;
    case SemKind::Builtin:
        return quals + builtin_text(type, Spelling::Cove);
    case SemKind::Nullptr:
        return "nullptr_t";
    case SemKind::Pointer: {
        if (!quals.empty()) {
            quals.pop_back();
        }

        return describe(type->base, with_module, inside) + " *" + quals;
    }
    case SemKind::Array: {
        // An array of arrays shows its lengths in declared order, as `int[2][3]`.
        std::string lengths;
        const SemType *element = type;

        for (; element->kind == SemKind::Array; element = element->base) {
            lengths += "[" + (element->length          ? std::to_string(*element->length)
                               : element->untold_length ? "?"
                                                        : "") + "]";
        }

        return describe(element, with_module, inside) + lengths;
    }
    case SemKind::Function:
        return describe_function(type, with_module, inside);
    case SemKind::Tag:
        return quals + tag_spelling(*type->tag, with_module, inside);
    case SemKind::Results:
        return describe_results(type, with_module, inside);
    case SemKind::Param:
        return quals + type->param->name.name;
    case SemKind::Vector:
        return quals + describe(type->base, with_module, inside) + "<" + std::to_string(type->lanes) + ">";
    case SemKind::Matrix:
        return quals + describe(type->base->base, with_module, inside) + "<" + std::to_string(type->lanes) +
               "," + std::to_string(type->base->lanes) + ">";
    }

    return "<unknown>";
}

}

std::string describe_type(const SemType *type, const WithModule &with_module) {
    return describe(type, with_module, false);
}

/** True for `void`. */
bool is_void(const SemType *type) {
    return type->kind == SemKind::Builtin && type->builtin == BuiltinKind::Void;
}

/** True if `expr`, checked, is a bit-field itself, in parentheses or not; `+f.a` is its value. */
bool is_bit_field(const Expr *expr) {
    const Field *field = strip_parens(expr)->access->field;

    return field != nullptr && field->bit_field;
}

bool is_pointer(const SemType *type) {
    return type->kind == SemKind::Pointer;
}

const SemType *integer_type_of(const SemType *type) {
    return is_enum(type) ? type->tag->underlying : type;
}

/** True for integer builtins (including `bool` and `char`) and enums. */
bool is_integer(const SemType *type) {
    if (is_enum(type)) {
        return true;
    }

    bool standard = type->kind == SemKind::Builtin && integer_rank(type->builtin) != IntegerRank::NotInteger;

    return standard || is_bit_int(type);
}

/** True for integer, real floating and complex types. */
bool is_arithmetic(const SemType *type) {
    return is_integer(type) || is_floating(type) || is_complex(type);
}

bool is_complex(const SemType *type) {
    return real_floating_rank(type) >= 0 && !is_floating(type);
}

bool is_bit_int(const SemType *type) {
    return type->kind == SemKind::Builtin &&
           (type->builtin == BuiltinKind::BitInt || type->builtin == BuiltinKind::UnsignedBitInt);
}

bool nests_too_deep(const SemType *type) {
    return type->nesting > MAX_TYPE_ARGUMENT_DEPTH;
}

std::string endless_instantiation(const Symbol &generic) {
    return "instantiating '" + generic.name + "' does not end: its type arguments nest more than " +
           std::to_string(MAX_TYPE_ARGUMENT_DEPTH) + " levels deep (spec 8.5)";
}

namespace {

/** The type parameters of `generic`, its impl's first, as types: what its copies' arguments are written over. */
std::vector<const SemType *> own_params(TypeTable &types, const Symbol &generic) {
    std::vector<const SemType *> own;

    for (const std::vector<TypeParam> *list : {generic.impl_type_params(), generic.type_params()}) {
        for (size_t i = 0; list != nullptr && i < list->size(); i++) {
            own.push_back(types.type_param((*list)[i]));
        }
    }

    return own;
}

/**
 * True if a stretch whose written types make `image` of its generic's parameters `own` nests one of them ever deeper
 * when repeated: some parameter's image holds, strictly inside it, a parameter whose images lead back to it.
 * Qualifiers alone do not count: `const T` is `T` again.
 */
bool nests_ever_deeper(const std::vector<const SemType *> &own, const std::vector<const SemType *> &image) {
    size_t n = own.size();
    std::vector<std::vector<bool>> leads(n, std::vector<bool>(n));  // leads[a][b]: repeating puts `b` into `a`'s image

    for (size_t a = 0; a < n; a++) {
        for (size_t b = 0; b < n; b++) {
            leads[a][b] = holds(image[a], *own[b]->param);
        }
    }

    for (size_t via = 0; via < n; via++) {
        for (size_t a = 0; a < n; a++) {
            for (size_t b = 0; b < n; b++) {
                leads[a][b] = leads[a][b] || (leads[a][via] && leads[via][b]);
            }
        }
    }

    // A parameter whose image is not a parameter holds each parameter in it strictly inside.
    auto deeper = [&](size_t a) { return image[a]->kind != SemKind::Param && leads[a][a]; };

    return std::ranges::any_of(std::views::iota(size_t{0}, n), deeper);
}

/**
 * True if the steps of `chain` from copy `from` to copy `to`, made again and again from copy `to`, never fail and make
 * a copy that nests too deep before one already made, the two copies counted as made (spec 8.5).
 */
bool repeats_too_deep(const std::vector<GenericCopy> &chain, const RepeatStep &step, size_t from, size_t to) {
    std::set<std::vector<const SemType *>> made = {chain[from].args, chain[to].args};

    for (std::optional<std::vector<const SemType *>> args = chain[to].args;;) {
        for (size_t i = from; i < to && args.has_value(); i++) {
            args = step(i, *args);
        }

        if (!args.has_value() || !made.insert(*args).second) {
            return false;
        }

        if (std::ranges::any_of(*args, nests_too_deep)) {
            return true;
        }
    }
}

} // namespace

const Symbol *endless_generic_of(TypeTable &types, const std::vector<GenericCopy> &chain, const RepeatStep &step) {
    std::set<const Symbol *> tried;

    // Each generic from its last copy only, back over the chain to its first, composing the written steps on the way.
    for (size_t to = chain.size(); to-- > 1;) {
        const Symbol *generic = chain[to].generic;
        std::vector<const SemType *> own = own_params(types, *generic);
        std::optional<std::vector<const SemType *>> image = own;  // copy `to`'s arguments over copy `from`'s parameters
        auto first = static_cast<size_t>(std::ranges::find(chain, generic, &GenericCopy::generic) - chain.begin());

        for (size_t from = tried.insert(generic).second ? to : 0; from-- > first;) {
            // Step `from` made from its generic's own parameters, the arguments of copy `from + 1` over them.
            auto written = image ? step(from, own_params(types, *chain[from].generic)) : std::nullopt;
            image = written ? image : std::nullopt;
            Substitution put = written ? bind_function_type_args(*chain[from + 1].generic, *written) : Substitution{};

            for (size_t i = 0; image.has_value() && i < image->size(); i++) {
                (*image)[i] = types.substitute((*image)[i], put);
            }

            bool grows = chain[from].generic == generic && (!image.has_value() || nests_ever_deeper(own, *image));

            if (grows && repeats_too_deep(chain, step, from, to)) {
                return generic;
            }
        }
    }

    return chain.back().generic;
}

std::vector<const SemType *> type_parts(const SemType *type) {
    std::vector<const SemType *> parts = type->kind == SemKind::Tag       ? type->tag->type_args
                                         : type->kind == SemKind::Results ? type->results
                                                                          : type->params;

    if (type->base != nullptr) {
        parts.push_back(type->base);
    }

    return parts;
}

bool holds_param(const SemType *type) {
    return type->kind == SemKind::Param || std::ranges::any_of(type_parts(type), holds_param);
}

bool holds(const SemType *type, const TypeParam &param) {
    return (type->kind == SemKind::Param && type->param == &param) ||
           std::ranges::any_of(type_parts(type), [&](const SemType *part) { return holds(part, param); });
}

/** True for struct and union types. */
bool is_record(const SemType *type) {
    return type->kind == SemKind::Tag && type->tag->kind != TagKind::Enum;
}

bool is_struct(const SemType *type) {
    return type != nullptr && type->kind == SemKind::Tag && type->tag->kind == TagKind::Struct;
}

bool is_callable(const SemType *type) {
    const SemType *called = type != nullptr && type->kind == SemKind::Pointer ? type->base : type;

    return called != nullptr && called->kind == SemKind::Function;
}

bool undefined_c_tag(const TagInfo &tag) {
    bool c_tag = tag.def == nullptr && (tag.sym == nullptr || tag.sym->is_c_struct());

    return tag.c_declared_only || (c_tag && tag.kind != TagKind::Enum && tag.fields_state != FieldsState::Built);
}

bool reads_field(const SemType *type, const std::string &name) {
    const TagInfo *tag = is_record(type) && type->tag->fields_state == FieldsState::Built ? type->tag : nullptr;
    bool field = tag != nullptr && std::ranges::find(tag->fields, name, &Field::name) != tag->fields.end();

    return type->kind == SemKind::Vector ? swizzle_shaped(name) : field;
}

/** The struct a `compose` field of type `type` promotes from: an unqualified struct with a definition; else null. */
TagInfo *composable_struct(const SemType *type) {
    bool is_struct = type->kind == SemKind::Tag && type->tag->kind == TagKind::Struct;

    bool defined = is_struct && (type->tag->def != nullptr || type->tag->fields_state == FieldsState::Built);

    return defined && type->quals == 0 ? type->tag : nullptr;
}

const SemType *slice_element(const SemType *type) {
    const TagInfo *tag = type != nullptr && type->kind == SemKind::Tag ? type->tag : nullptr;
    bool slice = tag != nullptr && tag->type_args.size() == 1 && is_std(tag->sym, "std::slice", "Slice");

    return slice ? tag->type_args[0] : nullptr;
}

bool is_std_str(const SemType *type) {
    return type != nullptr && type->kind == SemKind::Tag && is_std(type->tag->sym, "std::string", "Str");
}

const StdSubscripts *std_subscripts(const SemType *type) {
    static constexpr std::array<StdSubscripts, 6> TYPES = {{
        {.module = "std::slice", .name = "Slice", .owns = false, .parts = true, .inside = false},
        {.module = "std::string", .name = "Str", .owns = false, .parts = true, .inside = false},
        {.module = "std::list", .name = "List", .owns = true, .parts = true, .inside = false},
        {.module = "std::list", .name = "SmallList", .owns = true, .parts = true, .inside = true},
        {.module = "std::list", .name = "SegmentedList", .owns = true, .parts = false, .inside = false},
        {.module = "std::deque", .name = "Deque", .owns = true, .parts = false, .inside = false},
    }};
    const Symbol *sym = type != nullptr && type->kind == SemKind::Tag ? type->tag->sym : nullptr;
    const auto *row = std::ranges::find_if(TYPES, [sym](const auto &of) { return is_std(sym, of.module, of.name); });

    return row != TYPES.end() ? row : nullptr;
}

bool adds_qualifiers(const SemType *from, const SemType *element) {
    return from != nullptr && element != nullptr && same_type(from, element) &&
           (element->quals & from->quals) == from->quals && ((element->quals ^ from->quals) & QUAL_ATOMIC) == 0;
}

namespace {

/** What compatible_as asks of two types. */
enum class Rule : uint8_t {
    Compatible,  // C's compatibility (C23 6.2.7)
    Signature,   // the same, but an enum is compatible only with itself (spec 3.3)
    Same,        // one C type: as Signature, and arrays of one length
    Exact        // as Signature, without qualifiers below the top level and functions' parameters (spec 7.13)
};

/**
 * True if C counts `a` and `b` as one tag: the same one, two instances of one generic for the same types, or a tag one
 * C file only declares and one of its kind and C name, not a block's, that another defines (C23 6.2.7, spec 2.4).
 */
bool one_tag(const TagInfo &a, const TagInfo &b) {
    bool instances = !a.type_args.empty() && a.sym == b.sym && same_arguments(a.type_args, b.type_args);
    bool declared = a.c_declared_only != b.c_declared_only && a.kind == b.kind && !is_block_tag(a) && !is_block_tag(b);

    return &a == &b || instances || (declared && c_tag_spelling(a) == c_tag_spelling(b));
}

/** How `a` and `b` compare by `rule`, their own qualifiers only when `quals`, as a parameter's do not count. */
Compatibility compatible_as(const SemType *a, const SemType *b, bool quals, Rule rule) {
    bool same_quals = !quals || a->quals == b->quals;

    if (a->plain == b->plain && same_quals) {
        return Compatibility::Yes;
    }

    // A spelled unknown type is a canonical C type Cove does not model, so it is only itself.
    if (a->kind == SemKind::Unknown || b->kind == SemKind::Unknown) {
        auto unspelled = [](const SemType *type) { return type->kind == SemKind::Unknown && type->spelling.empty(); };
        bool one = a->kind == b->kind && a->spelling == b->spelling && same_quals;

        return unspelled(a) || unspelled(b) ? Compatibility::Unknown : one ? Compatibility::Yes : Compatibility::No;
    }

    // An enum is compatible with its underlying type (C23 6.7.3.3), at any pointer level.
    for (auto [one, other] : {std::pair{a, b}, std::pair{b, a}}) {
        if (rule == Rule::Compatible && is_enum(one) && other->kind == SemKind::Builtin && same_quals) {
            const SemType *underlying = one->tag->underlying;

            return !is_integer(underlying)         ? Compatibility::Unknown
                   : same_type(underlying, other) ? Compatibility::Yes
                                                  : Compatibility::No;
        }
    }

    bool deep = rule != Rule::Exact;

    if (a->kind != b->kind || !same_quals || a->lanes != b->lanes || a->results.size() != b->results.size() ||
        (deep && (a->variadic != b->variadic || a->params.size() != b->params.size())) ||
        (a->length && b->length && a->length != b->length)) {
        return Compatibility::No;
    }

    // Any other type without parts is only itself.
    if (a->base == nullptr && a->kind != SemKind::Results) {
        return a->kind == SemKind::Tag && one_tag(*a->tag, *b->tag) ? Compatibility::Yes : Compatibility::No;
    }

    Compatibility result = a->base != nullptr ? compatible_as(a->base, b->base, deep, rule) : Compatibility::Yes;

    for (auto parts : {&SemType::params, &SemType::results}) {
        for (size_t i = 0; deep && i < (a->*parts).size(); i++) {
            result = std::min(result, compatible_as((a->*parts)[i], (b->*parts)[i], false, rule));
        }
    }

    // One C type has one length: `[]` is not `[3]`, and a length Cove does not compute may be either.
    bool untold = rule == Rule::Same && (a->untold_length || b->untold_length);

    return untold ? std::min(result, Compatibility::Unknown)
                  : (rule == Rule::Same && a->length != b->length ? Compatibility::No : result);
}

} // namespace

bool same_type(const SemType *a, const SemType *b) {
    bool declared = a->declared_tag || b->declared_tag;  // which another C file may define (one_tag)

    return !is_unknown(a) && (a->plain == b->plain ||
                              (declared && compatible_as(a, b, false, Rule::Same) == Compatibility::Yes));
}

Compatibility compatible(const SemType *a, const SemType *b) {
    return compatible_as(a, b, true, Rule::Compatible);
}

Compatibility same_c_type(const SemType *a, const SemType *b) {
    return compatible_as(a, b, true, Rule::Same);
}

bool matches_trait_type(const SemType *trait, const SemType *impl) {
    return compatible_as(trait, impl, false, Rule::Signature) != Compatibility::No;
}

bool matches_exactly(const SemType *value, const SemType *param) {
    return compatible_as(value, param, false, Rule::Exact) == Compatibility::Yes;
}

int stored_lanes(int lanes) {
    return lanes == 3 ? 4 : lanes;
}

bool valid_vector(const SemType *lane, long long lanes) {
    size_t size = lane_bytes(lane);
    bool power_of_two = lanes > 0 && (lanes & (lanes - 1)) == 0;

    return size != 0 && (lanes == 3 || (power_of_two && lanes * static_cast<long long>(size) <= MAX_VECTOR_BYTES));
}

std::string vector_spelling(const std::string &lane, long long lanes, bool ext) {
    if (ext) {
        return "typeof(" + lane + " __attribute__((ext_vector_type(" + std::to_string(lanes) + "))))";
    }

    // The C23 attribute form is not accepted inside a type name, and `sizeof` lets the C compiler count the bytes.
    return "typeof(" + lane + " __attribute__((vector_size(" + std::to_string(stored_lanes(static_cast<int>(lanes))) +
           " * sizeof(" + lane + ")))))";
}

const Attribute *vector_attribute(const Attributes &attrs) {
    for (const Attribute &attr : attrs) {
        if (attr.prefix == "gnu" && attr.name == "vector_size") {
            return &attr;
        }
    }

    return nullptr;
}

long long decimal_count(std::string_view text) {
    bool decimal = !text.empty() && (text[0] != '0' || text == "0") &&
                   std::ranges::all_of(text, [](char c) { return c >= '0' && c <= '9'; });

    return decimal ? std::stoll(std::string(text.substr(0, MAX_COUNT_DIGITS))) : -1;
}

const SemType *vector_type(TypeTable &types, const SemType *lane, const std::string &lanes, std::string &problem) {
    const SemType *plain = types.without_quals(lane);
    long long count = decimal_count(lanes);

    if (count < 0) {
        problem = std::string(LANE_COUNT_RULE);
    } else if (lane->kind == SemKind::Unknown) {
        return lane;
    } else if (lane_bytes(plain) == 0) {
        problem = "a vector's lanes are an integer type other than 'bool', 'float' or 'double', not '" +
                  describe_type(lane) + "'" +
                  (plain->kind == SemKind::Param ? "; a type parameter is one only with the bound 'ops::Float'" : "") +
                  " (spec 7.11)";
    } else if (!valid_vector(plain, count)) {
        problem = "a vector has 3 lanes or a power of two lanes, at most 64 bytes in all, so '" + describe_type(plain) +
                  "<" + lanes + ">' does not fit" +
                  (is_float_param(plain) ? "; a '" + describe_type(plain) + "' bounded by 'ops::Float' counts as " +
                                               "'double', 8 bytes"
                                         : "") +
                  " (spec 7.11)";
    }

    // A qualified lane type qualifies the vector, as in C.
    return problem.empty() ? types.with_quals(types.vector(plain, static_cast<uint8_t>(count)), lane->quals) : nullptr;
}

std::string matrix_spelling(BuiltinKind element, long long columns, long long rows) {
    return "cove_" + std::string(builtin_spelling(element, Spelling::C)) + "_x" + std::to_string(columns) + "x" +
           std::to_string(rows) + "__";
}

const SemType *matrix_type(TypeTable &types, const SemType *element, const Type &written, std::string &problem) {
    const SemType *plain = types.without_quals(element);
    const std::string &columns = written.rare->columns.name;
    const std::string &rows = written.rare->lanes.name;
    long long column_count = decimal_count(columns);
    long long row_count = decimal_count(rows);
    auto fits = [](long long count) { return count >= MIN_MATRIX_COUNT && count <= MAX_MATRIX_COUNT; };

    if (column_count < 0 || row_count < 0) {
        problem = std::string(LANE_COUNT_RULE);
    } else if (written.kind == TypeKind::Named && written.name.to.type_param() == nullptr) {
        problem = "a matrix's elements are written 'float' or 'double', or as a type parameter bounded by "
                  "'ops::Float', as in 'float<4,4>' or 'T<4,4>'; a typedef names the whole matrix: 'typedef "
                  "float<4,4> Mat4;' (spec 7.17)";
    } else if (!is_float_or_double(plain)) {
        problem = "a matrix's elements are 'float', 'double' or a type parameter bounded by 'ops::Float', not '" +
                  describe_type(element) + "' (spec 7.17)";
    } else if (!fits(column_count) || !fits(row_count)) {
        problem = "a matrix has 2 to 4 columns and 2 to 4 rows, so '" + describe_type(plain) + "<" + columns + "," +
                  rows + ">' does not fit (spec 7.17)";
    }

    if (!problem.empty()) {
        return nullptr;
    }

    // A qualified element type qualifies the matrix, as for a vector.
    const SemType *column = types.vector(plain, static_cast<uint8_t>(row_count));

    return types.with_quals(types.matrix(column, static_cast<uint8_t>(column_count)), element->quals);
}

const SemType *vector_attribute_type(TypeTable &types, const Attribute &attr, const SemType *lane,
                                     std::string &problem) {
    long long count = decimal_count(attr.args.size() == 1 ? attr.args[0] : "");
    const SemType *plain = types.without_quals(lane);
    long long size = static_cast<long long>(lane_bytes(plain));
    long long lanes = size != 0 && count % size == 0 ? count / size : 0;

    if (is_float_param(plain)) {
        problem = "'gnu::vector_size' counts bytes, which differ between 'float' and 'double', so it takes no lane "
                  "type '" + describe_type(plain) + "'; write '" + describe_type(plain) + "<4>' (spec 7.11)";
    } else if (count < 0) {
        problem = "'vector_size' takes its size in bytes as a decimal integer literal (spec 7.11)";
    } else if (size != 0 && (lanes == 3 || !valid_vector(plain, lanes))) {    // C's sizes are powers of two
        problem = "a vector has 3 lanes or a power of two lanes, at most 64 bytes in all, so 'gnu::vector_size(" +
                  attr.args[0] + ")' on '" + describe_type(lane) + "' does not fit (spec 7.11)" +
                  (lanes == 3 ? "; write '" + describe_type(plain) + "<3>' for 3 lanes" : "");
    }

    return problem.empty() ? vector_type(types, lane, std::to_string(lanes), problem) : nullptr;
}

std::string without_keyword(const std::string &text) {
    for (std::string_view keyword : {"struct ", "union ", "enum "}) {
        if (text.starts_with(keyword)) {
            return text.substr(keyword.size());
        }
    }

    return text;
}

namespace {

/** The C spelling of a tag type: `struct main__Vec2`, or a C tag as its header names it: `struct tm`, `div_t`. */
std::string tag_spelling(const TagInfo &tag) {
    if (!tag.type_args.empty()) {
        return "struct " + copy_c_name(*tag.sym, tag.type_args);
    }

    // A C struct is spelled as its header names it, also when an impl gave it a symbol (spec 8.5).
    return tag.sym == nullptr || tag.sym->is_c_struct() ? tag.name()
                                                        : std::string(tag_keyword(tag.kind)) + " " + tag.sym->c_name;
}

/** Each of `types` as `form` makes it text, joined by `separator`. */
template <typename Form>
std::string joined(const std::vector<const SemType *> &types, const std::string &separator, Form form) {
    std::string text;

    for (const SemType *type : types) {
        text += (text.empty() ? "" : separator) + form(type);
    }

    return text;
}

/** The qualifiers in `quals` as words joined with `_`: `const_volatile`. */
std::string qualifier_words(uint8_t quals) {
    constexpr std::array<std::pair<uint8_t, std::string_view>, 4> WORDS = {{
        {QUAL_CONST, "const"}, {QUAL_VOLATILE, "volatile"}, {QUAL_RESTRICT, "restrict"}, {QUAL_ATOMIC, "atomic"},
    }};
    std::string words;

    for (const auto &[bit, word] : WORDS) {
        words += (quals & bit) != 0 ? std::string(words.empty() ? "" : "_") + std::string(word) : "";
    }

    return words;
}

/**
 * A declaration of `inner` (empty for a type name) with semantic type `type`, as C spells it, built inside-out like
 * declarator_text. An array has its length where Cove computes it, else one element, as a question's stand-in then
 * needs only its element type, or with `lengths` none (SemType::length).
 */
std::string spelled(const SemType *type, const std::string &inner, bool lengths) {
    std::string quals = qualifiers_text(type->quals, Spelling::C);

    if (type->kind == SemKind::Array) {
        bool known = lengths ? type->length.has_value() : type->length.value_or(0) > 0;
        std::string length = known ? std::to_string(*type->length) : lengths ? "" : "1";

        return spelled(type->base, (inner.starts_with("*") ? "(" + inner + ")" : inner) + "[" + length + "]", lengths);
    }

    if (type->kind == SemKind::Pointer) {
        std::string text = "*" + quals + inner;

        return spelled(type->base, type->base->kind == SemKind::Function ? "(" + text + ")" : text, lengths);
    }

    if (type->kind == SemKind::Function) {
        auto param_text = [lengths](const SemType *param) { return spelled(param, "", lengths); };
        std::string params = joined(type->params, ", ", param_text);
        params = params.empty() && !type->variadic ? "void" : params + (type->variadic ? ", ..." : "");

        return spelled(type->base, inner + "(" + params + ")", lengths);
    }

    std::string lane =
        type->kind == SemKind::Vector ? std::string(builtin_spelling(type->base->builtin, Spelling::C)) : "";
    const TagInfo *tag = type->kind == SemKind::Tag ? type->tag : nullptr;
    std::string base = tag != nullptr && !tag->c_spelling.empty() ? tag->c_spelling
                       : tag != nullptr                           ? tag_spelling(*tag)
                       : type->kind == SemKind::Vector            ? vector_spelling(lane, type->lanes, type->ext)
                       : type->kind == SemKind::Matrix
                           ? matrix_spelling(type->base->base->builtin, type->lanes, type->base->lanes)
                       : type->kind == SemKind::Nullptr           ? "__typeof__(nullptr)"
                       : !type->spelling.empty()                  ? type->spelling
                                                                  : builtin_text(type, Spelling::C);

    return quals + base + (inner.empty() ? "" : " " + inner);
}

/**
 * The mangled form of `type` inside another form: an instance's ends in `_end`, so a `_ptr` after it applies to the
 * instance, not to its last argument (`Two<P> *` is `Two__P_end_ptr`, `Two<P *>` is `Two__P_ptr`, spec 8.5).
 */
std::string part_form(const SemType *type) {
    bool instance = type->kind == SemKind::Tag && !type->tag->type_args.empty();

    return mangled_type(type) + (instance ? "_end" : "");
}

} // namespace

std::string mangled_type(const SemType *type) {
    std::string words = qualifier_words(type->quals);

    // The lane of a family, whose functions' C names hold it (spec 8.6).
    if (type->kind == SemKind::Param) {
        return type->param->name.name;
    }

    if (type->kind == SemKind::Pointer) {
        return part_form(type->base) + "_ptr" + (words.empty() ? "" : "_" + words);
    }

    // `bitint24`, `double_complex`: a space replaced would give the `__` that separates mangled parts (spec 3.6).
    std::string bits = (type->builtin == BuiltinKind::UnsignedBitInt ? "unsigned bitint" : "bitint") +
                       std::to_string(type->bits);
    std::string form = type->kind == SemKind::Tag ? without_keyword(tag_spelling(*type->tag))
                       : is_bit_int(type)         ? bits
                                                  : std::string(builtin_spelling(type->builtin, Spelling::Cove));

    std::ranges::replace(form, ' ', '_');

    if (type->kind == SemKind::Vector) {
        form = part_form(type->base) + "_x" + std::to_string(type->lanes);
    }

    if (type->kind == SemKind::Matrix) {
        form = part_form(type->base->base) + "_x" + std::to_string(type->lanes) + "x" +
               std::to_string(type->base->lanes);
    }

    if (type->kind == SemKind::Function) {
        std::string params = joined(type->params, "_and_", part_form);
        params = (params.empty() ? "void" : params) + (type->variadic ? "_va" : "");
        form = "fn_" + params + "_to_" + part_form(type->base) + "_end";
    }

    return (words.empty() ? "" : words + "_") + form;
}

std::string copy_c_name(const Symbol &generic, const std::vector<const SemType *> &args) {
    return generic.c_name + "__" + joined(args, "__", part_form);
}

std::string c_declaration(const SemType *type, const std::string &name, bool lengths) {
    return spelled(type, name, lengths);
}

std::string c_type_spelling(const SemType *type) {
    bool spelled_unknown = type->kind == SemKind::Unknown && !type->spelling.empty();
    bool plain = type->quals == 0 && (type->kind == SemKind::Builtin || type->kind == SemKind::Tag ||
                                      type->kind == SemKind::Vector || type->kind == SemKind::Matrix ||
                                      spelled_unknown);

    return plain ? spelled(type, "", false) : "typeof(" + spelled(type, "", false) + ")";
}

std::string c_tag_spelling(const TagInfo &tag) {
    const Symbol *named_by = tag.def != nullptr ? tag.def->typedef_sym : nullptr;

    return named_by != nullptr       ? std::string(tag_keyword(tag.kind)) + " " + named_by->c_name
           : !tag.c_spelling.empty() ? tag.c_spelling
                                     : tag_spelling(tag);
}

bool is_unnamed(const TagInfo &tag) {
    return tag.def != nullptr ? !tag.def->has_name() && tag.def->typedef_sym == nullptr
                              : tag.c_spelling.starts_with("__cove_");
}

bool is_block_tag(const TagInfo &tag) {
    return tag.def != nullptr ? tag.sym == nullptr && tag.def->has_name()
                              : tag.c_spelling.starts_with(tag_keyword(tag.kind));
}

/**
 * The prelude's choice of a matrix product's form by target (spec 7.17): the printer passes each macro the form
 * measured fastest on optimized x86-64, or there with AVX, then the other one. `cove_x86__` takes the first where the C
 * compiler optimizes for SSE2, which is every optimized x86-64 build, and `cove_avx__` where it optimizes for AVX.
 * Elsewhere both take the second, today's columns: at `-O0`, where the first forms' union copies and macros stay, and
 * on AArch64 and RISC-V, where the first forms take more instructions or as many.
 */
constexpr std::string_view PRODUCT_FORMS = R"(#if defined(__OPTIMIZE__) && defined(__SSE2__)
#define cove_x86__(fast, other) fast
#else
#define cove_x86__(fast, other) other
#endif
#if defined(__OPTIMIZE__) && defined(__AVX__)
#define cove_avx__(fast, other) fast
#else
#define cove_avx__(fast, other) other
#endif
)";

/**
 * Definitions every generated file shares, through `cove_types.h`: `int128_t` and `uint128_t`, which name the 128-bit
 * integers in builtin_spelling (spec 7.10), the struct of each matrix shape and element type, an array `c` of its
 * columns (spec 7.17), and the macros that choose a product's form by target, `PRODUCT_FORMS`. `__extension__` keeps
 * `-pedantic-errors` from rejecting `__int128`, and the guard keeps other programs compiling on a target without one. A
 * function-local static, so no global's initialization order matters.
 */
const std::string &c_prelude() {
    static const std::string text = [] {
        std::string out = "#ifdef __SIZEOF_INT128__\n__extension__ typedef __int128 int128_t;\n"
                          "__extension__ typedef unsigned __int128 uint128_t;\n#endif\n";

        for (BuiltinKind element : {BuiltinKind::Float, BuiltinKind::Double}) {
            for (long long columns = MIN_MATRIX_COUNT; columns <= MAX_MATRIX_COUNT; columns++) {
                for (long long rows = MIN_MATRIX_COUNT; rows <= MAX_MATRIX_COUNT; rows++) {
                    std::string name = matrix_spelling(element, columns, rows);
                    out += "typedef struct " + name + " { " +
                           vector_spelling(std::string(builtin_spelling(element, Spelling::C)), rows) + " c[" +
                           std::to_string(columns) + "]; } " + name + ";\n";
                }
            }
        }

        out += PRODUCT_FORMS;

        return out;
    }();

    return text;
}

Substitution bind_type_params(const std::vector<TypeParam> &params, const std::vector<const SemType *> &args) {
    Substitution substitution;

    for (size_t i = 0; i < params.size() && i < args.size(); i++) {
        substitution[&params[i]] = args[i];
    }

    return substitution;
}

Substitution bind_trait_params(const TraitDecl &trait, const SemType *self, const std::vector<const SemType *> &args) {
    Substitution substitution = bind_type_params(trait.type_params, args);
    substitution[&trait.self_param] = self;

    // A parameter left out has its default, which is `Self` (spec 8.2).
    for (size_t i = args.size(); i < trait.type_params.size(); i++) {
        substitution[&trait.type_params[i]] = self;
    }

    return substitution;
}

Substitution bind_function_type_args(const Symbol &function, const std::vector<const SemType *> &args) {
    static const std::vector<TypeParam> none;
    const std::vector<TypeParam> &head = function.impl_type_params() != nullptr ? *function.impl_type_params() : none;
    const std::vector<TypeParam> &own = function.type_params() != nullptr ? *function.type_params() : none;
    Substitution substitution = bind_type_params(head, args);
    auto own_args = args.begin() + static_cast<std::ptrdiff_t>(std::min(head.size(), args.size()));
    substitution.merge(bind_type_params(own, {own_args, args.end()}));

    return substitution;
}

} // namespace cove
