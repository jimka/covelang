#include "sema/c_headers.h"

#include <clang-c/Index.h>

#include <algorithm>
#include <array>

#include "program.h"
#include "support/diag.h"

namespace cove {

namespace {

/** Name of the in-memory C file that includes every header, in the generated C's directory; only libclang sees it. */
constexpr const char *HEADERS_FILE = "cove-c-headers.c";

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
});

/** Copy a libclang string and free it; a null string is empty. */
std::string take(CXString text) {
    const char *chars = clang_getCString(text);
    std::string copy = chars != nullptr ? chars : "";
    clang_disposeString(text);

    return copy;
}

/** Converts the declarations of one libclang translation unit into CDeclarations and C tags. */
class HeaderReader {
public:
    HeaderReader(TypeTable &types, CDeclarations &out) : _types(types), _out(out) {}

    /** Record one top-level cursor: a typedef, function, variable, tag, enumeration (its constants) or macro. */
    void read_declaration(CXCursor cursor);

    /** Remove from `values` every name a header defines as a macro (spec 2.4). */
    void drop_macros() {
        for (const std::string &name : _out.macros) {
            _out.values.erase(name);
        }
    }

private:
    const SemType *convert(CXType type);
    const SemType *convert_unqualified(CXType type);
    const SemType *convert_function(CXType type);
    TagInfo &tag_of(CXCursor declaration);
    void collect_fields(CXType record, std::vector<Field> &out);

    TypeTable &_types;
    CDeclarations &_out;
    std::unordered_map<std::string, TagInfo *> _tags;  // by USR
};

/** `clang_visitChildren`'s callback: hand each child cursor to the HeaderReader in `reader`. */
CXChildVisitResult visit_declaration(CXCursor cursor, CXCursor /*parent*/, CXClientData reader) {
    static_cast<HeaderReader *>(reader)->read_declaration(cursor);

    return CXChildVisit_Continue;
}

/** `clang_Type_visitFields`'s callback: append each field cursor to the `std::vector<CXCursor>` in `fields`. */
CXVisitorResult visit_field(CXCursor field, CXClientData fields) {
    static_cast<std::vector<CXCursor> *>(fields)->push_back(field);

    return CXVisit_Continue;
}

void HeaderReader::read_declaration(CXCursor cursor) {
    CXCursorKind kind = clang_getCursorKind(cursor);
    std::string name = take(clang_getCursorSpelling(cursor));

    if (kind == CXCursor_TypedefDecl) {
        _out.typedefs[name] = convert(clang_getTypedefDeclUnderlyingType(cursor));
    } else if (kind == CXCursor_FunctionDecl || kind == CXCursor_VarDecl || kind == CXCursor_EnumConstantDecl) {
        _out.values[name] = convert(clang_getCursorType(cursor));
    } else if (kind == CXCursor_StructDecl || kind == CXCursor_UnionDecl) {
        // A struct that nothing else names, such as `struct tm` before any function uses it, still gets its members.
        tag_of(cursor);
    } else if (kind == CXCursor_EnumDecl) {
        tag_of(cursor);
        clang_visitChildren(cursor, visit_declaration, this);
    } else if (kind == CXCursor_MacroDefinition) {
        _out.macros.insert(name);
    }
}

/** The semantic type of a C type: its canonical type (typedefs resolved), with its qualifiers. */
const SemType *HeaderReader::convert(CXType type) {
    CXType canonical = clang_getCanonicalType(type);
    unsigned quals = (clang_isConstQualifiedType(canonical) != 0 ? QUAL_CONST : 0U) |
                     (clang_isVolatileQualifiedType(canonical) != 0 ? QUAL_VOLATILE : 0U) |
                     (clang_isRestrictQualifiedType(canonical) != 0 ? QUAL_RESTRICT : 0U);

    return _types.with_quals(convert_unqualified(canonical), static_cast<uint8_t>(quals));
}

/** The semantic type of a canonical C type, ignoring its qualifiers; unknown for a type Cove does not model. */
const SemType *HeaderReader::convert_unqualified(CXType type) {
    auto builtin = std::ranges::find(BUILTIN_KINDS, type.kind, &std::pair<CXTypeKind, BuiltinKind>::first);

    if (builtin != BUILTIN_KINDS.end()) {
        return _types.builtin(builtin->second);
    }

    if (type.kind == CXType_Pointer) {
        return _types.pointer_to(convert(clang_getPointeeType(type)));
    }

    if (type.kind == CXType_ConstantArray || type.kind == CXType_IncompleteArray ||
        type.kind == CXType_VariableArray) {
        return _types.array_of(convert(clang_getArrayElementType(type)));
    }

    if (type.kind == CXType_FunctionProto || type.kind == CXType_FunctionNoProto) {
        return convert_function(type);
    }

    if (type.kind == CXType_Atomic) {
        return _types.with_quals(convert(clang_Type_getValueType(type)), QUAL_ATOMIC);
    }

    if (type.kind == CXType_NullPtr) {
        return _types.nullptr_type();
    }

    if (type.kind == CXType_Record || type.kind == CXType_Enum) {
        return _types.tag_type(tag_of(clang_getTypeDeclaration(type)));
    }

    return _types.unknown();
}

/** The semantic type of a C function type; libclang gives its parameters already adjusted to pointers. */
const SemType *HeaderReader::convert_function(CXType type) {
    std::vector<const SemType *> params;
    int count = clang_getNumArgTypes(type);  // -1 for a function without a prototype

    for (int i = 0; i < count; ++i) {
        params.push_back(convert(clang_getArgType(type, static_cast<unsigned>(i))));
    }

    return _types.function(convert(clang_getResultType(type)), std::move(params),
                           clang_isFunctionTypeVariadic(type) != 0);
}

