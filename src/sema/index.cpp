// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include "sema/index.h"

#include <algorithm>
#include <functional>
#include <map>
#include <optional>
#include <ranges>
#include <set>
#include <span>
#include <string_view>
#include <tuple>
#include <unordered_map>
#include <unordered_set>

#include "lex/lexer.h"
#include "lex/words.h"
#include "modules/module_graph.h"
#include "sema/collect.h"
#include "sema/fixes.h"
#include "sema/impls.h"
#include "sema/lookup.h"
#include "sema/names.h"
#include "support/diag.h"

// The editor index of `cove check --index` (docs/build/editor-index.md, The editor index): one line per name in a
// module's file, with what the name is, where it is declared and how it is used, and the lines of what the checker
// knows that an editor would otherwise guess: each declaration's lines and its type's declaration, each `.`'s receiver
// and its members. Each module's nodes are read from its arenas, one node kind at a time, so no walk of the syntax tree
// is needed.

namespace cove {

namespace {

/**
 * Where `sym` is declared in Cove; nowhere for the symbol an impl makes for a C struct, a built-in type or one instance
 * of a generic struct, so that no wrong place is given.
 */
Loc declared_at(const Symbol &sym) {
    return sym.module != nullptr ? sym.loc : Loc{};
}

/** A record's target: the file as the index prints it, the line and the byte column; "", 0 and 0 for none. */
std::string target_of(const std::string &file, uint32_t line, uint32_t col) {
    return file + '\t' + std::to_string(line) + '\t' + std::to_string(col);
}

std::string target_of(const Loc &loc) {
    return loc.file == nullptr ? target_of("", 0, 0) : target_of(loc.file->path, loc.line, loc.col);
}

std::string target_of(const CPlace &place) {
    return target_of(place.file, place.line, place.col);
}

/** The target of no declaration. */
const std::string NO_TARGET = target_of("", 0, 0);

/** The kinds of record whose use reads, writes, calls or takes the address of a value. */
const std::set<std::string_view> VALUE_KINDS = {"variable", "parameter", "property", "enumMember", "function", "method",
                                                "macro"};

} // namespace

const char *c_kind(const CName &c, bool as_type) {
    bool function = c.type != nullptr && c.type->kind == SemKind::Function;

    return as_type ? "type" : c.kind == CKind::Macro ? "macro" : function ? "function" : "variable";
}

std::optional<std::pair<const char *, const CName *>> c_declared(const CMeaning &c) {
    const CName *name = c.macro.name != nullptr ? c.macro.name : c.type.name != nullptr ? c.type.name : c.value.name;

    return name != nullptr ? std::optional(std::pair{c_kind(*name, name->is_type()), name}) : std::nullopt;
}

namespace {

/**
 * Where a C file declares a doc statement's entry, as find_c_doc_entry found it there (spec 2.8): its member's place,
 * its tag's, or its name's, which has no file for a `-D` flag's macro; nothing where it found none.
 */
std::optional<CPlace> documented_place(const CDocEntry &entry) {
    if (!entry.member.name.empty()) {
        return entry.field != nullptr ? std::optional(entry.field->c_place) : std::nullopt;
    }

    if (!entry.keyword.empty()) {
        return entry.tag != nullptr ? std::optional(entry.tag->c_place) : std::nullopt;
    }

    const CName *c = entry.c_name;

    return c != nullptr ? std::optional(CPlace{c->file, c->line, c->col}) : std::nullopt;
}

/** How an export or import line ends for a symbol: its kind, where it is declared, and 1 if static, else 0. */
std::string declared(const Symbol &sym) {
    return std::string(symbol_kind(sym)) + '\t' + target_of(declared_at(sym)) + '\t' + (sym.is_static ? "1" : "0");
}

/** A struct, union or enum's key among the program's tags: its keyword and its name, `struct P` (tag_keys). */
std::string tag_key(const Symbol &tag) {
    return std::string(tag_keyword(tag.tag_kind)) + " " + tag.name;
}

/**
 * The key of each of the program's structs, unions and enums, once per tag: every module's own, std's included
 * (tag_key), and each C tag of the headers it reads, whose name is its key (TypeTable::tags): a tag with no Cove
 * definition and no module's symbol, which a struct a module only declares has.
 */
std::multiset<std::string> tag_keys(Program &program) {
    std::multiset<std::string> keys;

    for (const auto &module : program.modules) {
        for (const auto &sym : module->scope.symbols | std::views::values) {
            if (sym->kind == SymbolKind::Tag && sym->module == module.get()) {
                keys.insert(tag_key(*sym));
            }
        }
    }

    for (const TagInfo &tag : program.types.tags()) {
        if (tag.def == nullptr && (tag.sym == nullptr || tag.sym->is_c_struct())) {
            keys.insert(tag.name());
        }
    }

    return keys;
}

/** The Markdown of `word`: its paragraphs, with its example and then `note` before the last one, its See:. */
std::string word_markdown(const Word &word, std::string_view note) {
    std::string markdown;
    size_t see = word.text.rfind('\n') + 1;
    auto add_paragraphs = [&markdown](std::string_view text) {
        for (char c : text) {
            markdown.append(c == '\n' ? 2 : 1, c);  // an empty line ends a paragraph
        }
    };

    add_paragraphs(word.text.substr(0, see));

    if (!word.example.empty()) {
        markdown += word.runs ? "Example:\n```cove" : "Example (not run):\n```cove";
        markdown += word.example;
        markdown += "```\n\n";
    }

    add_paragraphs(note);
    add_paragraphs(word.text.substr(see));

    return markdown;
}

class Indexer {
public:
    Indexer(Program &program, std::ostream &out) : _program(program), _out(out), _tag_keys(tag_keys(program)) {}

    /**
     * Write the sorted lines: an `impl` line for each impl, with the declaration of the type it is on; an `alias` line
     * at each impl's head and at each of its functions for each typedef that names its type, saying whether the impl
     * applies to it (alias_lines); an `unreached` line where a module's call through such a typedef does not reach a
     * function (unreached_lines); an `implements` line for each function of a trait impl, to the trait's declaration of
     * it; the `static` lines at each segment before `::` that names a type (qualifiers); an `unused` line for each
     * unused import; with them the `alias`, `binding`, `callable`, `cdecl`, `cname`, `cprivate`, `designates`, `doc`,
     * `export`, `exported`, `exportstmt`, `impl`, `import`, `importentry`, `importstmt`, `item`, `list`, `macrocall`,
     * `module`, `number`, `qualifier`, `span`, `spelling`, `type`, `typeparam`, `tag`, `test` and `value` lines
     * (docs/build/editor-index.md, The editor index). Then the `member` lines of each type a `dot` line numbered, each
     * type's followed by its `shadowed` lines, in the order completion offers them.
     */
    void members(const std::vector<UnusedImport> &unused) {
        for (const ImplInfo &impl : _program.impls.all) {
            const TraitDecl *trait = impl.trait != nullptr ? impl.trait->trait_def : nullptr;
            impl_line(impl, impl_type_place(*impl.type));

            for (const auto &[name, function] : impl.defined) {
                const Decl *declared = trait != nullptr ? find_trait_function(*trait, name) : nullptr;

                if (declared != nullptr) {
                    _sorted.push_back("implements\t" + target_of(function->loc) + '\t' + target_of(declared->name.loc) +
                                      '\n');
                    inherited_type_params(*function, *declared);
                }
            }
        }

        alias_lines();

        for (const UnusedImport &finding : unused) {
            const Loc &at = finding.import->loc;
            _sorted.push_back("unused\t" + at.file->path + '\t' + std::to_string(at.line) + '\t' +
                              std::to_string(at.col) + '\t' + finding.entry + '\t' +
                              fields_of(finding.entry.empty() ? Loc{} : finding.loc) + '\n');
        }

        std::ranges::sort(_sorted);
        _sorted.erase(std::ranges::unique(_sorted).begin(), _sorted.end());

        for (const std::string &line : _sorted) {
            _out << line;
        }

        for (size_t number = 0; number < _numbered.size(); number++) {
            receiver_members(number, _numbered[number]);
        }
    }

    /**
     * Write the records of `module`'s file, in the order of their places, and its block lines; keep the names it binds
     * and what `m::` reaches through it, which also gives completion the file's own names and C names, and the facts
     * editors read in place of its text: its import statements, argument and parameter lists, doc comments and
     * module name.
     */
    void module(const Module &module) {
        _module = &module;
        accesses();
        imports();
        export_lines();
        c_doc_statements();
        declarations();
        uses();
        labels();
        lists();
        _sorted.push_back("module\t" + module.file->path + '\t' + module.name + '\n');

        for (const auto &[offset, line] : _lines) {
            _out << line;
        }

        _lines.clear();
        blocks();
        dots();
        arguments();
        words();

        for (const auto &[at, type] : _module->type_words) {
            number_line(target_of(_module->tokens[at].loc), "", _program.types.builtin(type));
        }

        bindings();
        tags();
        exports(module);
        docs();

        // A test file reaches the statics of the modules it names (spec 7.9).
        if (module.is_test_file) {
            _sorted.push_back("test\t" + module.file->path + '\n');
        }
    }

    /** Keep `module`'s `module` and `export` lines and its declarations' `span` and `doc` lines, for write_names. */
    void names(const Module &module) {
        _module = &module;
        std::set<std::string> reached = reached_names(module);

        // Whether the module declares `name` for its importers, itself or through an `import c` header of its own.
        auto declares = [&](const std::string &name) {
            NameMeaning found = meaning_in(module, module, name);

            return found.cove.empty() ? found.c != nullptr && owns(module, name)
                                      : found.cove[0]->module == &module && !found.cove[0]->is_static;
        };

        // Whether `name` is a C name whose header a submodule `module` passes on imports, as std::libc::io does for
        // std::libc: that one offers it.
        auto submodule_brings = [&](const std::string &name) {
            return meaning_in(module, module, name).cove.empty() &&
                   std::ranges::any_of(module.reexports, [&](const Module *source) {
                       return source->name.starts_with(module.name + "::") && source->c_exposed.contains(name) &&
                              owns(*source, name);
                   });
        };

        bool passes_only = std::ranges::none_of(reached, declares);
        _sorted.push_back("module\t" + module.file->path + '\t' + module.name + '\n');

        for (const std::string &name : reached) {
            const Symbol *own = module.scope.find_own(name);
            bool listed = (declares(name) || (passes_only && !submodule_brings(name))) &&
                          !(name.starts_with("_") && !meaning_in(module, module, name).cove.empty());
            std::string found = listed ? resolved(module, name) : "";

            if (found.empty() || (own != nullptr && own->is_static)) {
                continue;
            }

            _sorted.push_back("export\t" + module.file->path + '\t' + name + '\t' + found + '\n');

            if (own != nullptr) {
                symbol_span(*own);
            }
        }

        docs();
    }

    /** Write the sorted lines of names, each once, but C names' `type` and `number` lines, which no reader needs. */
    void names_end() {
        std::ranges::sort(_sorted);
        _sorted.erase(std::ranges::unique(_sorted).begin(), _sorted.end());

        for (const std::string &line : _sorted) {
            _out << (line.starts_with("type\t") || line.starts_with("number\t") ? "" : line);
        }
    }

    /**
     * Write the `worddoc` lines: each line of the Markdown of every entry of WORDS but the shared ones, under its key,
     * a builtin's with the shared builtin text's first paragraph as its note; then of the shared text of each key of
     * `_unlisted` under that key.
     */
    void word_docs() {
        auto write = [this](const std::string &key, const std::string &markdown) {
            for (const auto &line : std::views::split(markdown, '\n')) {
                _out << "worddoc\t" << key << '\t' << std::string_view(line.begin(), line.end()) << '\n';
            }
        };
        std::string_view note = find_word(WordKind::Builtin, "")->text;
        note = note.substr(0, note.find('\n') + 1);  // the shared builtin text's first paragraph, with its '\n'

        for (const Word &entry : WORDS) {
            if (!entry.name.empty()) {  // the shared entries go out under _unlisted's keys
                write(word_key(entry), word_markdown(entry, entry.kind == WordKind::Builtin ? note : ""));
            }
        }

        for (const auto &[key, shared] : _unlisted) {
            write(key, word_markdown(*shared, ""));
        }
    }

private:
    /**
     * Keep the `export` lines of `module`, which an importer names as `m`, and whose names declared in `module`'s file
     * and C names are among those the file sees unqualified (spec 2.5): for each name `m::name` reaches, how it
     * resolves, where that differs from what the first module `module` passes on whole resolves it to, and a `passes`
     * line for each such module, written now so that its order is the imports' order. A module that passes on `module`
     * in turn, a cycle, is not inherited from.
     */
    void exports(const Module &module) {
        std::vector<const Module *> passed;

        for (const Import &import : module.imports.imports) {
            bool whole = import.passes_whole && import.target != nullptr;

            if (whole && std::ranges::find(import.target->reexports, &module) == import.target->reexports.end()) {
                passed.push_back(import.target);
                _out << "passes\t" << module.file->path << '\t' << import.target->file->path << '\n';
            }
        }

        private_c_names(module);

        for (const std::string &name : reached_names(module)) {
            std::string own = resolved(module, name);
            std::string inherited;

            for (size_t i = 0; inherited.empty() && i < passed.size(); i++) {
                inherited = resolved(*passed[i], name);
            }

            if (own != inherited) {
                _sorted.push_back("export\t" + module.file->path + '\t' + name + '\t' +
                                  (own.empty() ? "none\t\t0\t0\t0" : own) + '\n');
            }

            shadowed_c_name(module, name);
        }
    }

    /** Every name `m::name` may reach when `m` names `module` (spec 2.5), statics and ambiguous ones included. */
    static std::set<std::string> reached_names(const Module &module) {
        std::set<std::string> names;
        auto add_names = [&names](const auto &map) {
            std::ranges::for_each(map, [&names](const auto &entry) { names.insert(entry.first); });
        };

        for (const Module *source : module.reexports) {
            add_names(source->scope.symbols);
        }

        add_names(module.scope.symbols);

        std::ranges::for_each(module.c_exposed | std::views::keys | std::views::filter(std::not_fn(is_tag_key)),
                              [&](std::string_view key) { names.emplace(key); });

        return names;
    }

    /**
     * Keep a `cprivate` line for each C name `module`'s own headers make visible to it that it does not pass on, which
     * its own file sees but its importers do not (spec 2.2).
     */
    void private_c_names(const Module &module) {
        for (std::string_view key : c_keys(module, true)) {
            bool hidden = !is_tag_key(key) && !module.c_exposed.contains(key);
            std::string name(key);

            if (auto c = hidden ? c_declared(c_meaning(module, name)) : std::nullopt) {
                _sorted.push_back("cprivate\t" + module.file->path + '\t' + name + '\t' + c->first + '\t' +
                                  c_target(*c->second, name) + '\n');
            }
        }
    }

