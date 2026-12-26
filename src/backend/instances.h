// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#pragma once

#include <array>
#include <map>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

#include "sema/copies.h"
#include "sema/types.h"

// What printing C keeps as it goes, and the copies of generics it prints (spec 8.5). Program::copies holds them all: a call
// or a name with type arguments is looked up by the copy being printed, which each file lists once it names it.

namespace cove {

struct CpuCopy;
struct Mocks;
struct Module;
struct Program;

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

/** The C name a call or an operator calls; empty where the callee prints as written or `how` is not Function. */
struct CalledName {
    BoundCallee::How how = BoundCallee::How::Function;
    std::string name;
};

/** What the printer is in and has printed: the copy being printed, and the copies and instances each file names. */
class Instances {
public:
    explicit Instances(Program &program);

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

    /** The program printed. */
    const Program &program;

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
     * unless `as_type`), noted for the file, and for a generic function the name of what it names (callee_name).
     */
    std::string name_text(const NamePath &path, bool as_type);

    /** The C name `call`, a call or an operator, calls in the copy being printed (called_function, callee_name). */
    CalledName called_name(const Expr &call);

    /**
     * What Copies::callee holds for `at`, an operator, a call or a name at `loc`, in the copy or instance being printed.
     * An internal error when it holds nothing, as find_copies lists each such place that C spells.
     */
    const CopyCallee &callee(const void *at, const Loc &loc);

    /** The function copy being printed; null outside one. */
    const FunctionCopy *printed_copy() const;

    /** `type` with the arguments of the copy or instance being printed put in. */
    const SemType *substituted(const SemType *type);

    /** impl_type of `impl` with the arguments of the copy being printed put in (spec 8.6). */
    const SemType *copy_impl_type(const ImplDecl &impl);

    /**
     * `type` after substitution and without its own qualifiers, as a copy spells the temporary that copies a receiver or
     * an operand (c_type_spelling), which must be modifiable; notes the instances in it for the file.
     */
    std::string spelled_type(const SemType *type);

    /** Whether `type`, after substitution, is an integer or enum type that C's integer promotions change (C23 6.3.1.1). */
    bool promotes(const SemType *type);

    /** The instance `path` names, with the arguments of the copy or instance being printed put in. */
    TagInfo &struct_instance(const NamePath &path);

    /** Note `instance` for the file (file_structs); an internal error unless Copies::instances holds it. */
    void note_instance(TagInfo &instance);

    /** Note every instance `type` contains, behind a pointer or not. */
    void note_struct_types(const SemType *type);

    /** The C spelling of a type parameter of the copy or instance being printed: its argument. */
    std::string type_parameter_text(const TypeParam &param);

    /** The argument of a type parameter of the copy or instance being printed; null outside one. */
    const SemType *type_argument(const TypeParam &param);

    /** The C name of an instance's struct tag: the generic's C name and each argument's mangled form (spec 8.5). */
    static std::string struct_name(const TagInfo &instance);

    /** The function copies this module's C names, in the order printing meets them; printing one may append more. */
    const std::vector<const FunctionCopy *> &functions() const;

    /**
     * The modules of the hiding functions this module's copies call, and of the impl functions its operators and bound
     * calls call, each once (spec 8.6, 8.7); cleared by start_module.
     */
    const std::vector<const Module *> &impl_modules() const;

    /** Binds type parameters to their arguments while a copy or an instance prints. */
    class Scope {
    public:
        /** The arguments of the function copy `copy`, which is printed_copy until the scope ends; none for null. */
        Scope(Instances &instances, const FunctionCopy *copy);

        /** The arguments of `instance`. */
        Scope(Instances &instances, const TagInfo &instance);

        ~Scope();
        Scope(const Scope &) = delete;
        Scope &operator=(const Scope &) = delete;

    private:
        Instances &_instances;
        Substitution _saved;
        const FunctionCopy *_saved_copy;
        const TagInfo *_saved_instance;
    };

private:
    std::string callee_name(const CopyCallee &callee, bool always_inline);
    void note_copy(const FunctionCopy &copy);

    TypeTable &_types;

    /** The type arguments of the copy or instance being printed; empty for module code. */
    Substitution _substitution;

    /** The function copy and the instance being printed, null outside one. */
    const FunctionCopy *_printed_copy = nullptr;
    const TagInfo *_printed_instance = nullptr;

    /** The copies noted since start_module, in order and as a set. */
    std::vector<const FunctionCopy *> _functions;
    std::unordered_set<const FunctionCopy *> _function_seen;
    std::vector<const Module *> _impl_modules;

    /** Copies::instances. */
    std::unordered_set<const TagInfo *> _listed;

    /** The instances noted since start_file, in order and as a set. */
    std::vector<TagInfo *> _file_structs;
    std::unordered_set<const TagInfo *> _file_seen;
};

/** The printer's state, as it is a set of free functions with no context parameter. Null outside emission. */
void set_active_instances(Instances *instances);
Instances &active_instances();

} // namespace cove
