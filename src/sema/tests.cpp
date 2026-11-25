#include "sema/tests.h"

#include <algorithm>
#include <span>

#include "sema/impls.h"
#include "support/diag.h"

namespace cove {

namespace {

/** The end of a test file's module name, `scores_test` for `scores_test.cove` (spec 7.8). */
constexpr std::string_view TEST_MODULE_SUFFIX = "_test";

/** The `[[test]]` of any declaration of a module's function or variable, or null. */
const Attribute *test_attribute(const Symbol &sym) {
    const Attribute *attr = nullptr;

    for (const Decl *decl : {sym.definition, sym.decl}) {
        if (decl != nullptr && decl->group != nullptr) {
            attr = attr != nullptr ? attr : find_attribute(decl->attrs, "test");
            attr = attr != nullptr ? attr : find_attribute(decl->group->attrs, "test");
        }
    }

    return attr;
}

/** Whether `sym` can be a test: an exported `void name()` with a body, at file scope, and not generic. */
bool is_test_shaped(const Symbol &sym) {
    if (sym.kind != SymbolKind::Function || sym.is_static || sym.impl != nullptr || sym.definition == nullptr ||
        sym.is_generic()) {
        return false;
    }

    const Type &type = *sym.definition->type;

    return type.params.empty() && !type.variadic && !sym.definition->has_va_param() &&
           type.base->kind == TypeKind::Builtin && type.base->builtin == BuiltinKind::Void;
}

/** The function of a module under test that `sym`, of an impl on one instance, would hide (spec 8.6), or null. */
const Symbol *replaced_function(const ImplTable &impls, const Symbol &sym) {
    const SemType *type = sym.impl != nullptr ? sym.impl->type->type : nullptr;

    if (type == nullptr || type->kind != SemKind::Tag) {
        return nullptr;
    }

    const Symbol *hidden = hiding_function(impls, *type->tag->sym, sym);

    return hidden != nullptr && !is_test_module(*hidden->module) ? hidden : nullptr;
}

/** Report `sym` if a test build cannot hold it. Returns false after an error. */
bool check_test_build(const Program &program, const Symbol &sym) {
    if (sym.c_name == "main") {
        error(sym.loc, "cove test supplies main: move what is tested out of the module with one (spec 7.8)");

        return false;
    }

    if (!is_test_module(*sym.module)) {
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

/** Check one symbol and, in a test build, record it if it is a test. Returns false after an error. */
bool check_symbol(Program &program, const Symbol &sym) {
    bool ok = !program.is_test_build() || check_test_build(program, sym);
    const Attribute *attr = test_attribute(sym);

    if (attr == nullptr) {
        return ok;
    }

    if (!is_test_module(*sym.module) || attr->has_args || !is_test_shaped(sym)) {
        error(attr->loc, "[[test]] marks an exported function 'void name()' with a body, at the file scope of a "
                         "*_test.cove file in the source root (spec 7.8)");

        return false;
    }

    if (program.is_test_build()) {
        program.tests.push_back(&sym);
    }

    return ok;
}

} // namespace

bool is_test_module(const Module &module) {
    return module.in_source_root && module.name.ends_with(TEST_MODULE_SUFFIX);
}

std::string test_name(const Symbol &test) {
    return test.module->name + "::" + test.name;
}

bool collect_tests(Program &program) {
    bool ok = true;

    for (const auto &module : program.modules) {
        size_t first = program.tests.size();

        for (const auto &[name, sym] : module->scope.symbols) {
            ok = check_symbol(program, *sym) && ok;
        }

        for (const auto &sym : module->scope.impl_functions) {
            ok = check_symbol(program, *sym) && ok;
        }

        if (ok && program.is_test_build() && is_test_module(*module) && program.tests.size() == first) {
            warning(Loc{.file = module->file.get(), .line = 1, .col = 1}, "this test file has no [[test]] function");
        }

        // In source order: a scope is a hash map.
        std::ranges::sort(std::span(program.tests).subspan(first), {}, [](const Symbol *sym) { return sym->loc.offset; });
    }

    return ok;
}

} // namespace cove