    /**
     * Keep a `cname` line for the C name `name` that `module` exposes when a Cove declaration of that name is what
     * `m::name` reaches (spec 2.5), so that its importers' scope completion still has the C name they see (spec 2.2).
     */
    void shadowed_c_name(const Module &module, const std::string &name) {
        bool shadowed = module.c_exposed.contains(name) && !meaning_in(module, module, name).cove.empty();
        auto c = shadowed ? c_declared(c_meaning(module, name)) : std::nullopt;

        if (c) {
            _sorted.push_back("cname\t" + module.file->path + '\t' + name + '\t' + c->first + '\t' +
                              c_target(*c->second, name) + '\n');
        }
    }

    /**
     * What `m::name` names when `m` names `module`, as an export line's last five fields: kind, place, and 1 if static
     * (spec 2.5): the one Cove declaration, else the C name or macro `module` exposes; empty if it names nothing or is
     * ambiguous.
     */
    std::string resolved(const Module &module, const std::string &name) {
        NameMeaning found = meaning_in(module, module, name);

        if (const Symbol *sym = found.sym()) {
            return declared(*sym);
        }

        auto c = found.c != nullptr ? c_declared(*found.c) : std::nullopt;

        return c ? std::string(c->first) + '\t' + c_target(*c->second, name) + "\t0" : "";
    }

    /**
     * Keep a `binding` line for each module name the file binds, which it can put before `::`, and an `import` line for
     * each name its imports bind unqualified, listed or by `*` (spec 2.5); an ambiguous `*` name binds none.
     */
    void bindings() {
        const std::string &file = _module->file->path;

        for (const auto &[name, target] : _module->scope.module_bindings) {
            _sorted.push_back("binding\t" + file + '\t' + name + '\t' + target->file->path + '\n');
        }

        for (const auto &[name, bound] : _module->scope.imported) {
            _sorted.push_back("import\t" + file + '\t' + name + '\t' + declared(*bound.sym) + '\n');
        }
    }

    /**
     * Write a `block` line for each scope a body opens (C23 6.2.1): a function definition's, from its name to its `}`,
     * which holds its parameters and type parameters, then each compound statement's and each `for`'s. A body that did
     * not parse, which `cove check` goes on past, leaves no nodes and so gives no line; a `partial` line marks it at
     * its function's name, so that an editor can keep an earlier index and say which body does not parse.
     */
    void blocks() {
        for (const Decl &decl : _module->ast.all<Decl>()) {
            bool in_impl = decl.sym != nullptr && decl.sym->impl != nullptr;

            if (decl.body != nullptr) {
                block(decl.name.loc, decl.body->end_loc, decl.has_self ? "method" : in_impl ? "impl" : "function");
            } else if (decl.has_body) {
                _out << "partial\t" << _module->file->path << '\t' << decl.name.loc.line << '\t' << decl.name.loc.col
                     << '\n';
            }
        }

        for (const Stmt &stmt : _module->ast.all<Stmt>()) {
            if (stmt.kind == StmtKind::Compound || stmt.kind == StmtKind::For) {
                block(stmt.loc, stmt.end_loc, "block");
            }
        }

        scope_blocks();
    }

    /**
     * Write a `generic` block over each generic struct, from its name to its `}`, and each generic impl, from `impl`
     * to its `}`, which holds their type parameters; and a `prototype` block over each parameter list but a function
     * definition's, from its `(` to its `)`, which holds parameters of prototype scope (C23 6.2.1).
     */
    void scope_blocks() {
        std::set<const Type *> defined;  // each function definition's own type, whose parameters its block holds

        for (const Decl &decl : _module->ast.all<Decl>()) {
            if (decl.has_body) {
                defined.insert(decl.type);
            }
        }

        for (const TagDecl &tag : _module->ast.all<TagDecl>()) {
            if (!tag.type_params.empty() && tag.has_body) {
                block(tag.name.segments.back().loc, tag.body_end, "generic");
            }
        }

        for (const ImplDecl &impl : _module->ast.all<ImplDecl>()) {
            if (!impl.type_params.empty()) {
                block(impl.loc, impl.end_loc, "generic");
            }
        }

        for (const TraitDecl &trait : _module->ast.all<TraitDecl>()) {
            if (!trait.type_params.empty()) {
                block(trait.loc, trait.end_loc, "generic");
            }
        }

        for (const Type &type : _module->ast.all<Type>()) {
            if (type.kind == TypeKind::Function && !defined.contains(&type)) {
                block(type.loc, type.end_loc, "prototype");
            }
        }
    }

    /**
     * Write a `dot` line at each `.`, `->` and `?.` whose operand's type is known, with the number of the type whose
     * members it reaches: the operand's, or for `->` what it points to.
     */
    void dots() {
        for (const Expr &expr : _module->ast.all<Expr>()) {
            const SemType *type = expr.kind == ExprKind::Member && expr.lhs != nullptr ? expr.lhs->sem : nullptr;
            bool through = type != nullptr && (type->kind == SemKind::Pointer || type->kind == SemKind::Array);
            type = expr.op == "->" ? (through ? type->base : nullptr) : type;

            if (type != nullptr && type->kind != SemKind::Unknown && expr.op_loc.file == _module->file.get()) {
                _out << "dot\t" << _module->file->path << '\t' << expr.op_loc.line << '\t' << expr.op_loc.col << '\t'
                     << type_number(type) << '\n';
            }
        }
    }

    /**
     * The parameters a named argument not finished may name, at its `.`, in order, each with its name's place, for
     * completion (spec 7.16).
     */
    void arguments() {
        for (const Expr &expr : _module->ast.all<Expr>()) {
            for (const ArgName &named : expr.arg_names) {
                for (size_t k = 0; k < named.offered.size(); k++) {
                    if (!named.offered[k].name.name.empty() && named.dot.file == _module->file.get()) {
                        _out << "argument\t" << _module->file->path << '\t' << named.dot.line << '\t' << named.dot.col
                             << '\t' << named.offered[k].name.name << '\t' << described(named.offered_types[k]) << '\t'
                             << target_of(named.offered[k].name.loc) << '\n';
                    }
                }
            }
        }
    }

    /** The offsets of the names of `_module` that libclang answered are clang builtins (CAnswer::Builtin, spec 2.4). */
    std::set<uint32_t> builtin_names() const {
        std::set<uint32_t> offsets;

        for (const NameFinding &finding : _module->name_findings) {
            if (finding.problem == NameProblem::Unknown &&
                c_name_answer(_program, *_module, *finding.path) == CAnswer::Builtin) {
                offsets.insert(finding.path->segments[0].loc.offset);
            }
        }

        return offsets;
    }

    /**
     * The `word` line of each keyword token, attribute name token and word of the import section, in order: an
     * attribute's name follows `[[` or a `,` of its list, with its `:: name`, and a `(`, `,` or `]` follows it (C23
     * 6.7.13.2); a list ends at its `]` or at a token its grammar does not allow there, as the parser stops; a keyword
     * anywhere else is one, also among an attribute's arguments; and so is each identifier token that names a clang
     * builtin (builtin_names).
     */
    void words() {
        for (const Token &t : _module->imports.words) {
            word(t, std::string(t.text));
        }

        const std::vector<Token> &tokens = _module->tokens;
        auto is_name = [](const Token &t) {
            return t.kind == TokenKind::Identifier || t.kind == TokenKind::Keyword;
        };
        std::set<uint32_t> builtins = builtin_names();
        bool list = false;
        bool name = false;
        int depth = 0;

        // Every `[` and `]` is followed by a token, at least the closing Eof, and every name and `::` by one.
        for (size_t i = 0; i < tokens.size(); i++) {
            const Token &t = tokens[i];
            bool top = list && depth == 0;
            bool named = top && name && is_name(t);
            bool prefixed = named && tokens[i + 1].is("::") && is_name(tokens[i + 2]);
            const Token &after = tokens[named ? i + (prefixed ? 3 : 1) : i];

            if (!list && t.is("[") && tokens[i + 1].is("[")) {
                list = name = true;
                i++;
            } else if (top && t.is("]")) {
                list = false;
                i += tokens[i + 1].is("]");
            } else if (top && t.is(",")) {
                name = true;
            } else if (named && (after.is("(") || after.is(",") || after.is("]"))) {
                const Token &last = prefixed ? tokens[i + 2] : t;
                std::string attribute =
                    (prefixed ? canonical_attribute_name(t.text) + "::" : "") + canonical_attribute_name(last.text);
                std::string key = "[[" + attribute + "]]";

                // An unknown attribute is the parser's error, with no text, unless prefixed: it shares one text.
                if (prefixed || find_word(WordKind::Attribute, attribute) != nullptr ||
                    find_word(WordKind::CoveAttribute, last.text) != nullptr) {
                    word(t, key);
                }

                if (prefixed) {
                    word(last, key);
                    i += 2;

                    if (find_word(WordKind::CompilerAttribute, attribute) == nullptr) {
                        _unlisted.emplace(key, find_word(WordKind::CompilerAttribute, ""));
                    }
                }

                name = false;
            } else {
                list = list && (!top || (!name && t.is("(")));
                depth += list ? int(t.is("(")) - int(t.is(")")) : 0;

                if (t.kind == TokenKind::Keyword) {
                    word(t, std::string(t.text));
                } else if (builtins.contains(t.loc.offset)) {
                    word(t, std::string(t.text));

                    if (find_word(WordKind::Builtin, t.text) == nullptr) {
                        _unlisted.emplace(t.text, find_word(WordKind::Builtin, ""));
                    }
                }
            }
        }
    }

    /** Write the `word` line of `token`, under `key`, which word_docs gives a text. */
    void word(const Token &token, const std::string &key) {
        _out << "word\t" << _module->file->path << '\t' << token.loc.line << '\t' << token.loc.col << '\t'
             << token.text.size() << '\t' << key << '\n';
    }

    /** The number of `type` without its qualifiers, numbered on first use, whose members `members` writes. */
    size_t type_number(const SemType *type) {
        type = _program.types.without_quals(type);
        auto [found, added] = _numbers.try_emplace(type, _numbered.size());

        if (added) {
            _numbered.push_back(type);
        }

        return found->second;
    }

    /**
     * A struct that a level's type composes, at one depth (spec 5.2): its type, its path, the names of the composed
     * fields that reach it, as `a.c`, and the structs on that path, the level's type first.
     */
    struct Composed {
        const SemType *type;
        std::string path;
        std::vector<const SemType *> on;
    };

    /**
     * Write the `member` lines of type `number`, `type`, as completion offers them after `.` (spec 3.4, 4.1, 5.2): at
     * each pointer level, outermost first, its members, then one depth at a time those of the structs its composed
     * fields hold, by each path, but not a struct already on it, as the checker's `next_depth` walks them; each level
     * and depth one rank more, and within one, by name; each `member` line ending in whether `x.name` can call it, then
     * its path; then the type's `shadowed` lines (shadowed_lines).
     */
    void receiver_members(size_t number, const SemType *type) {
        uint32_t rank = 0;
        std::set<std::string> shadowed;

        for (const SemType *level = type; level != nullptr; level = pointee(level)) {
            std::vector<Composed> depth{{level, "", {level}}};

            for (; !depth.empty(); rank++) {
                std::set<std::string> lines;  // this rank's, sorted by name
                std::vector<Composed> next;

                for (const Composed &each : depth) {
                    own_members(each.type, [&](const std::string &name, const char *kind, const std::string &at,
                                               const SemType *member_type, const Symbol *function, bool applies,
                                               const std::string &owner) {
                        lines.insert("member\t" + std::to_string(number) + '\t' + name + '\t' + kind + '\t' + at +
                                     '\t' + described(member_type) + '\t' + std::to_string(rank) + '\t' +
                                     (function != nullptr ? "1" : "0") + '\t' + owner + (applies ? "\t1\t" : "\t0\t") +
                                     each.path + '\n');
                        const SemType *held = _program.types.without_quals(member_type);

                        if (function != nullptr) {
                            shadowed_lines(number, each, *function, shadowed);
                        }

                        if (std::string_view(kind) == "composed" && std::ranges::find(each.on, held) == each.on.end()) {
                            next.push_back({held, each.path.empty() ? name : each.path + '.' + name, each.on});
                            next.back().on.push_back(held);
                        }
                    });
                }

                std::ranges::for_each(lines, [this](const std::string &line) { _out << line; });
                depth = std::move(next);
            }
        }

        std::ranges::for_each(shadowed, [this](const std::string &line) { _out << line; });
    }

    /** What a pointer points to, without its qualifiers; null for another type. */
    const SemType *pointee(const SemType *type) {
        return type->kind == SemKind::Pointer ? _program.types.without_quals(type->base) : nullptr;
    }

    /**
     * A member's name, kind, place as a target, type, its impl function for a method of an impl, whose scope rule
     * decides whether a file can call it (spec 3.5), else null, whether `x.name` can call it, and for a C member its
     * struct's or union's name (owner_of).
     */
    using MemberSink = std::function<void(const std::string &, const char *, const std::string &, const SemType *,
                                          const Symbol *, bool, const std::string &)>;

    /**
     * Give `sink` the members of `type` itself: the fields of a struct, union or instance; the methods of its impls
     * (functions_of), a generic's and a C tag declaration's included, with the instance's types, callable where the
     * impl applies to it (impl_applies); for a type parameter, its bounds' functions (bound_methods).
     */
    void own_members(const SemType *type, const MemberSink &sink) {
        TagInfo *tag = type->kind == SemKind::Tag && type->tag->kind != TagKind::Enum ? type->tag : nullptr;
        bool instance = tag != nullptr && !tag->type_args.empty();
        bool built = tag != nullptr && tag->fields_state == FieldsState::Built;
        const std::vector<Field> *fields = instance ? _program.types.instance_fields(*tag) : built ? &tag->fields : nullptr;

        for (size_t i = 0; fields != nullptr && i < fields->size(); i++) {
            const Field &field = (*fields)[i];
            sink(field.name, field.is_composed ? "composed" : "property", field_target(field), field.type, nullptr,
                 true, owner_of(field));
        }

        for (const Symbol *function : functions_of(_program.impls, type).every_function()) {
            const SemType *typed = function->decl->has_self ? function_type(type, *function) : nullptr;

            if (typed != nullptr) {
                sink(function->name, "method", target_of(function->loc), typed, function,
                     impl_applies(_program.impls, _program.types, *function->impl, type), "");
            }
        }

        if (type->kind == SemKind::Param) {
            bound_methods(type, sink);
        }
    }

