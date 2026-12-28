// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include "sema/c_reader.h"

#include <algorithm>

namespace cove {

namespace {

/** C's builtin types as libclang names them after typedefs are resolved; any kind missing here is unknown. */
constexpr auto BUILTIN_KINDS = std::to_array<std::pair<CXTypeKind, BuiltinKind>>({
    {CXType_Void, BuiltinKind::Void}, {CXType_Bool, BuiltinKind::Bool}, {CXType_Char_S, BuiltinKind::Char},
    {CXType_Char_U, BuiltinKind::Char}, {CXType_SChar, BuiltinKind::SignedChar},
    {CXType_UChar, BuiltinKind::UnsignedChar}, {CXType_Short, BuiltinKind::Short},
    {CXType_UShort, BuiltinKind::UnsignedShort}, {CXType_Int, BuiltinKind::Int},
    {CXType_UInt, BuiltinKind::UnsignedInt}, {CXType_Long, BuiltinKind::Long},
    {CXType_ULong, BuiltinKind::UnsignedLong}, {CXType_LongLong, BuiltinKind::LongLong},
    {CXType_ULongLong, BuiltinKind::UnsignedLongLong}, {CXType_Float, BuiltinKind::Float},
    {CXType_Double, BuiltinKind::Double}, {CXType_LongDouble, BuiltinKind::LongDouble},
    {CXType_Int128, BuiltinKind::Int128}, {CXType_UInt128, BuiltinKind::UnsignedInt128},
});

/** Where a declaration with a type as clang spells it has its name: in `int (*)(void)` before the first `)`. */
size_t name_place(const std::string &type) {
    size_t inner = type.find("(*");  // a pointer to a function or an array, whose name goes inside the parentheses
    size_t size = type.find('[');    // an array's, which may hold a `(*` of its own
    size_t at = inner < size ? type.find_first_of(")[", inner) : size;

    return std::min(at, type.size());
}

/** The C declaration of `name` with its name at `at` of `type`: `int (*)(void)` and `f` give `int (*f)(void)`. */
std::string declare(const std::string &type, size_t at, const std::string &name) {
    return type.substr(0, at) + (type[at - 1] == '*' ? "" : " ") + name + type.substr(at);
}

/**
 * The prototype of the function `cursor` declares as `name`, from its types, for cove check --index's `cdoc` lines:
 * each parameter in braces, with `@` where its name goes, as `int f({int @}, {...})`; empty where a type may name a
 * parameter, with `typeof` or a parameter's name in an array's size, as `int a[n]`, or has `_Atomic`'s parentheses,
 * which name_place would take for a declarator's.
 */
std::string prototype_of(CXCursor cursor, const std::string &name) {
    CXType type = clang_getCursorType(cursor);
    std::string result = take(clang_getTypeSpelling(clang_getResultType(type)));
    std::string sizes;  // each parameter's type from its first `[` on
    std::set<std::string, std::less<>> names;
    std::string params;

    for (unsigned i = 0; i < static_cast<unsigned>(clang_Cursor_getNumArguments(cursor)); ++i) {
        CXCursor param = clang_Cursor_getArgument(cursor, i);
        CXType declared = clang_getCursorType(param);  // keeps an array's size, which the function's own type drops
        std::string spelling = take(clang_getTypeSpelling(declared));
        std::string returned = take(clang_getTypeSpelling(clang_getResultType(declared)));
        // `int f(int)`, of type `int (int)`, has its name where its result's declaration has it; a typedef's has not.
        bool function = !returned.empty() && spelling.find('(') != std::string::npos;
        names.insert(take(clang_getCursorSpelling(param)));
        sizes += spelling.substr(std::min(spelling.find('['), spelling.size()));
        params += (i == 0 ? "{" : ", {") + declare(spelling, name_place(function ? returned : spelling), "@") + "}";
    }

    params += clang_isFunctionTypeVariadic(type) == 0 ? "" : params.empty() ? "{...}" : ", {...}";

    if ((result + params).find("typeof") != std::string::npos ||
        (result + params).find("_Atomic(") != std::string::npos ||
        std::ranges::any_of(c_identifiers(sizes), [&](std::string_view word) { return names.contains(word); })) {
        return "";
    }

    return declare(result, name_place(result), name + '(' + (params.empty() ? "void" : params) + ')');
}

/** A record clang declares itself in every C file, with no file, which C source names only through clang's typedef. */
struct ClangRecord {
    std::string_view name;          // its own name, `__va_list_tag`
    std::string_view typedef_name;  // the typedef clang declares for it, `__builtin_va_list`
    bool element = false;           // the typedef names an array of it, so C writes it as `typeof(**(T *)0)`
};

/** The records clang 20 declares itself in C (spec 2.4), by register_tag's lookup of their own name. */
constexpr auto CLANG_RECORDS = std::to_array<ClangRecord>({
    {"__NSConstantString_tag", "__NSConstantString", false},  // every target
    {"__va_list", "__builtin_va_list", false},                // AArch64
    {"__va_list_tag", "__builtin_va_list", true},             // x86-64: `struct __va_list_tag[1]`
});

/** `clang_Type_visitFields`'s callback: append each field cursor to the `std::vector<CXCursor>` in `fields`. */
CXVisitorResult visit_field(CXCursor field, CXClientData fields) {
    static_cast<std::vector<CXCursor> *>(fields)->push_back(field);

    return CXVisit_Continue;
}

/** `clang_visitChildren`'s callback: set the `bool` in `found` when the child is a must-use attribute. */
CXChildVisitResult visit_attribute(CXCursor child, CXCursor /*parent*/, CXClientData found) {
    if (clang_getCursorKind(child) == CXCursor_WarnUnusedResultAttr) {
        *static_cast<bool *>(found) = true;
    }

    return CXChildVisit_Continue;
}

/**
 * The value of the enumeration constant `constant`, read as its enum's integer type is signed or not (spec 7.13);
 * nullopt for a 128-bit type, as libclang's values hold 64 bits.
 */
std::optional<WideInt> enum_constant_value(CXCursor constant) {
    CXTypeKind integer = clang_getCanonicalType(clang_getEnumDeclIntegerType(clang_getCursorSemanticParent(constant))).kind;

    if (integer == CXType_Int128 || integer == CXType_UInt128) {
        return std::nullopt;
    }

    return is_unsigned_kind(integer) ? WideInt{clang_getEnumConstantDeclUnsignedValue(constant)}
                                     : WideInt{clang_getEnumConstantDeclValue(constant)};
}

/** `clang_visitChildren`'s callback: hand the declaration of each DeclRefExpr and TypeRef, at any depth, to `found`. */
CXChildVisitResult visit_referencing(CXCursor cursor, CXCursor /*parent*/, CXClientData found) {
    CXCursorKind kind = clang_getCursorKind(cursor);

    if (kind == CXCursor_DeclRefExpr || kind == CXCursor_TypeRef) {
        (*static_cast<std::function<void(CXCursor)> *>(found))(cursor);
    }

    return CXChildVisit_Recurse;
}

/**
 * True for a function its header marks `[[nodiscard]]` or `__attribute__((warn_unused_result))`: libclang reports
 * both spellings, and the attribute a redeclaration inherits, as a WarnUnusedResultAttr child (spec 6.1).
 */
bool is_must_use(CXCursor function) {
    bool found = false;
    clang_visitChildren(function, visit_attribute, &found);

    return found;
}

/**
 * True for a union definition clang keeps `transparent_union` on (spec 7.1). libclang exposes that attribute only as an
 * unexposed one with no name, so this reads its printing of the definition without the members, which spells each
 * attribute by its canonical name, whatever spelling or macro the header used; clang drops the attribute, with a
 * warning, where it does not hold, so such a definition never prints it.
 */
bool is_transparent_union(CXCursor definition) {
    if (clang_Cursor_hasAttrs(definition) == 0) {
        return false;
    }

    CXPrintingPolicy policy = clang_getCursorPrintingPolicy(definition);
    clang_PrintingPolicy_setProperty(policy, CXPrintingPolicy_TerseOutput, 1);
    std::string printed = take(clang_getCursorPrettyPrinted(definition, policy));
    clang_PrintingPolicy_dispose(policy);

    return printed.find("__attribute__((transparent_union))") != std::string::npos ||
           printed.find("[[gnu::transparent_union]]") != std::string::npos;
}

/** A digest of the members or constants of the tag `definition`: each one's name, kind and size, and no place. */
std::string members_digest(CXCursor definition) {
    std::string members;

    for (CXCursor member : children_of(definition)) {
        CXCursorKind kind = clang_getCursorKind(member);

        if (kind != CXCursor_FieldDecl && kind != CXCursor_EnumConstantDecl) {
            continue;  // a tag declared within, whose spelling has its place
        }

        CXType type = clang_getCanonicalType(clang_getCursorType(member));
        members += take(clang_getCursorSpelling(member)) + ":" + std::to_string(type.kind) + ":" +
                   std::to_string(clang_Type_getSizeOf(type)) + " ";
    }

    return text_digest(members);
}

/**
 * Append to `out` how a parse lays out the tag `definition`, each part with a `;` after it: an enum's enumerators,
 * `'RED' as 0`, or each member of `record`, an anonymous struct's too, from bit `start` on, `'a' as int at bit 32`, with
 * those of a struct without a name after `path`. Every pointer reads alike.
 */
void add_layout(CXCursor definition, CXType record, const std::string &path, long long start, std::string &out) {
    for (CXCursor member : children_of(definition)) {
        std::string own = take(clang_getCursorSpelling(member));
        std::string name = path + own;

        if (clang_getCursorKind(member) == CXCursor_EnumConstantDecl) {
            out += "'" + name + "' as " + decimal_text(enum_constant_value(member).value_or(0)) + ";";
        } else if (clang_Cursor_isAnonymousRecordDecl(member) != 0) {
            add_layout(member, record, path, start, out);
        } else if (clang_getCursorKind(member) == CXCursor_FieldDecl && !own.empty()) {
            CXType type = clang_getCanonicalType(clang_getCursorType(member));
            long long at = start + clang_Type_getOffsetOf(record, own.c_str());
            int width = clang_getFieldDeclBitWidth(member);
            std::string lengths;

            for (; clang_getArrayElementType(type).kind != CXType_Invalid; type = clang_getArrayElementType(type)) {
                lengths += "[" + std::to_string(std::max(clang_getArraySize(type), 0LL)) + "]";
            }

            bool pointer = type.kind == CXType_Pointer;
            std::string text = pointer ? "pointer" : take(clang_getTypeSpelling(clang_getUnqualifiedType(type)));
            text = text.substr(0, text.find("(unnamed") != text.npos ? text.find(' ') : text.npos);  // `struct`
            text = text.starts_with("long long") ? text.substr(5) : text;  // of one size and sign
            text = text == "unsigned long long" ? "unsigned long" : text;
            out += "'" + name + "' as " + text + lengths + " at bit " + std::to_string(at);
            out += width < 0 ? ";" : " of width " + std::to_string(width) + ";";

            while (type.kind == CXType_Pointer) {
                type = clang_getPointeeType(type);
            }

            if (CXCursor inner = clang_getTypeDeclaration(type); clang_Cursor_isAnonymous(inner) != 0) {
                add_layout(inner, type, name + ".", pointer ? 0 : at, out);
            }
        }
    }
}

} // namespace

std::string take(CXString text) {
    const char *chars = clang_getCString(text);
    std::string copy = chars != nullptr ? chars : "";
    clang_disposeString(text);

    return copy;
}

CPlace place_of(CXCursor cursor) {
    CPlace place;
    CXFile file = nullptr;
    clang_getExpansionLocation(clang_getCursorLocation(cursor), &file, &place.line, &place.col, nullptr);
    place.file = file != nullptr ? take(clang_getFileName(file)) : "";

    return place;
}

CXChildVisitResult visit_child(CXCursor cursor, CXCursor /*parent*/, CXClientData children) {
    static_cast<std::vector<CXCursor> *>(children)->push_back(cursor);

    return CXChildVisit_Continue;
}

std::vector<CXCursor> children_of(CXCursor cursor) {
    std::vector<CXCursor> children;
    clang_visitChildren(cursor, visit_child, &children);

    return children;
}

std::vector<CXCursor> top_level(CXTranslationUnit unit) {
    return children_of(clang_getTranslationUnitCursor(unit));
}

CXFile file_of(CXCursor cursor) {
    CXFile file = nullptr;
    clang_getExpansionLocation(clang_getCursorLocation(cursor), &file, nullptr, nullptr, nullptr);

    return file;
}

std::string_view text_of(FileTexts &texts, CXTranslationUnit unit, CXFile file) {
    auto [text, is_new] = texts.try_emplace(file);

    if (is_new && file != nullptr) {
        size_t size = 0;
        const char *contents = clang_getFileContents(unit, file, &size);
        text->second = {contents != nullptr ? contents : "", contents != nullptr ? size : 0};
    }

    return text->second;
}

bool is_unsigned_kind(CXTypeKind kind) {
    return kind >= CXType_Bool && kind <= CXType_UInt128;
}

std::string reference_key(CXCursor declaration) {
    CXCursorKind kind = clang_getCursorKind(declaration);
    std::string name = take(clang_getCursorSpelling(declaration));
    std::optional<TagKind> tag = kind == CXCursor_StructDecl ? std::optional(TagKind::Struct)
                                 : kind == CXCursor_UnionDecl ? std::optional(TagKind::Union)
                                 : kind == CXCursor_EnumDecl  ? std::optional(TagKind::Enum)
                                                              : std::nullopt;

    if (!tag) {
        return name;
    }

    return clang_Cursor_isAnonymous(declaration) != 0 || name.empty() ? "" : c_tag_key(*tag, name);
}

void visit_references(CXCursor root, std::function<void(CXCursor)> found) {
    clang_visitChildren(root, visit_referencing, &found);
}

bool enum_is_fixed(CXCursor declaration) {
    CXTranslationUnit unit = clang_Cursor_getTranslationUnit(declaration);
    CXToken *tokens = nullptr;
    unsigned count = 0;
    bool fixed = false;
    clang_tokenize(unit, clang_getCursorExtent(declaration), &tokens, &count);

    for (unsigned i = 0; i < count && !fixed; i++) {
        std::string token = take(clang_getTokenSpelling(unit, tokens[i]));

        if (token == "{") {
            break;
        }

        fixed = token == ":";
    }

    clang_disposeTokens(unit, tokens, count);

    return fixed;
}

/** Record one top-level cursor: a typedef, function, variable, tag (its nested names) or macro. */
void UnitReader::read_declaration(CXCursor cursor) {
    CXCursorKind kind = clang_getCursorKind(cursor);
    std::string name = take(clang_getCursorSpelling(cursor));
    CXFile file = file_of(cursor);

    // A macro of a file is recorded by the places it takes effect from (read_macros); a built-in or predefined one,
    // which every module's C sees, here, once a run, unless a -U flag removes it (command_line_source).
    if (kind == CXCursor_MacroDefinition) {
        if (file == nullptr && !_program.predefined_macros.macros.contains(name) &&
            _run._command_line.find("\n#undef " + name + "\n") == std::string::npos) {
            _program.c_macros.insert(name);
            record(cursor, kind, name, _program.predefined_macros);
        }

        return;
    }

    CDeclarations *names = _names_of[file];

    if (kind == CXCursor_StructDecl || kind == CXCursor_UnionDecl || kind == CXCursor_EnumDecl) {
        // A struct that nothing else names, such as `struct tm` before any function uses it, still gets its members.
        // C gives the constants of an enum and the tags nested in a struct file scope.
        TagInfo &tag = tag_of(cursor);

        if (names != nullptr && tag.name() == c_tag_key(tag.kind, name)) {
            names->tags.emplace(tag.name(), CTag{&tag});
        }

        // An enum's constants are its children, and no enum holds another (record).
        _fixed_enum = kind == CXCursor_EnumDecl && enum_is_fixed(cursor);
        std::ranges::for_each(children_of(cursor), [this](CXCursor child) { read_declaration(child); });
    } else if (names != nullptr) {
        record(cursor, kind, name, *names);
    }
}

/**
 * Add the typedef, function, variable, enumeration constant or macro `cursor` declares as `name` to `out`. At the first
 * macro `assert` of a system header, set `Program::c_assert_file` too, which parses `<assert.h>` (find_assert_file).
 *
 * @param probes - a macro's: what the probes at the place it is recorded for say of it; none for a predefined one.
 * @param known - a macro's shape, when read already (macro_shape).
 */
void UnitReader::record(CXCursor cursor, CXCursorKind kind, const std::string &name, CDeclarations &out,
                          const MacroProbes *probes, const MacroShape *known) {
    CName *c = nullptr;

    if (kind == CXCursor_TypedefDecl) {
        c = &(out.typedefs[name] = CName{.type = convert(clang_getTypedefDeclUnderlyingType(cursor)),
                                         .kind = CKind::Typedef});
        c->type_place = _run.type_place(clang_getTypedefDeclUnderlyingType(cursor));
    } else if (kind == CXCursor_FunctionDecl || kind == CXCursor_VarDecl || kind == CXCursor_EnumConstantDecl) {
        bool function = kind == CXCursor_FunctionDecl;
        CXType type = clang_getCursorType(cursor);
        CKind value = function ? CKind::Function : kind == CXCursor_VarDecl ? CKind::Variable : CKind::Constant;
        c = &(out.values[name] = CName{convert(type), function && is_must_use(cursor), value});
        c->type_place = _run.type_place(function ? clang_getResultType(type) : type);
        c->definition = function ? prototype_of(cursor, name) : "";
        c->internal = kind != CXCursor_EnumConstantDecl && clang_getCursorLinkage(cursor) == CXLinkage_Internal;

        // C23 6.7.3.3: a constant has its enum's type when the enum has a fixed one or a value outside `int`, for
        // which libclang gives it the underlying type, else `int`.
        if (kind == CXCursor_EnumConstantDecl) {
            c->constant = enum_constant_value(cursor);
            c->enum_type = convert(clang_getCursorType(clang_getCursorSemanticParent(cursor)));
            bool as_int = !_fixed_enum && clang_getCanonicalType(type).kind == CXType_Int;
            c->type = as_int ? _types.builtin(BuiltinKind::Int) : c->enum_type;
        }
    } else if (kind == CXCursor_MacroDefinition) {
        const MacroProbes none;
        const MacroProbes &found = probes != nullptr ? *probes : none;
        const SemType *type = found.type_name != nullptr ? found.type_name
                              : found.type != nullptr    ? found.type
                                                         : _types.unknown();
        c = &(out.macros[name] = CName{.type = type, .kind = CKind::Macro, .addressable = found.addressable});
        FileTexts no_texts;  // a predefined macro, whose shape is not read already, has no file
        MacroShape shape = known != nullptr ? *known : macro_shape(cursor, no_texts);
        c->function_like = shape.function_like;
        c->params = static_cast<uint8_t>(shape.parameters - (shape.variadic ? 1 : 0));
        c->variadic = shape.variadic;
        c->parenthesized = shape.parenthesized;
        c->names_type = found.type_name != nullptr;
        c->uses = std::move(shape.uses);
        c->constant = found.constant;
        c->references = found.references;
        c->effects = found.effects;
        c->hold = found.hold;
        c->definition = std::move(shape.definition);
        c->tokens = std::hash<std::string>{}(shape.tokens);
        c->pastes = std::move(shape.pastes);
    }

    if (c == nullptr) {
        return;
    }

    c->system = clang_Location_isInSystemHeader(clang_getCursorLocation(cursor)) != 0;
    c->order = _recorded[name]++;
    CPlace place = place_of(cursor);
    c->command_line = place.file == _path && place.line <= _run._command_lines;

    // Whether a system header's `assert` is the C implementation's needs the file of `<assert.h>`'s (spec 7.4), which
    // a run asks once; each context that has one lists that parse's files.
    if (c->kind == CKind::Macro && c->system && name == "assert") {
        _run.find_assert_file();
        _asserts = true;
    }

    // A macro of the module's own has no place in a header; cove check --index places it in the module's file.
    if (place.file != _path) {
        CXSourceRange extent = clang_getCursorExtent(cursor);
        clang_getExpansionLocation(clang_getRangeStart(extent), nullptr, &c->first_line, nullptr, nullptr);
        clang_getExpansionLocation(clang_getRangeEnd(extent), nullptr, &c->last_line, nullptr, nullptr);
        c->file = std::move(place.file);
        c->line = place.line;
        c->col = place.col;
        c->doc = _run.documented(cursor, c->last_line);
    }
}

/**
 * The comments of the file `cursor` is in, where its macro expansion puts it, from libclang's tokens, which hold them,
 * once per file this run reads: each with whether only blanks stand before it and after it on its lines. The in-memory
 * file documents nothing.
 */
const std::vector<Comment> &HeaderReader::comments_of(CXCursor cursor) {
    CXFile file = nullptr;
    clang_getExpansionLocation(clang_getCursorLocation(cursor), &file, nullptr, nullptr, nullptr);
    auto [found, is_new] = _comments.try_emplace(file != nullptr ? take(clang_getFileName(file)) : "");
    CXTranslationUnit unit = clang_Cursor_getTranslationUnit(cursor);
    size_t size = 0;
    bool read = is_new && !found->first.empty() && found->first != _path;
    const char *text = read ? clang_getFileContents(unit, file, &size) : nullptr;

    if (text == nullptr) {
        return found->second;
    }

    std::string_view bytes(text, size);
    auto blank = [&bytes](size_t from, size_t to) {  // a `\r` too, which stands before each `\n` of a Windows header
        return bytes.substr(from, to - from).find_first_not_of(" \t\f\v\r") == std::string_view::npos;
    };
    CXSourceRange whole = clang_getRange(clang_getLocationForOffset(unit, file, 0),
                                         clang_getLocationForOffset(unit, file, static_cast<unsigned>(size)));
    CXToken *tokens = nullptr;
    unsigned count = 0;
    clang_tokenize(unit, whole, &tokens, &count);

    for (unsigned i = 0; i < count; i++) {
        if (clang_getTokenKind(tokens[i]) != CXToken_Comment) {
            continue;
        }

        CXSourceRange extent = clang_getTokenExtent(unit, tokens[i]);
        Comment comment;
        unsigned start = 0;
        unsigned end = 0;
        TextRange &range = comment.range;
        clang_getSpellingLocation(clang_getRangeStart(extent), nullptr, &range.line, &range.col, &start);
        clang_getSpellingLocation(clang_getRangeEnd(extent), nullptr, &range.end_line, &range.end_col, &end);
        size_t line_start = start == 0 ? 0 : bytes.rfind('\n', start - 1) + 1;  // npos + 1 is 0
        comment.line_comment = bytes.substr(start, 2) == "//";
        comment.alone_before = blank(line_start, start);
        comment.alone_after = blank(end, std::min(bytes.find('\n', end), size));
        found->second.push_back(comment);
    }

    clang_disposeTokens(unit, tokens, count);

    return found->second;
}

/** The doc comment of the declaration `cursor`, whose signature ends on line `signature` (doc_comment). */
TextRange HeaderReader::documented(CXCursor cursor, unsigned signature) {
    unsigned first = 0;
    clang_getExpansionLocation(clang_getRangeStart(clang_getCursorExtent(cursor)), nullptr, &first, nullptr, nullptr);

    return doc_comment(comments_of(cursor), first, signature);
}

std::string presumed_file(CXCursor cursor) {
    CXString file;
    clang_getPresumedLocation(clang_getCursorLocation(cursor), &file, nullptr, nullptr);

    return take(file);
}

std::vector<CXCursor> of_kind(std::vector<CXCursor> cursors, CXCursorKind kind) {
    std::erase_if(cursors, [kind](CXCursor cursor) { return clang_getCursorKind(cursor) != kind; });

    return cursors;
}

std::vector<CXCursor> children_of(CXCursor cursor, CXCursorKind kind) {
    return of_kind(children_of(cursor), kind);
}

/**
 * The semantic type of a C type: its canonical type (typedefs resolved), with its qualifiers. Its parts are read as
 * written, so their typedefs stay; a record clang declares itself is named and written by register_tag
 * (CLANG_RECORDS).
 */
const SemType *UnitReader::convert(CXType type) {
    CXType canonical = clang_getCanonicalType(type);
    unsigned quals = (clang_isConstQualifiedType(canonical) != 0 ? QUAL_CONST : 0U) |
                     (clang_isVolatileQualifiedType(canonical) != 0 ? QUAL_VOLATILE : 0U) |
                     (clang_isRestrictQualifiedType(canonical) != 0 ? QUAL_RESTRICT : 0U);
    CXType written = type;

    while (written.kind == CXType_Elaborated || written.kind == CXType_Typedef) {
        if (written.kind == CXType_Elaborated) {
            written = clang_Type_getNamedType(written);
            continue;
        }

        written = clang_getTypedefDeclUnderlyingType(clang_getTypeDeclaration(written));
    }

    // The written type where it has the canonical type's form, so its pointee, elements and parameters keep their
    // typedefs.
    CXType parts = written.kind == canonical.kind ? written : canonical;

    return _types.with_quals(convert_unqualified(canonical, parts), static_cast<uint8_t>(quals));
}

/**
 * The semantic type of a canonical C type, ignoring its qualifiers, whose pointee, elements and parameters are those of
 * `parts`, a type of the same form; for a type Cove does not model, the unknown type of its spelling.
 */
const SemType *UnitReader::convert_unqualified(CXType type, CXType parts) {
    auto builtin = std::ranges::find(BUILTIN_KINDS, type.kind, &std::pair<CXTypeKind, BuiltinKind>::first);

    if (builtin != BUILTIN_KINDS.end()) {
        return _types.builtin(builtin->second);
    }

    if (type.kind == CXType_Pointer) {
        return _types.pointer_to(convert(clang_getPointeeType(parts)));
    }

    if (type.kind == CXType_ConstantArray || type.kind == CXType_IncompleteArray ||
        type.kind == CXType_VariableArray) {
        long long size = _untold_lengths ? -1 : clang_getArraySize(type);  // -1 for `[]` and a variable length
        std::optional<uint64_t> length = size >= 0 ? std::optional(static_cast<uint64_t>(size)) : std::nullopt;

        return _types.array_of(convert(clang_getArrayElementType(parts)), length, _untold_lengths);
    }

    if (type.kind == CXType_FunctionProto || type.kind == CXType_FunctionNoProto) {
        return convert_function(parts);
    }

    if (type.kind == CXType_Atomic) {
        return _types.with_quals(convert(clang_Type_getValueType(parts)), QUAL_ATOMIC);
    }

    if (type.kind == CXType_NullPtr) {
        return _types.nullptr_type();
    }

    if (type.kind == CXType_Record || type.kind == CXType_Enum) {
        return _types.tag_type(tag_of(clang_getTypeDeclaration(type)));
    }

    std::string spelling = take(clang_getTypeSpelling(clang_getUnqualifiedType(type)));  // convert adds them

    // `double _Complex` by its element type; GNU's complex integers stay unknown.
    if (type.kind == CXType_Complex) {
        constexpr auto COMPLEX_KINDS = std::to_array<std::pair<CXTypeKind, BuiltinKind>>({
            {CXType_Float, BuiltinKind::FloatComplex}, {CXType_Double, BuiltinKind::DoubleComplex},
            {CXType_LongDouble, BuiltinKind::LongDoubleComplex},
        });
        CXTypeKind element = clang_getElementType(type).kind;
        const auto *row = std::ranges::find(COMPLEX_KINDS, element, &std::pair<CXTypeKind, BuiltinKind>::first);

        return row != COMPLEX_KINDS.end() ? _types.builtin(row->second) : _types.unknown(spelling, true);
    }

    // libclang 20 has no kind for a bit-precise type, which it spells `_BitInt(24)` or `unsigned _BitInt(24)`.
    constexpr std::string_view UNSIGNED = "unsigned ";
    constexpr std::string_view BIT_INT = "_BitInt(";
    bool is_unsigned = spelling.starts_with(UNSIGNED);
    std::string bits = spelling.substr(is_unsigned ? UNSIGNED.size() : 0);

    if (type.kind == CXType_Unexposed && bits.starts_with(BIT_INT) && bits.ends_with(")")) {
        long long width = decimal_count(bits.substr(BIT_INT.size(), bits.size() - BIT_INT.size() - 1));

        return width > 0 ? _types.bit_int(is_unsigned, static_cast<uint32_t>(width)) : _types.unknown(spelling, true);
    }

    // gcc's `vector_size` and clang's `ext_vector_type` (spec 7.11).
    if (type.kind == CXType_Vector || type.kind == CXType_ExtVector) {
        const SemType *lane = _types.without_quals(convert(clang_getElementType(parts)));
        long long lanes = clang_getNumElements(type);

        bool ext = type.kind == CXType_ExtVector;

        return valid_vector(lane, lanes) ? _types.vector(lane, static_cast<uint8_t>(lanes), ext)
                                         : _types.unknown(spelling);
    }

    // A builtin type Cove does not model, as `_Float16`, is arithmetic, a scalar a brace list may hold (C23 6.2.5).
    return _types.unknown(spelling, type.kind >= CXType_FirstBuiltin && type.kind <= CXType_LastBuiltin);
}

/** The semantic type of a C function type; libclang gives its parameters already adjusted to pointers. */
const SemType *UnitReader::convert_function(CXType type) {
    std::vector<const SemType *> params;
    int count = clang_getNumArgTypes(type);  // -1 for a function without a prototype

    for (int i = 0; i < count; ++i) {
        params.push_back(convert(clang_getArgType(type, static_cast<unsigned>(i))));
    }

    // A function without a prototype, only under a `-std` before C23, takes any number of arguments (spec 3.4).
    return _types.function(convert(clang_getResultType(type)), std::move(params),
                           clang_isFunctionTypeVariadic(type) != 0 || count < 0);
}

/**
 * The TagInfo of a C struct, union or enum, as the parse `declaration` is in reads it (spec 2.4): one per definition,
 * by its USR and place, whose members it reads; for a tag with a name of its own, the first definition of its kind
 * and name is the tag Cove source shares (TypeTable::c_tag), and in a parse that only declares it, one tag per USR,
 * declared only, which lists the places of the definitions the program reads (TagInfo::c_definitions).
 */
TagInfo &UnitReader::tag_of(CXCursor declaration) {
    std::string spelling = take(clang_getTypeSpelling(clang_getCursorType(declaration)));

    // A Cove tag a question declares is never a C tag (CReader::ask): a block's is only one the question's own C
    // declares, as a header may have its name, and a module's none its function declares, as a macro may there.
    bool own = !_question.tags.empty() && presumed_file(declaration) == QUESTION_FILE;
    bool inner = own && clang_getCursorKind(clang_getCursorSemanticParent(declaration)) == CXCursor_FunctionDecl;

    for (TagInfo *tag : _question.tags) {
        if (c_tag_spelling(*tag) == spelling && (is_block_tag(*tag) ? own : !inner)) {
            return *tag;
        }
    }

    CXCursor definition = clang_getCursorDefinition(declaration);
    MetTag met;
    met.defined = clang_Cursor_isNull(definition) == 0;
    CXCursor shown = met.defined ? definition : declaration;
    CXCursorKind cursor_kind = clang_getCursorKind(declaration);
    met.kind = cursor_kind == CXCursor_UnionDecl  ? TagKind::Union
               : cursor_kind == CXCursor_EnumDecl ? TagKind::Enum
                                                  : TagKind::Struct;
    met.usr = take(clang_getCursorUSR(declaration));
    met.place = _run.declared_at(shown);
    met.of_clang = file_of(shown) == nullptr;
    std::string name = take(clang_getCursorSpelling(declaration));

    // libclang spells an own-named tag `struct tm`, a typedef-named one `div_t`, others `struct (unnamed at …)`.
    met.own_name = spelling == std::string(tag_keyword(met.kind)) + " " + name;
    // libclang gives the tag without a name, or of a function, of each question one USR and place.
    bool alone = !met.own_name || clang_getCursorKind(clang_getCursorSemanticParent(shown)) == CXCursor_FunctionDecl;
    met.question = alone && _record == nullptr && file_of(shown) == _own_file ? _asked : "";
    met.name = met.own_name ? name : met.question.empty() && spelling.find(' ') == std::string::npos ? spelling : "";

    // libclang gives the tags without a name of one macro call one USR and place too, which their members tell apart.
    if (met.name.empty()) {
        CXCursor holder = declaration;  // a macro's type probe: the tag's own USR has an offset in the C file

        while (_record != nullptr && place_of(shown).file == _path &&
               clang_getCursorKind(clang_getCursorSemanticParent(holder)) != CXCursor_TranslationUnit) {
            holder = clang_getCursorSemanticParent(holder);
        }

        met.usr = take(clang_getCursorUSR(holder)) + " " + members_digest(shown);
    }

    std::string key = _run.tag_key(met);

    // A context's parse records each tag once, so a struct that points to itself stops here.
    if (auto known = _met.find(key); _record != nullptr && known != _met.end()) {
        return *_record->tags[known->second].tag;
    }

    met.place.doc = _run.documented(shown, met.place.line);

    // An enum declared but not defined without a fixed type has none, as C reports its use (spec 7.4); one whose
    // values exceed every integer type gets clang's, which truncates them, with a warning.
    CXType integer = clang_getEnumDeclIntegerType(shown);
    const SemType *underlying = integer.kind != CXType_Invalid ? convert(integer) : nullptr;
    auto warned = [&](auto at) { return clang_equalLocations(at, clang_getCursorLocation(definition)) != 0; };
    met.too_large = met.defined && std::ranges::any_of(_too_large, warned);
    met.transparent = met.kind == TagKind::Union && met.defined && is_transparent_union(definition);
    met.size_zero = met.defined && clang_Type_getSizeOf(clang_getCursorType(definition)) == 0;
    met.underlying = underlying != nullptr && underlying->kind == SemKind::Builtin && is_integer(underlying)
                         ? underlying
                         : nullptr;

    if (met.defined) {
        CXType type = clang_getCursorType(definition);
        add_layout(definition, type, "", 0, met.layout);
        met.layout += "its size as " + std::to_string(clang_Type_getSizeOf(type)) + " and its alignment as " +
                      std::to_string(clang_Type_getAlignOf(type));
    }

    TagInfo &tag = _run.register_tag(met);
    bool build = tag.kind != TagKind::Enum && tag.fields_state != FieldsState::Built && met.defined;

    if (build) {
        tag.fields_state = FieldsState::Built;  // before the fields, so a struct that points to itself stops here
    }

    if (_record == nullptr) {
        if (build) {
            bool outer = std::exchange(_untold_lengths, _untold_lengths && !met.question.empty());
            collect_fields(clang_getCursorType(definition), tag.fields);
            _untold_lengths = outer;
        }

        return tag;
    }

    // Every tag a context defines gets the members its own parse reads, also one an earlier context built, so its
    // section holds what its parse alone gives (ContextRecord); the program's tag keeps the first context's.
    size_t index = _record->tags.size();
    _met.emplace(key, index);
    met.tag = &tag;
    _record->tags.push_back(std::move(met));

    if (tag.kind != TagKind::Enum && _record->tags[index].defined) {
        std::vector<Field> fields;  // collect_fields may meet more tags, which grow _record->tags
        collect_fields(clang_getCursorType(definition), fields);
        _record->tags[index].fields = std::move(fields);
    }

    if (build) {
        tag.fields = _record->tags[index].fields;
    }

    return tag;
}

/** The key `_tags` and a part's text have of a tag: its USR, and a definition's place and question, each a TagInfo. */
std::string HeaderReader::tag_key(const MetTag &met) const {
    std::string at = met.place.file + ":" + std::to_string(met.place.line) + ":" + std::to_string(met.place.col);

    return met.defined ? met.usr + " " + at + met.question : met.usr;
}

/**
 * The TagInfo of `met`, made the first time its key is met (tag_key): the first definition of a USR is the tag Cove
 * source shares, a later one distinct, and a tag only declared lists the definitions read before it and after it; a
 * record clang declares itself is never shared.
 */
TagInfo &HeaderReader::register_tag(const MetTag &met) {
    auto [entry, is_new] = _tags.try_emplace(tag_key(met), nullptr);

    if (is_new) {
        // `struct <name>` in C source for a record clang declares itself would declare another tag. It is named and
        // written through the typedef clang declares for it (CLANG_RECORDS), and one the table lacks is a type Cove
        // cannot tell.
        bool of_call = met.own_name && !met.question.empty();  // one that a macro call declares in a block
        bool own_record = met.own_name && (met.of_clang || of_call);
        bool named = met.own_name && !own_record;  // a tag Cove source and other parses share by name
        const auto *row = std::ranges::find(CLANG_RECORDS, met.name, &ClangRecord::name);
        bool listed = own_record && row != CLANG_RECORDS.end();
        std::string record_name = listed && !row->element ? std::string(row->typedef_name)
                                                          : std::string(tag_keyword(met.kind)) + " " + met.name;
        std::vector<CPlace> &definitions = _definitions[met.usr];
        std::string digest = met.question.substr(0, met.question.find(' '));
        entry->second = own_record            ? &_types.anonymous_c_tag(met.kind, record_name)
                        : !named              ? &_types.anonymous_c_tag(met.kind, met.name)
                        : !met.defined        ? &_types.declared_c_tag(met.kind, met.name)
                        : !definitions.empty() || !met.question.empty() ? &_types.distinct_c_tag(met.kind, met.name)
                                                                        : &_types.c_tag(met.kind, met.name);
        entry->second->c_place = met.place;
        entry->second->c_spelling =
            listed && row->element ? "typeof(**(" + std::string(row->typedef_name) + " *)0)"
            : of_call ? record_name
            : !named && !met.question.empty() ? "__cove_" + text_digest(digest + met.usr)
                                              : "";

        if (own_record && !listed && !of_call) {
            entry->second->type = _types.untold("'" + record_name + "' is a record clang declares itself, which Cove "
                                                "cannot write in C");
        }

        entry->second->c_definitions = met.own_name && !met.defined ? definitions : std::vector<CPlace>{};
        entry->second->transparent = met.transparent;
        entry->second->size_zero = met.size_zero;
        entry->second->c_layout = met.layout;
        entry->second->underlying = met.too_large              ? _types.too_large_enum(entry->second->name())
                                    : met.underlying != nullptr ? met.underlying
                                                                : entry->second->underlying;

        // A definition goes to the tag of the parses that only declare its kind and name, whichever is read first.
        if (auto declared = _tags.find(met.usr); named && met.defined && declared != _tags.end()) {
            declared->second->c_definitions.push_back(met.place);
        }

        if (named && met.defined) {
            definitions.push_back(met.place);
        }

        // Another definition, whose USR is another one where a struct without a tag has a typedef's name.
        if (met.defined && !met.name.empty() && _defined.try_emplace(met.name, met.layout).first->second != met.layout) {
            _program.c_tags_read_otherwise.insert(met.name);
        }
    }

    return *entry->second;
}

/**
 * Append the named members of the struct or union `record` to `out`, flattening C11 anonymous members, each field of
 * one marked with its tag (Field::anonymous), and skipping unnamed bit-fields.
 */
void UnitReader::collect_fields(CXType record, std::vector<Field> &out) {
    std::vector<CXCursor> fields;
    clang_Type_visitFields(record, visit_field, &fields);

    for (CXCursor field : fields) {
        CXType type = clang_getCanonicalType(clang_getCursorType(field));

        if (clang_Cursor_isAnonymousRecordDecl(clang_getTypeDeclaration(type)) != 0) {
            TagInfo &inner = tag_of(clang_getTypeDeclaration(type));
            const std::vector<Field> &members =
                _record == nullptr ? inner.fields : std::ranges::find(_record->tags, &inner, &MetTag::tag)->fields;

            for (Field member : members) {
                member.anonymous = &inner;
                out.push_back(std::move(member));
            }
        } else if (std::string name = take(clang_getCursorSpelling(field)); !name.empty()) {
            CPlace place = _run.declared_at(field);
            unsigned last = 0;
            CXSourceLocation end = clang_getRangeEnd(clang_getCursorExtent(field));
            clang_getExpansionLocation(end, nullptr, &last, nullptr, nullptr);
            place.doc = _run.documented(field, last);
            out.push_back(Field{std::move(name), convert(type), false, Loc{}, std::move(place),
                                _run.type_place(clang_getCursorType(field))});
            out.back().bit_field = clang_Cursor_isBitField(field) != 0;
        }
    }
}

/**
 * Where a header declares `cursor`, for cove check --index (place_of). For what a macro call of a question or a macro's
 * probe makes, a struct or its member, that is where its name stands in the macro's replacement list, of the inner
 * macro when macros nest, as libclang tells each token's. A name that is an argument, or that `##` pastes, stands in
 * none, and has the name in the definition of the macro that the module's text calls, the innermost of a call in
 * another's argument: where the text writes the argument is not known here, as calls of one text share a question. No
 * file for what the in-memory file has otherwise, as by a `-D` flag's macro.
 */
CPlace HeaderReader::declared_at(CXCursor cursor) const {
    CPlace place = place_of(cursor);

    if (place.file != _path) {
        return place;
    }

    CXFile own = file_of(cursor);
    CXFile file = nullptr;
    clang_getSpellingLocation(clang_getCursorLocation(cursor), &file, &place.line, &place.col, nullptr);
    place.file = file != nullptr && file != own ? take(clang_getFileName(file)) : "";

    if (!place.file.empty()) {
        return place;
    }

    unsigned at = 0;  // the argument's place, or for a pasted name its macro's
    clang_getFileLocation(clang_getCursorLocation(cursor), nullptr, nullptr, nullptr, &at);

    for (CXCursor call : of_kind(top_level(clang_Cursor_getTranslationUnit(cursor)), CXCursor_MacroExpansion)) {
        unsigned start = 0;
        unsigned end = 0;
        clang_getFileLocation(clang_getRangeStart(clang_getCursorExtent(call)), nullptr, nullptr, nullptr, &start);
        clang_getFileLocation(clang_getRangeEnd(clang_getCursorExtent(call)), nullptr, nullptr, nullptr, &end);

        // The calls come in the order of their places, so the innermost that holds `at` is the last.
        if (file_of(call) == own && start <= at && at < end) {
            place = place_of(clang_getCursorReferenced(call));
        }
    }

    return place.file.empty() || place.file == _path ? CPlace{} : place;
}

/**
 * Where the declaration of `type`'s struct, union, enum or typedef is (declared_at), through pointers and arrays, for
 * cove check --index's type lines; no file for a built-in or function type, which has none.
 */
CPlace HeaderReader::type_place(CXType type) const {
    while (type.kind == CXType_Pointer || clang_getArrayElementType(type).kind != CXType_Invalid) {
        type = type.kind == CXType_Pointer ? clang_getPointeeType(type) : clang_getArrayElementType(type);
    }

    CXCursor declaration = clang_getTypeDeclaration(type);

    return clang_isDeclaration(clang_getCursorKind(declaration)) != 0 ? declared_at(declaration) : CPlace{};
}

} // namespace cove
