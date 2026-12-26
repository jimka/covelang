// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include "backend/c_printer.h"
#include "backend/instances.h"
#include "program.h"
#include "support/diag.h"

// The C of mocks (spec 7.9): hooks, the uses of mocked C functions, and the calls of std::test's mock and unmock.

namespace cove {

namespace {

/** What mock and unmock print where mocks have no hooks, so that no test goes on without its mock. */
constexpr const char *MOCKS_OFF = "std__test__skip(\"mocks are off under --release\")";

/**
 * The C name of `function`'s definition being printed, or of the generic copy being printed, an always-inline copy's
 * or one for the functions of its `inline` parameters being its ordinary copy's: what a mock's hook goes by, which
 * those copies test too.
 */
std::string ordinary_copy_name(const Symbol &function) {
    return function.is_generic() ? active_instances().printed_copy().ordinary : function.c_name;
}

/** The hook of `function`, a function's or copy's C name, registered so that it is declared and defined. */
std::string hook_name(const std::string &function) {
    return *active_instances().mocks.used_hooks.insert(function + "__mock__").first;
}

/**
 * The adapter from `fake` to `target`, a function with several results of C name `name`: each returns a struct of its
 * own, so the adapter returns what the fake returns in the target's struct.
 */
std::string adapter(const NamePath &target, const std::string &name, const std::string &fake) {
    const Symbol &sym = *target.to.sym();
    const Decl &decl = sym.definition != nullptr ? *sym.definition : *sym.decl;
    std::vector<const SemType *> args = target.rare->head_type_arg_types;
    args.insert(args.end(), target.type_arg_types.begin(), target.type_arg_types.end());

    Instances &instances = active_instances();
    Instances::Scope scope(instances, bind_function_type_args(sym, args),
                           FunctionCopy{&sym, args, name, false, {}, name});
    std::string out = "cove_fake" + std::to_string(instances.mocks.adapters++) + "__";
    std::string head = function_base_text(decl) + " " + declarator_text(decl.type, out);
    std::string text = "[[maybe_unused]] static " + head + " { " + forwarded_return_text(decl, fake) + " }\n";
    instances.adapters += without_marks(text);

    return out;
}

} // namespace

std::string use_text(const NamePath &path) {
    std::string name = name_text(path, false);
    Instances &instances = active_instances();
    const Symbol *sym = path.to.sym();
    const Binding &local = path.to;
    bool binding = sym != nullptr && sym->kind == SymbolKind::Function && sym->definition == nullptr;
    // A block-scope declaration of a function, `int atoi(const char *);`, names the external function (C23 6.2.2).
    bool local_function = local.decl() != nullptr && local.decl()->type->kind == TypeKind::Function;
    bool from_c = sym == nullptr && (local.decl() == nullptr || local_function) && local.param() == nullptr &&
                  local.enumerator() == nullptr;

    if ((!binding && !from_c) || !instances.mocks.c_functions.contains(name) ||
        path.loc().file == instances.mocks.unmocked) {
        return name;
    }

    if (instances.in_static_initializer) {
        error(path.loc(), "'" + name + "' is mocked by a test, and a static initializer cannot follow a mock; put a "
                              "Cove function in between and mock that (spec 7.9)");
    }

    std::string hook = hook_name(name);

    // A function designator, as the name is, so `&f` keeps working. typeof(f) also leaves out gcc's const and pure.
    return "(*(" + hook + " != nullptr ? (typeof(" + name + ") *)" + hook + " : &" + name + "))";
}

std::string hook_prologue(const Decl &function) {
    Instances &instances = active_instances();
    const Symbol *sym = function.sym;

    if (!instances.mocks.functions.contains(sym)) {
        return "";
    }

    // An always-inline copy tests its ordinary copy's hook.
    std::string name = ordinary_copy_name(*sym);
    std::string hook = hook_name(name);
    std::string callee = "((typeof(" + name + ") *)" + hook + ")";

    return " if (" + hook + " != nullptr) { " + forwarded_return_text(function, callee) + " }";
}

std::string mock_text(const Expr &call, bool mocks) {
    const NamePath &target = call.args[0]->name;
    std::string name = name_text(target, false);
    std::string type = "typeof(" + name + ") *";
    bool hooks = active_instances().mocks.hooks;
    std::string value = hooks ? "nullptr" : "sizeof(" + type + ")";

    if (mocks) {
        bool several = target.to.sym() != nullptr && target.to.sym()->decl->group->base->kind == TypeKind::Results;
        std::string fake = expr_text(call.args[1]);

        // With one result check_mock compared the fake's type, but for types Cove cannot see, which C compares here:
        // the selection has no association for another.
        value = !several ? "_Generic((" + fake + "), " + type + ": (" + fake + "))"
                : hooks  ? adapter(target, name, fake)
                         : fake;
    }

    if (!hooks) {
        return "((void)" + value + ", " + MOCKS_OFF + ")";
    }

    return "((void)(" + hook_name(name) + " = (void (*)(void))" + value + "))";
}

} // namespace cove