    /**
     * Give `sink` the functions of type parameter `type`'s bounds that `x.name` looks up (bound_function, spec 8.7),
     * `type` for `Self` and the bound's arguments for the trait's parameters, each saying whether a body may call it: a
     * method of a trait other than an operator trait, or `Ord`'s (callable_on_bound), not a static function.
     */
    void bound_methods(const SemType *type, const MemberSink &sink) {
        for (const NamePath &bound : type->param->bounds) {
            const TraitDecl *trait = bound.sym != nullptr ? bound.sym->trait_def : nullptr;
            Substitution self =
                trait != nullptr ? bind_trait_params(*trait, type, bound.type_arg_types) : Substitution{};

            for (const DeclGroup *group : trait != nullptr ? trait->items : std::vector<DeclGroup *>{}) {
                for (const Decl *decl : group->decls) {
                    if (bound_function(bound, decl->name.name) == decl) {
                        sink(decl->name.name, decl->has_self ? "method" : "function", target_of(decl->name.loc),
                             _program.types.substitute(decl->sem, self), nullptr,
                             decl->has_self && callable_on_bound(*bound.sym), "");
                    }
                }
            }
        }
    }

    /**
     * Keep in `lines` a `shadowed` line for each module whose call `x.name()` on a value of the struct `at` holds, by
     * its path in type `number`, does not reach its impl method `function`, which the module can call (spec 3.4, 3.5):
     * where reach finds it shadowed, by an inherent method in the module's scope or by a field or swizzle of the name.
     */
    void shadowed_lines(size_t number, const Composed &at, const Symbol &function, std::set<std::string> &lines) {
        const TypeFunctions &functions = functions_of(_program.impls, at.type);

        for (const auto &module : _program.modules) {
            if (reach(at.type, functions, function, *module) == Reach::Shadowed) {
                lines.insert("shadowed\t" + module->file->path + '\t' + std::to_string(number) + '\t' + at.path +
                             '\t' + target_of(function.loc) + '\n');
            }
        }
    }

    /** Write a block line: its start and end, the `}` or the last token of a `for`, and its kind. */
    void block(const Loc &from, const Loc &to, const char *kind) {
        if (to.file != nullptr) {
            _out << "block\t" << _module->file->path << '\t' << from.line << '\t' << from.col << '\t' << to.line << '\t'
                 << to.col << '\t' << kind << '\n';
        }
    }

    /**
     * Keep a `tag` line for each tag the file can name after `struct`, `union` or `enum`: its module's Cove tags, those
     * its imports bind and the C tags its module sees (spec 2.2), each under its keyword, with its declaration.
     */
    void tags() {
        auto add = [this](TagKind kind, const std::string &name, const std::string &to) {
            if (to != NO_TARGET) {
                _sorted.push_back("tag\t" + _module->file->path + '\t' + std::string(tag_keyword(kind)) + '\t' + name +
                                  '\t' + to + '\n');
            }
        };

        auto add_symbol = [&add](const std::string &name, const Symbol &sym) {
            if (sym.kind == SymbolKind::Tag) {
                add(sym.tag_kind, name, target_of(declared_at(sym)));
            }
        };

        for (const auto &[name, sym] : _module->scope.symbols) {
            add_symbol(name, *sym);
        }

        for (const auto &[name, bound] : _module->scope.imported) {
            add_symbol(name, *bound.sym);
        }

        for (std::string_view key : c_keys(*_module, false)) {
            if (const TagInfo *tag = is_tag_key(key) ? c_meaning(*_module, std::string(key)).tag_info : nullptr) {
                add(tag->kind, without_keyword(tag->name()), c_place_target(tag->c_place));
            }
        }
    }

    /**
     * Each imported module's name, to the module's file, and each segment of its path; each listed name, to what it
     * names, a C name as `m::name` resolves it, or as the module sees it for a C header's list.
     */
    void imports() {
        for (const Import &import : _module->imports.imports) {
            import_path(import);
            statement(import);

            for (const ImportedName &listed : import.names) {
                auto bound = _module->scope.imported.find(listed.binding);
                const CMeaning *c = import.target != nullptr ? meaning_in(*_module, *import.target, listed.name).c
                                                             : &c_meaning(*_module, listed.name);
                auto c_name = c != nullptr ? c_declared(*c) : std::nullopt;

                if (bound != _module->scope.imported.end() && bound->second.entry == &listed) {
                    const Symbol &sym = *bound->second.sym;
                    std::string to = target_of(declared_at(sym));
                    record("use", Ident{listed.name, listed.loc}, symbol_kind(sym), to);
                    record("use", Ident{listed.binding, listed.binding_loc}, symbol_kind(sym), to);
                } else if (c_name) {
                    record("use", Ident{listed.name, listed.loc}, c_name->first, c_target(*c_name->second, listed.name));
                }
            }
        }
    }

    /** A module import's path segments, then the name it binds, which `as` may give, to the imported module. */
    void import_path(const Import &import) {
        record("use", Ident{import.binding, import.binding_loc}, "namespace", path_uses(import.path, import.path_locs));
    }

    /**
     * Each segment of a module path, as a module name: to the module the path up to it names when the program loaded
     * one, else to none.
     *
     * @returns the last segment's target.
     */
    std::string path_uses(const std::vector<std::string> &path, const std::vector<Loc> &path_locs) {
        std::string name;
        std::string to;

        for (size_t i = 0; i < path_locs.size(); i++) {
            name += (i == 0 ? "" : "::") + path[i];
            const Module *module = loaded(name);
            to = module != nullptr ? target_of(module->file->path, 1, 1) : target_of(Loc{});
            record("use", Ident{path[i], path_locs[i]}, "namespace", to);
        }

        return to;
    }

    /**
     * Keep the `exportstmt` line of each export line, from its `export` to its `;`, with its path's places, and record
     * what it names: a module path's segments as an import path's, and each list entry's module name before `::`, then
     * the entry, to what it passes on (spec 2.2).
     */
    void export_lines() {
        for (const Export &line : _module->imports.exports) {
            bool path = !line.path.empty();
            std::string path_end = path ? fields_of(line.path_locs.back(), line.path.back().size()) : fields_of(Loc{});
            _sorted.push_back("exportstmt\t" + _module->file->path + '\t' + fields_of(line.loc) + '\t' +
                              fields_of(line.end) + '\t' + fields_of(path ? line.path_locs[0] : Loc{}) + '\t' +
                              path_end + '\t' + join_path(line.path, "::") + '\n');
            path_uses(line.path, line.path_locs);

            for (const ExportedName &entry : line.names) {
                exported_entry(entry);
            }
        }
    }

    /**
     * Keep, for each doc statement of the module (spec 2.8), a `span` line from its first `[` to after its `;` and a
     * `doc` line of its comment, both at its first entry's place, which no record targets; and for each entry a
     * `cdocentry` line, and a `use` record at its name, or its member's, to the C declaration the build has.
     */
    void c_doc_statements() {
        for (const CDoc &statement : _module->ast.c_docs) {
            std::string at = target_of(statement.entries[0].loc);
            _sorted.push_back(span_line(at, statement.loc, statement.end, statement.end.line));
            doc_line(at, statement.doc);

            for (const CDocEntry &entry : statement.entries) {
                const Ident &last = entry.member.name.empty() ? entry.name : entry.member;
                size_t length = last.loc.offset + last.name.size() - entry.loc.offset;
                _sorted.push_back("cdocentry\t" + target_of(entry.loc) + '\t' + std::to_string(length) + '\t' +
                                  c_doc_shape(entry) + '\n');

                if (entry.field != nullptr) {
                    record("use", entry.member, "property", c_place_target(entry.field->c_place), "", entry.tag->name());
                } else if (!entry.keyword.empty() && entry.member.name.empty() && entry.tag != nullptr) {
                    const char *kind = entry.tag->kind == TagKind::Enum ? "enum" : "struct";
                    record("use", entry.name, kind, c_place_target(entry.tag->c_place));
                } else if (entry.keyword.empty() && entry.member.name.empty() && entry.c_name != nullptr) {
                    const CName &c = *entry.c_name;
                    record("use", entry.name, c_kind(c, c.kind == CKind::Typedef), c_target(c, entry.name.name));
                }
            }
        }
    }

    /**
     * A `cdocentry` line's last two fields: for a C function, its named parameters, with `...` after them for a
     * variadic one, and its results, 0 or 1; for a function-like macro, its parameters so and `-`, as a call's type
     * depends on its arguments; `-` and `-` for anything else; `?` and `?` for an entry the build does not declare.
     */
    static std::string c_doc_shape(const CDocEntry &entry) {
        const CName *c = entry.keyword.empty() && entry.member.name.empty() ? entry.c_name : nullptr;
        const SemType *type = c != nullptr && c->kind == CKind::Function ? c->type : nullptr;

        if (!documented_place(entry)) {
            return "?\t?";
        }

        if (type != nullptr && type->kind == SemKind::Function) {
            std::string variadic = type->variadic ? "..." : "";

            return std::to_string(type->params.size()) + variadic + '\t' + (is_void(type->base) ? "0" : "1");
        }

        if (c != nullptr && c->function_like) {
            return std::to_string(c->params) + (c->variadic ? "..." : "") + "\t-";
        }

        return "-\t-";
    }

    /**
     * An export list entry's `m` as a module name, and its name to what it passes on: the one declaration `m::name`
     * names, else the C name the import's module passes on, or, for a bare entry no import gives, the module's own.
     */
    void exported_entry(const ExportedName &entry) {
        Ident qualifier{entry.qualifier, entry.qualifier_loc};
        qualifier_line(qualifier);
        module_use(qualifier);
        const Module *target = entry.import != nullptr ? entry.import->target : nullptr;
        bool own = entry.import == nullptr && owns(*_module, entry.name);
        NameMeaning found = target != nullptr ? meaning_in(*_module, *target, entry.name)
                            : own             ? NameMeaning{{}, &c_meaning(*_module, entry.name)}
                                              : NameMeaning{};
        auto c_name = found.c != nullptr ? c_declared(*found.c) : std::nullopt;

        if (const Symbol *sym = found.sym()) {
            record("use", Ident{entry.name, entry.loc}, symbol_kind(*sym), target_of(declared_at(*sym)));
        } else if (c_name) {
            record("use", Ident{entry.name, entry.loc}, c_name->first, c_target(*c_name->second, entry.name));
        }
    }

    /**
     * Keep the `importstmt` line of `import`, with the places an editor removes its entries by, and an `importentry`
     * line for each listed name and `*`: from its `import` to its `;`, with ends after their last byte.
     */
    void statement(const Import &import) {
        const std::string &file = _module->file->path;
        std::string head = fields_of(import.loc);
        bool path = !import.path.empty();
        std::string path_end = path ? fields_of(import.path_locs.back(), import.path.back().size()) : fields_of(Loc{});
        std::string list = fields_of(import.list_open) + '\t' + fields_of(import.list_close);
        _sorted.push_back("importstmt\t" + file + '\t' + head + '\t' + fields_of(path ? import.path_locs[0] : Loc{}) +
                          '\t' + path_end + '\t' + fields_of(import.binding_loc, import.binding.size()) + '\t' + list +
                          '\t' + fields_of(import.end) + '\t' + import.module_name() + '\t' + import.binding + '\n');

        for (const ImportedName &listed : import.names) {
            _sorted.push_back("importentry\t" + file + '\t' + head + '\t' + fields_of(listed.loc) + '\t' +
                              fields_of(listed.binding_loc, listed.binding.size()) + '\t' + listed.name + '\n');
        }

        if (import.is_wildcard) {
            _sorted.push_back("importentry\t" + file + '\t' + head + '\t' + fields_of(import.wildcard_loc) + '\t' +
                              fields_of(import.wildcard_loc, 1) + "\t*\n");
        }
    }

    /** A place's line and its column `bytes` after it as two fields, `0` and `0` for none. */
    static std::string fields_of(const Loc &loc, size_t bytes = 0) {
        return loc.file == nullptr ? "0\t0" : std::to_string(loc.line) + '\t' + std::to_string(loc.col + bytes);
    }

    /** The module the program loaded as `name` (`util::text`), or null. */
    const Module *loaded(const std::string &name) const {
        auto found =
            std::ranges::find_if(_program.modules, [&name](const auto &module) { return module->name == name; });

        return found != _program.modules.end() ? found->get() : nullptr;
    }

