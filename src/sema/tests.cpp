// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include "sema/tests.h"

#include <algorithm>
#include <array>
#include <filesystem>
#include <map>
#include <set>
#include <span>

#include "lex/lexer.h"
#include "sema/impls.h"
#include "support/diag.h"

namespace fs = std::filesystem;

namespace cove {

namespace {

/** The attribute `[[name]]` of any declaration of a module's function or variable, or null. */
const Attribute *test_attribute(const Symbol &sym, std::string_view name) {
    const Attribute *attr = nullptr;

    for (const Decl *decl : {sym.definition, sym.decl}) {
        if (decl != nullptr && decl->group != nullptr) {
            attr = attr != nullptr ? attr : find_attribute(decl->attrs, name);
            attr = attr != nullptr ? attr : find_attribute(decl->group->attrs, name);
        }
    }

    return attr;
}

/**
 * Why `sym` cannot be a test, the first condition it fails, or "" when it can: a test is a function of a test file, at
 * file scope, exported, with a body, not generic, taking no parameters and returning void (spec 7.8). Outside a
 * project's build no file is a test file, which the problem says, as a `*_test.cove` file may look like one there.
 */
std::string mark_problem(const Program &program, const Symbol &sym) {
    std::string name = "'" + sym.name + "'";

    if (!sym.module->is_test_module) {
        return "'" + sym.module->file->path + "' is not a test file" +
               (program.project_build ? ""
                                      : ", as the build is of a single file named on the command line, and only a "
                                        "project's build has test files");
    }

    if (sym.kind != SymbolKind::Function) {
        return name + " is not a function";
    }

    const Type *type = sym.definition != nullptr ? sym.definition->type : nullptr;
    bool takes = type != nullptr && (!type->params.empty() || type->variadic || sym.definition->has_va_param());
    bool returns_void = type != nullptr && type->base->kind == TypeKind::Builtin &&
                        type->base->builtin == BuiltinKind::Void;

    return sym.impl != nullptr        ? name + " is in an impl"
           : sym.is_static            ? name + " is static"
           : sym.definition == nullptr ? name + " has no body"
           : sym.is_generic()         ? name + " is generic"
           : takes                    ? name + " takes parameters"
           : !returns_void            ? name + " does not return void"
                                      : "";
}

/**
 * The function of a module under test that `sym`, of an impl on one instance or family member, would hide (spec 8.6),
 * or null.
 */
const Symbol *replaced_function(const ImplTable &impls, const Symbol &sym) {
    const Symbol *hidden = sym.impl != nullptr ? hidden_function(impls, sym) : nullptr;

    return hidden != nullptr && !hidden->module->is_test_module ? hidden : nullptr;
}

/** Report `sym` if a test build cannot hold it. Returns false after an error. */
bool check_test_build(const Program &program, const Symbol &sym) {
    if (sym.c_name == "main") {
        error(sym.loc, "cove test supplies main: move what is tested out of the module with one (spec 7.8)");

        return false;
    }

    if (!sym.module->is_test_module) {
        return true;
    }

    // Every mangled name holds `__`, and no [[export]] name does (spec 3.6).
    if (!sym.c_name.empty() && sym.c_name.find("__") == std::string::npos) {
        error(sym.loc, "a test file takes no [[export]], which every test would share (spec 7.8)");

        return false;
    }

    if (const Symbol *hidden = replaced_function(program.impls, sym)) {
        error(sym.loc, "a test file cannot replace '" + sym.name + "' of a generic under test (spec 7.8)");
        note(hidden->loc, "the replaced '" + hidden->name + "' is here");

        return false;
    }

    return true;
}

/**
 * The `[[test]]` and `[[bench]]` marks on module-level symbols, by file and offset: why each cannot mark a test
 * (mark_problem), or "" for one that marks a valid test.
 */
using Marks = std::map<std::pair<const SourceFile *, uint32_t>, std::string>;

/**
 * The name tokens of the `[[test]]` and `[[bench]]` marks among `tokens`: a name directly after `[[`, or after a `,`
 * at the top level of an attribute list, and not followed by `::` (C23 6.7.13.2). `[[` opens nothing else in C.
 */
std::vector<const Token *> test_marks(const std::vector<Token> &tokens) {
    std::vector<const Token *> marks;
    bool inside = false;
    int depth = 0;  // of the parentheses inside the attribute list

    for (size_t i = 0; i + 2 < tokens.size(); i++) {
        bool opens = !inside && tokens[i].is("[") && tokens[i + 1].is("[");

        if (opens || (inside && depth == 0 && tokens[i].is(","))) {
            inside = true;
            i += opens ? 1 : 0;
            const Token &name = tokens[i + 1];
            bool marks_test = name.text == "test" || name.text == "bench";

            if (name.kind == TokenKind::Identifier && marks_test && !tokens[i + 2].is("::")) {
                marks.push_back(&name);
            }
        } else if (inside && depth == 0 && tokens[i].is("]") && tokens[i + 1].is("]")) {
            inside = false;
            i++;
        } else if (inside) {
            depth += static_cast<int>(tokens[i].is("(")) - static_cast<int>(tokens[i].is(")"));
        }
    }

    return marks;
}

/**
 * Report each mark among `tokens` that `marks` does not accept, with why it cannot mark a test: its problem in
 * `marks`, else `unplaced`, the problem of a mark on no module-level symbol, which may be "". Returns false if it
 * reported one.
 */
bool report_marks(const std::vector<Token> &tokens, const Marks &marks, const std::string &unplaced) {
    bool ok = true;

    for (const Token *mark : test_marks(tokens)) {
        auto found = marks.find({mark->loc.file, mark->loc.offset});
        std::string problem = found != marks.end() ? found->second : unplaced;

        if (found == marks.end() || !problem.empty()) {
            error(mark->loc, "[[" + std::string(mark->text) + "]] marks an exported function 'void name()' with a "
                             "body, at the file scope of a *_test.cove file in a project's source root (spec 7.8)" +
                                 (problem.empty() ? "" : ": " + problem));
            ok = false;
        }
    }

    return ok;
}

/**
 * Record in `marks` each `[[test]]` and `[[bench]]` on `sym` with `problem`, why `sym` cannot be a test, or for a valid
 * test, why a mark with arguments cannot mark it. Returns true if it accepted one.
 */
bool accept_marks(const Symbol &sym, const std::string &problem, Marks &marks) {
    bool found = false;

    for (const Decl *decl : {sym.definition, sym.decl}) {
        if (decl == nullptr || decl->group == nullptr) {
            continue;
        }

        for (const Attributes *attrs : std::array<const Attributes *, 2>{&decl->attrs, &decl->group->attrs}) {
            for (const Attribute &attr : *attrs) {
                if (attr.spelling == "test" || attr.spelling == "bench") {
                    std::string why = problem.empty() && attr.has_args ? "the mark takes no arguments" : problem;
                    marks[{attr.loc.file, attr.loc.offset}] = why;
                    found = found || why.empty();
                }
            }
        }
    }

    return found;
}

/**
 * Check one symbol, record its marks with why each cannot mark a test and, in a test build, record it if it is a test
 * or a benchmark. Returns false after an error.
 */
bool check_symbol(Program &program, const Symbol &sym, Marks &marks) {
    bool ok = !program.is_test_build() || check_test_build(program, sym);

    if (accept_marks(sym, mark_problem(program, sym), marks) && program.is_test_build()) {
        program.tests.push_back(&sym);
    }

    return ok;
}

/** Whether another test file imports `module`, which is then a helper for tests (spec 7.8). */
bool imported_by_tests(const Program &program, const Module &module) {
    auto imports_module = [&](const Module *test) {
        return test != &module && std::ranges::any_of(test->imports.imports,
                                                      [&](const Import &import) { return import.target == &module; });
    };

    return std::ranges::any_of(program.test_modules, imports_module);
}

/**
 * The attributes that let a C compiler drop, merge or end at a call, or assume what it returns or touches, so that a
 * hook or fake would be skipped or misread.
 */
constexpr auto BLOCKING_ATTRIBUTES = std::to_array<std::string_view>({"const", "pure", "malloc", "noreturn",
    "returns_nonnull", "unsequenced", "reproducible", "leaf", "alloc_size", "assume_aligned"});

/** True if `attrs` hold one of BLOCKING_ATTRIBUTES, with any prefix and also spelled `__name__` (C23 6.7.13.1). */
bool has_blocking(const Attributes &attrs) {
    auto blocking = [](const Attribute &attr) { return std::ranges::count(BLOCKING_ATTRIBUTES, attr.name) > 0; };

    return std::ranges::any_of(attrs, blocking);
}

/** True if the declaration `decl`, which may be null, lets a C compiler skip a hook or a fake. */
bool blocks_mocks(const Decl *decl) {
    return decl != nullptr && (has_blocking(decl->group->attrs) || has_blocking(decl->attrs));
}

/**
 * The Cove function with a body that `[[export]]` gives the C name `name`, or null (spec 3.6, 7.9): what a header's C
 * declaration of that name names by C's linkage. An export name no C declaration gives is bound to its function
 * already (NamePath::by_c_name).
 */
const Symbol *exported_function(const Program &program, const std::string &name) {
    auto exports = [&](const Symbol *sym) {
        return sym->kind == SymbolKind::Function && sym->definition != nullptr && sym->c_name == name &&
               name.find("__") == std::string::npos;  // a mangled name holds `__`, an [[export]] name none
    };

    for (const auto &module : program.modules) {
        for (const auto &[spelling, sym] : module->scope.symbols) {
            if (exports(sym.get())) {
                return sym.get();
            }
        }

        for (const auto &sym : module->scope.impl_functions) {
            if (exports(sym.get())) {
                return sym.get();
            }
        }
    }

    return nullptr;
}

/**
 * Why the C name `target`, what mock names in a function of `module`, cannot be mocked, or empty (spec 7.9). Whether a
 * C function returns is asked of clang (CReader::returns), which reads every attribute and macro that says so.
 */
std::string c_mock_refusal(const Program &program, const Module &module, const NamePath &target) {
    const CName *c = target.to.c_name();

    // Optimization makes macros of some C functions, which matters only where a hook would replace their uses.
    if (program.mocks.hooks && program.c_macros.contains(target.spelling())) {
        return "it is a macro";
    }

    if (c == nullptr) {
        return "Cove sees no C function of that name (is its header imported here?)";
    }

    if (c->type->kind != SemKind::Function && c->type->kind != SemKind::Unknown) {
        return "it is not a function";
    }

    if (c->kind != CKind::Function) {
        return "";
    }

    const MacroAnswer &answer = program.c_reader->returns(module, target.segments.back().name, c->type);

    std::string problem = "with stand-ins for its arguments, C reports \"" + answer.problem + "\"";

    return !answer.problem.empty() ? "Cove cannot tell whether it returns: " + problem
           : !answer.falls_off     ? "it does not return"
                                   : "";
}

/**
 * Why `target`, what mock names in `caller`'s body in `module`, cannot be mocked, or empty (spec 7.9); `sym` is the
 * Cove function it names, also through an `[[export]]` C name, or null for a C function.
 */
std::string mock_refusal(const Program &program, const Module &module, const NamePath &target, const Symbol *sym,
                         const Decl *caller) {
    if (sym == nullptr) {
        return c_mock_refusal(program, module, target);
    }

    // A generic's body cannot tell which function its copy's type arguments reach (spec 8.6).
    bool in_generic = sym->is_generic() && caller != nullptr && caller->sym->is_generic();
    const Decl *body = sym->definition;
    bool variadic = body != nullptr && (body->type->variadic || body->has_va_param());

    return sym->kind != SymbolKind::Function ? "it is not a function"
           : in_generic ? "a generic's copy is mocked only outside generic functions"
           : variadic   ? "it takes a variable number of arguments"
           : blocks_mocks(sym->decl) || blocks_mocks(body) ? "an attribute tells the C compiler what it does"
                                                           : "";
}

} // namespace

std::string test_name(const Symbol &test) {
    return test.module->name + "::" + test.name;
}

bool is_bench(const Symbol &sym) {
    return test_attribute(sym, "bench") != nullptr;
}

const Symbol *mock_function(const Expr &expr) {
    const Expr *callee = expr.lhs != nullptr ? strip_parens(expr.lhs) : nullptr;
    const Symbol *sym = callee != nullptr && callee->kind == ExprKind::Name ? callee->name.to.sym() : nullptr;

    return is_std(sym, "std::test", "mock") || is_std(sym, "std::test", "unmock") ? sym : nullptr;
}

void check_mock(Program &program, const Module &module, const Expr &call, const Decl *caller) {
    const Symbol *function = mock_function(call);

    if (function == nullptr) {
        return;
    }

    bool mocks = function->name == "mock";

    if (!program.is_test_build() || call.args.size() != (mocks ? 2U : 1U) || call.args[0]->kind != ExprKind::Name) {
        error(call.lhs->loc, "mock(function, fake) and unmock(function) take a function's name and "
                             "work only in cove test (spec 7.9)");

        return;
    }

    const NamePath &target = call.args[0]->name;

    if (target.to.sym() != nullptr && target.to.sym()->kind == SymbolKind::Trait) {
        return;  // name_type reported `Tr::m` when it typed the argument (spec 3.4)
    }

    const Symbol *sym = target.to.sym() != nullptr ? target.to.sym() : exported_function(program, target.spelling());

    if (std::string why = mock_refusal(program, module, target, sym, caller); !why.empty()) {
        error(target.loc(), "cannot mock '" + target.spelling() + "': " + why +
                                "; put a Cove function in between and mock that (spec 7.9)");

        return;
    }

    const SemType *type = call.args[0]->sem;

    // With several results each function returns a struct of its own (spec 7.4), so an adapter calls the fake.
    if (mocks && type->kind == SemKind::Function && type->base->kind == SemKind::Results) {
        const Expr *fake = call.args[1];

        if (fake->kind != ExprKind::Name || fake->name.to.sym() == nullptr ||
            compatible(type, fake->sem) == Compatibility::No) {
            error(fake->loc, "the fake of a function with several results must be the name of a function of type '" +
                                 describe_type(type) + "' (spec 7.9)");
        }
    } else if (mocks && type->kind == SemKind::Function) {
        // A function, or a pointer to one, of `f`'s type; one whose type Cove does not know is C's to check
        // (mock_text).
        const SemType *fake = call.args[1]->sem;
        const SemType *called = fake->kind == SemKind::Pointer ? fake->base : fake;
        bool fits = called->kind == SemKind::Function && compatible(type, called) != Compatibility::No;

        if (fake->kind != SemKind::Unknown && !fits) {
            error(call.args[1]->loc, "the fake must have the type of '" + target.spelling() + "', '" +
                                         describe_type(type) + "', but it has '" + describe_type(fake) +
                                         "' (spec 7.9)");
        }
    }

    if (!program.mocks.hooks) {
        return;  // --release has no hooks
    }

    program.mocks.unmocked = function->module->file.get();

    if (sym != nullptr && sym->definition != nullptr) {
        program.mocks.functions.insert(sym);
    } else {
        program.mocks.c_functions.insert(sym != nullptr ? sym->c_name : target.spelling());
    }

    if (sym != nullptr) {
        std::vector<Param> &params = (sym->definition != nullptr ? sym->definition : sym->decl)->type->params;

        // The hook and the adapter pass each parameter on by its name.
        for (size_t i = 0; i < params.size(); i++) {
            if (params[i].name.name.empty()) {
                params[i].name.name = "cove_p" + std::to_string(i) + "__";
            }
        }
    }
}

bool collect_tests(Program &program) {
    bool ok = true;
    Marks marks;

    for (const auto &module : program.modules) {
        size_t first = program.tests.size();

        for (const auto &[name, sym] : module->scope.symbols) {
            if (program.is_test_build() && sym->c_name == "main" && !module->is_test_module) {
                sym->c_name = module->mangle_prefix + "__main";
                sym->was_main = true;
            }

            ok = check_symbol(program, *sym, marks) && ok;
        }

        for (const auto &sym : module->scope.impl_functions) {
            ok = check_symbol(program, *sym, marks) && ok;
        }

        ok = report_marks(module->tokens, marks, "") && ok;
        bool helper = imported_by_tests(program, *module);

        if (ok && program.is_test_build() && module->is_test_module && program.tests.size() == first && !helper) {
            warning(Loc{.file = module->file.get(), .line = 1, .col = 1}, "this test file has no [[test]] function");
        }

        // In source order: a scope is a hash map.
        std::ranges::sort(std::span(program.tests).subspan(first), {}, [](const Symbol *sym) { return sym->loc.offset; });
    }

    return ok;
}

std::vector<std::string> marked_unloaded_files(Program &program, bool &ok) {
    std::set<fs::path> loaded;
    std::vector<std::string> marked;

    for (const auto &module : program.modules) {
        loaded.insert(fs::weakly_canonical(module->file->path));
    }

    for (const std::string &path : program.source_files) {
        if (loaded.contains(fs::weakly_canonical(path))) {
            continue;
        }

        std::unique_ptr<SourceFile> file = load_source(path);

        if (file == nullptr) {
            error_general(unreadable_source(path, path));
            ok = false;

            continue;
        }

        const SourceFile &scanned = *program.scanned_files.emplace_back(std::move(file));

        // A file that does not lex fails, as Cove cannot tell whether it holds a mark.
        try {
            if (!test_marks(tokenize(scanned, 0)).empty()) {
                marked.push_back(path);
            }
        } catch (const FatalError &) {
            ok = false;
        }
    }

    return marked;
}

bool report_unloaded_marks(const Program &scan, const std::vector<std::string> &files) {
    bool ok = true;

    for (const auto &module : scan.modules) {
        const std::string &path = module->file->path;
        auto same = [&](const std::string &file) { return fs::path(file).lexically_normal() == fs::path(path); };

        if (std::ranges::any_of(files, same)) {
            ok = report_marks(module->tokens, {}, "'" + path + "' is not a test file") && ok;
        }
    }

    return ok;
}

bool is_mocked_c_function(const Mocks &mocks, const NamePath &path) {
    if (mocks.c_functions.empty() || path.loc().file == mocks.unmocked) {
        return false;
    }

    const Symbol *sym = path.to.sym();
    const Decl *local = path.to.decl();
    bool binding = sym != nullptr && sym->kind == SymbolKind::Function && sym->definition == nullptr;
    // A block-scope declaration of a function, `int atoi(const char *);`, names the external function (C23 6.2.2).
    bool local_function = local != nullptr && local->type->kind == TypeKind::Function;
    bool from_c = sym == nullptr && (local == nullptr || local_function) && path.to.param() == nullptr &&
                  path.to.enumerator() == nullptr;

    return (binding || from_c) && mocks.c_functions.contains(sym != nullptr ? sym->c_name : path.spelling());
}

} // namespace cove