/**
 * The one TagInfo of a C struct, union or enum: the tag Cove source shares when it has a name of its own, else an
 * anonymous one. A struct or union definition's members are read on first sight.
 */
TagInfo &HeaderReader::tag_of(CXCursor declaration) {
    std::string usr = take(clang_getCursorUSR(declaration));

    if (auto found = _tags.find(usr); found != _tags.end()) {
        return *found->second;
    }

    CXCursorKind cursor_kind = clang_getCursorKind(declaration);
    TagKind kind = cursor_kind == CXCursor_UnionDecl  ? TagKind::Union
                   : cursor_kind == CXCursor_EnumDecl ? TagKind::Enum
                                                      : TagKind::Struct;
    std::string name = take(clang_getCursorSpelling(declaration));
    std::string spelled = take(clang_getTypeSpelling(clang_getCursorType(declaration)));

    // libclang spells a tag with a name of its own as `struct tm`; a typedef-named one as the typedef, `div_t`.
    TagInfo &tag = spelled == std::string(tag_keyword(kind)) + " " + name ? _types.c_tag(kind, name)
                                                                          : _types.anonymous_c_tag(kind);
    _tags[usr] = &tag;  // before the fields, so a struct that points to itself finds this tag

    CXCursor definition = clang_getCursorDefinition(declaration);

    if (kind != TagKind::Enum && clang_Cursor_isNull(definition) == 0) {
        collect_fields(clang_getCursorType(definition), tag.fields);
        tag.fields_state = FieldsState::Built;
    }

    return tag;
}

/**
 * Append the named members of the struct or union `record` to `out`, flattening C11 anonymous members and skipping
 * unnamed bit-fields.
 */
void HeaderReader::collect_fields(CXType record, std::vector<Field> &out) {
    std::vector<CXCursor> fields;
    clang_Type_visitFields(record, visit_field, &fields);

    for (CXCursor field : fields) {
        CXType type = clang_getCanonicalType(clang_getCursorType(field));

        if (clang_Cursor_isAnonymousRecordDecl(clang_getTypeDeclaration(type)) != 0) {
            collect_fields(type, out);
        } else if (std::string name = take(clang_getCursorSpelling(field)); !name.empty()) {
            out.push_back(Field{std::move(name), convert(type), false});
        }
    }
}

/** The in-memory C file: per header, a `#line` naming its `import c`, then the `#include`. */
std::string headers_source(const std::vector<const Import *> &imports) {
    std::string source;

    for (const Import *import : imports) {
        source += "#line " + std::to_string(import->loc.line) + " \"" + import->loc.file->path + "\"\n";
        source += "#include \"" + import->header + "\"\n";
    }

    return source;
}

/**
 * Report each error libclang found at a source location, at the location `#line` gives it. Errors without a
 * location concern flags only the C compiler knows, so they are left to it.
 *
 * @returns true if there was no such error.
 */
bool report_header_errors(CXTranslationUnit unit) {
    bool ok = true;

    for (unsigned i = 0; i < clang_getNumDiagnostics(unit); ++i) {
        CXDiagnostic diagnostic = clang_getDiagnostic(unit, i);
        CXString file;
        unsigned line = 0;
        unsigned column = 0;

        clang_getPresumedLocation(clang_getDiagnosticLocation(diagnostic), &file, &line, &column);
        std::string path = take(file);

        if (clang_getDiagnosticSeverity(diagnostic) >= CXDiagnostic_Error && !path.empty()) {
            error(path, line, column, take(clang_getDiagnosticSpelling(diagnostic)));
            ok = false;
        }

        clang_disposeDiagnostic(diagnostic);
    }

    return ok;
}

} // namespace

bool read_c_headers(Program &program, const std::vector<std::string> &cflags, const std::string &c_dir) {
    std::vector<const Import *> imports = program.c_headers();

    if (imports.empty()) {
        return true;
    }

    std::string source = headers_source(imports);
    std::vector<const char *> args;

    for (const std::string &flag : cflags) {
        args.push_back(flag.c_str());
    }

    // No warnings, even those the flags make errors (-Werror, -pedantic-errors): this file is not the generated C,
    // which uses the headers, so the C compiler gives the warnings that apply.
    args.push_back("-w");

    std::string path = c_dir + "/" + HEADERS_FILE;
    CXUnsavedFile file{path.c_str(), source.data(), source.size()};
    CXIndex index = clang_createIndex(0, 0);
    CXTranslationUnit unit = nullptr;
    unsigned options = CXTranslationUnit_SkipFunctionBodies | CXTranslationUnit_DetailedPreprocessingRecord;
    CXErrorCode status = clang_parseTranslationUnit2(index, path.c_str(), args.data(), static_cast<int>(args.size()),
                                                     &file, 1, options, &unit);

    if (status != CXError_Success) {
        error_general("libclang cannot read the C headers");
    }

    bool ok = status == CXError_Success && report_header_errors(unit);

    if (ok) {
        HeaderReader reader(program.types, program.c_declarations);
        clang_visitChildren(clang_getTranslationUnitCursor(unit), visit_declaration, &reader);
        reader.drop_macros();
    }

    if (unit != nullptr) {
        clang_disposeTranslationUnit(unit);
    }

    clang_disposeIndex(index);

    return ok;
}

} // namespace cove