    /**
     * Every declaration: of tags, fields, enumerators, traits, functions, variables, typedefs and parameters; a typed
     * discard declares nothing (spec 6.3).
     */
    void declarations() {
        // The name each struct's or union's fields are reached by: its own, or, for an anonymous one, the typedef's that
        // names it, and for one with no declarator in another, whose fields are the other's (C23 6.7.3.2), the other's.
        std::unordered_map<const TagDecl *, std::string> reached;
        auto reach = [&reached](auto &self, const TagDecl &tag, const std::string &name) -> void {
            reached[&tag] = name;

            for (const DeclGroup *group : tag.members) {
                if (group->decls.empty() && group->base != nullptr && group->base->tag != nullptr &&
                    !group->base->tag->has_name()) {
                    self(self, *group->base->tag, name);
                }
            }
        };

        for (const DeclGroup &group : _module->ast.all<DeclGroup>()) {
            if (group.base != nullptr && group.base->tag != nullptr && (group.storage & STORAGE_TYPEDEF) != 0 &&
                !group.base->tag->has_name() && !group.decls.empty()) {
                reach(reach, *group.base->tag, group.decls[0]->name.name);
            }
        }

        for (const TagDecl &tag : _module->ast.all<TagDecl>()) {
            if (tag.has_name()) {
                reach(reach, tag, tag.name.segments.back().name);
            }
        }

        for (const TagDecl &tag : _module->ast.all<TagDecl>()) {
            const Ident *name = tag.has_name() ? &tag.name.segments.back() : nullptr;

            if (tag.has_body && name != nullptr) {
                declare(*name, tag.kind == TagKind::Enum ? "enum" : "struct", tag.name.sym);
                span(*name, tag.loc, tag.signature_end, tag.body_end.line);
            }

            for (const DeclGroup *group : tag.members) {
                for (const Decl *decl : group->decls) {
                    declare(decl->name, "property", nullptr, decl->sem, reached[&tag]);
                }
            }

            for (const Enumerator &value : tag.enumerators) {
                declare(value.name, "enumMember", value.sym);
                span(value.name, value.name.loc, value.end, value.end.line);
                value_line(value, name);
            }
        }

        for (const TraitDecl &trait : _module->ast.all<TraitDecl>()) {
            declare(trait.name, "interface", trait.sym);
            span(trait.name, trait.loc, trait.signature_end, trait.end_loc.line);

            for (const DeclGroup *group : trait.items) {
                for (const Decl *decl : group->decls) {
                    declare(decl->name, decl->has_self ? "method" : "function", nullptr, decl->sem, trait.name.name);
                }
            }
        }

        std::set<const Decl *> discards;  // the typed discards, `T _`, which declare nothing (spec 6.3)

        for (const Stmt &stmt : _module->ast.all<Stmt>()) {
            for (const DeclGroup *element : stmt.elements) {
                if (element != nullptr && is_typed_discard(*element)) {
                    discards.insert(element->decls.front());
                }
            }
        }

        for (const Decl &decl : _module->ast.all<Decl>()) {
            if (discards.contains(&decl)) {
                continue;
            }

            bool is_typedef = decl.group != nullptr && (decl.group->storage & STORAGE_TYPEDEF) != 0;
            const char *kind =
                is_typedef ? "type" : decl.has_self ? "method" : decl.is_function() ? "function" : "variable";
            declare(decl.name, kind, decl.sym, decl.sem);
            type_line(decl.name, type_target(decl.type, decl.sem));

            if (is_typedef && spells(decl.name)) {
                number_line(target_of(decl.name.loc), "", decl.sem);
            }

            bool exported = find_attribute(decl.attrs, "export") != nullptr ||
                            (decl.group != nullptr && find_attribute(decl.group->attrs, "export") != nullptr);

            if (exported && decl.sym != nullptr && spells(decl.name)) {
                _sorted.push_back("exported\t" + target_of(decl.name.loc) + '\t' + decl.sym->c_name + '\n');
            }

            if (decl.group != nullptr && decl.end_loc.file != nullptr) {
                span(decl.name, decl.group->loc, decl.signature_end, decl.end_loc.line);
            }
        }

        _module->ast.each_type_param_list([this](const std::vector<TypeParam> &params) { type_params(params); });
        type_param_docs();

        for (const ImplDecl &impl : _module->ast.all<ImplDecl>()) {
            impl_head(impl);
            path(impl.trait, nullptr, true);
        }

        for (const Type &type : _module->ast.all<Type>()) {
            for (const Param &param : type.params) {
                declare(param.name, "parameter", nullptr, param.sem);
                type_line(param.name, type_target(param.type, param.sem));

                if (param.loc.file != nullptr) {
                    span(param.name, param.loc, after(param.name), param.name.loc.line);
                }
            }

            declare(type.va_param.name, "parameter", nullptr, type.va_param.sem);
        }
    }

    /**
     * Keep the `impl` line of `impl`: where its head is (head_place), where its trait is, and `type`, where the type it
     * is on is declared (impl_type_place); and a `span` line at its head, from its `impl` to its `{`.
     */
    void impl_line(const ImplInfo &impl, const std::string &type) {
        const ImplDecl &decl = *impl.decl;
        const Loc trait = impl.trait != nullptr ? declared_at(*impl.trait) : Loc{};
        std::string at = head_place(impl);
        _sorted.push_back("impl\t" + at + '\t' + target_of(trait) + '\t' + type + '\n');
        _sorted.push_back(span_line(at, decl.loc, decl.signature_end, decl.end_loc.line));
    }

    /** Where an impl's head is, as a target: its last name segment, else its `impl` keyword (`impl int`). */
    static std::string head_place(const ImplInfo &impl) {
        return target_of(head_loc(*impl.decl));
    }

    /** The place head_place spells, of `impl`. */
    static const Loc &head_loc(const ImplDecl &impl) {
        return impl.target.segments.empty() ? impl.loc : impl.target.segments.back().loc;
    }

    /**
     * Keep an `alias` line at the head of each impl a type has and at each of its functions (functions_of), for each
     * typedef that names the type (typedef_names): the impls a method call and `T::f` search, each line ending in `1`
     * where the impl applies to the type, its bounds met (impl_applies), else `0`.
     */
    void alias_lines() {
        for (const auto &[type, to, name] : typedef_names()) {
            const TypeFunctions &functions = functions_of(_program.impls, type);
            // The structured bindings captured by init-captures, which the static analyzer follows.
            auto alias = [&, of = type, &typedef_at = to, &spelled = name](const std::string &at,
                                                                           const ImplInfo &impl) {
                bool applies = impl_applies(_program.impls, _program.types, impl, of);
                _sorted.push_back("alias\t" + at + '\t' + typedef_at + '\t' + spelled + trait_part(impl) +
                                  (applies ? "\t1\n" : "\t0\n"));
            };

            for (const ImplInfo *impl : functions.impls) {
                alias(head_place(*impl), *impl);
            }

            for (const Symbol *function : functions.every_function()) {
                alias(target_of(function->loc), *function->impl);
                unreached_lines(type, functions, *function, to);
            }
        }
    }

    /**
     * What the call `x.name()` or `T::name()` that a module writes does with one of a type's impl functions (spec 3.4,
     * 3.5): OutOfScope, the module cannot call the function's impl; Reached, the call reaches it; Ambiguous, the call
     * is ambiguous, the function among its candidates; Shadowed, the call reaches another function of the name and
     * kind, or, for a method, the field or swizzle of the name, which comes first.
     */
    enum class Reach : uint8_t { OutOfScope, Reached, Ambiguous, Shadowed };

    /**
     * What the call of `function`'s name and kind on `type`, whose impl functions are `functions`, that `module` writes
     * does with `function` (Reach): `lookup_impl_function`, which the checker's `x.m()` and `T::f` ask, and for a
     * method `reads_field`.
     */
    static Reach reach(const SemType *type, const TypeFunctions &functions, const Symbol &function,
                       const Module &module) {
        if (!impl_in_scope(module, *function.impl->module)) {
            return Reach::OutOfScope;
        }

        bool method = function.decl->has_self;
        ImplLookup found = lookup_impl_function(functions, function.name, module,
                                                method ? ImplFunctionKind::Method : ImplFunctionKind::Static);

        if ((method && reads_field(type, function.name)) ||
            (found.outcome == ImplLookup::Outcome::Found && found.function != &function)) {
            return Reach::Shadowed;
        }

        return found.outcome == ImplLookup::Outcome::Ambiguous ? Reach::Ambiguous : Reach::Reached;
    }

    /**
     * Keep an `unreached` line for each module that can call `function`, a function of `type`'s impls (spec 3.5), where
     * the call through `to`, a module's own typedef of `type` (_own_typedefs), whose hover reads these lines, does not
     * reach it (spec 3.4): where reach finds it shadowed, by another function of the name and kind or by a field or
     * swizzle, or the call ambiguous.
     */
    void unreached_lines(const SemType *type, const TypeFunctions &functions, const Symbol &function,
                         const std::string &to) {
        if (!_own_typedefs.contains(to)) {
            return;
        }

        for (const auto &module : _program.modules) {
            Reach reached = reach(type, functions, function, *module);

            if (reached == Reach::Ambiguous || reached == Reach::Shadowed) {
                _sorted.push_back("unreached\t" + module->file->path + '\t' + target_of(function.loc) + '\t' + to +
                                  '\n');
            }
        }
    }

    /** `::` and the name of an impl's trait, or empty for an inherent impl. */
    static std::string trait_part(const ImplInfo &impl) {
        return impl.trait != nullptr ? "::" + impl.trait->name : "";
    }

    /**
     * An impl as its functions' `top` lines name it: its type, `Point`, or for a type with no declaration of its own the
     * type in full (in_full), `float<3>` or `struct geo::Box<struct geo::P>`, then `::` and its trait.
     */
    static std::string impl_spelling(const ImplInfo &impl) {
        const Symbol &type = *impl.type;

        return (type.type != nullptr ? in_full(type.type) : type.name) + trait_part(impl);
    }

    /**
     * A type as the index's containers, `alias` lines and `cove query`'s answers name it, the same in every build: as
     * described, but an instance with every module path, `struct geo::Box<struct geo::P>`.
     */
    static std::string in_full(const SemType *type) {
        return describe_type(type, [](const Symbol &) { return true; });
    }

    /**
     * The type of impl function `function` as `type` has it, a generic impl's parameters bound (impl_arguments), or
     * null where the impl does not decide its parameters for `type` (spec 8.6), whose functions get no line.
     */
    const SemType *function_type(const SemType *type, const Symbol &function) {
        std::optional<std::vector<const SemType *>> arguments =
            impl_arguments(_program.impls, _program.types, *function.impl, type);

        if (!arguments) {
            return nullptr;
        }

        return _program.types.substitute(function.decl->sem, bind_function_type_args(function, *arguments));
    }

    /**
     * A `static` line at `to`, the place of a name written before `::`, for impl function `function` typed `type`,
     * ending in whether its impl applies.
     */
    std::string static_line(const std::string &to, const Symbol &function, const SemType *type, bool applies) const {
        return "static\t" + to + '\t' + function.name + '\t' + target_of(function.loc) + '\t' + described(type) +
               (applies ? "\t1\n" : "\t0\n");
    }

    /**
     * Keep a `static` line at `to`, the place of a segment before `::`, in the module being written, for `type`, the
     * type that segment names (Qualifier::type): for each static function name, the function `T::f` reaches from that
     * module, or each candidate where the call is ambiguous there (reach), each line ending in whether its impl applies
     * (impl_applies): what completion offers after `T::`.
     */
    void statics_at(const std::string &to, const SemType *type) {
        const TypeFunctions &functions = functions_of(_program.impls, type);

        for (const Symbol *function : functions.every_function()) {
            Reach reached = function->decl->has_self ? Reach::OutOfScope : reach(type, functions, *function, *_module);

            const SemType *typed = reached == Reach::Reached || reached == Reach::Ambiguous
                                       ? function_type(type, *function)
                                       : nullptr;

            if (typed != nullptr) {
                bool applies = impl_applies(_program.impls, _program.types, *function->impl, type);
                _sorted.push_back(static_line(to, *function, typed, applies));
            }
        }
    }

    /**
     * The typedefs that name each type impls can be on, as `T::f` takes them (spec 3.4): each type, the typedef's place
     * as a target and its name. They are every module's own Cove typedefs, the C typedefs its `import c` lines make
     * visible, the own spelling of each instance the generated C defines (Program::instances) or another line spells
     * (_spelled_instances), `struct Pair<int>`, at its generic struct's place, but for an instance over a type
     * parameter, which is no one type, as each impl's or function's `Box<T>` spells alike, and each family's `float`
     * and `double` members' own spellings, `double<3>`, at NO_TARGET (spec 8.6). Notes the places of the Cove typedefs
     * in _own_typedefs, and keeps a `spelling` line for each such instance: its spelling and its spelling with every
     * module path, which `cove query` reads. An instance a walk made on its way to spec 8.5's limit is neither, so no
     * line spells it in full, 2^32 parts for a doubling one.
     */
    std::set<std::tuple<const SemType *, std::string, std::string>> typedef_names() {
        std::set<std::tuple<const SemType *, std::string, std::string>> names;
        TypeTable &types = _program.types;
        // Taken now: the spelling lines below describe instances too (described).
        std::unordered_set<const TagInfo *> listed(_spelled_instances.begin(), _spelled_instances.end());
        listed.insert(_program.instances.begin(), _program.instances.end());

        for (TagInfo &tag : types.tags()) {
            if (listed.contains(&tag) && !tag.type_args.empty() && std::ranges::none_of(tag.type_args, holds_param)) {
                const SemType *type = types.tag_type(tag);
                std::string full = in_full(type);
                names.emplace(type, impl_type_place(*tag.sym), full);
                _sorted.push_back("spelling\t" + described(type) + '\t' + full + '\n');
            }
        }

        for (const Family &family : _program.impls.families | std::views::values) {
            for (BuiltinKind lane : {BuiltinKind::Float, BuiltinKind::Double}) {
                const SemType *member = owner_instance(types, family.symbol, {types.builtin(lane)});
                names.emplace(member, NO_TARGET, described(member));
            }
        }

        for (const auto &module : _program.modules) {
            for (const auto &[name, sym] : module->scope.symbols) {
                if (sym->kind == SymbolKind::Typedef) {
                    _own_typedefs.insert(target_of(declared_at(*sym)));
                    names.emplace(sym->decl->sem, target_of(declared_at(*sym)), name);
                }
            }

            // Each visible typedef is some module's own, or the command line's, which the entry gives.
            for (std::string_view key : c_keys(*module, module.get() != _program.entry)) {
                std::string name(key);
                const CName *c = is_tag_key(key) ? nullptr : c_meaning(*module, name).used(true, false);

                if (c != nullptr && c->kind == CKind::Typedef && c->type != nullptr) {
                    names.emplace(c->type, target_of(c->file, c->line, c->col), name);
                }
            }
        }

        return names;
    }

    /**
     * Where the struct, union or enum an impl is on is declared, through pointers and typedefs (spec 3.7, 3.8, 8.6):
     * for a generic impl or an instance's, the generic struct; NO_TARGET for a built-in type.
     */
    std::string impl_type_place(const Symbol &type) {
        const SemType *sem = owner_type(_program.types, type);

        for (; sem->kind == SemKind::Pointer; sem = sem->base) {
        }

        return sem->kind == SemKind::Tag ? tag_target(*sem->tag) : NO_TARGET;
    }

    /**
     * Where the type a declaration is declared with is declared, through pointers, arrays and a function's result: the
     * declaration a written type name names, else for a struct, union or enum, as `auto` or `typeof` give one, its
     * tag's; NO_TARGET for any other type.
     */
    std::string type_target(const Type *type, const SemType *sem) {
        for (; type != nullptr && type->base != nullptr && is_derived(type->kind); type = type->base) {
        }

        // A name whose declaration has no place, as a C typedef libclang gives no file, has its checked type's.
        std::string named = type != nullptr && type->kind == TypeKind::Named ? name_target(type->name, true).second
                                                                             : NO_TARGET;

        if (named != NO_TARGET) {
            return named;
        }

        for (; sem != nullptr && sem->base != nullptr && is_derived_type(*sem); sem = sem->base) {
        }

        return sem != nullptr && sem->kind == SemKind::Tag ? tag_target(*sem->tag) : NO_TARGET;
    }

    /** Whether a checked type is a pointer, an array or a function, whose base the walk to a declaration follows. */
    static bool is_derived_type(const SemType &type) {
        return type.kind == SemKind::Pointer || type.kind == SemKind::Array || type.kind == SemKind::Function;
    }

