// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#pragma once

#include <array>
#include <map>
#include <set>
#include <string>
#include <tuple>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

#include "sema/types.h"

// The copies of generic declarations the backend prints (spec 8.5). Copies are found while the C is printed: printing a
// name with type arguments substitutes the arguments of the copy being printed and registers the result.

namespace cove {

struct CpuCopy;
struct ImplTable;
struct Mocks;
struct Module;
struct Program;
class PrintedNames;

/**
 * One copy of a generic function: the function, its type arguments, the C name of the copy, whether it is the
 * always-inline copy that `[[inline]]` calls call (spec 7.5), and the functions its `inline` parameters receive (spec
 * 8.5).
 */
struct FunctionCopy {
    const Symbol *generic = nullptr;
    std::vector<const SemType *> args;
    std::string c_name;
    bool always_inline = false;

    /**
     * Per parameter of the copied function: the C name of the function its argument names, for an `inline` one; empty
     * when no argument names one, so the copy is the shared one.
     */
    std::vector<std::string> functions;

    /** The copy's name without `__fn__` parts or the always-inline suffix, which a mock's hook goes by (spec 7.9). */
    std::string ordinary;
};

/** A name or member an expansion call prints as its place (expansion_leaf), and the spelling it stands for. */
struct ExpansionLeaf {
    const Expr *expr = nullptr;
    std::string spelling;
};

/** The outermost expansion call being printed: the module whose C file its question is asked in, and its leaves. */
struct Expansion {
    const Module *module = nullptr;
    std::vector<ExpansionLeaf> leaves;
};

/** The lines around a piece of printed text that give its names the macros its module has (guarded, spec 8.5). */
struct MacroGuard {
    std::string save;
    std::string restore;
};

/** The registry of the function copies of the module being printed and the struct instances of the program. */
class Instances {
public:
    /** @param printed - the program's printed C names, which each new copy and instance claims (spec 3.6). */
    Instances(TypeTable &types, const ImplTable &impls, Mocks &mocks, const std::unordered_set<std::string> &c_macros,
              PrintedNames &printed)
        : mocks(mocks), c_macros(c_macros), _types(types), _impls(impls), _printed(printed) {}

    /** The program's mocks, with the hooks printing uses (spec 7.9). */
    Mocks &mocks;

    /** Every name a C file of the program defines as a macro (Program::c_macros), for the calls that may expand one. */
    const std::unordered_set<std::string> &c_macros;

    /** The adapters of the mocks the module being printed makes (spec 7.9); cleared by start_module. */
    std::string adapters;

    /** How many of functions() have their prototypes printed (copy_prototypes); cleared by start_module. */
    size_t declared_functions = 0;

    /** While true, a static initializer prints, which cannot test a hook (spec 7.9). */
    bool in_static_initializer = false;

    /** While true, a macro's argument prints, which the preprocessor ends at a comma outside parentheses (C23 6.10.5). */
    bool in_macro_argument = false;

    /** The program printed, set by emit_program, whose C reader asks the expansion questions. */
    const Program *program = nullptr;

    /** The outermost expansion call being printed (call_text); null outside one. */
    Expansion *expansion = nullptr;

    /** The callee being printed (call_body_text), which is no leaf. */
    const Expr *printing_callee = nullptr;

    /** Set when an assert prints, so that the program gets cove_assert__ (spec 7.4). */
    bool printed_assert = false;

    /**
     * While a copy of a `[[cpu]]` function prints, the function, and the index of the copy's set in its cpu_sets, which
     * is their count for the copy for the build's flags (spec 7.18); else null.
     */
    const Decl *cpu_function = nullptr;
    size_t cpu_set = 0;

    /** The names file's lines printing finds (Program::debug_names), each as often as it is printed. */
    std::vector<std::array<std::string, 4>> debug_names;

    /** Program::cpu_copies, which printing fills, where the program keeps its `[[cpu]]` copies; else null. */
    std::vector<CpuCopy> *cpu_copies = nullptr;

    /**
     * The guard of each module's pieces per reader, null for a header's piece, each made once (guarded): what it is
     * made of, the modules' written_names and macros, is complete before printing.
     */
    std::map<std::pair<const Module *, const Module *>, MacroGuard> guards;

    /** Forget the previous module's function copies: each module that uses a copy has a `static` copy of its own. */
    void start_module();

    /** Start a new generated file: forget the instances the previous one spelled. start_module calls it. */
    void start_file();

    /** The instances spelled since start_file, each once, in the order first spelled (spec 8.5). */
    const std::vector<TagInfo *> &file_structs() const;

    /**
     * The C name for `path`, a name written with type arguments: `struct <name>` for a generic struct (the bare name
     * unless `as_type`), the copy's name for a generic function, its always-inline copy's when `inline_call`, the
     * `[[inline]]` call it is the callee of, is given (spec 7.5). Registers what it names.
     */
    std::string name_text(const NamePath &path, bool as_type, const Expr *inline_call = nullptr,
                          const std::vector<std::string> &functions = {});

    /**
     * The C name of the copy of the generic impl method `method` for the type `receiver`, which gives a generic impl's
     * parameters their arguments (impl_arguments), and the method's own `args`: substituted, registered, or the
     * instance's own function that hides it (spec 8.6); the always-inline copy when `inline_call`, the `[[inline]]`
     * call it is the callee of, is given; the copy for `functions`, those its `inline` parameters receive
     * (called_functions), when one names a function.
     */
    std::string method_copy_name(const Symbol &method, const SemType *receiver,
                                 const std::vector<const SemType *> &args, const Expr *inline_call = nullptr,
                                 const std::vector<std::string> &functions = {});

