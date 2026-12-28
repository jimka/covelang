// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include "sema/c_reader.h"

#include <algorithm>
#include <iterator>
#include <ranges>

namespace cove {

namespace {

/** Prefix of the probe variable read_macros declares for each macro to ask whether C takes its address. */
constexpr std::string_view ADDRESS_PROBE_PREFIX = "__cove_addr_";

/** Prefix of the probe typedef read_macros declares for each name of CLANG_TYPEDEFS:
 *  `__cove_clang_type___builtin_va_list`. */
constexpr std::string_view CLANG_TYPE_PROBE_PREFIX = "__cove_clang_type_";

/** Prefix of the variable read_macros declares for a macro the C file no longer defines: `__cove_gone_SIZE`. */
constexpr std::string_view GONE_PROBE_PREFIX = "__cove_gone_";

/** `clang_visitChildren`'s callback: store the first parenthesized expression in the `CXCursor` in `paren`. */
CXChildVisitResult visit_paren(CXCursor cursor, CXCursor /*parent*/, CXClientData paren) {
    if (clang_getCursorKind(cursor) != CXCursor_ParenExpr) {
        return CXChildVisit_Recurse;
    }

    *static_cast<CXCursor *>(paren) = cursor;

    return CXChildVisit_Break;
}

/**
 * The macros among the top level `tops` that a file defines, a `-D` flag's included (command_line_source). A built-in
 * or predefined macro has no file, so read_declaration never uses its type.
 */
std::vector<CXCursor> file_macros(std::vector<CXCursor> tops) {
    std::erase_if(tops, [](CXCursor cursor) {
        return clang_getCursorKind(cursor) != CXCursor_MacroDefinition || file_of(cursor) == nullptr;
    });

    return tops;
}

/**
 * True if the expression at `cursor` is `va_arg` or one of clang's atomic operations, for which libclang has no cursor
 * kind of its own: the token it starts at names it, through macros and `##` too. An implicit conversion, which starts
 * at `operand`, its operand, is none.
 */
bool is_unexposed_operation(CXCursor cursor, CXCursor operand) {
    CXSourceLocation at = clang_getCursorLocation(cursor);

    if (clang_getCursorKind(cursor) != CXCursor_UnexposedExpr ||
        clang_equalLocations(at, clang_getCursorLocation(operand)) != 0) {
        return false;
    }

    CXTranslationUnit unit = clang_Cursor_getTranslationUnit(cursor);
    CXToken *token = clang_getToken(unit, at);
    std::string name = token != nullptr ? take(clang_getTokenSpelling(unit, *token)) : "";
    clang_disposeTokens(unit, token, token != nullptr ? 1 : 0);

    return name == "__builtin_va_arg" || name.starts_with("__c11_atomic_") || name.starts_with("__atomic_") ||
           name.starts_with("__scoped_atomic_");
}

/** Every macro of the C file with its definitions (spec 2.4), and whether it may expand to a pragma. */
std::vector<ProbedMacro> probed_macros(const std::vector<MacroDefinition> &definitions) {
    std::map<std::string, ProbedMacro> seen;
    std::vector<ProbedMacro> batch;
    std::set<std::string> pragmas{"_Pragma", "__pragma"};  // and each macro that uses one or pastes a name
    auto pragma = [&](const std::string &name) { return pragmas.contains(name); };
    auto holds = [&](const MacroDefinition &macro) {
        return !macro.shape.pastes.empty() || std::ranges::any_of(macro.shape.uses, pragma);
    };

    for (size_t met = 0; std::exchange(met, pragmas.size()) != pragmas.size();) {
        auto more = definitions | std::views::filter(holds) | std::views::transform(&MacroDefinition::name);
        pragmas.insert(more.begin(), more.end());
    }

    for (size_t next = 0; next < definitions.size(); ++next) {
        const MacroDefinition &definition = definitions[next];
        ProbedMacro &macro = seen.try_emplace(definition.name, definition.name, pragma(definition.name)).first->second;
        macro.several = macro.several || (!macro.all.empty() && definitions[macro.all.back()].shape.definition !=
                                                                    definition.shape.definition);
        macro.split = macro.split && definition.shape.split;
        macro.typable = macro.typable || definition.shape.typable;
        macro.all.push_back(next);
    }

    std::ranges::move(seen | std::views::values, std::back_inserter(batch));

    return batch;
}

/**
 * The C file `source` with a batch of probes after it, those of a macro under its `#ifdef`, for an object-like one:
 * - `struct __cove_type_EOF { EOF *__cove_type_EOF, __cove_type_EOF_; };`, where it may be a type (typable): members,
 *   so that no name but a tag's reaches a later probe, and first, so that a tag's definition is this one;
 * - `static __auto_type __cove_macro_EOF = (EOF);`, its value;
 * - `static __typeof__(&(EOF)) __cove_addr_EOF;`, which C's `&` makes valid exactly for a function designator or an
 *   lvalue that is no bit-field (C23 6.5.4.2).
 * One whose text does not balance its brackets gets none, one with a `;` outside braces (split) only the first, as C
 * would read declarations after the `;`. Under `#else`, a gone probe, `static int __cove_gone_EOF;`. Around one that can
 * hold a pragma, the packing is saved, with a slot for each expansion to pop. Any with several definitions is expanded
 * in the last one's form, by its value probe or in a function after the batch, any arguments empty (read_probes).
 * Last, `typedef __builtin_va_list __cove_clang_type___builtin_va_list;`, and so for each of CLANG_TYPEDEFS.
 */
ProbeText probe_text(const std::string &source, const std::vector<MacroDefinition> &definitions,
                     const std::vector<ProbedMacro> &batch) {
    ProbeText probe;
    unsigned lines = 1;  // the physical line after the text counted so far
    size_t counted = 0;  // the size of that text
    auto append = [&](const std::string &text) { probe.text += text; };
    auto next_line = [&] {  // the physical line the text appended next starts on
        lines += static_cast<unsigned>(std::count(probe.text.begin() + static_cast<ptrdiff_t>(counted), probe.text.end(), '\n'));
        counted = probe.text.size();

        return lines;
    };

    append(source);
    std::vector<const ProbedMacro *> calls;  // those with several definitions and no value probe, after the batch

    for (const ProbedMacro &macro : batch) {
        const MacroShape &shape = definitions[macro.all.back()].shape;
        bool asked = !shape.function_like && shape.balanced;
        append(asked && macro.pragma ? "#pragma push_macro(\"push\")\n#undef push\n#pragma pack(push, __cove)\n"
                                       "#pragma pack(push)\n#pragma pack(push)\n#pragma pop_macro(\"push\")\n" : "");
        append("#ifdef " + macro.name + "\n");

        if (asked && macro.typable) {
            std::string name = std::string(TYPE_PROBE_PREFIX) + macro.name;
            append("struct " + name + " { " + macro.name + " *" + name + ", " + name + "_; };\n");
        }

        if (asked && !macro.split) {
            if (macro.several) {
                probe.expansions.emplace(next_line(), macro.name);
            }

            append("static __auto_type " + std::string(PROBE_PREFIX) + macro.name + " = (" + macro.name + ");\n");
            append("static __typeof__(&(" + macro.name + ")) " + std::string(ADDRESS_PROBE_PREFIX) + macro.name +
                   ";\n");
        }

        append("#else\nstatic int " + std::string(GONE_PROBE_PREFIX) + macro.name + ";\n#endif\n");
        append(asked && macro.pragma ? "#pragma push_macro(\"pop\")\n#undef pop\n#pragma pack(pop, __cove)\n"
                                       "#pragma pop_macro(\"pop\")\n" : "");

        if (macro.several && shape.balanced && (!asked || macro.split)) {
            calls.push_back(&macro);
        }
    }

    for (const ProbedMacro *macro : calls) {
        const MacroShape &shape = definitions[macro->all.back()].shape;
        std::string commas(shape.parameters > 0 ? shape.parameters - 1 : 0, ',');
        probe.expansions.emplace(next_line() + 1, macro->name);  // after its `#ifdef`
        append("#ifdef " + macro->name + "\nvoid __cove_call_" + macro->name + "(void) { " + macro->name +
               (shape.function_like ? "(" + commas + ")" : "") + "; }\n#endif\n");
    }

    // Which typedefs clang declares itself the target has: a probe is valid exactly for those (CLANG_TYPEDEFS).
    for (std::string_view name : CLANG_TYPEDEFS) {
        append("typedef " + std::string(name) + " " + std::string(CLANG_TYPE_PROBE_PREFIX) + std::string(name) + ";\n");
    }

    return probe;
}

} // namespace

MacroShape macro_shape(CXCursor cursor, FileTexts &texts) {
    CXTranslationUnit unit = clang_Cursor_getTranslationUnit(cursor);
    CXToken *tokens = nullptr;
    unsigned count = 0;
    clang_tokenize(unit, clang_getCursorExtent(cursor), &tokens, &count);
    std::vector<std::string> text;
    std::vector<CXTokenKind> kinds;
    std::vector<unsigned> offsets;
    CXFile file = nullptr;

    for (unsigned i = 0; i < count; i++) {
        text.push_back(take(clang_getTokenSpelling(unit, tokens[i])));
        kinds.push_back(clang_getTokenKind(tokens[i]));
        offsets.push_back(0);
        clang_getSpellingLocation(clang_getTokenLocation(unit, tokens[i]), &file, nullptr, nullptr, &offsets.back());
    }

    clang_disposeTokens(unit, tokens, count);
    MacroShape shape;
    std::string_view contents = text_of(texts, unit, file);
    size_t end = count > 0 ? offsets.back() + text.back().size() : 0;
    std::string written(contents.empty() ? "" : contents.substr(offsets[0], end - offsets[0]));

    // On one line, as C reads it: a backslash-newline joins its lines (C23 5.1.1.2), and any other newline is in a
    // comment; a carriage return before a newline is whitespace.
    std::erase(written, '\r');

    for (size_t i = 0; i < written.size(); i++) {
        bool joined = written[i] == '\\' && i + 1 < written.size() && written[i + 1] == '\n';
        shape.definition += joined ? "" : written[i] == '\n' ? " " : std::string(1, written[i]);
        i += joined ? 1 : 0;
    }

    shape.function_like = count == 0 ? clang_Cursor_isMacroFunctionLike(cursor) != 0
                                     : count > 1 && text[1] == "(" && offsets[1] == offsets[0] + text[0].size();
    shape.tokens = shape.function_like ? "(" : "";

    for (size_t i = 0; i < text.size(); i++) {
        shape.tokens += kinds[i] == CXToken_Comment ? "" : " " + text[i];  // C reads a comment as a space
    }

    auto close_at = shape.function_like ? std::ranges::find(text, ")") : text.begin();
    auto close = static_cast<size_t>(close_at - text.begin());  // the token before the replacement list
    std::vector<std::string> parameters(text.begin() + std::min<ptrdiff_t>(2, close_at - text.begin()), close_at);
    // A keyword too, which a macro may define; not a prefixed literal, as `L"a b"`.
    auto identifier = [&](size_t i) { return kinds[i] == CXToken_Identifier || kinds[i] == CXToken_Keyword; };
    bool listed = shape.function_like && close > 2 && close < text.size();  // after the name and `(`
    shape.parameters = listed ? static_cast<size_t>(std::count(text.begin(), close_at, ",")) + 1 : 0;
    shape.variadic = listed && text[close - 1] == "...";  // `...` or GNU's `args...`

    // A `##` operand that is a parameter is the argument as written, `#<index>` (C23 6.10.5.3).
    auto operand = [&](size_t i) {
        auto named = std::ranges::find(parameters, text[i]);
        bool rest = text[i] == "__VA_ARGS__" && shape.variadic;
        size_t index = rest ? shape.parameters - 1 : static_cast<size_t>(std::count(parameters.begin(), named, ","));

        return named != parameters.end() || rest ? "#" + std::to_string(index) : text[i];
    };
    shape.typable = close + 1 < text.size() && kinds[close + 1] != CXToken_Literal && text[close + 1] != "(";
    std::string open;  // the brackets of the replacement list still open, innermost last

    for (size_t i = close + 1; i < text.size(); i++) {
        size_t closes = text[i].size() == 1 ? std::string_view(")]}").find(text[i][0]) : std::string_view::npos;

        if (identifier(i) && std::ranges::find(parameters, text[i]) == parameters.end()) {
            shape.uses.push_back(text[i]);
        }

        if (text[i] == "##" && i > close + 1 && i + 1 < text.size()) {
            bool chained = i >= close + 3 && text[i - 2] == "##";  // `a ## b ## c`: b's `##` pastes onto a's result
            shape.pastes.emplace_back(chained ? "##" : operand(i - 1), operand(i + 1));
        }

        if (text[i] == "(" || text[i] == "[" || text[i] == "{") {
            open += text[i];
        } else if (text[i] == ";") {
            shape.split = shape.split || (open.find('{') == open.npos && std::ranges::find(text, "<%") == text.end());
        } else if (closes != std::string_view::npos && shape.balanced) {
            shape.balanced = !open.empty() && open.back() == "([{"[closes];
            open = shape.balanced ? open.substr(0, open.size() - 1) : open;
        }
    }

    shape.balanced = shape.balanced && open.empty();

    if (!shape.function_like) {
        return shape;
    }

    int depth = 0;
    size_t closes = text.size();  // where the group that opens the replacement list closes

    for (size_t i = close + 1; i < text.size() && closes == text.size(); i++) {
        depth += static_cast<int>(text[i] == "(") - static_cast<int>(text[i] == ")");
        closes = depth == 0 ? i : closes;
    }

    // No C declaration and no type name starts with `(`, so such a macro's call is an expression (spec 2.4).
    shape.parenthesized = close + 1 >= text.size() || (text[close + 1] == "(" && closes + 1 == text.size());

    return shape;
}

CXChildVisitResult visit_probe(CXCursor cursor, CXCursor /*parent*/, CXClientData probes) {
    CXCursorKind kind = clang_getCursorKind(cursor);
    std::string name = take(clang_getCursorSpelling(cursor));

    bool variable = name.starts_with(PROBE_PREFIX) || name.starts_with(ADDRESS_PROBE_PREFIX) ||
                    name.starts_with(GONE_PROBE_PREFIX);

    if ((kind == CXCursor_VarDecl && variable) ||
        (kind == CXCursor_StructDecl && name.starts_with(TYPE_PROBE_PREFIX)) ||
        (kind == CXCursor_TypedefDecl && name.starts_with(CLANG_TYPE_PROBE_PREFIX))) {
        static_cast<std::vector<CXCursor> *>(probes)->push_back(cursor);
    }

    return CXChildVisit_Continue;
}

std::optional<WideInt> probe_value(CXCursor probe) {
    constexpr long long EVALUATED_BYTES = 8;  // the `long long` clang_EvalResult_getAsLongLong returns

    if (clang_Type_getSizeOf(clang_getCursorType(probe)) > EVALUATED_BYTES) {
        return std::nullopt;
    }

    CXEvalResult result = clang_Cursor_Evaluate(probe);
    std::optional<WideInt> value;

    if (result != nullptr && clang_EvalResult_getKind(result) == CXEval_Int) {
        value = clang_EvalResult_isUnsignedInt(result) != 0 ? WideInt{clang_EvalResult_getAsUnsigned(result)}
                                                             : WideInt{clang_EvalResult_getAsLongLong(result)};
    }

    if (result != nullptr) {
        clang_EvalResult_dispose(result);
    }

    return value;
}

char operator_hold(CXCursor cursor) {
    CXCursorKind kind = clang_getCursorKind(cursor);
    CXUnaryOperatorKind unary = clang_getCursorUnaryOperatorKind(cursor);

    if (kind == CXCursor_BinaryOperator) {
        std::string op = take(clang_getBinaryOperatorKindSpelling(clang_getCursorBinaryOperatorKind(cursor)));

        return op == ","   ? COMMA_HOLD
               : op == "=" ? ASSIGNMENT_HOLD
                           : static_cast<char>(BINARY_HOLD + operator_precedence(op));
    }

    bool postfix = unary == CXUnaryOperator_PostInc || unary == CXUnaryOperator_PostDec;
    bool prefix = kind == CXCursor_CStyleCastExpr || kind == CXCursor_UnaryExpr || kind == CXCursor_UnaryOperator;

    // libclang has no kind for GNU's `x ?: y`, but only it has one operand twice, the condition and the value.
    std::vector<CXCursor> parts = kind == CXCursor_UnexposedExpr ? children_of(cursor) : std::vector<CXCursor>{};
    bool conditional = kind == CXCursor_ConditionalOperator ||
                       (parts.size() > 1 && clang_equalCursors(parts[0], parts[1]) != 0);

    return kind == CXCursor_CompoundAssignOperator ? ASSIGNMENT_HOLD
           : conditional                           ? BINARY_HOLD
           : prefix && !postfix                    ? PREFIX_HOLD
                                                   : POSTFIX_HOLD;
}

char hold_of(CXCursor probe, int parens) {
    for (int i = 0; i < parens; i++) {
        clang_visitChildren(probe, visit_paren, &probe);
    }

    std::vector<CXCursor> inner = children_of(probe);

    // Through C's implicit conversions.
    while (inner.size() == 1 && clang_getCursorKind(inner[0]) == CXCursor_UnexposedExpr &&
           operator_hold(inner[0]) == POSTFIX_HOLD) {
        inner = children_of(inner[0]);
    }

    return inner.size() == 1 ? operator_hold(inner[0]) : POSTFIX_HOLD;
}

bool probe_only(CXCursor cursor) {
    std::string name = take(clang_getCursorSpelling(cursor));

    return clang_getCursorKind(cursor) == CXCursor_VarDecl &&
           (name == "__cove_address__" || name == "__cove_null__" || name == "__cove_fixed__");
}

namespace {

/** Add to `labels` the name of each label under `cursor`. */
void add_labels(CXCursor cursor, std::set<std::string> &labels) {
    if (clang_getCursorKind(cursor) == CXCursor_LabelStmt) {
        labels.insert(take(clang_getCursorSpelling(cursor)));
    }

    std::ranges::for_each(children_of(cursor), [&labels](CXCursor child) { add_labels(child, labels); });
}

/** has_effects of a part of an expression whose own labels are `labels`, `addressed` where its address is taken. */
bool part_has_effects(CXCursor cursor, const std::set<std::string> &labels, bool addressed) {
    CXCursorKind kind = clang_getCursorKind(cursor);
    CXUnaryOperatorKind unary = kind == CXCursor_UnaryOperator ? clang_getCursorUnaryOperatorKind(cursor)
                                                               : CXUnaryOperator_Invalid;
    bool stores = kind == CXCursor_CompoundAssignOperator || unary == CXUnaryOperator_PreInc ||
                  unary == CXUnaryOperator_PostInc || unary == CXUnaryOperator_PreDec ||
                  unary == CXUnaryOperator_PostDec ||
                  (kind == CXCursor_BinaryOperator && clang_getCursorBinaryOperatorKind(cursor) == CXBinaryOperator_Assign);
    bool lvalue = kind == CXCursor_DeclRefExpr || kind == CXCursor_MemberRefExpr || kind == CXCursor_ArraySubscriptExpr ||
                  unary == CXUnaryOperator_Deref;

    if (probe_only(cursor) || kind == CXCursor_StructDecl) {  // a struct's member lengths are constant
        return false;
    }

    if (kind == CXCursor_CallExpr || stores ||
        (lvalue && !addressed && clang_isVolatileQualifiedType(clang_getCursorType(cursor)) != 0)) {
        return true;
    }

    std::vector<CXCursor> children = children_of(cursor);

    bool leaves = kind == CXCursor_ReturnStmt || kind == CXCursor_IndirectGotoStmt ||
                  (kind == CXCursor_GotoStmt &&
                   (children.empty() || !labels.contains(take(clang_getCursorSpelling(children.front())))));

    if (leaves || (!children.empty() && is_unexposed_operation(cursor, children.front()))) {
        return true;
    }

    size_t first = kind == CXCursor_GenericSelectionExpr ? 1 : 0;  // the controlling expression
    bool dot = kind == CXCursor_MemberRefExpr && !children.empty() &&
               clang_getCursorType(children.front()).kind != CXType_Pointer;  // `.`, not `->`, which reads the pointer
    bool passes = unary == CXUnaryOperator_AddrOf || (kind == CXCursor_ParenExpr && addressed) || (dot && addressed);
    CXEvalResult constant = kind == CXCursor_UnaryExpr ? clang_Cursor_Evaluate(cursor) : nullptr;  // sizeof, alignof

    if (constant != nullptr) {
        clang_EvalResult_dispose(constant);

        return false;
    }

    return std::any_of(children.begin() + static_cast<std::ptrdiff_t>(std::min(first, children.size())), children.end(),
                       [&labels, passes](CXCursor child) { return part_has_effects(child, labels, passes); });
}

} // namespace

bool has_effects(CXCursor cursor) {
    std::set<std::string> labels;
    add_labels(cursor, labels);

    return part_has_effects(cursor, labels, false);
}

std::vector<CXFile> macro_files(const MacroDefinition &definition, const MacrosByName &definitions) {
    std::vector<CXFile> files{file_of(definition.cursor)};
    std::vector<std::string> pending = definition.shape.uses;
    std::set<std::string> seen;

    while (!pending.empty()) {
        std::string name = std::move(pending.back());
        pending.pop_back();
        auto found = seen.insert(name).second ? definitions.find(name) : definitions.end();

        if (found == definitions.end()) {
            continue;
        }

        for (const MacroDefinition *reached : found->second) {
            files.push_back(file_of(reached->cursor));
            std::ranges::copy(reached->shape.uses, std::back_inserter(pending));
        }
    }

    return files;
}

bool on_conditional_line(CXCursor expansion, FileTexts &texts) {
    CXFile file = nullptr;
    unsigned offset = 0;
    clang_getExpansionLocation(clang_getCursorLocation(expansion), &file, nullptr, nullptr, &offset);
    std::string_view before = text_of(texts, clang_Cursor_getTranslationUnit(expansion), file).substr(0, offset);
    size_t start = before.rfind('\n');

    while (start != std::string_view::npos && start > 0 && before[start - 1] == '\\') {
        start = start > 1 ? before.rfind('\n', start - 2) : std::string_view::npos;
    }

    std::string_view line = before.substr(start == std::string_view::npos ? 0 : start + 1);
    line.remove_prefix(std::min(line.find_first_not_of(" \t"), line.size()));
    bool directive = line.starts_with('#');
    line.remove_prefix(std::min(line.find_first_not_of(" \t#"), line.size()));

    return directive && (line.starts_with("if") || line.starts_with("elif"));
}

/**
 * Read the probe parse `unit` of `text` (probe_text) into `out`: the types and constants of the value probes, the
 * address probes, the types that the type probes name, the gone probes, for each expansion probe the definition its
 * expansion references, by its index in `definitions`, the parse's own definitions in the same order, and the type of
 * each valid CLANG_TYPEDEFS probe, into `clang_typedefs`.
 */
void UnitReader::read_probes(CXTranslationUnit unit, const ProbeText &text,
                             const std::vector<MacroDefinition> &definitions, FileProbes &out) {
    std::vector<CXCursor> probes;
    clang_visitChildren(clang_getTranslationUnitCursor(unit), visit_probe, &probes);
    CXFile own = clang_getFile(unit, _path.c_str());
    auto references_of = [own](CXCursor probe) {  // the declarations outside the C file itself, by key
        std::set<std::string> keys;

        visit_references(probe, [&](CXCursor reference) {
            CXCursor declaration = clang_getCursorReferenced(reference);
            CXFile file = nullptr;
            clang_getFileLocation(clang_getCursorLocation(declaration), &file, nullptr, nullptr, nullptr);
            std::string key = reference_key(declaration);
            bool undefined = is_tag_key(key) && clang_Cursor_isNull(clang_getCursorDefinition(declaration)) != 0;

            // A tag that only the expansion names, which C declares there, is Cove's or none.
            if (!key.empty() && (file != own || undefined)) {
                keys.insert(std::move(key));
            }
        });

        return std::vector<std::string>(keys.begin(), keys.end());
    };

    for (CXCursor probe : probes) {
        std::string name = take(clang_getCursorSpelling(probe));
        bool valid = clang_isInvalidDeclaration(probe) == 0;

        if (name.starts_with(GONE_PROBE_PREFIX)) {
            out.gone.insert(name.substr(GONE_PROBE_PREFIX.size()));
        } else if (name.starts_with(CLANG_TYPE_PROBE_PREFIX) && valid) {
            std::string typedef_name = name.substr(CLANG_TYPE_PROBE_PREFIX.size());
            out.clang_typedefs[typedef_name] = convert(clang_getTypedefDeclUnderlyingType(probe));
        } else if (name.starts_with(TYPE_PROBE_PREFIX)) {
            auto start = [](CXCursor cursor) { return clang_getRangeStart(clang_getCursorExtent(cursor)); };
            std::vector<CXCursor> members = children_of(probe);
            std::erase_if(members, [](CXCursor tag) {  // one the text defines
                return clang_getCursorKind(tag) != CXCursor_FieldDecl && clang_Cursor_isAnonymousRecordDecl(tag) == 0;
            });
            CXCursor pointer = members.size() > 1 ? members[members.size() - 2] : clang_getTranslationUnitCursor(unit);

            // The text may declare members before it, as `int a,` does, but in no other declaration, as `int a; int`.
            if (take(clang_getCursorSpelling(pointer)) == name && clang_isInvalidDeclaration(pointer) == 0 &&
                clang_equalLocations(start(members.front()), start(pointer)) != 0) {
                MacroProbes &found = out.probes[name.substr(TYPE_PROBE_PREFIX.size())];
                CXType type = clang_getPointeeType(clang_getCursorType(pointer));  // none after GNU's `mode`
                found.type_name = convert(type.kind != CXType_Invalid ? type : clang_getCursorType(members.back()));
                found.references = references_of(pointer);
            }
        } else if (name.starts_with(ADDRESS_PROBE_PREFIX) && valid) {
            out.probes[name.substr(ADDRESS_PROBE_PREFIX.size())].addressable = true;
        } else if (const SemType *type = name.starts_with(PROBE_PREFIX) ? expansion_type(probe) : nullptr) {
            MacroProbes &found = out.probes[name.substr(PROBE_PREFIX.size())];
            found.type = type;
            found.constant = is_integer(type) ? probe_value(probe) : std::nullopt;
            found.references = references_of(probe);
            found.effects = has_effects(probe);
            found.hold = hold_of(probe, 1);
        }
    }

    std::vector<CXCursor> tops = text.expansions.empty() ? std::vector<CXCursor>{} : top_level(unit);
    std::vector<CXCursor> made = file_macros(tops);  // the parse's own, which `definitions` lists in its order

    for (CXCursor expansion : made.size() == definitions.size() ? of_kind(tops, CXCursor_MacroExpansion)
                                                                : std::vector<CXCursor>{}) {
        CXFile file = nullptr;
        unsigned line = 0;
        clang_getFileLocation(clang_getCursorLocation(expansion), &file, &line, nullptr, nullptr);
        auto probe = file == own ? text.expansions.find(line) : text.expansions.end();

        if (probe == text.expansions.end() || take(clang_getCursorSpelling(expansion)) != probe->second) {
            continue;
        }

        CXCursor definition = clang_getCursorReferenced(expansion);
        auto found = std::ranges::find_if(made, [&](CXCursor macro) { return clang_equalCursors(macro, definition) != 0; });

        if (found != made.end()) {
            out.referenced[probe->second] = static_cast<size_t>(found - made.begin());
        }
    }
}

/**
 * Record each macro definition of the file being read in its file's part (_names_of, spec 2.4): one with the
 * tokens of the definition C reads after the headers in `macros`, typed by the probes there; any other but a `__` name's
 * in `replaced`, where the part has none C reads and C reads something under the name. The definition C reads is the
 * only one, or the one the expansion of a macro with several references; where none does, as after a header's `#pragma
 * pop_macro` that restores one of another form or parameter count, the last stands in for all, `shape_unknown`.
 */
void UnitReader::place_macros(const std::vector<MacroDefinition> &definitions, const std::vector<ProbedMacro> &batch,
                              const FileProbes &probes) {
    for (const ProbedMacro &macro : batch) {
        const std::string &name = macro.name;
        auto referenced = probes.referenced.find(name);
        auto found = probes.probes.find(name);
        bool told = !macro.several ||
                    (referenced != probes.referenced.end() && definitions[referenced->second].name == name);
        size_t in_effect = macro.several && told ? referenced->second : macro.all.back();
        const MacroShape &read = definitions[in_effect].shape;
        bool gone = probes.gone.contains(name);
        bool reserved = name.starts_with("__");

        if (gone && (reserved || std::ranges::none_of(_drafts, [&](auto &names) { return names.has(name); }))) {
            continue;
        }

        // The one in effect last, so that a file that has several alike has its place.
        std::vector<size_t> order = reserved ? std::vector<size_t>{} : macro.all;
        std::erase(order, in_effect);
        order.push_back(in_effect);

        for (size_t i : order) {
            const auto &[cursor, _, shape] = definitions[i];
            bool alike = !gone && (!told || shape.tokens == read.tokens);

            CDeclarations *names = _names_of[file_of(cursor)];

            if (names == nullptr || (!alike && names->macros.contains(name))) {
                continue;
            }

            record(cursor, CXCursor_MacroDefinition, name, *names,
                   alike && found != probes.probes.end() ? &found->second : nullptr, alike ? &read : &shape);
            names->replaced.erase(name);

            if (alike) {
                names->macros.at(name).shape_unknown = !told;
                _tokens[name] = told ? read.tokens : "";
            } else {
                names->replaced.insert(names->macros.extract(name));
            }
        }
    }
}

/**
 * Record the macros of the parse's top level, a module's C file `source` (context_source), as they stand
 * after its headers (spec 2.4). `source` is parsed again with a batch of probes after it (probe_text), which types
 * their expansions: each record holds what the probes say (place_macros), and puts the typedefs clang declares itself
 * that the target has in the part of CLANG_OWN, the last make_parts made.
 *
 * @returns the macros' definitions, in the order the file makes them.
 */
std::vector<MacroDefinition> UnitReader::read_macros(const Index &index, const std::string &source) {
    std::vector<MacroDefinition> definitions;
    FileTexts texts;

    for (CXCursor cursor : file_macros(_tops)) {
        std::string name = take(clang_getCursorSpelling(cursor));
        _program.c_macros.insert(name);
        _record->macros.insert(name);
        definitions.push_back({cursor, name, macro_shape(cursor, texts)});
    }

    std::vector<ProbedMacro> batch = probed_macros(definitions);
    ProbeText text = probe_text(source, definitions, batch);

    // Many probes are errors, such as each macro that is not a constant. None is reported, and none stops the parse.
    // No probe reads a header's function bodies. Only an expansion probe needs the preprocessing record.
    std::vector<const char *> args = _run._args;
    args.insert(args.end(), ROLE_FLAGS.begin(), ROLE_FLAGS.end());
    unsigned options = CXTranslationUnit_SkipFunctionBodies;
    options |= text.expansions.empty() ? CXTranslationUnit_None : CXTranslationUnit_DetailedPreprocessingRecord;
    FileProbes probes;

    if (Unit unit = _run.parse_unit(index, text.text, args, options)) {
        read_probes(unit.get(), text, definitions, probes);
    }

    place_macros(definitions, batch, probes);

    // The typedefs clang declares itself that the target has, in every C file, visible where a list names them.
    for (const auto &[name, type] : probes.clang_typedefs) {
        _drafts.back().typedefs[name] = CName{.type = type, .kind = CKind::Typedef};
    }

    return definitions;
}

/**
 * The type of the macro expansion in the probe variable `probe`: that of its parenthesized initializer, before C's
 * conversions (`"hello"` is `char[6]`). Null when the probe is invalid, as when the expansion is a type, a keyword or
 * empty.
 */
const SemType *UnitReader::expansion_type(CXCursor probe) {
    CXCursor initializer{};
    bool found = clang_isInvalidDeclaration(probe) == 0 && clang_visitChildren(probe, visit_paren, &initializer) != 0;

    return found ? convert(clang_getCursorType(initializer)) : nullptr;
}

} // namespace cove