    /**
     * Keep a `type` line from the declaration of `name` to `to`, the declaration of its type, unless that is none; at
     * the name's place in the module's file, also where it is not spelled, as `self` at its method's `(`, which its
     * uses target.
     */
    void type_line(const Ident &name, const std::string &to) {
        if (to != NO_TARGET && name.loc.file == _module->file.get()) {
            _sorted.push_back("type\t" + target_of(name.loc) + '\t' + to + '\n');
        }
    }

    /**
     * Keep a `span` line of the declaration of `name`, from `first`, its first token, to `signature_end`, the place
     * after its signature, and its last line; and the lines its doc comment is looked for by.
     */
    void span(const Ident &name, const Loc &first, const Loc &signature_end, uint32_t last) {
        if (spells(name)) {
            _sorted.push_back(span_line(target_of(name.loc), first, signature_end, last));
            _docs[target_of(name.loc)] = {first.line, first.col, signature_end.line};
        }
    }

    /** The `span` line of `sym`, a symbol of the module, from its declaration (span). */
    void symbol_span(const Symbol &sym) {
        if (const Decl *decl = sym.decl; decl != nullptr && decl->group != nullptr && decl->end_loc.file != nullptr) {
            span(decl->name, decl->group->loc, decl->signature_end, decl->end_loc.line);
        } else if (const TagDecl *tag = sym.tag_def; tag != nullptr && tag->has_name()) {
            span(tag->name.segments.back(), tag->loc, tag->signature_end, tag->body_end.line);
        } else if (const TraitDecl *trait = sym.trait_def; trait != nullptr) {
            span(trait->name, trait->loc, trait->signature_end, trait->end_loc.line);
        } else if (const Enumerator *value = sym.enumerator; value != nullptr) {
            span(value->name, value->name.loc, value->end, value->end.line);
        }
    }

    /** A `span` line at `to`: the first line, the signature's last, the last, then the two columns. */
    static std::string span_line(const std::string &to, const Loc &first, const Loc &signature_end, uint32_t last) {
        return "span\t" + to + '\t' + std::to_string(first.line) + '\t' + std::to_string(signature_end.line) + '\t' +
               std::to_string(last) + '\t' + std::to_string(first.col) + '\t' + std::to_string(signature_end.col) +
               '\n';
    }

    /** The place just after `name`, on its line. */
    static Loc after(const Ident &name) {
        Loc end = name.loc;
        end.col += static_cast<uint32_t>(name.name.size());

        return end;
    }

    /**
     * Write a `doc` line for each declaration of `_docs` whose doc comment the module's file has (doc_comment), a
     * comment documenting only the declaration that starts first of those it is found for, as a one-line enum's and
     * not its enumerators'; and one for its module doc comment at its file's line 1, column 1, the place a use of its
     * name targets.
     */
    void docs() {
        std::vector<std::pair<std::tuple<uint32_t, uint32_t, uint32_t>, std::string>> starts;
        std::set<std::pair<uint32_t, uint32_t>> given;  // the doc comments written, by their start

        for (const auto &[to, lines] : _docs) {
            starts.emplace_back(lines, to);
        }

        std::ranges::sort(starts);  // by the first token's line and column

        for (const auto &[lines, to] : starts) {
            TextRange doc = doc_comment(_module->comments, std::get<0>(lines), std::get<2>(lines));

            if (given.emplace(doc.line, doc.col).second) {
                doc_line(to, doc);
            }
        }

        _docs.clear();
        doc_line(target_of(_module->file->path, 1, 1), _module->doc);
    }

    /**
     * Keep a `value` line for a Cove enumerator: its place, the place of its enum's name, `enum_name`, or none for an
     * anonymous enum, then its value in decimal and nothing, or `-` and why Cove cannot tell it.
     */
    void value_line(const Enumerator &enumerator, const Ident *enum_name) {
        auto found = _program.enumerator_values.find(&enumerator);

        if (found == _program.enumerator_values.end() || !spells(enumerator.name)) {
            return;
        }

        _sorted.push_back("value\t" + target_of(enumerator.name.loc) + '\t' +
                          (enum_name != nullptr ? target_of(enum_name->loc) : NO_TARGET) + '\t' + found->second + '\n');
    }

    /** Keep a `doc` line for the declaration at `to`, with its doc comment's range, unless it has none. */
    void doc_line(const std::string &to, const TextRange &doc) {
        if (doc.line != 0) {
            _sorted.push_back("doc\t" + to + '\t' + std::to_string(doc.line) + '\t' + std::to_string(doc.col) + '\t' +
                              std::to_string(doc.end_line) + '\t' + std::to_string(doc.end_col) + '\n');
        }
    }

    /** An impl's head: its module segment, then its last segment to head_target's declaration. */
    void impl_head(const ImplDecl &impl) {
        const NamePath &head = impl.target;

        if (head.segments.empty()) {
            return;
        }

        module_use(head.c_module);  // `m` of `impl m::ctype`, which resolution dropped
        qualifier_line(head.c_module);
        qualifiers(head);
        auto [kind, to] = head_target(impl);

        if (to != NO_TARGET) {
            record("use", head.segments.back(), kind, to);
        }
    }

    /**
     * What an impl's head names, which `Self` names in it too, as an index kind and a target, once per impl: the
     * declaration its name names as written (ImplDecl::head), a typedef or an instance's generic too; a C typedef by
     * its header place; the C struct of `impl struct X`; for a head written as a type (`impl box_t *`, `impl struct tm
     * *`, `impl int`), the declaration it names through pointers, by its spelling or else its type (type_target),
     * none for a built-in type.
     */
    std::pair<const char *, std::string> head_target(const ImplDecl &impl) {
        auto known = _heads.find(&impl);

        if (known != _heads.end()) {
            return known->second;
        }

        const NamePath &head = impl.target;
        std::pair<const char *, std::string> found{"type", NO_TARGET};

        if (impl.type != nullptr) {
            found.second = type_target(impl.type, head.sym != nullptr ? head.sym->type : nullptr);
        } else if (impl.head != nullptr && impl.head->module != nullptr) {
            found = {symbol_kind(*impl.head), target_of(declared_at(*impl.head))};
        } else if (head.c_decl != nullptr) {
            found = {"type", c_target(*head.c_decl, head.segments.back().name)};
        } else if (impl.target_is_tag && head.sym != nullptr) {
            found = {"struct", impl_type_place(*head.sym)};
        }

        return _heads.emplace(&impl, found).first->second;
    }

    /**
     * Keep the `typeparam` lines of the module's functions, types, traits and generic impls: each type parameter's to
     * its own declaration, and an impl's to the struct's or the trait's too (impl_param_docs). A generic impl gets the
     * lines its doc comment is looked for by, which start before its type parameters'.
     */
    void type_param_docs() {
        for (const Decl &decl : _module->ast.all<Decl>()) {
            own_type_params(decl.type_params, decl.name.loc);
        }

        for (const TagDecl &tag : _module->ast.all<TagDecl>()) {
            if (tag.has_name()) {
                own_type_params(tag.type_params, tag.name.segments.back().loc);
            }
        }

        for (const TraitDecl &trait : _module->ast.all<TraitDecl>()) {
            own_type_params(trait.type_params, trait.name.loc);
        }

        for (const ImplDecl &impl : _module->ast.all<ImplDecl>()) {
            if (!impl.type_params.empty()) {
                own_type_params(impl.type_params, head_loc(impl));
                impl_param_docs(impl);
                _docs[target_of(head_loc(impl))] = {impl.loc.line, impl.loc.col, impl.signature_end.line};
            }
        }
    }

    /** Keep the `typeparam` line of each of `params` to its own declaration, that of the name at `owner`. */
    void own_type_params(const std::vector<TypeParam> &params, const Loc &owner) {
        for (const TypeParam &param : params) {
            type_param_line(param, owner, param);
        }
    }

    /**
     * Keep the `typeparam` line of each type parameter of `impl` that another declaration describes: the struct's at
     * its position, as spec 8.6 has an impl name the struct's in order; of a later one, or one of an impl on no generic
     * struct, the trait's that it is the type argument for, of the impl's trait, else of the first bound.
     */
    void impl_param_docs(const ImplDecl &impl) {
        const std::vector<TypeParam> *owned = impl.target.sym != nullptr ? impl.target.sym->type_params() : nullptr;
        std::vector<const NamePath *> traits{&impl.trait};

        for (const TypeParam &param : impl.type_params) {
            std::ranges::transform(param.bounds, std::back_inserter(traits), [](const NamePath &b) { return &b; });
        }

        for (size_t i = 0; i < impl.type_params.size(); i++) {
            const TypeParam &param = impl.type_params[i];

            if (owned != nullptr && i < owned->size()) {
                type_param_line(param, impl.target.sym->tag_def->name.segments.back().loc, (*owned)[i]);
                continue;
            }

            for (const NamePath *trait : traits) {
                const std::vector<const SemType *> &args = trait->type_arg_types;
                auto n = static_cast<size_t>(std::ranges::find(args, _program.types.type_param(param)) - args.begin());
                const TraitDecl *decl = trait->sym != nullptr ? trait->sym->trait_def : nullptr;

                if (n < args.size() && decl != nullptr && n < decl->type_params.size()) {
                    type_param_line(param, decl->name.loc, decl->type_params[n]);
                    break;
                }
            }
        }
    }

    /** Keep the `typeparam` line of each type parameter of `function`, a trait impl's, to that of the trait's. */
    void inherited_type_params(const Symbol &function, const Decl &declared) {
        const std::vector<TypeParam> *params = function.type_params();

        for (size_t i = 0; params != nullptr && i < std::min(params->size(), declared.type_params.size()); i++) {
            type_param_line((*params)[i], declared.name.loc, declared.type_params[i]);
        }
    }

    /** Keep a `typeparam` line: `param`, then `described`, the one the doc comment of the name at `owner` describes. */
    void type_param_line(const TypeParam &param, const Loc &owner, const TypeParam &described) {
        _sorted.push_back("typeparam\t" + target_of(param.name.loc) + '\t' + target_of(owner) + '\t' +
                          target_of(described.name.loc) + '\n');
    }

    /** Type parameters, and the traits their bounds name. */
    void type_params(const std::vector<TypeParam> &params) {
        for (const TypeParam &param : params) {
            declare(param.name, "typeParameter", nullptr);

            for (const NamePath &bound : param.bounds) {
                path(bound, nullptr, true);
            }
        }
    }

    /**
     * Declare `name`: with `sym`, a module-level symbol or impl function, which an outline shows, at the symbol's
     * place (a function's first declaration), with a function's or a typedef's type, `type`, as its detail and an
     * impl function's impl as its container; else at its own place, with `type`, its declared type, as its detail, and
     * `container`, a field's struct or union or a trait function's trait.
     */
    void declare(const Ident &name, const char *kind, const Symbol *sym, const SemType *type = nullptr,
                 const std::string &container = "") {
        if (spells(name)) {
            _docs.try_emplace(target_of(name.loc), name.loc.line, name.loc.col, name.loc.line);
        }

        if (sym == nullptr) {
            record("decl", name, kind, target_of(name.loc), described(type), container);

            return;
        }

        std::string impl = sym->impl != nullptr ? impl_spelling(*sym->impl) : "";
        std::string detail =
            sym->kind == SymbolKind::Function || sym->kind == SymbolKind::Typedef ? described(type) : "";
        record("top", name, symbol_kind(*sym), target_of(declared_at(*sym)), detail, impl);
    }

    /**
     * Fill `_access` with how each name of an expression is used (docs/build/editor-index.md, The editor index): an
     * argument of a function-like macro's call, as its expansion uses it (macro_arguments), then the name a store
     * writes, a designator or a named argument's name, then a call's callee, then the operand of `&`, after
     * parentheses, a name's last segment or a member's name; then every other name of an expression, which is read.
     */
    void accesses() {
        _access.clear();
        auto mark = [this](const Expr *expr, const char *access) {
            expr = expr != nullptr ? strip_parens(expr) : nullptr;
            bool named = expr != nullptr && expr->kind == ExprKind::Name && !expr->name.segments.empty();
            const Ident *name = named                                               ? &expr->name.segments.back()
                                : expr != nullptr && expr->kind == ExprKind::Member ? &expr->member
                                                                                    : nullptr;

            if (name != nullptr) {
                _access.try_emplace(name->loc.offset, access);
            }
        };
        const auto &exprs = _module->ast.all<Expr>();

        for (const Expr &e : exprs) {
            if (is_macro_call(e)) {
                macro_arguments(e, mark);
            }
        }

        std::ranges::for_each(exprs, [&](const Expr &e) { mark(written_operand(e), "write"); });

        for (const Initializer &init : _module->ast.all<Initializer>()) {
            for (const InitItem &item : init.items) {
                std::ranges::for_each(item.designators, [this](const Designator &d) {
                    if (d.is_field) {
                        _access.try_emplace(d.field.loc.offset, "write");
                    }
                });
            }
        }

        // A named argument gives its parameter a value, as a designator gives a field one (spec 7.16).
        for (const Expr &e : exprs) {
            std::ranges::for_each(e.arg_names, [this](const ArgName &named) {
                _access.try_emplace(named.name.loc.offset, "write");
            });
        }

        std::ranges::for_each(exprs, [&](const Expr &e) {
            mark(e.kind == ExprKind::Call ? callee_of(e.lhs) : nullptr, "call");
        });
        std::ranges::for_each(exprs, [&](const Expr &e) {
            mark(e.kind == ExprKind::Unary && e.op == "&" ? e.lhs : nullptr, "address");
        });
        std::ranges::for_each(exprs, [&](const Expr &e) { mark(&e, "read"); });
    }

    /** True if `e` calls a function-like macro by its name. */
    static bool is_macro_call(const Expr &e) {
        bool named = e.kind == ExprKind::Call && e.lhs != nullptr && e.lhs->kind == ExprKind::Name;

        return named && e.lhs->name.c_decl != nullptr && e.lhs->name.c_decl->function_like;
    }

