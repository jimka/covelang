// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include "sema/c_reader.h"

#include <algorithm>
#include <charconv>
#include <climits>
#include <filesystem>
#include <fstream>
#include <sstream>

namespace cove {

namespace {

/** The marker a role probe passes as a macro's argument `i`: `__cove_arg_0__` (role_probes). */
constexpr std::string_view ARGUMENT_MARKER = "__cove_arg_";

/** The struct a role probe gives marker `k` as its type, `struct __cove_of_0`, whose members it names (role_probes). */
constexpr std::string_view MARKER_STRUCT = "__cove_of_";

/** The lines of a role probe's text before its first probe: the marker structs (role_probes). */
constexpr unsigned ROLE_PROBES_START = 2;

/**
 * The start of the place of a leaf of an expansion call (expansion_leaf): a raw newline, which no C token holds, then
 * LEAF_END, so that no text of the call, as a string, is taken for one; the line marks start alike (c_statements.cpp).
 */
constexpr std::string_view LEAF_START = "\n\x03";

/** The end of the place of a leaf, after its index. */
constexpr char LEAF_END = '\x03';

/** libclang 20's text before the message of a `_Static_assert` that fails, an expansion's (macro_uses). */
constexpr std::string_view ASSERTION_FAILED = "static assertion failed: ";

/** The lines, one per view, of a role probe's call in each of its places (role_probes). */
constexpr unsigned ROLE_VIEWS = 3;

/**
 * What a warnings question's parse passes libclang in place of `-w`: every warning off, the null-pointer warnings its
 * stand-ins would give among them, then the ones it reads: control reaching the end of the returns question's function
 * (CReader::returns), and an enum's values exceeding every integer type (Checker::decide_enum). A pragma after the
 * headers adds FORMAT_FLAGS (HeaderReader::ask).
 */
constexpr std::array<const char *, 3> WARNING_FLAGS = {"-Wno-everything", "-Wreturn-type", "-Wenum-too-large"};

/** clang 20's flags of the warnings, in the group `-Wformat`, that a call does not fit its format (spec 7.6). */
constexpr std::array<std::string_view, 4> FORMAT_FLAGS = {
    "-Wformat", "-Wformat-extra-args", "-Wformat-insufficient-args", "-Wformat-invalid-specifier"};

/** clang 20's flags of the warnings that are errors in Cove, where a question asks for them (Checker::as_c_reads). */
constexpr std::array<std::string_view, 9> STRICTER = {
    "-Wincompatible-pointer-types", "-Wincompatible-pointer-types-discards-qualifiers",
    "-Wincompatible-function-pointer-types", "-Wpointer-sign", "-Wint-conversion", "-Wcompare-distinct-pointer-types",
    "-Wpointer-integer-compare", "-Wpointer-type-mismatch", "-Wconditional-type-mismatch"};

/** The ranges clang attaches to `diagnostic`, in presumed lines. */
std::vector<TextRange> diagnostic_ranges(CXDiagnostic diagnostic) {
    std::vector<TextRange> ranges(clang_getDiagnosticNumRanges(diagnostic));

    for (unsigned i = 0; i < ranges.size(); i++) {
        CXSourceRange range = clang_getDiagnosticRange(diagnostic, i);
        clang_getPresumedLocation(clang_getRangeStart(range), nullptr, &ranges[i].line, &ranges[i].col);
        clang_getPresumedLocation(clang_getRangeEnd(range), nullptr, &ranges[i].end_line, &ranges[i].end_col);
    }

    return ranges;
}

/** The text of clang 20's warning that control reaches the end of a function that returns a value (read_answer). */
constexpr std::string_view FALLS_OFF = "non-void function does not return a value";

/**
 * Whether clang 20's built-in `name` has in its type `FILE` (`P`), `jmp_buf` (`J`) or `ucontext_t` (`K`), which clang
 * takes from a header: `__builtin_fprintf` is undeclared before one declares `FILE` (HeaderReader::needs_headers).
 */
bool typed_by_header(std::string_view name) {
#define BUILTIN(ID, TYPE, ATTRS)                                                   \
    if constexpr (std::string_view(TYPE).find_first_of("PJK") != std::string_view::npos) { \
        if (name == #ID) {                                                         \
            return true;                                                           \
        }                                                                          \
    }
#include <clang/Basic/Builtins.inc>
#undef BUILTIN

    return false;
}

/** Marker `i` of a role probe, `__cove_arg_0__`. */
std::string argument_marker(size_t i) {
    return std::string(ARGUMENT_MARKER) + std::to_string(i) + "__";
}

/**
 * The C that starts a role probe's text, on one line: `struct __cove_of_<k> { char __cove_none__; };` for each `k`
 * below `pieces`, the largest piece count of its probes, so that any member a probe names in one is reported.
 */
std::string marker_structs(size_t pieces) {
    std::string text;

    for (size_t k = 0; k < pieces; k++) {
        text += "struct " + std::string(MARKER_STRUCT) + std::to_string(k) + " { char __cove_none__; }; ";
    }

    return text + "\n";
}

/**
 * The role probes of a call of `probe.callee` (spec 2.4): three functions, one per line, that call it as a statement
 * with the marker, macro or nothing that each piece is, the markers being undeclared in the first,
 * values of their marker structs in the second and those structs' typedefs in the third, then three that initialize
 * with the call, as only there C reads a brace list with designators (read_roles).
 */
std::string role_probes(const RoleProbe &probe) {
    std::string call = probe.callee + "(";
    std::string values;
    std::string types;

    for (size_t i = 0; i < probe.pieces.size(); i++) {
        std::string marker = probe.pieces[i] == RoleProbe::MARKED ? argument_marker(i) : "";
        std::string of = "struct " + std::string(MARKER_STRUCT) + std::to_string(i) + " " + marker + "; ";
        call += (i > 0 ? ", " : "") + (marker.empty() ? probe.pieces[i] : marker);
        values += marker.empty() ? "" : "extern " + of;
        types += marker.empty() ? "" : "typedef " + of;
    }

    std::string text;

    for (const std::string &use : {call + ");", "int __cove_object__ = " + call + ");"}) {
        for (const std::string &declared : {std::string(), values, types}) {
            text += "void __cove_roles_" + std::to_string(text.size()) + "(void) { " + declared + "{ " + use + " } }\n";
        }
    }

    return text;
}

/**
 * The role of each piece of `probe`, whose text role_probes wrote after a `#line 1` naming `file` and the marker
 * structs, read from the errors libclang reports on its lines (spec 2.4). libclang gives no other record of how
 * an expansion looks a name up: a reference to a declared marker is lost where the expansion is invalid with it, so
 * the errors at undeclared or mismatched markers, which C reports whatever follows, are read, each by the fixed text
 * of its diagnostic in libclang 20, the version Cove links. A marker that is undeclared where C looks it up as an
 * ordinary identifier is a type (`unknown type name`) or a value (`use of undeclared identifier`, `call to undeclared
 * function`, or as a typedef `unexpected type name`); one that a marker struct lacks as a member is a member of that
 * argument; any other is not looked up. A call with a syntax error in both views with declared markers as a statement
 * may hide a marker, so there a piece not looked up has its role in the call as an initializer, perhaps
 * (MacroRole::perhaps), and is perhaps looked up where that has one too. A callee libclang does not know gives Unknown
 * roles.
 */
std::vector<MacroRole> read_roles(CXTranslationUnit unit, std::string_view file, const RoleProbe &probe) {
    std::vector<MacroRole> none(probe.pieces.size(), MacroRole{MacroRole::Other});
    std::array<std::vector<MacroRole>, 2> roles{none, none};  // as a statement, as an initializer
    std::array<std::set<unsigned>, 2> rejected;               // the views of each with a syntax error
    bool unknown = false;

    // clang_getNumDiagnostics builds the diagnostics again on each call when they hold notes, so it is called once.
    for (unsigned d = 0, count = clang_getNumDiagnostics(unit); d < count; ++d) {
        CXDiagnostic diagnostic = clang_getDiagnostic(unit, d);
        CXString name;
        unsigned line = 0;
        clang_getPresumedLocation(clang_getDiagnosticLocation(diagnostic), &name, &line, nullptr);
        std::string text = take(clang_getDiagnosticSpelling(diagnostic));
        bool error = clang_getDiagnosticSeverity(diagnostic) >= CXDiagnostic_Error;
        clang_disposeDiagnostic(diagnostic);
        size_t form = (line - ROLE_PROBES_START) / ROLE_VIEWS;
        unsigned view = (line - ROLE_PROBES_START) % ROLE_VIEWS;
        size_t open = text.find('\'');
        size_t close = open != std::string::npos ? text.find('\'', open + 1) : std::string::npos;

        if (!error || take(name) != file || line < ROLE_PROBES_START || form >= roles.size()) {
            continue;
        }

        if (text.starts_with("expected ")) {
            rejected.at(form).insert(view);
        }

        std::string kind = text.substr(0, open);
        std::string quoted = close != std::string::npos ? text.substr(open + 1, close - open - 1) : "";
        bool undeclared =
            view == 0 && (kind == "use of undeclared identifier " || kind == "call to undeclared function ");
        unknown = unknown || (undeclared && quoted == probe.callee);

        for (size_t i = 0; i < probe.pieces.size(); i++) {
            size_t base = text.find(MARKER_STRUCT, close);
            MacroRole &role = roles.at(form)[i];

            if (quoted != argument_marker(i)) {
                continue;
            }

            if (view == 0 && kind == "unknown type name ") {
                role = {MacroRole::Type, 0, form == 1};
            } else if ((undeclared || (view == 2 && kind == "unexpected type name ")) && role.kind != MacroRole::Type) {
                role = {MacroRole::Value, 0, form == 1};
            } else if (view > 0 && kind == "no member named " && base != std::string::npos &&
                       role.kind == MacroRole::Other) {
                role = {MacroRole::Member, static_cast<uint8_t>(std::stoul(text.substr(base + MARKER_STRUCT.size()))),
                        form == 1};
            }
        }
    }

    // In the first view, an undeclared marker may end the parse of the expression without an error of syntax.
    auto lost = [&](size_t form) { return rejected.at(form).contains(1) && rejected.at(form).contains(2); };

    for (size_t i = 0; i < probe.pieces.size(); i++) {
        bool hidden = lost(0) && roles[0][i].kind == MacroRole::Other;
        roles[0][i] = unknown ? MacroRole{MacroRole::Unknown} : roles[hidden ? 1 : 0][i];
        roles[0][i].perhaps = roles[0][i].perhaps || (hidden && lost(1) && roles[0][i].kind == MacroRole::Other);
    }

    return roles[0];
}

/** What a block of a question holds: its declarations, each with the scopes around it, and its references. */
struct BlockNames {
    std::vector<std::pair<CXCursor, std::vector<CXCursor>>> declared;
    std::vector<CXCursor> references;
    std::vector<CXCursor> around;  // the scopes around the `;` that ends the call, the block first
};

/** The line of `cursor` in the question itself, for a token of an expansion that of the macro's name. */
unsigned written_line(CXCursor cursor) {
    unsigned line = 0;
    clang_getExpansionLocation(clang_getCursorLocation(cursor), nullptr, &line, nullptr, nullptr);

    return line;
}

/** The offset of `cursor` in the question itself, as written_line. */
unsigned written_offset(CXCursor cursor) {
    unsigned offset = 0;
    clang_getExpansionLocation(clang_getCursorLocation(cursor), nullptr, nullptr, nullptr, &offset);

    return offset;
}

/** Add to `names` what is under `parent`; `scopes` are the block, inner blocks and loops around it (C23 6.2.1). */
void read_block(CXCursor parent, const std::vector<CXCursor> &scopes, BlockNames &names) {
    for (CXCursor child : children_of(parent)) {
        CXCursorKind kind = clang_getCursorKind(child);
        bool tag = clang_isCursorDefinition(child) != 0 && is_tag_key(reference_key(child));
        bool scope = kind == CXCursor_CompoundStmt || kind == CXCursor_IfStmt || kind == CXCursor_SwitchStmt ||
                     kind == CXCursor_ForStmt || kind == CXCursor_WhileStmt || kind == CXCursor_DoStmt;
        bool declares = tag || kind == CXCursor_VarDecl || kind == CXCursor_FunctionDecl ||
                        kind == CXCursor_TypedefDecl || kind == CXCursor_EnumConstantDecl;
        auto met = [&](const auto &name) { return clang_equalCursors(name.first, child) != 0; };  // a tag comes twice

        if (declares && std::ranges::none_of(names.declared, met)) {
            names.declared.emplace_back(child, scopes);
        } else if (kind == CXCursor_DeclRefExpr || kind == CXCursor_TypeRef) {
            names.references.push_back(child);
        } else if (kind == CXCursor_NullStmt && written_line(child) > written_line(scopes.front())) {
            names.around = scopes;
        }

        std::vector<CXCursor> inner = scopes;
        inner.insert(inner.end(), scope ? 1 : 0, child);
        read_block(child, inner, names);
    }
}

/**
 * MacroAnswer::Declared::args of `declared`, by `references` in a block of a `__cove_names__`,
 * which starts on line `first`: each argument of the call stands on a line of its own, two lines after the last.
 */
std::string argument_uses(CXCursor declared, std::vector<CXCursor> references, unsigned first) {
    std::string args;
    references.push_back(declared);  // libclang has it reference itself, as `n` in `DEF(n, 1)` does

    for (CXCursor reference : references) {
        CXCursor referenced = clang_getCursorReferenced(reference);
        unsigned line = 0;  // the call's own, `first`, for a token of the macro's
        clang_getSpellingLocation(clang_getCursorLocation(reference), nullptr, &line, nullptr, nullptr);

        if (line > first && reference_key(referenced) == reference_key(declared)) {
            size_t arg = (line - first - 1) / 2;
            args.resize(std::max(args.size(), arg + 1), '-');
            char use = clang_equalCursors(referenced, declared) != 0 ? 'd' : 'o';
            args[arg] = args[arg] == '-' || args[arg] == use ? use : '?';
        }
    }

    return args;
}

/** Where in the question the call that `probe`, a function of it, asks about starts: past the stand-ins it declares. */
unsigned call_start(CXCursor probe) {
    std::vector<CXCursor> bodies = children_of(probe, CXCursor_CompoundStmt);
    std::vector<CXCursor> statements;
    clang_visitChildren(bodies.empty() ? probe : bodies.front(), visit_child, &statements);

    auto asks = [](CXCursor statement) {
        std::vector<CXCursor> declared = children_of(statement, CXCursor_VarDecl);
        std::string name = declared.empty() ? "" : take(clang_getCursorSpelling(declared.front()));

        return clang_getCursorKind(statement) == CXCursor_CompoundStmt || name == "__cove_result__" ||
               name == "__cove_object__";
    };
    auto first = std::ranges::find_if(statements, asks);

    return first != statements.end() ? written_offset(*first) : UINT_MAX;
}

/**
 * Read into `answer` what a question's parse, of top level `tops`, references: MacroAnswer::references and `stand_ins`,
 * by its probes `__cove_type__`, `__cove_stmt__` and `__cove_value__`, and `macro T` for each macro `T` its own C
 * expands.
 */
void read_references(const std::vector<CXCursor> &tops, MacroAnswer &answer) {
    std::set<std::string> outside;
    std::set<std::string> stand_ins;

    for (CXCursor probe : tops) {
        CXCursorKind kind = clang_getCursorKind(probe);
        std::string name = kind == CXCursor_TypedefDecl || kind == CXCursor_FunctionDecl
                               ? take(clang_getCursorSpelling(probe)) : "";

        if (name != "__cove_type__" && name != "__cove_stmt__" && name != "__cove_value__") {
            continue;
        }

        unsigned start = name == "__cove_type__" ? 0 : call_start(probe);

        visit_references(probe, [&](CXCursor reference) {
            CXCursor declaration = clang_getCursorReferenced(reference);
            std::string key = written_offset(reference) >= start ? reference_key(declaration) : "";
            bool own = presumed_file(declaration) == QUESTION_FILE;

            if (!key.empty() && !own) {
                outside.insert(std::move(key));
            } else if (!key.empty() && written_offset(declaration) < start && !key.starts_with("__cove_")) {
                stand_ins.insert(std::move(key));
            }
        });
    }

    for (CXCursor expansion : of_kind(tops, CXCursor_MacroExpansion)) {
        if (presumed_file(expansion) == QUESTION_FILE) {
            outside.insert(std::string(MACRO_KEY) + take(clang_getCursorSpelling(expansion)));
        }
    }

    answer.references.assign(outside.begin(), outside.end());
    answer.stand_ins.assign(stand_ins.begin(), stand_ins.end());
}

/** The stand-in number `n` of a cast to `__cove_arg_<n> *` (check_macros.cpp), or nullopt for another cursor. */
std::optional<size_t> stand_in_cast(CXCursor cursor) {
    std::string type = take(clang_getTypeSpelling(clang_getCursorType(cursor)));
    constexpr std::string_view STAND_IN = "__cove_arg_";
    size_t n = 0;
    bool cast = clang_getCursorKind(cursor) == CXCursor_CStyleCastExpr && type.starts_with(STAND_IN) &&
                type.ends_with(" *");
    const char *digits = type.data() + STAND_IN.size();
    auto [end, ec] = cast ? std::from_chars(digits, type.data() + type.size() - 2, n) : std::from_chars_result{};

    return cast && ec == std::errc() && end == type.data() + type.size() - 2 ? std::optional(n) : std::nullopt;
}

/**
 * How the expression above the stand-in at the end of `path`, the cursors from a probe down to the `*` over its cast,
 * uses it (MacroAnswer::accesses): walking up through parentheses, implicit conversions, each `*` and each subscript
 * of which it is the array, the callee of a call calls it; past a `*` or a subscript it is read; else the operand of
 * `&` has its address taken, the operand of `++` or `--` and the left operand of an assignment are written, and
 * anything else reads it.
 */
char stand_in_access(const std::vector<CXCursor> &path) {
    size_t at = path.size() - 1;
    bool passed = false;
    auto first_child = [](CXCursor parent, CXCursor child) {
        std::vector<CXCursor> children = children_of(parent);

        return !children.empty() && clang_equalCursors(children.front(), child) != 0;
    };
    auto unary = [&](size_t i) {
        return clang_getCursorKind(path[i]) == CXCursor_UnaryOperator ? clang_getCursorUnaryOperatorKind(path[i])
                                                                        : CXUnaryOperator_Invalid;
    };

    for (; at > 0; at--) {
        CXCursorKind parent = clang_getCursorKind(path[at - 1]);
        bool subscript = parent == CXCursor_ArraySubscriptExpr && first_child(path[at - 1], path[at]);
        bool through = parent == CXCursor_ParenExpr || parent == CXCursor_UnexposedExpr ||
                       unary(at - 1) == CXUnaryOperator_Deref || subscript;

        if (!through) {
            break;
        }

        passed = passed || subscript || unary(at - 1) == CXUnaryOperator_Deref;
    }

    CXCursorKind parent = at > 0 ? clang_getCursorKind(path[at - 1]) : CXCursor_UnexposedExpr;
    CXUnaryOperatorKind op = at > 0 ? unary(at - 1) : CXUnaryOperator_Invalid;
    bool left = at > 0 && first_child(path[at - 1], path[at]);
    bool assigned = parent == CXCursor_CompoundAssignOperator ||
                    (parent == CXCursor_BinaryOperator &&
                     clang_getCursorBinaryOperatorKind(path[at - 1]) == CXBinaryOperator_Assign);
    bool stepped = op == CXUnaryOperator_PreInc || op == CXUnaryOperator_PostInc || op == CXUnaryOperator_PreDec ||
                   op == CXUnaryOperator_PostDec;

    return parent == CXCursor_CallExpr && left ? 'c'
           : passed                          ? 'r'
           : op == CXUnaryOperator_AddrOf    ? 'a'
           : stepped || (assigned && left)   ? 'w'
                                             : 'r';
}

/**
 * How tightly what is above the stand-in at the end of `path` holds it in the expansion (MacroAnswer::holds): NO_HOLD
 * where it encloses it, as parentheses, a call's argument or a declaration, and BARE_HOLD where that is only the
 * probe's parentheses.
 */
char stand_in_hold(const std::vector<CXCursor> &path) {
    auto place = [](CXCursor cursor) {
        unsigned offset = 0;
        clang_getExpansionLocation(clang_getCursorLocation(cursor), nullptr, nullptr, nullptr, &offset);

        return offset;
    };
    auto kind = [&](size_t i) { return clang_getCursorKind(path[i]); };
    size_t at = path.size() - 2;  // the stand-in's own parentheses

    while (at > 1 && kind(at - 1) == CXCursor_UnexposedExpr && operator_hold(path[at - 1]) == POSTFIX_HOLD) {
        at--;
    }

    CXCursorKind parent = kind(at - 1);
    std::vector<CXCursor> children = children_of(path[at - 1]);
    bool first = !children.empty() && clang_equalCursors(children.front(), path[at]) != 0;
    // The question's text has the probe's parentheses before the call, whose tokens all have its place.
    bool outermost = parent == CXCursor_ParenExpr && place(path[at - 1]) != place(path.back());
    char hold = operator_hold(path[at - 1]);
    bool holds = hold != POSTFIX_HOLD || parent == CXCursor_MemberRefExpr || parent == CXCursor_UnaryOperator ||
                 (first && (parent == CXCursor_ArraySubscriptExpr || parent == CXCursor_CallExpr));

    return outermost ? BARE_HOLD : parent == CXCursor_UnaryExpr ? POSTFIX_HOLD : holds ? hold : NO_HOLD;
}

/**
 * Fill `accesses` with how the expansion in `probe`, a question's `__cove_value__` or `__cove_stmt__`, uses each
 * stand-in (stand_in_access), the first of `w`, `c`, `a` and `r` for one it uses several times, the address and null
 * pointer probes left out (probe_only), and `holds` with what takes it (stand_in_hold).
 */
void read_accesses(CXCursor probe, std::string &accesses, std::string &holds) {
    std::vector<CXCursor> path{probe};
    constexpr std::string_view ORDER = "wcar?";  // the strongest first; `?` for one not met
    std::function<void()> visit = [&]() {
        std::vector<CXCursor> children = children_of(path.back());
        std::erase_if(children, probe_only);
        bool deref = clang_getCursorKind(path.back()) == CXCursor_UnaryOperator &&
                     clang_getCursorUnaryOperatorKind(path.back()) == CXUnaryOperator_Deref;
        std::optional<size_t> n = deref && !children.empty() ? stand_in_cast(children.front()) : std::nullopt;

        if (n) {
            accesses.resize(std::max(accesses.size(), *n + 1), '?');
            char access = stand_in_access(path);
            accesses[*n] = ORDER.find(access) < ORDER.find(accesses[*n]) ? access : accesses[*n];
            holds.resize(accesses.size(), NO_HOLD);
            holds[*n] = std::max(holds[*n], stand_in_hold(path));
        }

        for (CXCursor child : n ? std::vector<CXCursor>{} : children) {
            path.push_back(child);
            visit();
            path.pop_back();
        }
    };
    visit();
}

/** The function that holds the probes of a Value, Statement or Names question. */
std::string_view probe_function(CQuestion::Kind kind) {
    return kind == CQuestion::Kind::Value       ? "__cove_value__"
           : kind == CQuestion::Kind::Statement ? "__cove_stmt__"
                                                : "__cove_names__";
}

/** Read the expansions that an Expansions question's errors spell, by their indexes, into `answer`. */
void read_expansions(MacroAnswer &answer) {
    const std::string tag = std::string(ASSERTION_FAILED) + std::string(EXPANSION_TAG);

    for (const MacroAnswer::Error &error : answer.errors) {
        const std::string &text = error.text;
        size_t index = 0;
        auto [end, failed] = text.starts_with(tag)
                                 ? std::from_chars(text.data() + tag.size(), text.data() + text.size(), index)
                                 : std::from_chars_result{nullptr, std::errc::invalid_argument};

        if (failed == std::errc{} && *end == ' ') {  // `text` ends in a null character
            answer.expansions.resize(std::max(answer.expansions.size(), index + 1));
            answer.expansions[index] = text.substr(static_cast<size_t>(end + 1 - text.data()));
        }
    }
}

/**
 * Read how the expansion in `function`, a Value or Statement question's, uses its stand-ins and whether it has effects,
 * where C accepts it: a value with a type, as its address and null pointer lines may be errors. clang's evaluator drops
 * the effects of `(f(), 5)`, whose value is then not all it means, so only a constant keeps its value then.
 */
void read_use(CXCursor function, CQuestion::Kind kind, MacroAnswer &answer) {
    if (kind == CQuestion::Kind::Value ? answer.value != nullptr
                                       : kind == CQuestion::Kind::Statement && answer.problem.empty()) {
        read_accesses(function, answer.accesses, answer.holds);
        answer.effects = has_effects(function);
    }

    answer.integer = answer.constant == true || answer.effects == false ? answer.integer : std::nullopt;
}

/** The digest of `question`, but its tags, which its text declares: a member it leaves out does not compile. */
std::string question_digest(const CQuestion &question) {
    const auto &[kind, text, macros, tags, call, untold_lengths, warnings, lasting] = question;
    std::ostringstream parts;
    parts << static_cast<int>(kind) << untold_lengths << static_cast<int>(warnings) << lasting << call.callee << '\n'
          << macros << text;  // which has the call's pieces

    return text_digest(parts.str());
}

} // namespace

/**
 * The parse of a question's C, `source`, for the C file of `key`: that in `kept` again when it was of that C file and
 * `warnings`, else a new one, which takes its place; null when libclang cannot parse it. With `preamble`, the first
 * parse builds a precompiled preamble of its headers, which memory keeps for the next, while the in-memory C file
 * exists on disk (ask). By `warnings`, other flags take the place of the `-w` the constructor appends last.
 */
CXTranslationUnit HeaderReader::question_unit(QuestionUnit &kept, const std::string &key, const std::string &source,
                                              CWarnings warnings, bool preamble) {
    std::vector<const char *> args = _args;

    if (warnings == CWarnings::Some) {
        args.pop_back();
        args.insert(args.end(), WARNING_FLAGS.begin(), WARNING_FLAGS.end());
    } else if (warnings == CWarnings::Stricter) {
        args.back() = "-fno-lax-vector-conversions";  // an error for two vectors of unlike lanes (spec 7.11)
    }

    args.insert(args.end(), ROLE_FLAGS.begin(), ROLE_FLAGS.end());

    if (kept.unit != nullptr && key == kept.key && warnings == kept.warnings) {
        std::vector<CXUnsavedFile> files = unsaved_c_files(source);

        if (clang_reparseTranslationUnit(kept.unit.get(), static_cast<unsigned>(files.size()), files.data(),
                                         clang_defaultReparseOptions(kept.unit.get())) == 0) {
            return kept.unit.get();
        }
    }

    kept = {.key = key, .warnings = warnings};  // a reparse that failed leaves a unit only disposal may use

    if (_question_index == nullptr) {
        CXIndexOptions in_memory{};
        in_memory.Size = sizeof in_memory;
        in_memory.ExcludeDeclarationsFromPCH = 1;  // a question reads only what follows the preamble (read_answer)
        in_memory.StorePreamblesInMemory = 1;      // no temporary file per preamble
        _question_index.reset(clang_createIndexWithOptions(&in_memory));
    }

    unsigned options = (preamble ? CXTranslationUnit_PrecompiledPreamble | CXTranslationUnit_CreatePreambleOnFirstParse
                                 : CXTranslationUnit_None) |
                       CXTranslationUnit_SkipFunctionBodies | CXTranslationUnit_LimitSkipFunctionBodiesToPreamble |
                       CXTranslationUnit_DetailedPreprocessingRecord;  // the macros a question expands (read_answer)

    kept.unit = parse_unit(_question_index, source, args, options);

    return kept.unit.get();
}

/**
 * Read into `answer` what the call in `block` declares (MacroAnswer::declares), typed, and the `__cove_result__` there;
 * in a `__cove_names__`, `untyped`, with how the arguments use each name, beside what its earlier blocks told.
 */
void UnitReader::read_declares(CXCursor block, bool untyped, MacroAnswer &answer) {
    BlockNames names;
    read_block(block, {block}, names);
    auto next = answer.declares.begin();  // each way to write the call declares its names in one order
    auto loops = std::ranges::count(names.around, CXCursor_ForStmt, clang_getCursorKind) +
                 std::ranges::count(names.around, CXCursor_WhileStmt, clang_getCursorKind);
    answer.heads = std::max(answer.heads, loops > 0                 ? MacroAnswer::Heads::Loop
                                          : names.around.size() > 1 ? MacroAnswer::Heads::Condition
                                                                    : MacroAnswer::Heads::None);

    for (const auto &[cursor, in] : names.declared) {
        CXCursorKind kind = clang_getCursorKind(cursor);
        MacroAnswer::Declared name{.name = reference_key(cursor), .type = _types.unknown()};
        bool body = in.size() <= names.around.size() && clang_equalCursors(names.around[in.size() - 1], in.back()) != 0;
        name.scope = in.size() == 1 ? MacroAnswer::Scope::Block
                     : body         ? MacroAnswer::Scope::Body
                                    : MacroAnswer::Scope::Inner;
        bool typed = !untyped && clang_isInvalidDeclaration(cursor) == 0;

        if (is_tag_key(name.name)) {
            name.type = typed ? convert(clang_getCursorType(cursor)) : name.type;
        } else {
            CDeclarations read;
            _fixed_enum = kind == CXCursor_EnumConstantDecl && enum_is_fixed(clang_getCursorSemanticParent(cursor));
            record(cursor, kind, name.name, read);
            const CName &c = kind == CXCursor_TypedefDecl ? read.typedefs.at(name.name) : read.values.at(name.name);
            name.type = typed ? c.type : name.type;
            name.kind = c.kind;
            name.constant = c.constant;
        }

        if (name.name == "__cove_result__") {
            answer.value = name.type->base;
            continue;
        }

        name.linked = clang_getCursorLinkage(cursor) > CXLinkage_NoLinkage;
        name.args = untyped ? argument_uses(cursor, names.references, written_line(block)) : "";
        auto known = std::find_if(next, answer.declares.end(), [&](const auto &told) { return told.name == name.name; });
        known = known == answer.declares.end() ? answer.declares.insert(next, name) : known;
        known->args.resize(std::max(known->args.size(), name.args.size()), '-');
        std::ranges::transform(name.args, known->args, known->args.begin(),
                               [](char use, char earlier) { return earlier == '-' ? use : earlier; });
        next = known + 1;
    }
}

/**
 * Read the errors of the question's parse: libclang's first error in the question, or a fatal error in any file, after
 * which clang reads no more, as in a header the question includes (CReader::name_question), and the first note libclang
 * attaches to that error (MacroAnswer::note). The warning FALLS_OFF, matched by its fixed text as read_roles matches
 * libclang 20's, sets `falls_off` at any severity and is no error; ENUM_TOO_LARGE, matched alike, and STRICTER and
 * FORMAT_FLAGS, by clang's flags, are problems as an error is, the last with their ranges.
 */
void UnitReader::read_errors(MacroAnswer &answer) {
    // clang_getNumDiagnostics builds the diagnostics again on each call when they hold notes, so it is called once.
    for (unsigned i = 0, count = clang_getNumDiagnostics(_unit); i < count; ++i) {
        CXDiagnostic diagnostic = clang_getDiagnostic(_unit, i);
        CXString file;
        unsigned line = 0;
        unsigned column = 0;
        CXSourceLocation at = clang_getDiagnosticLocation(diagnostic);
        clang_getPresumedLocation(at, &file, &line, nullptr);

        // For a token of a macro's argument, the place there, where the presumed one is the macro's name.
        unsigned call = 0;
        unsigned token = 0;
        clang_getExpansionLocation(at, nullptr, &call, nullptr, nullptr);
        clang_getFileLocation(at, nullptr, &token, &column, nullptr);

        std::string text = take(clang_getDiagnosticSpelling(diagnostic));
        bool own = take(file) == QUESTION_FILE && text.find("__cove_untold__") == std::string::npos;
        answer.falls_off = answer.falls_off || (own && text == FALLS_OFF);
        CXDiagnosticSeverity severity = clang_getDiagnosticSeverity(diagnostic);
        bool fatal = severity == CXDiagnostic_Fatal;  // clang reads no more, also in a header the question includes

        // clang has no flag for `p < 3`, and one flag for a qualifier lost at any level, below the first left to clang.
        std::string flag = take(clang_getDiagnosticOption(diagnostic, nullptr));
        bool format = std::ranges::find(FORMAT_FLAGS, flag) != FORMAT_FLAGS.end();
        bool wanted = format || text == ENUM_TOO_LARGE ||
                      text.starts_with("ordered comparison between pointer and integer") ||
                      (std::ranges::find(STRICTER, flag) != STRICTER.end() &&
                       !text.ends_with("discards qualifiers in nested pointer types"));

        if ((own || fatal) && ((severity >= CXDiagnostic_Error && text != FALLS_OFF) || wanted)) {
            CXDiagnosticSet notes = clang_getChildDiagnostics(diagnostic);  // clang's notes on the error
            CXDiagnostic note = answer.problem.empty() ? clang_getDiagnosticInSet(notes, 0) : nullptr;  // null for none
            answer.note = note != nullptr ? take(clang_getDiagnosticSpelling(note)) : answer.note;
            clang_disposeDiagnostic(note);
            answer.problem = answer.problem.empty() ? text : answer.problem;

            if (own) {
                _error_lines.insert(line);
                answer.errors.push_back({line + token - call, column, text, severity < CXDiagnostic_Error,
                                         format ? diagnostic_ranges(diagnostic) : std::vector<TextRange>{}});
            }
        }

        clang_disposeDiagnostic(diagnostic);
    }
}

/**
 * Read a Value question's probes, each in the body of `__cove_value__` or in a block of its own there, into `answer`.
 * A probe's type is that of the expression on its line, so libclang's recovery from an error there, as `typeof ("x")`
 * from `("x" name)`, is no answer; a declaration's type is written.
 */
void UnitReader::read_value(CXCursor function, MacroAnswer &answer) {
    std::vector<CXCursor> bodies = children_of(function, CXCursor_CompoundStmt);

    if (!bodies.empty()) {
        std::vector<CXCursor> blocks = children_of(bodies.front(), CXCursor_CompoundStmt);
        bodies.insert(bodies.end(), blocks.begin(), blocks.end());
    }

    for (CXCursor body : bodies) {
        for (CXCursor statement : children_of(body, CXCursor_DeclStmt)) {
            std::vector<CXCursor> declared = children_of(statement, CXCursor_VarDecl);

            for (CXCursor decl : declared) {
                unsigned line = 0;
                clang_getPresumedLocation(clang_getCursorLocation(decl), nullptr, &line, nullptr);

                if (clang_isInvalidDeclaration(decl) != 0 || _error_lines.contains(line)) {
                    continue;
                }

                CXType type = clang_getCursorType(decl);
                std::string name = take(clang_getCursorSpelling(decl));

                if (name == "__cove_result__") {
                    answer.value = convert(clang_getPointeeType(type));
                    answer.hold = hold_of(decl, 2);  // the last one's, the first asking about a comma
                } else if (name == "__cove_address__") {
                    answer.addressable = true;
                } else if (name == "__cove_null__") {
                    answer.null_pointer = true;
                } else if (name == "__cove_constant__") {
                    CXType array = clang_getCanonicalType(clang_getPointeeType(type));
                    answer.constant = array.kind == CXType_ConstantArray;
                } else if (name == "__cove_fixed__") {
                    answer.fixed = true;
                } else if (name == "__cove_integer__" && is_integer(convert(type))) {
                    answer.integer = probe_value(decl);
                } else if (name == "__cove_object__" && declared.size() == 1) {
                    answer.value = convert(type);  // `T x = {1}, y;` declares two, so its text is no initializer
                }
            }
        }
    }
}

/**
 * Read a Statement or Names question's call into `answer`, in a block of its own in `function`, in a Names question in
 * one per way to write it, then as a typedef, and the type a Names question's typedef at file scope names.
 */
void UnitReader::read_call(CXCursor function, MacroAnswer &answer) {
    std::vector<CXCursor> bodies = children_of(function, CXCursor_CompoundStmt);
    std::vector<CXCursor> blocks = bodies.empty() ? bodies : children_of(bodies.front(), CXCursor_CompoundStmt);
    bool names = _question.kind == CQuestion::Kind::Names;

    for (size_t i = 0; i < blocks.size() && (i == 0 || i + 1 < blocks.size()); i++) {
        read_declares(blocks[i], names, answer);
    }

    if (!names || blocks.empty()) {
        return;
    }

    BlockNames last;
    read_block(blocks.back(), {blocks.back()}, last);
    bool named = std::ranges::any_of(last.declared, [](const auto &name) {
        return reference_key(name.first) == "__cove_type__" && clang_isInvalidDeclaration(name.first) == 0;
    });

    for (CXCursor top : of_kind(_tops, CXCursor_TypedefDecl)) {
        if (take(clang_getCursorSpelling(top)) == "__cove_type__" && clang_isInvalidDeclaration(top) == 0) {
            answer.type = convert(clang_getTypedefDeclUnderlyingType(top));
        }
    }

    bool rejected = answer.type != nullptr && _error_lines.contains(1);  // the typedef's line in macro_call
    answer.type = rejected                           ? _types.untold("libclang rejects a part of the macro type")
                  : named && answer.type == nullptr ? _types.untold("C alone cannot tell it")
                                                    : answer.type;
}

/**
 * Read what the question's C declares at file scope into `answer`: a Conditionals question's markers, and whether a
 * FileScope question's call declares anything, unless libclang made it up to recover from an error on its line, as from
 * `f(1);`, which it reads as a declaration without a type.
 */
void UnitReader::read_file_scope(MacroAnswer &answer) const {
    for (CXCursor top : _tops) {
        CXCursorKind kind = clang_getCursorKind(top);
        unsigned line = 0;
        clang_getPresumedLocation(clang_getCursorLocation(top), nullptr, &line, nullptr);
        std::string name = take(clang_getCursorSpelling(top));

        if (name.starts_with(KEPT_MARKER)) {
            size_t marker = std::stoul(name.substr(KEPT_MARKER.size()));
            answer.kept.resize(std::max(answer.kept.size(), marker + 1), '0');
            answer.kept[marker] = '1';
        } else if (kind == CXCursor_VarDecl || kind == CXCursor_FunctionDecl) {
            answer.declares_at_file_scope = answer.declares_at_file_scope ||
                                            (presumed_file(top) == QUESTION_FILE &&
                                             clang_isInvalidDeclaration(top) == 0 && !_error_lines.contains(line));
        }
    }
}

/** Read `question`'s parse, of key `asked` in HeaderReader::_answers, into an answer, as its kind says. */
MacroAnswer UnitReader::read_answer(const CQuestion &question, const std::string &asked) {
    _question = question;
    _asked = asked;
    _untold_lengths = question.untold_lengths;
    MacroAnswer answer;
    read_errors(answer);

    switch (question.kind) {
    case CQuestion::Kind::Check:
    case CQuestion::Kind::Returns:
        break;  // read_errors read it
    case CQuestion::Kind::Roles:
        answer.roles = read_roles(_unit, QUESTION_FILE, question.call);
        break;
    case CQuestion::Kind::Expansions:
        read_expansions(answer);
        break;
    case CQuestion::Kind::FileScope:
    case CQuestion::Kind::Conditionals:
        read_file_scope(answer);
        break;
    case CQuestion::Kind::Value:
    case CQuestion::Kind::Statement:
    case CQuestion::Kind::Names:
        for (CXCursor function : of_kind(_tops, CXCursor_FunctionDecl)) {
            if (take(clang_getCursorSpelling(function)) == probe_function(question.kind)) {
                question.kind == CQuestion::Kind::Value ? read_value(function, answer) : read_call(function, answer);
                read_use(function, question.kind, answer);
            }
        }

        read_references(_tops, answer);
    }

    return answer;
}

/**
 * Whether the answer to `question`, of digest `digest`, may depend on the headers of the module that asks: it has a
 * Cove tag, includes a header, or names what a C file of the program declares or defines as a macro, the command line's
 * and predefined ones too, or a built-in that rests on a header's type (typed_by_header). A module's conditionals always
 * may, as a poisoned name or `__COUNTER__` decides them too, and the C compiler never sees them. Every answer may under
 * a flag that brings a file into each C file, as only a module's C file lists the files it read. Any other question is
 * asked once, of a C file without headers.
 */
bool HeaderReader::needs_headers(const CQuestion &question, const std::string &digest) {
    auto from_header = [&](std::string_view name) {
        return name == "include" || _program.c_identifiers.contains(name) || typed_by_header(name);
    };

    // One text is asked about many times, as each call of a macro asks for its roles.
    auto [needs, is_new] = _needs_headers.try_emplace(digest);

    if (is_new) {
        _brings_file = _brings_file ? _brings_file : brings_file({_args.begin(), _args.end()});
        needs->second = question.kind == CQuestion::Kind::Conditionals || *_brings_file ||
                        std::ranges::any_of(c_identifiers(question.text), from_header);
    }

    return needs->second || !question.tags.empty();  // which question_digest leaves out
}

const MacroAnswer &HeaderReader::ask(const Module &module, const CQuestion &question) {
    std::string key;
    std::string digest = question_digest(question);
    bool headers = needs_headers(question, digest);
    std::vector<CHeaderLine> lines = headers ? context(module, key) : std::vector<CHeaderLine>{};
    const ContextRecord &record = headers ? _records.at(module.c_context) : _headerless;

    // The answer holds while the C file reads the same files (ContextRecord::digest); the key tells C files apart also
    // when the cache is off and every digest is empty.
    digest = text_digest(key + "\n" + record.digest + "\n" + digest);
    std::string asked = digest;  // two blocks' tags may have one C text
    std::ranges::for_each(question.tags,
                          [&](auto *tag) { asked += " " + std::to_string(reinterpret_cast<uintptr_t>(tag)); });
    auto [answer, is_new] = _answers.try_emplace(asked);

    if (!is_new) {
        return answer->second;
    }

    std::map<std::string, std::string> &file = answers_of(record.digest);

    if (auto cached = file.find(digest); cached != file.end()) {
        answer->second = decoded(cached->second, question.tags, record.tags);

        return answer->second;
    }

    // The prelude ends the precompiled preamble, when there is one, which every question of the context reuses.
    std::string source = context_source(lines) + c_prelude() + "\n" + question.macros;

    // After the headers, so that no flag of the build and no pragma of a header decides; the strict one hides another.
    if (question.warnings == CWarnings::Stricter) {
        source += "#pragma clang diagnostic ignored \"-Wincompatible-function-pointer-types-strict\"\n";
        std::ranges::for_each(STRICTER, [&](std::string_view flag) {
            source += "#pragma clang diagnostic warning \"" + std::string(flag) + "\"\n";
        });
    }

    source += question.warnings == CWarnings::Some ? "#pragma clang diagnostic warning \"-Wformat\"\n" : "";

    source += "#line 1 \"" + std::string(QUESTION_FILE) + "\"\n" + question.text;

    // A preamble names the files it read by their absolute paths without `.` parts or repeated `/` (clang 20's
    // ASTWriter), so it is kept only where the C file's parse names each file so; else a question would name others.
    bool preamble = std::ranges::all_of(record.files, [](const auto &read) {
        std::filesystem::path path(read.first);

        return path.is_absolute() && path.lexically_normal().native() == read.first;
    });

    // libclang keeps a preamble only of a main file it finds on disk; one that cannot be made only costs the preamble.
    std::error_code error;
    bool made = false;

    if (preamble && !std::filesystem::exists(_path, error)) {
        std::filesystem::create_directories(directory_of(_path), error);
        made = std::ofstream(_path).is_open();
    }

    CXTranslationUnit unit = question_unit(_questions.at(headers ? 1 : 0), key, source, question.warnings, preamble);
    answer->second.problem = UNPARSED_FLAGS;

    if (unit != nullptr) {
        answer->second = UnitReader(*this, unit).read_answer(question, asked);
    }

    bool lasts = unit != nullptr && question.lasting;
    std::string encoded_lines = lasts ? encoded(answer->second, question.tags, record.tags) : "";

    if (!encoded_lines.empty()) {
        file[digest] = std::move(encoded_lines);
        _grown_answers.insert(record.digest);
    }

    // An answer that does not last reads files no C file's parse lists, which --watch watches all the same
    // (write_watch_list): those its `#include` directives name, as clang_getInclusions leaves out every file included
    // after a precompiled preamble.
    if (!question.lasting && unit != nullptr) {
        for (CXCursor directive : of_kind(top_level(unit), CXCursor_InclusionDirective)) {
            CXFile included = clang_getIncludedFile(directive);  // null for a file not found

            if (included != nullptr) {
                _program.preprocessed_files.insert(take(clang_getFileName(included)));
            }
        }
    }

    if (made) {
        std::filesystem::remove(_path, error);
    }

    return answer->second;
}

/**
 * Note the files that `text`, a module's own directives, tests for among the lookups, under the key `_path`, which no
 * C file's record reads.
 *
 * @returns whether the directives' answer depends on no such file, as far as the text tells (tested_names).
 */
bool HeaderReader::note_own_tests(const std::string &text) {
    std::set<Look> tests;
    bool told = tested_names(text, directory_of(_path), tests);
    bool none = tests.empty();
    _looks[_path].merge(tests);

    if (!told) {
        _unknown_lookups.insert(_path);
    }

    return told && none;
}

std::string expansion_leaf(size_t i) {
    return std::string(LEAF_START) + std::to_string(i) + LEAF_END;
}

std::string spelled_leaves(std::string_view text, const std::vector<std::string> &names, size_t kept,
                           std::string_view alias) {
    std::string out;
    size_t done = 0;

    for (size_t at = text.find(LEAF_START); at != text.npos; at = text.find(LEAF_START, done)) {
        size_t i = std::stoul(std::string(text.substr(at + LEAF_START.size())));  // up to LEAF_END
        out += text.substr(done, at - done);
        out += i == kept ? std::string(alias) + std::to_string(i) + "__" : names[i];
        done = text.find(LEAF_END, at + LEAF_START.size()) + 1;
    }

    return out + std::string(text.substr(done));
}

std::string undeclared_name(const std::string &text) {
    constexpr std::string_view UNDECLARED = "use of undeclared identifier '";
    size_t start = UNDECLARED.size();

    return text.starts_with(UNDECLARED) ? text.substr(start, text.find('\'', start) - start) : "";
}

CQuestion probe_question(CQuestion::Kind kind, const std::string &body, const std::string &parameters,
                         const std::string &head) {
    std::string function = "void " + std::string(probe_function(kind)) + "(" + parameters + ") {\n" + body + "}\n";

    return {kind, head + function};
}

const std::vector<MacroRole> &CReader::macro_roles(const Module &module, const RoleProbe &probe) {
    std::string text = marker_structs(probe.pieces.size()) + role_probes(probe);

    return ask(module, {.kind = CQuestion::Kind::Roles, .text = text, .call = probe}).roles;
}

std::vector<uint8_t> CReader::macro_uses(const Module &module, uint32_t line, const std::string &call,
                                         const std::vector<std::string> &names) {
    std::string at = "#line " + std::to_string(line) + "\n";
    std::vector<std::string> expansions;
    // The question's names start with the first of `__cove_`, `__cove__`, … that the call's expansion with every name
    // spelled does not hold, as in a string of the call or of a macro, so that each one an expansion holds is the
    // question's; a call whose expansion holds `__cove_`, as Cove's own names, is asked once more.
    std::string fresh = "__cove";

    while (expansions.empty() || expansions[0].find(fresh) != std::string::npos) {
        fresh += '_';
        std::string question(EXPANSION_MACROS);

        for (size_t i = 0; i < names.size(); i++) {
            question += "#define " + fresh + "name_" + std::to_string(i) + "__(...) " + fresh + "called__ " + names[i];
            question += "(__VA_ARGS__)\n";
        }

        // The call as printed, then once per name with only its alias kept (`i - 1` is SIZE_MAX for the first).
        for (size_t i = 0; i <= names.size(); i++) {
            question += at + "_Static_assert(0, \"" + std::string(EXPANSION_TAG) + std::to_string(i);
            question += " \" __cove_x((" + spelled_leaves(call, names, i - 1, fresh + "name_") + ")));\n";
        }

        expansions = ask(module, {CQuestion::Kind::Expansions, question}).expansions;
        expansions.resize(names.size() + 1);
    }

    std::vector<uint8_t> uses;

    for (size_t i = 0; i < names.size(); i++) {
        std::string alias = fresh + "name_" + std::to_string(i) + "__";
        uses.push_back(copy_uses(expansions[0], expansions[i + 1], alias, fresh + "called__", names[i]));
    }

    return uses;
}

const MacroAnswer &CReader::name_question(const Module &module, const std::string &name, const std::string &header) {
    std::string unnamed = "!defined(" + name + ")";
    std::string include = header.empty() ? "" : "#include \"" + header + "\"\n";
    std::string question = include + "#if " + unnamed + " && __is_identifier(" + name + ")\n" +
                           "void __cove_name__(void) { __typeof__(" + name + ") *__cove_use__; }\n" + "#elif " +
                           unnamed + " && __has_builtin(" + name + ")\n#error " + BUILTIN_NOT_CALLED + "\n#endif\n";

    return ask(module, {.text = question, .lasting = header.empty()});
}

const MacroAnswer &CReader::returns(const Module &module, const std::string &name, const SemType *function) {
    std::string arguments;

    for (const SemType *param : function->params) {
        arguments += arguments.empty() ? "" : ", ";
        arguments += "(*(__typeof__(" + c_declaration(param, "") + ") *)0)";
    }

    return ask(module, {.kind = CQuestion::Kind::Returns,
                        .text = "int __cove_returns__(void) {\n    " + name + "(" + arguments + ");\n}\n",
                        .warnings = CWarnings::Some});
}

} // namespace cove