    /**
     * Per parameter of `callee`, the C name of the function its argument in `call` names, argument `i` meeting
     * parameter `skipped + call.argument_position(i)`, after `self` (spec 7.16): for an `inline` parameter, an
     * argument that is, without parentheses and one `&`, the name of a function, of a copy, or of an `inline` parameter
     * of the copy being printed that received one (spec 8.5); empty for any other parameter or argument, and none at
     * all unless `callee` is a generic function with `inline` parameters.
     */
    std::vector<std::string> called_functions(const Symbol *callee, const Expr &call, size_t skipped);

    /**
     * The C name to call for `method` of `trait` on `type` with the method's own `args`, after substitution (spec 8.7,
     * 8.8): the impl function, its inline copy or a copy; empty when no impl defines it, for a built-in type that
     * satisfies an operator trait as C does. Its module joins impl_modules.
     */
    std::string bound_callee(const SemType *type, const Symbol &trait, const std::string &method,
                             const std::vector<const SemType *> &args);

    /** The function copy being printed; one with no generic and empty names outside one. */
    const FunctionCopy &printed_copy() const;

    /** `type` with the arguments of the copy or instance being printed put in. */
    const SemType *substituted(const SemType *type);

    /** impl_type of `impl` with the arguments of the copy being printed put in (spec 8.6). */
    const SemType *copy_impl_type(const ImplDecl &impl);

    /**
     * `type` after substitution and without its own qualifiers, as a copy spells the temporary that copies a receiver or
     * an operand (c_type_spelling), which must be modifiable; registers the instances in it.
     */
    std::string spelled_type(const SemType *type);

    /** Whether `type`, after substitution, is an integer or enum type that C's integer promotions change (C23 6.3.1.1). */
    bool promotes(const SemType *type);

    /** The instance `path` names, with the arguments of the copy or instance being printed put in; not registered. */
    TagInfo &struct_instance(const NamePath &path);

    /**
     * Register `instance` unless its arguments nest too deeply, which is reported (spec 8.5).
     *
     * @returns true if it is registered, so the types header defines it.
     */
    bool register_instance(TagInfo &instance);

    /** Register every struct instance `type` contains, behind a pointer or not. */
    void note_struct_types(const SemType *type);

    /** The C spelling of a type parameter of the copy or instance being printed: its argument. */
    std::string type_parameter_text(const TypeParam &param);

    /** The argument of a type parameter of the copy or instance being printed; null outside one. */
    const SemType *type_argument(const TypeParam &param);

    /** The C name of an instance's struct tag: the generic's C name and each argument's mangled form (spec 8.5). */
    static std::string struct_name(const TagInfo &instance);

    /** This module's function copies in the order found; printing a copy may append more. */
    const std::vector<FunctionCopy> &functions() const;

    /** The program's struct instances in the order found; printing or ordering one may append more. */
    const std::vector<TagInfo *> &structs() const;

    /**
     * The modules of the hiding functions this module's copies call, and of the impl functions its operators and bound
     * calls call, each once (spec 8.6, 8.7); cleared by start_module.
     */
    const std::vector<const Module *> &impl_modules() const;

    /** Binds type parameters to their arguments while a copy or an instance prints. */
    class Scope {
    public:
        /** Binds `substitution` and, for a function copy, the `copy` (printed_copy) until the scope ends. */
        Scope(Instances &instances, Substitution substitution, FunctionCopy copy = {});
        ~Scope();
        Scope(const Scope &) = delete;
        Scope &operator=(const Scope &) = delete;

    private:
        Instances &_instances;
        Substitution _saved;
        FunctionCopy _saved_copy;
    };

private:
    std::vector<const SemType *> substituted(const std::vector<const SemType *> &types);
    std::string copy_name(const Symbol &generic, std::vector<const SemType *> args, const Expr *inline_call,
                          std::vector<std::string> functions);
    std::string function_named(const Expr *arg);
    void claim_copy(const Symbol &generic, const std::vector<const SemType *> &args, const std::string &name);
    std::string impl_function_name(const Symbol &function);
    bool fits(const std::vector<const SemType *> &args, const Symbol &generic) const;
    std::vector<const SemType *> followed_types(const SemType *type);
    const Symbol *endless_generic(const SemType *type, size_t index);
    const Symbol *endless_named();

    TypeTable &_types;
    const ImplTable &_impls;
    PrintedNames &_printed;

    /** The type arguments of the copy or instance being printed; empty for module code. */
    Substitution _substitution;
    /** The function copy being printed; one with no generic for module code and instances. */
    FunctionCopy _printed_copy;

    std::vector<FunctionCopy> _functions;
    std::set<std::tuple<const Symbol *, std::vector<const SemType *>, std::vector<std::string>, bool>> _function_keys;
    std::vector<TagInfo *> _structs;
    std::vector<const Module *> _impl_modules;
    /**
     * Each instance met, and whether it was registered: one that nests too deeply, or reaches through its fields one
     * that does (endless_generic), is reported once and left out.
     */
    std::unordered_map<const TagInfo *, bool> _registered;
    /** The types endless_generic found to end, as their instances nest little enough; others are walked again. */
    std::unordered_set<const SemType *> _ends;
    /** The types the walk from the instance endless_generic was asked about has met; met again, each ends there. */
    std::unordered_set<const SemType *> _endless_walked;
    /** The types endless_generic is in, from the instance it was asked about, each with its followed_types index. */
    std::vector<std::pair<const SemType *, size_t>> _endless_path;

    /** The registered instances spelled since start_file, in the order first spelled, and as a set. */
    std::vector<TagInfo *> _file_structs;
    std::unordered_set<const TagInfo *> _file_seen;
};

/** The registry the printer reaches: it is a set of free functions with no context parameter. Null outside emission. */
void set_active_instances(Instances *instances);
Instances &active_instances();

} // namespace cove