    /**
     * Mark each argument of `call`, a function-like macro's, that C looks up as a value, as its expansion uses it where
     * libclang reads the call's question (MacroAnswer::accesses), as that use would at its place: a write or the
     * address taken marks the argument, a call its callee, a read nothing, which the other rules then decide; and
     * `macro`, not known, where the answer does not tell.
     */
    template <typename Mark> void macro_arguments(const Expr &call, const Mark &mark) {
        const std::string none;
        const std::string &accesses = call.macro_answer != nullptr ? call.macro_answer->accesses : none;

        for (size_t i = 0; i < call.args.size(); i++) {
            const Expr *arg = call.args[i];
            MacroRole::Kind role = arg->macro_role.kind;
            char access = i < accesses.size() ? accesses[i] : '?';

            if (role != MacroRole::Value && role != MacroRole::Unknown) {
                continue;  // a type, a member or a name C does not look up is no value
            }

            if (access == 'w' || access == 'a') {
                mark(arg, access == 'w' ? "write" : "address");
            } else if (access == 'c') {
                mark(callee_of(arg), "call");
            } else if (access != 'r') {
                mark(arg, "macro");
            }
        }
    }

    /**
     * The expression a call calls, after parentheses, each `*` and each subscript's array or pointer operand, as
     * `(*fp)(1)`, `(**pp)(1)` and `fps[0](1)` call `fp`, `pp` and `fps` (C23 6.5.3.2, 6.5.4.2).
     */
    static const Expr *callee_of(const Expr *callee) {
        auto indexed = [](const Expr *operand) {
            const SemType *type = operand != nullptr ? operand->sem : nullptr;

            return type != nullptr && (type->kind == SemKind::Array || type->kind == SemKind::Pointer);
        };

        while (callee != nullptr) {
            callee = strip_parens(callee);
            bool deref = callee->kind == ExprKind::Unary && callee->op == "*";
            bool subscript = callee->kind == ExprKind::Index;

            if (!deref && !(subscript && (indexed(callee->lhs) || indexed(callee->rhs)))) {
                return callee;
            }

            callee = deref || indexed(callee->lhs) ? callee->lhs : callee->rhs;
        }

        return nullptr;
    }

    /**
     * Keep a `callable` line for the declaration at `to`, a value a use names, when `type`, its type, reaches a
     * function through arrays and pointers, so that `cove query callers` lists the uses of what can be called by its
     * type, not its kind.
     */
    void callable_line(const std::string &to, const SemType *type) {
        const SemType *reached = type;

        for (; reached != nullptr && (reached->kind == SemKind::Pointer || reached->kind == SemKind::Array);
             reached = reached->base) {
        }

        if (to != NO_TARGET && reached != type && reached != nullptr && reached->kind == SemKind::Function) {
            _sorted.push_back("callable\t" + to + '\n');
        }
    }

    /**
     * Keep a `designates` line from the use `name` of `c`, of type `type`, when `c` is an object-like macro whose value
     * designates a function in the module's C file, to that function, with its name, so that the use is a use of the
     * function (`#define cb real`). Its value is of function type and its replacement list names one identifier
     * (CName::uses, keywords included), so it is that name under parentheses or `*`, as `(real)`, not `(*hook)`, a
     * cast or `_Generic`; the name is followed through object-like macros as the C compiler rescans the expansion, a
     * macro's own name in it left as it is, to a function, none where a function-like macro has its name, at a call,
     * which the macro takes (C23 6.10.4), and at a read alike. The line is the use's, as another module's C file may
     * give the expansion another meaning.
     */
    void designates_line(const Ident &name, const CName *c, const SemType *type) {
        bool object_like = c != nullptr && c->kind == CKind::Macro && !c->function_like;

        if (!spells(name) || !object_like || type == nullptr || type->kind != SemKind::Function) {
            return;
        }

        std::set<std::string> expanding{name.name};  // the macros the expansion is in, whose names it leaves

        for (const CName *macro = c; macro->uses.size() == 1;) {
            const std::string &next = macro->uses[0];
            macro = expanding.contains(next) ? nullptr : c_meaning(*_module, next).macro.name;

            if (macro != nullptr && macro->function_like) {
                return;
            }

            if (macro == nullptr) {
                function_line(name, next);
                return;
            }

            expanding.insert(next);
        }
    }

    /** The `designates` line from the use `name` to the function `key` of the module's C file, if it is one. */
    void function_line(const Ident &name, const std::string &key) {
        const CName *value = c_meaning(*_module, key).value.name;
        std::string to = value != nullptr && value->kind == CKind::Function ? c_target(*value, key) : NO_TARGET;

        if (to != NO_TARGET) {
            _sorted.push_back("designates\t" + target_of(name.loc) + '\t' + to + '\t' + key + '\n');
        }
    }

    /** Names in types, calls, expressions and designators, and tags named without a body. */
    void uses() {
        // Calls first: the name a method call calls is the method's, which no other record may take.
        for (const Expr &expr : _module->ast.all<Expr>()) {
            if (expr.kind == ExprKind::Call && expr.lhs != nullptr) {
                callee(expr, *expr.lhs);
            }
        }

        for (const Type &type : _module->ast.all<Type>()) {
            if (type.kind == TypeKind::Named || type.kind == TypeKind::Macro) {
                path(type.name, nullptr, type.kind == TypeKind::Named);
            }
        }

        // A C tag named without a body, `struct tm`, to where its header declares it, before `path` finds no target.
        for (const TagDecl &tag : _module->ast.all<TagDecl>()) {
            const NamePath &name = tag.name;
            bool bare = !tag.has_body && tag.has_name() && name.sym == nullptr && name.local == LocalRef{};
            const TagInfo *c_tag = !bare                   ? nullptr
                                   : name.c_tag != nullptr ? name.c_tag
                                                           : _program.types.find_c_tag(tag.kind, name.segments[0].name);

            if (c_tag != nullptr) {
                const char *kind = tag.kind == TagKind::Enum ? "enum" : "struct";
                record("use", name.segments[0], kind, c_place_target(c_tag->c_place));
            }

            path(name, nullptr, true);
        }

        for (const Expr &expr : _module->ast.all<Expr>()) {
            // A name printing has not settled names the macro or the declaration it hides, which the index cannot tell
            // apart, unless the macro hides none (settle_expansion).
            bool told = !expr.name.printing_settles || expr.name.c_hidden == nullptr ||
                        (expr.uses & (Called | Bare)) != 0;

            if (expr.kind == ExprKind::Name && told) {
                path(expr.name, expr.sem, false);
            } else if (expr.kind == ExprKind::Member) {
                field(expr.member, expr.field);
            } else if (expr.kind == ExprKind::Binary && expr.bound_trait != nullptr) {
                operator_call(expr);
            }

            for (const ArgName &named : expr.arg_names) {
                if (named.param != nullptr) {
                    record("use", named.name, "parameter", target_of(named.param->name.loc), described(named.type));
                }
            }
        }

        for (const Initializer &init : _module->ast.all<Initializer>()) {
            for (const InitItem &item : init.items) {
                for (const Designator &designator : item.designators) {
                    field(designator.field, designator.named_field);
                }
            }
        }
    }

    /**
     * For a C member, the name of the struct or union whose fields hold it, as its `cdoc` line names it (c_doc_key);
     * empty for a Cove field.
     */
    std::string owner_of(const Field &field) {
        if (_owners.empty()) {
            for (const TagInfo &tag : _program.types.tags()) {
                std::ranges::for_each(tag.fields, [&](const Field &each) { _owners.emplace(&each, &tag); });
            }
        }

        auto owner = field.loc.file == nullptr ? _owners.find(&field) : _owners.end();

        return owner != _owners.end() ? owner->second->name() : "";
    }

    /** Where a field is declared: in a Cove struct, else in a C header (c_place_target). */
    std::string field_target(const Field &field) {
        return field.loc.file != nullptr ? target_of(field.loc) : c_place_target(field.c_place);
    }

    /**
     * Where a struct, union or enum is declared: a Cove tag's name, the generic's for an instance, a block-scope
     * definition's name, else the header's place for a C tag (c_place_target); NO_TARGET for none.
     */
    std::string tag_target(const TagInfo &tag) {
        if (tag.sym != nullptr && tag.sym->module != nullptr) {
            return target_of(tag.sym->loc);
        }

        return tag.def != nullptr && tag.def->has_name() ? target_of(tag.def->name.segments.back().loc)
                                                         : c_place_target(tag.c_place);
    }

    /**
     * A member or designator, to the field the checker found, if it found one, a macro's use for a member a macro
     * replaces, as C's tools have it; for a C member, a `type` line from its place to its type's declaration, as for any
     * C declaration a record names.
     */
    void field(const Ident &name, const Field *found) {
        record("use", name, found != nullptr && found->is_macro ? "macro" : "property",
               found != nullptr ? field_target(*found) : target_of(Loc{}),
               found != nullptr ? described(found->type) : "", found != nullptr ? owner_of(*found) : "");

        if (found != nullptr) {
            callable_line(field_target(*found), found->type);
        }

        if (found != nullptr && found->loc.file == nullptr && !found->c_type_place.file.empty()) {
            _sorted.push_back("type\t" + target_of(found->c_place) + '\t' + target_of(found->c_type_place) + '\n');
        }
    }

    /**
     * A record for each label, which declares it, and for each `goto`, to the label of its name in the same function,
     * or to none; a function is found by the start of its body, as bodies do not nest.
     */
    void labels() {
        std::set<uint32_t> bodies;  // the offset of each function body's `{`

        for (const Decl &decl : _module->ast.all<Decl>()) {
            if (decl.body != nullptr) {
                bodies.insert(decl.body->loc.offset);
            }
        }

        auto function_of = [&bodies](const Loc &at) {
            auto next = bodies.upper_bound(at.offset);

            return next == bodies.begin() ? UINT32_MAX : *std::prev(next);
        };
        std::map<std::pair<uint32_t, std::string>, Loc> declared;  // (function, name) -> the label's place

        for (const Stmt &stmt : _module->ast.all<Stmt>()) {
            if (stmt.kind == StmtKind::Label) {
                declared.emplace(std::pair{function_of(stmt.loc), stmt.label.name}, stmt.label.loc);
                record("decl", stmt.label, "label", target_of(stmt.label.loc));
                _docs.try_emplace(target_of(stmt.label.loc), stmt.label.loc.line, stmt.label.loc.col,
                                  stmt.label.loc.line);
            }
        }

        for (const Stmt &stmt : _module->ast.all<Stmt>()) {
            if (stmt.kind == StmtKind::Goto) {
                auto found = declared.find({function_of(stmt.loc), stmt.label.name});
                record("use", stmt.label, "label", target_of(found != declared.end() ? found->second : Loc{}));
            }
        }
    }

    /**
     * Keep a `list` line and an `item` line per argument or parameter (docs/build/editor-index.md, The editor index)
     * for each call in a module of the source root whose callee (callee_of) has a name and parameters Cove can tell,
     * after its `call` line (call_line), with each argument's effect (effect_of), and for each declaration of every
     * module whose own type is a function type, with each parameter's name place, a named variadic one's too.
     */
    void lists() {
        for (const Expr &call : _module->ast.all<Expr>()) {
            bool written = _module->in_source_root && call.kind == ExprKind::Call && call.close.file != nullptr;
            const Expr *callee = written ? callee_of(call.lhs) : nullptr;
            const Ident *name = callee != nullptr ? called_name(*callee) : nullptr;

            if (name != nullptr && spells(*name) && call_line(call, *callee, *name)) {
                bool receiver = receives_first(*callee, called_function(call, *callee));
                std::vector<std::string> items;
                std::ranges::transform(call.args, std::back_inserter(items), [this](const Expr *arg) {
                    return std::string(EFFECTS.at(effect_of(arg))) + '\t' + fields_of(Loc{});
                });
                list(*name, call.loc, call.commas, call.close, receiver, items);
            }
        }

        for (const Decl &decl : _module->ast.all<Decl>()) {
            const Type *type = decl.type;

            if (type != nullptr && type->kind == TypeKind::Function && type->end_loc.file != nullptr) {
                // `self` is not written in the list, where the parser places it at the `(` (Param::loc).
                std::vector<std::string> items;

                for (const Param &param : type->params) {
                    bool named = !param.name.name.empty();
                    items.insert(items.end(), param.loc.file != nullptr ? 1 : 0,
                                 '\t' + fields_of(named ? param.name.loc : Loc{}));
                }

                items.insert(items.end(), type->variadic ? 1 : 0, '\t' + fields_of(type->va_param.name.loc));
                list(decl.name, type->loc, type->commas, type->end_loc, false, items);
            }
        }
    }

    /** The name a call spells for what it calls, after `::` or `.`; null where its callee is no name. */
    static const Ident *called_name(const Expr &callee) {
        return callee.kind == ExprKind::Member ? &callee.member
               : callee.kind == ExprKind::Name ? &callee.name.segments.back()
                                               : nullptr;
    }

    /** The Cove function, method or bound's trait function `call` calls by name; null for another callee. */
    static const Decl *called_function(const Expr &call, const Expr &callee) {
        const Symbol *sym = callee.kind == ExprKind::Name ? callee.name.sym : nullptr;
        bool function = sym != nullptr && sym->kind == SymbolKind::Function && sym->decl->is_function();

        return call.method != nullptr        ? call.method->decl
               : call.bound_trait != nullptr ? find_trait_function(*call.bound_trait->trait_def,
                                                                   called_name(callee)->name)
               : function                    ? sym->decl
                                             : nullptr;
    }

    /** Whether the first argument of a call of `function` through `callee` is its `self`, as in `Tr::m(p)`. */
    static bool receives_first(const Expr &callee, const Decl *function) {
        return callee.kind == ExprKind::Name && function != nullptr && function->has_self;
    }

    /**
     * Keep the `call` line of `call` at `name`, its callee's name: the parameter each argument gives (passed_parameter),
     * one more after a `,` that no argument follows, and the signature of a callee no Cove function declares.
     *
     * @returns false when Cove cannot tell the callee's parameters, and the call gets no lines.
     */
    bool call_line(const Expr &call, const Expr &callee, const Ident &name) {
        const Decl *function = called_function(call, callee);
        const SemType *type = callee.sem;

        while (type != nullptr && (type->kind == SemKind::Pointer || type->kind == SemKind::Array)) {
            type = type->base;
        }

        if (function == nullptr && (type == nullptr || type->kind != SemKind::Function)) {
            return false;
        }

        size_t params = function != nullptr ? function->type->params.size() - (function->has_self ? 1 : 0)
                                            : type->params.size();
        bool variadic = function != nullptr ? function->type->variadic : type->variadic;
        size_t skipped = receives_first(callee, function) ? 1 : 0;
        std::string passed;

        for (size_t i = 0; i < std::max(call.args.size(), call.commas.size() + 1); i++) {
            size_t at = passed_parameter(call, i, skipped, params);
            at = variadic && at != SIZE_MAX ? std::min(at, params) : at;
            passed += (i == 0 ? "" : ",") + (at < params + (variadic ? 1 : 0) ? std::to_string(at) : "-");
        }

        _sorted.push_back("call\t" + target_of(name.loc) + '\t' + passed + '\t' +
                          (function != nullptr ? "\t" : signature_fields(name.name, *type)) + '\n');

        return true;
    }

