// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include "sema/c_reader.h"

#include <algorithm>
#include <cctype>
#include <iterator>
#include <ranges>
#include <span>

#include "support/diag.h"

namespace cove {

namespace {

/** Each key that header line or ExtraEntry `line` makes visible, with the `__` ones it alone has, to `add`. */
template <typename Add> void each_line_key(const Context &context, size_t line, const Add &add) {
    CReach at{static_cast<uint32_t>(line)};

    for (const CPart &part : context.parts) {
        bool reached = part.first == at || std::ranges::count(part.reach, at) != 0;
        part.names->each_key([&](std::string_view key) {
            if (reached && std::ranges::count(part.reach_of(key), at) != 0) {
                add(key);
            }
        });
    }
}

/** Each key that `module`'s own headers bring (owns), with the import line of the header, to `add`. */
template <typename Add> void each_own_key(const Module &module, const Add &add) {
    for (size_t i = 0; i < module.c_file_lines.size(); ++i) {
        // An own header that a module below includes too is still the module's own.
        if (const Import *own = own_import(module, module.c_file_lines[i])) {
            each_line_key(*module.c_context, i, [&](std::string_view key) {
                if (!is_reserved_c_name(key)) {
                    add(key, *own);
                }
            });
            std::ranges::for_each(own->names, [&](const ImportedName &listed) { add(listed.name, *own); });
        }
    }
}

/** Report each name `module`'s `import c` lines list that its C file lacks (spec 2.4); false if there is one. */
bool check_listed(const Module &module) {
    const Context &context = *module.c_context;
    bool ok = true;

    for (const Import &line : module.imports.imports) {
        if (line.kind != ImportKind::CHeader) {
            continue;  // a module import's list holds no name starting with `__`
        }

        for (const ImportedName &name : line.names) {
            if (context.holders(name.name).empty() && !context.predefined->has(name.name)) {
                bool clang = std::ranges::find(CLANG_TYPEDEFS, name.name) != CLANG_TYPEDEFS.end();
                error(name.loc, "C header '" + line.header + "' has no declaration named '" + name.name + "'" +
                                    (clang ? ", and clang does not declare it for this build's target and flags" : ""));
                ok = false;
            }
        }
    }

    return ok;
}

/**
 * Put in `module.c_exposed` what its export lines pass on of its own headers (spec 2.2), each key with the header it
 * comes from: the keys of each header they name, with the `__` names its `import c` line lists, and each export list
 * entry no import line gives, a C name of its own headers, also in `c_listed`.
 */
void expose_own_names(Module &module) {
    for (const Export &line : module.imports.exports) {
        for (const ExportedName &entry : line.names) {
            if (entry.import == nullptr && owns(module, entry.name)) {
                module.c_listed.insert(entry.name);
            }
        }
    }

    each_own_key(module, [&](std::string_view key, const Import &own) {
        if (own.passes_whole || module.c_listed.contains(std::string(key))) {
            module.c_exposed[key].insert(own.header);
        }
    });
}

/** Whether `c` is a macro that expands to its own name, `limit limit`, `twice(x) twice(x)`, which C then leaves. */
bool names_itself(const CName *c) {
    std::string_view text = c != nullptr && c->kind == CKind::Macro ? std::string_view(c->definition) : "";
    size_t half = text.size() / 2;

    return text.size() % 2 == 1 && text[half] == ' ' && text.substr(0, half) == text.substr(half + 1);
}

/** c_meaning but for `CFound::seen`: what `module`'s C file alone tells, so it asks no other module. */
CMeaning &c_reading(const Module &module, const std::string &key) {
    auto [kept, is_new] = module.c_meanings.try_emplace(key);
    CMeaning &meaning = kept->second;

    if (!is_new) {
        return meaning;
    }

    struct Holder {
        CHolder has;
        CFound at;  // without the name
        int rank;   // the lowest wins, the first of equal ones
    };

    const size_t headers = module.c_file_lines.size();
    std::vector<Holder> holders;  // the lines that have the key
    auto add = [&](const CHolder &has) {
        const CHeaderLine *line = has.at.line < headers ? &module.c_file_lines[has.at.line] : nullptr;
        bool own = line != nullptr && own_import(module, *line) != nullptr;
        bool given = line == nullptr || (own && !has.at.hidden) ||
                     std::ranges::any_of(module.imports.imports, [&](const Import &i) { return gives(i, key, line); });
        int rank = line == nullptr ? 5 : given ? (own ? 0 : 1) : own ? 2 : has.at.hidden ? 4 : 3;
        holders.push_back({has, {nullptr, line, has.at.hidden, line == nullptr || rank == 0, given}, rank});

        if (given && has.replaced != nullptr && (line != nullptr || meaning.replaced == nullptr)) {
            meaning.replaced = has.replaced;
        }
    };

    // The command line comes before the headers, so a header's definition of a macro is the one C reads.
    std::ranges::for_each(module.c_context->holders(key), add);
    bool by_flag = std::ranges::count(holders, headers + COMMAND_LINE, [](auto &at) { return at.has.at.line; }) != 0;
    meaning.in_file = !holders.empty();
    meaning.visible = std::ranges::any_of(module.imports.imports, [&](const Import &i) { return gives(i, key); }) ||
                      (by_flag && !is_reserved_c_name(key)) || owns(module, key);

    // A listed `__` name, or one that a header passed on does not have in this C file: Cove says nothing.
    meaning.untold = meaning.visible && std::ranges::none_of(holders, [](const Holder &each) { return each.at.given; });
    CHolder predefined{{static_cast<uint32_t>(headers + EXTRA_ENTRIES)}};
    predefined.take(*module.c_context->predefined, key);
    add(predefined);  // none of its kinds where no macro is predefined under the key
    std::ranges::stable_sort(holders, {}, &Holder::rank);

    for (Holder &holder : holders) {
        auto take = [&](CFound &kind, const auto *found) {
            if (found != nullptr && kind.name == nullptr && meaning.tag_info == nullptr) {
                kind = holder.at;

                if constexpr (std::is_same_v<decltype(found), const CTag *>) {
                    meaning.tag_info = found->tag;
                } else {
                    kind.name = found;
                }
            }
        };

        take(meaning.macro, holder.has.macro);
        take(meaning.type, holder.has.type);
        take(meaning.value, holder.has.value);
        take(meaning.tag, holder.has.tag);
    }

    return meaning;
}

/** What `module`'s C reads at a use of `key` (CMeaning::used), past a macro that expands to its own name, or null. */
const CName *read_under(const Module &module, const std::string &key, bool as_type, bool called) {
    const CMeaning &c = c_reading(module, key);

    return names_itself(c.used(as_type, called)) ? (as_type ? c.type : c.value).name : c.used(as_type, called);
}

/**
 * Whether the C `tokens` are one operand wherever they stand: a token, a cast or signs before one, or parentheses;
 * `1 + 1` is not, as in `TWO * 3`.
 */
bool one_operand(std::span<const std::string_view> tokens) {
    auto starts = [&](size_t at, std::string_view signs) { return signs.find(tokens[at]) != signs.npos; };
    auto nesting = [](std::string_view token) { return token == "(" ? 1 : token == ")" ? -1 : 0; };

    while (tokens.size() > 1 && (starts(0, "+-~!") || tokens[0] == "sizeof")) {
        tokens = tokens.subspan(1);
    }

    size_t close = 0;

    for (int depth = 0; close < tokens.size() && (depth += nesting(tokens[close])) != 0; close++) {
    }

    // After a `)` a sign may be an operator.
    return close + 1 >= tokens.size() || (close > 0 && !starts(close + 1, "+-*&") && one_operand(tokens.subspan(close + 1)));
}

/** Whether the replacement in `definition`, `TWO 1 + 1` of an object-like macro, is one operand. */
bool replaced_by_operand(std::string_view definition) {
    return one_operand(c_tokens(definition.substr(std::min(definition.find(' '), definition.size()))));
}

/** Whether two records have one constant, or none, and one type. */
bool same_value(const CName &a, const CName &b) {
    return a.constant == b.constant &&
           (describe_type(a.type) == describe_type(b.type) || compatible(a.type, b.type) != Compatibility::No);
}

/**
 * Whether two records surely read the same: none, one constant that no operator beside it takes apart, by whatever
 * tokens, one type, or one declaration.
 */
bool same_reading(const CName *a, const CName *b) {
    if (a == b || a == nullptr || b == nullptr) {
        return a == b;
    }

    // One whose text names something may expand to another in the other C file, which `difference` asks.
    auto plain = [](const CName &c) {
        return c.kind != CKind::Macro || (c.uses.empty() && replaced_by_operand(c.definition));
    };
    bool told = a->constant ? plain(*a) && plain(*b)
                            : (a->is_type() && b->is_type()) || (a->kind == b->kind && a->kind != CKind::Macro);

    return told && same_value(*a, *b);
}

/** The macro `name` with its expansion in `module`'s C file, as clang makes it, as its definition: `F(_0) (_0 + 8)`. */
std::string expanded(const Module &module, const std::string &name, const CName &macro) {
    std::string call = name + (macro.function_like ? "(" : "");

    for (int i = 0; i < macro.params + (macro.variadic ? 1 : 0); i++) {
        call += (i > 0 ? ", _" : "_") + std::to_string(i);
    }

    call += macro.function_like ? ")" : "";
    std::string question = std::string(EXPANSION_MACROS) + "#define __COUNTER__ 0\n#define __LINE__ __LINE__\n" +
                           "_Static_assert(0, \"" + std::string(EXPANSION_TAG) + "0 \" __cove_x(" + call + "));\n";
    CReader *reader = module.c_context->program->c_reader;  // null for the modules --names lists, once they are read
    auto made = reader != nullptr ? reader->ask(module, {CQuestion::Kind::Expansions, question}).expansions
                                  : std::vector<std::string>{};

    return made.empty() ? macro.definition : call + " " + made[0];
}

/**
 * What `module`'s C reads otherwise under `key`, `read`, than `other`'s, `there`; none for the same. Where a name that
 * a macro reaches differs, clang's expansion in each C file decides, then the declarations it names.
 */
const std::optional<PassedOther> &difference(const Module &module, const CName *read, const Module &other,
                                             const CName *there, const std::string &key) {
    auto [kept, is_new] = module.c_differing.try_emplace({&other, read, there});
    std::optional<PassedOther> &answer = kept->second;

    if (!is_new || same_reading(read, there)) {
        return answer;
    }

    answer = {&other, there != nullptr ? std::optional(*there) : std::nullopt, read != nullptr ? *read : CName{}, key};

    if (read == nullptr || there == nullptr || read->kind != CKind::Macro || there->kind != CKind::Macro) {
        return answer;
    }

    auto record = [](const Module &reader, const std::string &name, bool macros) {
        const CMeaning &c = c_reading(reader, name);

        return macros && c.macro.name != nullptr ? c.macro.name : (c.value.name != nullptr ? c.value : c.type).name;
    };
    const std::set<std::string> names = names_through(module, key);
    bool constants = read->constant && there->constant && !names.contains("__LINE__");
    // Whether the name's declarations differ, or with `macros`, what C expands, a macro that one C file lacks too.
    auto differs = [&](const std::string &name, bool macros) {
        const CName *a = record(module, name, macros);
        const CName *b = record(other, name, macros);

        return a != nullptr && b != nullptr ? !(macros ? same_definition(a, b) : same_reading(a, b))
                                            : a != b && macros && (a != nullptr ? a : b)->kind == CKind::Macro;
    };
    bool may_differ = std::ranges::any_of(names, [&](const std::string &name) {
        const CName *macro = c_reading(module, name).macro.name;

        return differs(name, false) || differs(name, true) ||
               (macro != nullptr && name != key && pastes_arguments(*macro));  // of an argument names_through lacks
    });

    // One constant by the same tokens, whose names are the same in both C files, needs no expansion.
    if (!may_differ && (!constants || same_value(*read, *there))) {
        return answer = std::nullopt;
    }

    answer->read.definition = expanded(module, key, *read);
    const std::string_view text = answer->name->definition = expanded(other, key, *there);
    bool same = c_tokens(text) == c_tokens(answer->read.definition);
    bool told = read->names_type || read->type->kind != SemKind::Unknown;  // its probe holds, so `references` does too

    for (std::string_view word : c_identifiers(text.substr(std::min(text.find(' '), text.size())))) {  // past `key`
        const std::string name(word);

        if (same && differs(name, false) && (!told || std::ranges::count(read->references, name) != 0)) {
            return answer = {&other, *record(other, name, false), *record(module, name, false), name, !told};
        }

        if (!constants && c_reading(module, name).macro.name != nullptr && record(other, name, true) == nullptr) {
            return answer = std::nullopt;  // `other`'s C lacks the macro, so its use does not compile there
        }
    }

    // One constant by other tokens, `2` and `(1 + 1)`, reads the same.
    bool equal = constants ? same_value(*read, *there) && (same || (replaced_by_operand(answer->read.definition) &&
                                                                    replaced_by_operand(answer->name->definition)))
                           : same;

    return equal ? answer = std::nullopt : answer;
}

/** Whether `module` sees the record of `kind` its C reads: it has it, or an import passes that very record on. */
bool sees(const Module &module, const std::string &key, CFound CMeaning::*kind, std::vector<const Module *> &visited) {
    const CMeaning &here = c_reading(module, key);
    visited.push_back(&module);

    return (here.*kind).own || std::ranges::any_of(module.imports.imports, [&](const Import &import) {
        if (!gives(import, key) || std::ranges::count(visited, import.target) != 0) {
            return false;
        }

        const CMeaning &there = c_reading(*import.target, key);
        const auto &differs = difference(module, (here.*kind).name, *import.target, (there.*kind).name, key);
        bool replaced = kind != &CMeaning::macro && there.expands(false) != nullptr && !names_itself(there.macro.name);

        return !replaced && (!differs || differs->untold) &&
               (there.tag_info != nullptr) == (here.tag_info != nullptr) && sees(*import.target, key, kind, visited);
    });
}

/** True for a character of an identifier or a number. */
bool word_char(char c) {
    return std::isalnum(static_cast<unsigned char>(c)) != 0 || c == '_';
}

/** The first token of `text`, a macro argument as written: a run of identifier characters, else one character. */
std::string first_token(std::string_view text) {
    size_t begin = text.find_first_not_of(" \t\n");
    size_t end = begin;

    while (end < text.size() && word_char(text[end])) {
        end++;
    }

    return begin == text.npos ? "" : std::string(text.substr(begin, std::max(end, begin + 1) - begin));
}

/** The last token of `text`, as first_token reads one. */
std::string last_token(std::string_view text) {
    size_t end = text.find_last_not_of(" \t\n");
    size_t begin = end;

    while (begin != text.npos && begin > 0 && word_char(text[end]) && word_char(text[begin - 1])) {
        begin--;
    }

    return end == text.npos ? "" : std::string(text.substr(begin, end - begin + 1));
}

/** The text a `##` operand of `macro` stands for in a call with `pieces`: an argument, the variadic ones joined, or itself. */
std::string operand_text(const CName &macro, const std::string &operand, const std::vector<std::string> &pieces) {
    bool parameter = operand.size() > 1 && operand[0] == '#' &&
                     std::ranges::all_of(operand.substr(1), [](char c) { return std::isdigit(c) != 0; });
    size_t index = parameter ? std::stoul(operand.substr(1)) : 0;
    std::string text;

    for (size_t i = index; parameter && i < pieces.size() && (i == index || (macro.variadic && index == macro.params)); i++) {
        text += (i > index ? "," : "") + pieces[i];
    }

    return parameter ? text : operand;
}

} // namespace

bool merge_reexported(Module &module, const Import &import) {
    // An import no export line names passes nothing on; checking here skips its target's keys, which passes_on would
    // each reject.
    if (!import.passes_any() || import.target == nullptr) {
        return false;
    }

    bool grew = false;

    for (const auto &[key, headers] : import.target->c_exposed) {
        if (import.passes_on(key)) {
            std::set<std::string_view> &into = module.c_exposed[key];
            size_t before = into.size();
            into.insert(headers.begin(), headers.end());
            grew = grew || into.size() != before;
        }
    }

    return grew;
}

bool add_listed(Module &module, const Import &import) {
    if (!import.passes_any() || import.target == nullptr) {
        return false;
    }

    size_t before = module.c_listed.size();

    if (import.passes_whole) {
        module.c_listed.insert(import.target->c_listed.begin(), import.target->c_listed.end());
    }

    for (const std::string &name : import.passed_names) {
        if (import.target->c_exposed.contains(name)) {
            module.c_listed.insert(name);
        }
    }

    return module.c_listed.size() != before;
}

const Import *own_import(const Module &module, const CHeaderLine &line) {
    auto is_own = [&](const Import &import) { return import.header == line.import->header; };
    auto own = std::ranges::find_if(module.imports.imports, is_own);

    return own != module.imports.imports.end() ? &*own : nullptr;
}

/**
 * Read the C file of `module`, its own headers after those of every module it imports, directly or not, and expose what
 * its export lines pass on of its own (expose_own_names). False after reporting libclang's errors or a listed name that
 * the C file lacks.
 */
bool HeaderReader::read_exports(Module &module) {
    std::string key;
    module.c_file_lines = context(module, key);
    const std::vector<CHeaderLine> &lines = module.c_file_lines;
    auto [entry, is_new] = _program.c_contexts.try_emplace(key);

    if (is_new) {
        entry->second.relies.resize(lines.size());
        entry->second.unreadable.resize(lines.size());
        entry->second.predefined = &_program.predefined_macros;
        entry->second.program = &_program;

        // A C file whose cache section still holds is read from it, so a change reads again only what it reaches.
        if (!load_context(key, entry->second) && !parse(lines, key.starts_with("\n"), entry->second)) {
            return false;
        }

        ContextRecord &record = _records.at(&entry->second);
        record.digest = context_digest(key, record);

        for (const MetTag &met : record.tags) {
            if (met.layout != met.tag->c_layout && !met.name.empty()) {
                met.tag->c_other_layouts.emplace(&entry->second, met.layout);
                _program.c_tags_read_otherwise.insert(met.name);
            }
        }
    }

    module.c_context = &entry->second;
    bool ok = check_listed(module);
    expose_own_names(module);

    return ok;
}

void CHolder::take(const CDeclarations &names, const std::string &key) {
    auto over = [&](const CName *&kind, const std::unordered_map<std::string, CName> &records) {
        auto found = records.find(key);
        bool later = found != records.end() && (kind == nullptr || kind->order < found->second.order);
        kind = later ? &found->second : kind;
    };
    over(type, names.typedefs);
    over(value, names.values);
    over(macro, names.macros);
    over(replaced, names.replaced);
    auto declared = names.tags.find(key);
    tag = declared != names.tags.end() ? &declared->second : tag;
    replaced = macro != nullptr ? nullptr : replaced;
}

void Context::index(size_t begin) {
    for (const CPart &part : parts | std::views::drop(begin)) {
        part.names->each_key([&](std::string_view key) {
            by_key.emplace_back(std::hash<std::string_view>{}(key), &part - parts.data());
        });
    }

    std::ranges::sort(by_key);  // a key of two kinds, as a typedef and a macro, comes twice
    by_key.erase(std::unique(by_key.begin(), by_key.end()), by_key.end());
    by_key.shrink_to_fit();  // kept to the end
}

std::vector<CHolder> Context::holders(const std::string &key) const {
    std::vector<CHolder> held;
    auto hash = static_cast<uint32_t>(std::hash<std::string>{}(key));

    for (const auto &[_, index] : std::ranges::equal_range(by_key, hash, {}, [](auto &each) { return each.first; })) {
        const CPart &part = parts[index];

        for (const CReach &at : part.names->has(key) ? part.reach_of(key) : std::span<const CReach>()) {
            auto holder = std::ranges::lower_bound(held, at, {}, &CHolder::at);

            if (holder == held.end() || holder->at != at) {
                holder = held.insert(holder, CHolder{at});
            }

            holder->take(*part.names, key);
        }
    }

    return held;
}

const CMeaning &c_meaning(const Module &module, const std::string &key) {
    CMeaning &meaning = c_reading(module, key);

    if (std::exchange(meaning.settled, true)) {
        return meaning;
    }

    for (CFound CMeaning::*kind : {&CMeaning::macro, &CMeaning::type, &CMeaning::value, &CMeaning::tag}) {
        std::vector<const Module *> visited;
        CFound &found = meaning.*kind;
        found.seen = found.own || (found.line != nullptr && (meaning.untold || sees(module, key, kind, visited)));
    }

    // C leaves a macro that expands to its own name to the declaration.
    bool itself = names_itself(meaning.macro.name) && meaning.replaced == nullptr;
    meaning.macro.seen = meaning.macro.seen || (itself && (meaning.type.seen || meaning.value.seen));

    return meaning;
}

std::optional<PassedOther> passed_other(const Module &module, const NamePath &path, bool as_type, bool called) {
    const std::string &key = path.segments.back().name;
    const Import *through = path.is_qualified() ? path.import->imports.front() : nullptr;
    const CFound &found = c_meaning(module, key).reads(as_type, called);
    const CName *read = read_under(module, key, as_type, called);
    bool judged = read != nullptr && !is_reserved_c_name(key) && (found.given || found.seen);

    for (const Import &import : module.imports.imports) {
        if (judged && (through != nullptr ? &import == through : !found.own && gives(import, key))) {
            const CName *there = read_under(*import.target, key, as_type, called);
            const auto &differs = difference(module, read, *import.target, there, key);

            if (differs && (there != nullptr || through != nullptr)) {
                return differs;
            }
        }
    }

    return std::nullopt;
}

const CName *CMeaning::replaced_name(bool as_type, bool called) const {
    const CFound &read = reads(as_type, called);

    if (read.name == nullptr || read.seen) {
        return nullptr;
    }

    if (replaced != nullptr && (called || !replaced->function_like)) {
        return replaced;
    }

    const CFound &wanted = as_type ? type : value;
    const CFound &other = as_type ? value : type;

    return wanted.given || wanted.seen ? wanted.name : other.given || other.seen ? other.name : nullptr;
}

bool gives(const Import &import, const std::string &key, const CHeaderLine *line) {
    return import.target != nullptr && import.target->c_exposed.contains(key) &&
           (line == nullptr || is_reserved_c_name(key) ||
            import.target->c_exposed.at(key).contains(line->import->header));
}

bool owns(const Module &module, const std::string &key) {
    auto brings = [&](const CHolder &holder) {
        return holder.at.line < module.c_file_lines.size() && !holder.at.hidden &&
               own_import(module, module.c_file_lines[holder.at.line]) != nullptr;
    };

    auto lists = [&](const Import &import) {
        return import.kind == ImportKind::CHeader && std::ranges::count(import.names, key, &ImportedName::name) > 0;
    };

    return is_reserved_c_name(key) ? std::ranges::any_of(module.imports.imports, lists)
                                   : std::ranges::any_of(module.c_context->holders(key), brings);
}

std::vector<std::string_view> c_keys(const Module &module, bool own) {
    std::vector<std::string_view> keys;
    auto add = [&](std::string_view key, const Import & /*own*/ = {}) { keys.push_back(key); };
    each_own_key(module, add);

    for (const Import &import : module.imports.imports) {
        if (!own && import.target != nullptr) {
            std::ranges::copy(import.target->c_exposed | std::views::keys, std::back_inserter(keys));
        }
    }

    if (!own) {
        each_line_key(*module.c_context, module.c_file_lines.size() + COMMAND_LINE, add);
    }

    std::ranges::sort(keys);
    keys.erase(std::ranges::unique(keys).begin(), keys.end());

    return keys;
}

TagInfo *c_tag_in(const Module &module, TagKind kind, const std::string &name) {
    return c_meaning(module, c_tag_key(kind, name)).tag_info;
}

uint8_t copy_uses(std::string_view real, const std::string &marked, std::string_view alias, std::string_view called,
                  std::string_view name) {
    auto plain = [](std::string text, std::string_view from, std::string_view to) {
        for (size_t at = text.find(from); at != std::string::npos; at = text.find(from, at + to.size())) {
            text.replace(at, from.size(), to);
        }

        std::erase(text, ' ');

        return text;
    };

    std::string flat = plain(marked, " ", "");

    if (real.empty() || marked.empty() ||
        plain(plain(flat, called, ""), alias, name) != plain(std::string(real), " ", "")) {
        return Untold;
    }

    std::vector<std::string_view> names = c_identifiers(marked);
    uint8_t uses = std::ranges::find(names, alias) != names.end() ? Bare : 0;

    for (size_t at = flat.find(called); at != std::string::npos; at = flat.find(called, at + 1)) {
        bool kept = flat.compare(at + called.size(), name.size() + 1, std::string(name) + "(") == 0;
        uses |= kept ? Bare | Untold : Called;
    }

    return uses;
}

std::vector<std::string> pasted_names(const CName &macro, const std::vector<std::string> &pieces) {
    std::vector<std::string> formed;  // the token each chain of `##` forms, its last one

    for (size_t i = 0; i < macro.pastes.size(); i++) {
        const auto &[left, right] = macro.pastes[i];
        std::string before = i > 0 ? operand_text(macro, macro.pastes[i - 1].second, pieces) : "";
        bool one_token = before.find_first_not_of(" \t\n") == std::string::npos || first_token(before) == last_token(before);

        // `a ## b ## c` pastes c onto what a ## b formed, unless b's argument holds several tokens.
        if (left == "##" && one_token && !formed.empty()) {
            std::string joined = formed.back() + first_token(operand_text(macro, right, pieces));
            formed.back() = joined;
            continue;
        }

        std::string lhs = left == "##" ? last_token(before) : last_token(operand_text(macro, left, pieces));
        formed.push_back(lhs + first_token(operand_text(macro, right, pieces)));
    }

    std::erase_if(formed, [](const std::string &token) {
        return token.empty() || std::isdigit(static_cast<unsigned char>(token[0])) != 0 || !std::ranges::all_of(token, word_char);
    });

    return formed;
}

bool pastes_arguments(const CName &macro) {
    auto parameter = [](const std::string &operand) { return operand.size() > 1 && operand[0] == '#'; };

    return std::ranges::any_of(macro.pastes, [&](const auto &paste) { return parameter(paste.first) || parameter(paste.second); });
}

void close_names(const Module &module, std::set<std::string> &names) {
    const Context *context = module.c_context;
    std::vector<std::string> pending(names.begin(), names.end());

    while (!pending.empty()) {
        std::string name = std::move(pending.back());
        pending.pop_back();

        // Every definition of the name the module's C file has, the hidden ones' included.
        for (const auto &found : context->holders(name)) {
            std::vector<std::string> reached = found.macro != nullptr ? found.macro->uses : std::vector<std::string>{};

            if (found.macro != nullptr && !pastes_arguments(*found.macro)) {
                std::ranges::copy(pasted_names(*found.macro, {}), std::back_inserter(reached));
            }

            for (const std::string &use : reached) {
                if (names.insert(use).second) {
                    pending.push_back(use);
                }
            }
        }
    }
}

std::set<std::string> names_through(const Module &module, const std::string &name) {
    std::set<std::string> names = {name};
    close_names(module, names);

    return names;
}

void close_written_names(Program &program) {
    for (const auto &module : program.modules) {
        close_names(*module, module->written_names);
    }
}

MacroGuard module_macros(const Program &program, const Module &piece, const std::vector<const Module *> &readers) {
    MacroGuard guard;

    for (const std::string &name : piece.written_names) {
        const CName *macro = program.c_macros.contains(name) ? c_meaning(piece, name).macro.name : nullptr;
        auto predefined = program.predefined_macros.macros.find(name);
        auto agrees = [&](const Module *reader) { return same_definition(macro, c_meaning(*reader, name).macro.name); };

        if (program.c_macros.contains(name) && !std::ranges::all_of(readers, agrees) &&
            (predefined == program.predefined_macros.macros.end() || macro != &predefined->second)) {
            guard.save += "#pragma push_macro(\"" + name + "\")\n#undef " + name + "\n" +
                          (macro != nullptr ? "#define " + macro->definition + "\n" : "");
            guard.restore += "#pragma pop_macro(\"" + name + "\")\n";
        }
    }

    return guard;
}

bool is_reserved_c_name(std::string_view key) {
    return key.substr(key.find(' ') + 1).starts_with("__");  // `struct __x` holds one space, a plain name none
}

} // namespace cove
