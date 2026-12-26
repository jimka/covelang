// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include "backend/instances.h"

#include <algorithm>
#include <utility>

#include "backend/c_printer.h"
#include "program.h"
#include "support/diag.h"

namespace cove {

namespace {

Instances *active = nullptr;

} // namespace

void set_active_instances(Instances *instances) {
    active = instances;
}

Instances &active_instances() {
    return *active;
}

Instances::Scope::Scope(Instances &instances, const FunctionCopy *copy)
    : _instances(instances),
      _saved(std::exchange(instances._substitution, copy != nullptr ? bind_function_type_args(*copy->generic, copy->args)
                                                                   : Substitution{})),
      _saved_copy(std::exchange(instances._printed_copy, copy)),
      _saved_instance(std::exchange(instances._printed_instance, nullptr)) {}

Instances::Scope::Scope(Instances &instances, const TagInfo &instance)
    : _instances(instances),
      _saved(std::exchange(instances._substitution, bind_type_params(instance.def->type_params, instance.type_args))),
      _saved_copy(std::exchange(instances._printed_copy, nullptr)),
      _saved_instance(std::exchange(instances._printed_instance, &instance)) {}

Instances::Scope::~Scope() {
    _instances._substitution = std::move(_saved);
    _instances._printed_copy = _saved_copy;
    _instances._printed_instance = _saved_instance;
}

Instances::Instances(Program &program)
    : mocks(program.mocks), c_macros(program.c_macros), program(program), _types(program.types),
      _listed(program.copies.instances.begin(), program.copies.instances.end()) {}

void Instances::start_module() {
    adapters.clear();
    declared_functions = 0;
    _functions.clear();
    _function_seen.clear();
    _impl_modules.clear();
    start_file();
}

void Instances::start_file() {
    _file_structs.clear();
    _file_seen.clear();
}

const std::vector<TagInfo *> &Instances::file_structs() const {
    return _file_structs;
}

const std::vector<const FunctionCopy *> &Instances::functions() const {
    return _functions;
}

const std::vector<const Module *> &Instances::impl_modules() const {
    return _impl_modules;
}

std::string Instances::struct_name(const TagInfo &instance) {
    return copy_c_name(*instance.sym, instance.type_args);
}

void Instances::note_instance(TagInfo &instance) {
    if (!_file_seen.insert(&instance).second) {
        return;
    }

    if (!_listed.contains(&instance)) {
        error(instance.sym->loc, "internal error: the program's instances lack '" +
                                     describe_type(_types.tag_type(instance)) + "', which its C needs");
    }

    _file_structs.push_back(&instance);
}

TagInfo &Instances::struct_instance(const NamePath &path) {
    return _types.instance_tag(*path.to.sym(), _types.substitute_all(path.type_arg_types, _substitution));
}

void Instances::note_struct_types(const SemType *type) {
    if (type->kind == SemKind::Tag && !type->tag->type_args.empty()) {
        note_instance(*type->tag);
    }

    for (const SemType *part : type_parts(type)) {
        note_struct_types(part);
    }
}

std::string Instances::name_text(const NamePath &path, bool as_type) {
    if (path.to.sym()->kind == SymbolKind::Tag) {
        TagInfo &instance = struct_instance(path);
        note_instance(instance);
        std::string name = struct_name(instance);

        return as_type ? "struct " + name : name;
    }

    return callee_name(callee(&path, path.loc()), false);
}

const CopyCallee &Instances::callee(const void *at, const Loc &loc) {
    static const CopyCallee NONE;
    const void *in = _printed_copy != nullptr ? static_cast<const void *>(_printed_copy) : _printed_instance;
    const CopyCallee *found = program.copies.callee(in, at);

    if (found == nullptr) {
        std::string where = _printed_copy != nullptr       ? "'" + _printed_copy->c_name + "'"
                            : _printed_instance != nullptr ? "'" + struct_name(*_printed_instance) + "'"
                                                           : "ordinary code";
        error(loc, "internal error: the program's copies lack what " + where + " calls here");
    }

    return found != nullptr ? *found : NONE;
}

CalledName Instances::called_name(const Expr &call) {
    const Callee &written = call.called->callee;
    const Symbol *function = called_function(call);
    bool bound = written.kind == Callee::Kind::Bound;

    if (!bound && (function == nullptr || call.forwards_va)) {
        return {.name = function != nullptr ? va_variant_name(*function) : ""};
    }

    if (!bound && call.kind == ExprKind::Call && !function->is_generic()) {
        std::string printed = function_name(*function, call.always_inline);

        return {.name = written.kind == Callee::Kind::Function && printed == function->c_name ? "" : printed};
    }

    const CopyCallee &found = callee(&call, call.loc);

    return {found.how, callee_name(found, call.always_inline)};
}

/** The C name of `callee`, noting its copy, or the module of a function that has none; empty where it is no function. */
std::string Instances::callee_name(const CopyCallee &callee, bool always_inline) {
    if (callee.copy != nullptr) {
        note_copy(*callee.copy);

        return callee.copy->c_name;
    }

    if (callee.function == nullptr) {
        return "";
    }

    if (std::ranges::find(_impl_modules, callee.function->module) == _impl_modules.end()) {
        _impl_modules.push_back(callee.function->module);
    }

    return function_name(*callee.function, always_inline);
}

/** Note `copy` for the module, after the copies its `inline` parameters stand for, and what its head names. */
void Instances::note_copy(const FunctionCopy &copy) {
    if (_function_seen.contains(&copy)) {
        return;
    }

    for (const PassedFunction &passed : copy.functions) {
        if (passed.copy != nullptr) {
            note_copy(*passed.copy);
        }
    }

    _function_seen.insert(&copy);
    _functions.push_back(&copy);

    for (const SemType *arg : copy.args) {
        note_struct_types(arg);
    }

    if (copy.ordinary != nullptr) {
        note_copy(*copy.ordinary);
    }
}

const FunctionCopy *Instances::printed_copy() const {
    return _printed_copy;
}

const SemType *Instances::substituted(const SemType *type) {
    return _types.substitute(type, _substitution);
}

const SemType *Instances::copy_impl_type(const ImplDecl &impl) {
    return substituted(impl_type(_types, impl));
}

std::string Instances::spelled_type(const SemType *type) {
    const SemType *spelled = _types.without_quals(substituted(type));
    note_struct_types(spelled);

    return c_type_spelling(spelled);
}

bool Instances::promotes(const SemType *type) {
    const SemType *own = _types.without_quals(substituted(type));

    return is_integer(own) && _types.promoted(own) != own;
}

std::string Instances::type_parameter_text(const TypeParam &param) {
    const SemType *argument = type_argument(param);

    // A file that spells an instance argument defines it (spec 8.5).
    if (argument != nullptr) {
        note_struct_types(argument);
    }

    return argument != nullptr ? c_type_spelling(argument) : param.name.name;
}

const SemType *Instances::type_argument(const TypeParam &param) {
    auto bound = _substitution.find(&param);

    return bound != _substitution.end() ? bound->second : nullptr;
}

} // namespace cove