    /**
     * The number, from 0 without `self`, of the parameter argument `i` of `call` gives, `params` or more for `...`;
     * SIZE_MAX for none: one of the first `skipped`, a name not finished or in error, or nothing typed after a name.
     */
    static size_t passed_parameter(const Expr &call, size_t i, size_t skipped, size_t params) {
        size_t first_named = call.args.size() - call.arg_names.size();

        if (!call.arg_names.empty() && i >= first_named) {
            const ArgName *named = i < call.args.size() ? &call.arg_names[i - first_named] : nullptr;

            return named != nullptr && named->param != nullptr ? named->position : SIZE_MAX;
        }

        if (i < skipped) {
            return SIZE_MAX;
        }

        // `...e` gives all of `...` (spec 7.6).
        return call.forwards_va && i + 1 == call.args.size() ? params : i - skipped;
    }

    /** The signature of `name`, of type `function`, and the byte ranges of its parameters in it, as two fields. */
    static std::string signature_fields(const std::string &name, const SemType &function) {
        std::string signature = describe_type(function.base) + ' ' + name + '(';
        std::string ranges;
        auto add = [&](const std::string &param) {
            signature += ranges.empty() ? "" : ", ";
            ranges += (ranges.empty() ? "" : ",") + std::to_string(signature.size()) + '-';
            signature += param;
            ranges += std::to_string(signature.size());
        };
        std::ranges::for_each(function.params, [&](const SemType *param) { add(describe_type(param)); });

        if (function.variadic) {
            add("...");
        }

        return signature + ")\t" + ranges;
    }

    /**
     * Keep the `list` line of the list after `name`, from `open` to `close` with `commas` between its items, and an
     * `item` line per entry of `items`: from after the `(` or `,` before it to the `,` or `)` after it, then the entry,
     * an argument's effect or nothing, and a parameter's name place or `0` and `0`; `receiver` when its first item is a
     * receiver, as in `Tr::m(p)`.
     */
    void list(const Ident &name, const Loc &open, const std::vector<Loc> &commas, const Loc &close, bool receiver,
              const std::vector<std::string> &items) {
        if (!spells(name)) {
            return;
        }

        bool comment = std::ranges::any_of(_module->comments, [&](const Comment &c) {
            return c.line_comment && open.offset < offset_of(c.range) && offset_of(c.range) < close.offset;
        });
        std::string at = target_of(name.loc);
        _sorted.push_back("list\t" + at + '\t' + fields_of(open) + '\t' + fields_of(close) + '\t' +
                          (receiver ? "1" : "0") + '\t' + (comment ? "1" : "0") + '\n');

        for (size_t i = 0; i < items.size() && i <= commas.size(); i++) {
            const Loc &before = i == 0 ? open : commas[i - 1];
            const Loc &after = i < commas.size() ? commas[i] : close;
            _sorted.push_back("item\t" + at + '\t' + std::to_string(i) + '\t' + fields_of(before, 1) + '\t' +
                              fields_of(after) + '\t' + items[i] + '\n');
        }
    }

    /** The offset in the module's file where a comment's range starts. */
    uint32_t offset_of(const TextRange &range) const {
        return _module->file->line_starts.at(range.line - 1) + range.col - 1;
    }

    /** The words of `item` lines for an argument's effect_of, from the weakest. */
    static constexpr std::array<std::string_view, 3> EFFECTS = {"none", "macro", "effect"};

    /**
     * What evaluating an argument `e` may do beyond giving its value, as an index into EFFECTS: an `effect` for a call,
     * an operator's of a trait too, a store, `++`, `--` or a read of a volatile object, not `addressed`; a macro's or a
     * function-like macro call's own as libclang reads it (macro_effect); else the strongest of what it evaluates. C
     * evaluates no operand of `alignof`, nor one of `sizeof` but a variable-length array's (C23 6.5.4.4), so a `sizeof`
     * operand counts only where its type may be such an array, a length Cove does not compute, and a type name after
     * `sizeof` by its arrays' sizes.
     */
    size_t effect_of(const Expr *e, bool addressed = false) const {
        if (e == nullptr) {
            return 0;
        }

        if (e->kind == ExprKind::AlignofType) {
            return 0;
        }

        if (e->kind == ExprKind::SizeofType || e->kind == ExprKind::TypeArg) {
            return array_sizes_effect(e->type);
        }

        if (e->kind == ExprKind::SizeofExpr) {
            const SemType *operand = e->lhs != nullptr ? e->lhs->sem : nullptr;
            bool variable = operand != nullptr && operand->kind == SemKind::Array && !operand->length;

            return variable ? effect_of(e->lhs) : 0;
        }

        bool stores = e->kind == ExprKind::Assign || e->kind == ExprKind::PostIncDec ||
                      (e->kind == ExprKind::Unary && (e->op == "++" || e->op == "--"));
        bool volatile_read = !addressed && e->sem != nullptr && (e->sem->quals & QUAL_VOLATILE) != 0 &&
                             (e->kind == ExprKind::Name || e->kind == ExprKind::Member ||
                              e->kind == ExprKind::Index || (e->kind == ExprKind::Unary && e->op == "*"));
        if (stores || volatile_read || e->bound_trait != nullptr || (e->kind == ExprKind::Call && !is_macro_call(*e))) {
            return 2;
        }

        bool pass_address = (e->kind == ExprKind::Unary && e->op == "&") || e->kind == ExprKind::Paren ||
                            (e->kind == ExprKind::Member && e->op == ".");
        size_t strongest = macro_effect(*e);
        auto take = [&strongest](size_t effect) { strongest = std::max(strongest, effect); };
        take(is_macro_call(*e) ? 0 : effect_of(e->lhs, pass_address && (addressed || e->op == "&")));
        take(effect_of(e->rhs));
        take(effect_of(e->cond));
        std::ranges::for_each(e->args, [&](const Expr *arg) { take(effect_of(arg)); });
        take(initializer_effect(e->init));

        return strongest;
    }

    /**
     * The effect of `e` itself when it names a macro or calls a function-like one, as libclang reads its expansion, the
     * answer where it is used first (MacroAnswer::effects, CName::effects), and hides_effect: `effect` or `none`, else
     * `macro` where no probe or question gives it, as for a macro that is no expression or a call C reports an error
     * for; `none` for anything else.
     */
    size_t macro_effect(const Expr &e) const {
        const CName *c = e.kind == ExprKind::Name ? e.name.c_decl : nullptr;
        bool typed = c != nullptr && c->type != nullptr && c->type->kind != SemKind::Unknown && !c->names_type;
        const MacroAnswer *answer = e.macro_answer;  // a call's, or an object-like macro's where it is used
        bool macro = (c != nullptr && c->kind == CKind::Macro) || is_macro_call(e);

        if (macro && hides_effect(*_module, (is_macro_call(e) ? *e.lhs : e).name.segments.back().name)) {
            return 2;
        }

        if (answer != nullptr && answer->effects) {
            return *answer->effects ? 2 : 0;
        }

        if (c != nullptr && c->kind == CKind::Macro) {
            return typed && !c->function_like ? (c->effects ? 2 : 0) : 1;
        }

        return is_macro_call(e) ? 1 : 0;
    }

    /** The strongest effect_of of the array sizes a type name writes, through its derived types. */
    size_t array_sizes_effect(const Type *type) const {
        size_t strongest = 0;

        for (; type != nullptr; type = type->base) {
            strongest = std::max(strongest, effect_of(type->array_size));
        }

        return strongest;
    }

    /** The strongest effect_of of the expressions an initializer holds, at any depth. */
    size_t initializer_effect(const Initializer *init) const {
        size_t strongest = init != nullptr ? effect_of(init->expr) : 0;

        for (const InitItem &item : init != nullptr ? init->items : std::vector<InitItem>{}) {
            strongest = std::max(strongest, initializer_effect(item.value));
        }

        return strongest;
    }

    /**
     * The function a call calls through `x.m()` or `Tr::m(p)`, with its type as the call has it, or the trait function
     * a bound's method call calls, whose type is not known: a `use` record where the name is written, a `made` line
     * where the checker made the callee, a view, `s[i]` or `x[a:b]` (spec 7.7, 7.14, 8.8).
     */
    void callee(const Expr &call, const Expr &function) {
        const TraitDecl *bound = call.bound_trait != nullptr ? call.bound_trait->trait_def : nullptr;
        const Expr &bare = *strip_parens(&function);  // `(cb)(1)` calls through `cb`'s value as `cb(1)` does
        bool object_like = bare.kind == ExprKind::Name && bare.name.c_decl != nullptr &&
                           bare.name.c_decl->kind == CKind::Macro && !bare.name.c_decl->function_like;

        if (function.kind == ExprKind::Member && (call.method != nullptr || bound != nullptr)) {
            std::string to = called_target(call.method, call.bound_trait, function.member.name);

            if (function.made) {
                made_line(function.member.loc, to, function.member.name);
            } else {
                record("use", function.member, "method", to, described(function.sem));
            }
        } else if (function.kind == ExprKind::Name && call.method != nullptr) {
            qualifiers(function.name);
            const Ident &last = function.name.segments.back();
            record("use", last, "method", target_of(call.method->loc), described(function.sem));
        } else if (function.kind == ExprKind::Name && function.name.c_decl != nullptr &&
                   function.name.c_decl->function_like) {
            macro_call(call, function.name);
        } else if (object_like) {
            macrocall_line(bare.name.segments.back(), call.sem);  // through an object-like macro's value
        } else if (bare.kind == ExprKind::Member && bare.field != nullptr && bare.field->is_macro) {
            macrocall_line(bare.member, call.sem);  // through a member macro's value, as glibc's `sa_handler`
        }
    }

    /**
     * A `macrocall` line at `name`, a macro's name at a call of it, function-like or not, with `type`, the call's type,
     * which hover gives there, as for a direct call of a function, for an object-like macro in place of its value's;
     * and an `untyped` line there with the reason when Cove cannot tell that type (spec 2.4).
     */
    void macrocall_line(const Ident &name, const SemType *type) {
        if (!spells(name)) {
            return;
        }

        _sorted.push_back("macrocall\t" + target_of(name.loc) + '\t' + described(type) + '\n');

        if (type != nullptr && type->kind == SemKind::Unknown && !type->reason.empty()) {
            _sorted.push_back("untyped\t" + target_of(name.loc) + '\t' + type->reason + '\n');
        }
    }

    /**
     * The target of a call of `function`, else of `trait`'s function `name`, as a bound's call or an operator on a `T`
     * calls it (spec 8.7, 8.8); NO_TARGET for neither.
     */
    std::string called_target(const Symbol *function, const Symbol *trait, const std::string &name) const {
        const Decl *declared =
            function == nullptr && trait != nullptr ? find_trait_function(*trait->trait_def, name) : nullptr;

        return function != nullptr   ? target_of(function->loc)
               : declared != nullptr ? target_of(declared->name.loc)
                                     : NO_TARGET;
    }

    /**
     * Keep a `made` line for a call the checker makes where no name is written (spec 7.7, 7.14, 8.8): at `at`, the
     * token that stands for it, the operator, the subscript's `[` or the call's `(`, with that token's length, to `to`,
     * the function's declaration, named `name`. None for NO_TARGET or a place outside the module's file.
     */
    void made_line(const Loc &at, const std::string &to, const std::string &name) {
        const std::vector<Token> &tokens = _module->tokens;
        auto token = std::ranges::lower_bound(tokens, at.offset, {}, [](const Token &t) { return t.loc.offset; });

        if (to == NO_TARGET || at.file != _module->file.get() || token == tokens.end() ||
            token->loc.offset != at.offset) {
            return;
        }

        _sorted.push_back("made\t" + target_of(at) + '\t' + std::to_string(token->text.size()) + '\t' + to + '\t' +
                          name + '\n');
    }

    /** The `made` line of an operator of std::ops, which calls its impl's function, on a `T` its trait's (spec 8.8). */
    void operator_call(const Expr &op) {
        std::string method(find_operator(op.op)->method);
        const Symbol *function = trait_function(_program.impls, op.receiver_type, *op.bound_trait, method);
        made_line(op.loc, called_target(function, op.bound_trait, method), method);
    }

    /** A function-like macro's name at its call, with the call's type as its detail and on a `macrocall` line. */
    void macro_call(const Expr &call, const NamePath &macro) {
        const Ident &last = macro.segments.back();
        record("use", last, "macro", c_target(*macro.c_decl, last.name), described(call.sem));
        type_line(last, type_target(nullptr, call.sem));
        macrocall_line(last, call.sem);
    }

    /** A name as written: its qualifiers, then its last segment, by what resolution bound it to. */
    void path(const NamePath &name, const SemType *type, bool as_type) {
        if (name.segments.empty()) {
            return;
        }

        module_use(name.c_module);  // `m` of `m::cname`, which resolution dropped
        qualifier_line(name.c_module);
        qualifiers(name);
        auto [kind, to] = name_target(name, as_type);

        if (kind != nullptr) {
            record("use", name.segments.back(), kind, to, described(type));
            callable_line(to, type);
            designates_line(name.segments.back(), name.c_decl, type);
        }

        // A macro's type is its use's, which no declaration of it gives: a `type` line at the use.
        if (name.c_decl != nullptr && name.c_decl->kind == CKind::Macro) {
            type_line(name.segments.back(), type_target(nullptr, type));
        }
    }

    /**
     * What resolution bound a name's last segment to: its index kind and its declaration as a target; a null kind for
     * nothing, or for a type name, `type` and NO_TARGET.
     */
    std::pair<const char *, std::string> name_target(const NamePath &name, bool as_type) {
        const LocalRef &local = name.local;

        if (name.self_impl != nullptr && !name.is_qualified()) {
            return head_target(*name.self_impl);
        }

        if (name.sym != nullptr) {
            return {symbol_kind(*name.sym), target_of(declared_at(*name.sym))};
        }

        if (local.decl != nullptr) {
            return {as_type ? "type" : "variable", target_of(local.decl->name.loc)};
        }

        if (local.param != nullptr) {
            return {"parameter", target_of(local.param->name.loc)};
        }

        if (local.tag != nullptr) {
            return {local.tag->kind == TagKind::Enum ? "enum" : "struct", target_of(local.tag->name.segments.back().loc)};
        }

        if (local.enumerator != nullptr) {
            return {"enumMember", target_of(local.enumerator->name.loc)};
        }

        if (local.type_param != nullptr) {
            return {"typeParameter", target_of(local.type_param->name.loc)};
        }

        if (name.c_decl != nullptr) {
            return {c_kind(*name.c_decl, as_type), c_target(*name.c_decl, name.segments.back().name)};
        }

        return {as_type ? "type" : nullptr, NO_TARGET};
    }

