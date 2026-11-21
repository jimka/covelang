#pragma once

#include <set>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include "sema/types.h"

// The copies of generic declarations the backend prints (spec 8.5). Copies are found while the C is printed: printing a
// name with type arguments substitutes the arguments of the copy being printed and registers the result.

namespace cove {

/** One copy of a generic function: the function, its type arguments and the C name of the copy. */
struct FunctionCopy {
    const Symbol *generic = nullptr;
    std::vector<const SemType *> args;
    std::string c_name;
};

/** The registry of the function copies of the module being printed and the struct instances of the program. */
class Instances {
public:
    explicit Instances(TypeTable &types) : _types(types) {}

    /** Forget the previous module's function copies: each module that uses a copy has a `static` copy of its own. */
    void start_module();

    /**
     * The C name for `path`, a name written with type arguments: `struct <name>` for a generic struct (the bare name
     * unless `as_type`), the copy's name for a generic function. Registers what it names.
     */
    std::string name_text(const NamePath &path, bool as_type);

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

    /** The C name of an instance's struct tag: the generic's C name and each argument's mangled form (spec 8.5). */
    static std::string struct_name(const TagInfo &instance);

    /** This module's function copies in the order found; printing a copy may append more. */
    const std::vector<FunctionCopy> &functions() const;

    /** The program's struct instances in the order found; printing or ordering one may append more. */
    const std::vector<TagInfo *> &structs() const;

    /** Binds type parameters to their arguments while a copy or an instance prints. */
    class Scope {
    public:
        Scope(Instances &instances, Substitution substitution);
        ~Scope();
        Scope(const Scope &) = delete;
        Scope &operator=(const Scope &) = delete;

    private:
        Instances &_instances;
        Substitution _saved;
    };

private:
    std::vector<const SemType *> substituted_args(const NamePath &path);
    bool fits(const std::vector<const SemType *> &args, const Symbol &generic) const;

    TypeTable &_types;

    /** The type arguments of the copy or instance being printed; empty for module code. */
    Substitution _substitution;

    std::vector<FunctionCopy> _functions;
    std::set<std::pair<const Symbol *, std::vector<const SemType *>>> _function_keys;
    std::vector<TagInfo *> _structs;
    /** Each instance met, and whether it was registered: one nesting too deeply is reported once and left out. */
    std::unordered_map<const TagInfo *, bool> _registered;
};

/** The registry the printer reaches: it is a set of free functions with no context parameter. Null outside emission. */
void set_active_instances(Instances *instances);
Instances &active_instances();

} // namespace cove