    /**
     * Where a C name is declared, as a target: its header's place, with a `span` line of its extent and a `type` line
     * to its type's declaration when the header reader gave them, and a type's `number` line; else NO_TARGET.
     */
    std::string c_target(const CName &c, const std::string &name) {
        if (c.file.empty()) {
            return NO_TARGET;
        }

        std::string to = c_place_target({c.file, c.line, c.col, c.doc});

        if (c.first_line != 0) {
            std::string last = std::to_string(c.last_line);
            _sorted.push_back("span\t" + to + '\t' + std::to_string(c.first_line) + '\t' + last + '\t' + last +
                              "\t0\t0\n");  // Cove keeps no columns of libclang's extents
        }

        if (!c.type_place.file.empty()) {
            _sorted.push_back("type\t" + to + '\t' + target_of(c.type_place) + '\n');
        }

        if (c.is_type()) {
            number_line(to, name, c.type);
        }

        return to;
    }

    /**
     * Keep the `number` line of `place`, a keyword or a typedef's name, where `type`, which may be null, is a number
     * type, without its qualifiers; `c_name` is the C name declared there, empty for a Cove file's place.
     */
    void number_line(const std::string &place, const std::string &c_name, const SemType *type) {
        if (type != nullptr && type->kind == SemKind::Builtin && type->builtin >= BuiltinKind::Bool &&
            type->builtin <= BuiltinKind::LongDouble) {
            _sorted.push_back("number\t" + place + '\t' + c_name + '\t' +
                              std::string(builtin_spelling(type->builtin, Spelling::Cove)) + '\n');
        }
    }

    /**
     * The place of a C declaration as a target, with a `cdecl` line, which tells a reader that a C declaration is
     * there, and a `doc` line of its doc comment, the header reader's (CPlace::doc); NO_TARGET for one without a file.
     */
    std::string c_place_target(const CPlace &place) {
        if (place.file.empty()) {
            return NO_TARGET;
        }

        std::string to = target_of(place);
        _sorted.push_back("cdecl\t" + to + '\n');
        doc_line(to, place.doc);

        return to;
    }

    /**
     * The segments before a name's last, by what resolution recorded (NamePath::qualifiers): a module, `Self` by what
     * its impl's head names, a symbol or a block's type at its declaration, a C typedef at its header place; at the
     * segment's own place, for a type, the static functions `T::f` reaches there (statics_at).
     */
    void qualifiers(const NamePath &name) {
        for (size_t i = 0; i + 1 < name.segments.size(); i++) {
            const Ident &ident = name.segments[i];
            const Qualifier qualifier = i < name.qualifiers.size() ? name.qualifiers[i] : Qualifier{};
            qualifier_line(ident);

            if (module_use(ident)) {
                continue;
            }

            std::string at = target_of(ident.loc);

            if (i == 0 && name.self_impl != nullptr) {
                auto [kind, to] = head_target(*name.self_impl);
                record("use", ident, kind, to);
                statics_at(at, qualifier.type);
            } else if (qualifier.sym != nullptr && qualifier.sym->module != nullptr) {
                record("use", ident, symbol_kind(*qualifier.sym), target_of(declared_at(*qualifier.sym)));
                statics_at(at, qualifier.type);
            } else if (qualifier.local != LocalRef{}) {
                NamePath named;
                named.local = qualifier.local;
                auto [kind, to] = name_target(named, true);
                record("use", ident, kind, to);
                statics_at(at, qualifier.type);
            } else if (qualifier.c_typedef != nullptr) {
                record("use", ident, "type", c_target(*qualifier.c_typedef, ident.name));
                statics_at(at, qualifier.type);
            }
        }
    }

    /** Keep a `qualifier` line at `ident`, a segment spelled before `::` outside an import. */
    void qualifier_line(const Ident &ident) {
        if (spells(ident)) {
            _sorted.push_back("qualifier\t" + target_of(ident.loc) + '\n');
        }
    }

    /** A module name the file binds, before `::`, to the module's file; false, with no record, for another name. */
    bool module_use(const Ident &ident) {
        auto bound = _module->scope.module_bindings.find(ident.name);

        if (bound != _module->scope.module_bindings.end()) {
            record("use", ident, "namespace", target_of(bound->second->file->path, 1, 1));
        }

        return bound != _module->scope.module_bindings.end();
    }

    /**
     * How the index spells a type: as cove's messages do, but an instance's spelling gives its generic and each struct,
     * union or enum in its arguments the module path where another of the program's tags has its key (_tag_keys), as
     * `struct Box<struct geo::P>`; empty when the frontend does not know the type.
     */
    std::string described(const SemType *type) const {
        auto shared = [this](const Symbol &tag) { return _tag_keys.count(tag_key(tag)) > 1; };

        if (is_unknown(type)) {
            return "";
        }

        note_spelled(type);

        return describe_type(type, shared);
    }

    /** Note each instance among `type`'s parts in _spelled_instances, each part once, as described spells them. */
    void note_spelled(const SemType *type) const {
        if (!_spelled_types.insert(type).second) {
            return;
        }

        if (type->kind == SemKind::Tag && !type->tag->type_args.empty()) {
            _spelled_instances.insert(type->tag);
        }

        for (const SemType *part : type_parts(type)) {
            note_spelled(part);
        }
    }

    /**
     * Whether `name` is spelled at its place in the module's file, unlike `self`, which the parser places at its
     * method's `(`, and its type `Self`, at the method's name.
     */
    bool spells(const Ident &name) const {
        const Loc &at = name.loc;

        return at.file == _module->file.get() && !name.name.empty() &&
               at.file->text.compare(at.offset, name.name.size(), name.name) == 0;
    }

    /**
     * Keep a record of twelve fields, unless its place has one already or the name is not spelled there: its access,
     * for a use of a value, how `_access` says the name is used, a function's or method's `address` where it is read;
     * `container`, an impl function's impl, a field's struct or union or a trait function's trait.
     */
    void record(const char *role, const Ident &name, const char *kind, const std::string &to,
                const std::string &detail = "", const std::string &container = "") {
        if (!spells(name)) {
            return;
        }

        const Loc &at = name.loc;
        auto found = std::string_view(role) == "use" && VALUE_KINDS.contains(kind) ? _access.find(at.offset)
                                                                                    : _access.end();
        bool function = std::string_view(kind) == "function" || std::string_view(kind) == "method";
        std::string_view access = found == _access.end()                           ? ""
                                  : function && std::string_view(found->second) == "read" ? "address"
                                                                                           : found->second;
        std::string line = std::string(role) + '\t' + at.file->path + '\t' + std::to_string(at.line) + '\t' +
                           std::to_string(at.col) + '\t' + std::to_string(name.name.size()) + '\t' + kind + '\t' + to +
                           '\t' + detail + '\t' + std::string(access) + '\t' + container + '\n';
        _lines.try_emplace(at.offset, std::move(line));
    }

    Program &_program;
    std::ostream &_out;

    /**
     * The key of each of the program's tags (tag_keys); one held twice is shared, and instance spellings give its tags
     * their module (described).
     */
    std::multiset<std::string> _tag_keys;
    const Module *_module = nullptr;

    /** How the current module's expressions use each name, by its offset (accesses). */
    std::unordered_map<uint32_t, const char *> _access;

    /** The struct or union whose fields hold each field, built on owner_of's first call. */
    std::unordered_map<const Field *, const TagInfo *> _owners;

    /** The types described has spelled, each walked once (note_spelled), and the instances among their parts. */
    mutable std::unordered_set<const SemType *> _spelled_types;
    mutable std::unordered_set<const TagInfo *> _spelled_instances;

    /** What each impl's head names (head_target). */
    std::unordered_map<const ImplDecl *, std::pair<const char *, std::string>> _heads;

    /** The places of the modules' own typedefs, the only ones whose hover reads `unreached` lines (typedef_names). */
    std::set<std::string> _own_typedefs;

    /** The number of each type a `dot` line names, and the types by number, whose `member` lines `members` writes. */
    std::unordered_map<const SemType *, size_t> _numbers;
    std::vector<const SemType *> _numbered;

    /**
     * The current module's declarations by their target, with their first token's line and column and their
     * signature's last line (docs).
     */
    std::map<std::string, std::tuple<uint32_t, uint32_t, uint32_t>> _docs;

    /** The current module's records by their offset: the first record for a place wins, and they print in order. */
    std::map<uint32_t, std::string> _lines;

    /** The lines of `members`, which sorts them and keeps each once: `export`, `impl`, `implements`, `span`, `type`… */
    std::vector<std::string> _sorted;

    /**
     * The keys of the prefixed attributes and the builtins `word` lines name that WORDS has no entry for, each with the
     * shared entry whose text it takes (word_docs).
     */
    std::map<std::string, const Word *> _unlisted;
};

/**
 * Write a `cdoc` line for each documented C name, tag or member (spec 2.8) at each place a parse of a C file of the
 * program declares it, with its key (c_doc_key), which tells apart what one place declares, its doc comment's place
 * and, for a function, its prototype.
 */
void write_c_docs(const Program &program, std::ostream &out) {
    // The documented entries by the name or tag each starts from, each with its line's fields for its doc comment.
    std::unordered_multimap<std::string, std::pair<CDocEntry, std::string>> documented;

    for (const DocumentedC &each : program.documented_c | std::views::values) {
        const TextRange &doc = each.statement->doc;
        std::string text = each.module->file->path + '\t' + std::to_string(doc.line) + '\t' + std::to_string(doc.col) +
                           '\t' + std::to_string(doc.end_line) + '\t' + std::to_string(doc.end_col) + '\t';
        documented.emplace(each.entry->base(), std::pair{*each.entry, std::move(text)});
    }

    std::set<std::string> lines;

    for (const Context &context : program.c_contexts | std::views::values) {
        for (size_t i = 0; i < context.entries(); i++) {
            const CDeclarations &c = context.entry(i);

            // A name that is both a typedef and a macro comes twice, and `lines` keeps its line once.
            auto add = [&](const auto &names) {
                for (const std::string &name : names | std::views::keys) {
                    auto [first, last] = documented.equal_range(name);
                    const CName *c_name = nullptr;
                    auto tag_entry = c.tags.find(name);
                    TagInfo *tag = tag_entry != c.tags.end() ? tag_entry->second.tag : nullptr;

                    for (const auto *kind : {&c.typedefs, &c.values, &c.macros}) {  // a macro hides a declaration
                        auto found = first != last ? kind->find(name) : kind->end();
                        c_name = found != kind->end() ? &found->second : c_name;
                    }

                    for (auto &[entry, text] : std::ranges::subrange(first, last) | std::views::values) {
                        find_c_doc_entry(c_name, tag, entry);
                        std::optional<CPlace> place = documented_place(entry);

                        if (place && !place->file.empty()) {
                            bool function = entry.c_name != nullptr && entry.c_name->kind == CKind::Function;
                            lines.insert("cdoc\t" + target_of(*place) + '\t' + c_doc_key(entry) + '\t' + text +
                                         (function ? entry.c_name->definition : "") + '\n');
                        }
                    }
                }
            };

            add(c.typedefs);
            add(c.values);
            add(c.macros);
            add(c.tags);
        }
    }

    for (const std::string &line : lines) {
        out << line;
    }
}

} // namespace

const char *symbol_kind(const Symbol &sym) {
    switch (sym.kind) {
    case SymbolKind::Function:
        return sym.decl != nullptr && sym.decl->has_self ? "method" : "function";
    case SymbolKind::Variable:
        return "variable";
    case SymbolKind::Typedef:
        return "type";
    case SymbolKind::Tag:
        return sym.tag_kind == TagKind::Enum ? "enum" : "struct";
    case SymbolKind::EnumConstant:
        return "enumMember";
    case SymbolKind::Trait:
        return "interface";
    }

    return "variable";
}

void write_names(Program &program, const std::vector<const Module *> &modules, std::ostream &out) {
    Indexer indexer(program, out);

    for (const Module *module : modules) {
        indexer.names(*module);
    }

    indexer.names_end();
}

void write_index(Program &program, const std::vector<std::string> &cflags, std::ostream &out,
                 const std::vector<UnusedImport> *unused) {
    Indexer indexer(program, out);

    if (program.index_entry_only) {
        indexer.module(*program.entry);

        return;
    }

    for (const auto &module : program.modules) {
        indexer.module(*module);
    }

    static const std::vector<UnusedImport> none;
    indexer.members(unused != nullptr ? *unused : none);

    // Each module, then each module whose impls it can call (spec 3.5), so that completion offers only their methods.
    for (const auto &from : program.modules) {
        for (const auto &to : program.modules) {
            if (impl_in_scope(*from, *to)) {
                out << "scope\t" << from->file->path << '\t' << to->file->path << '\n';
            }
        }
    }

    write_c_docs(program, out);

    // Each file the headers' reading read, so that an editor checks again when one of them changes.
    std::set<std::string> headers;

    for (const Context &context : program.c_contexts | std::views::values) {
        headers.insert(context.files.begin(), context.files.end());
    }

    for (const std::string &header : headers) {
        out << "header\t" << header << '\n';
    }

    // Each run of lines the build skips (spec 2.4), whose words rename offers as edits to confirm, and each rewrite.
    for (const auto &module : program.modules) {
        for (const auto &[first, last] : module->skipped) {
            out << "skip\t" << module->file->path << '\t' << first << '\t' << last << '\n';
        }

        write_rewrites(program, *module, out);
    }

    // Each module an import could name, so that an editor completes import paths (spec 2.6).
    for (const auto &[name, module] : importable_modules(program)) {
        out << "importable\t" << module.file << '\t' << name << '\t' << (module.test_file ? 1 : 0) << '\n';
    }

    if (unused == nullptr) {
        out << "unused\t" << error_count() << '\n';
    }

    // Each number type's size and limits in this build, as hover shows them.
    for (const auto &[kind, text] : number_limits(cflags)) {
        out << "limits\t" << builtin_spelling(kind, Spelling::Cove) << '\t' << text << " on " << program.target_triple
            << '\n';
    }

    for (std::string_view word : keywords()) {
        out << "keyword\t" << word << '\n';
    }

    indexer.word_docs();
}

} // namespace cove
