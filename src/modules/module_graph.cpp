// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include "modules/module_graph.h"

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <functional>
#include <iterator>
#include <ranges>
#include <sstream>
#include <unordered_map>
#include <unordered_set>

#include "support/diag.h"
#include "support/source.h"

namespace fs = std::filesystem;

namespace cove {

namespace {

constexpr std::string_view SOURCE_EXTENSION = ".cove";

/** The module name of an entry file that does not end in `.cove`, such as a script: a project's entry module's. */
constexpr std::string_view SCRIPT_MODULE = "main";

/** The reserved top-level module segment: `std::...` modules come only from the system directory (spec 2.6). */
constexpr std::string_view STD_SEGMENT = "std";

/** Linux's link to the running executable; the default system directory is found relative to it. */
constexpr const char *SELF_EXE = "/proc/self/exe";

/** True if `segment` can name a module: an identifier that is not a keyword and has no `__` (spec 3.6). */
bool is_valid_module_segment(const std::string &segment) {
    if (segment.empty() || is_keyword(segment) || segment.find("__") != std::string::npos) {
        return false;
    }

    auto ident_char = [](char c) { return std::isalnum(static_cast<unsigned char>(c)) != 0 || c == '_'; };

    return std::isdigit(static_cast<unsigned char>(segment[0])) == 0 &&
           std::all_of(segment.begin(), segment.end(), ident_char);
}

/** Discovers modules breadth-first from the entry file. */
class ModuleLoader {
public:
    ModuleLoader(Program &program, std::vector<fs::path> dirs) : _program(program), _dirs(std::move(dirs)) {}

    /** Load the entry file and everything it imports, transitively. */
    bool load(const fs::path &entry) {
        _program.entry = add_entry(entry);

        return _program.entry != nullptr && load_imports();
    }

    /**
     * Load each of `files` as an entry, the first being the program's, and what they import, transitively; for `tests`,
     * each is a test file and std::test is loaded too (spec 7.8).
     */
    bool load_entries(const std::vector<std::string> &files, bool tests) {
        for (const std::string &file : files) {
            Module *module = add_entry(fs::path(file).lexically_normal());

            if (module == nullptr) {
                return false;
            }

            module->is_test_file = tests;

            if (tests) {
                _program.test_modules.push_back(module);
            }
        }

        _program.entry = _program.modules.front().get();

        // The generated main calls std::test::run, so it is loaded whether a test imports it or not.
        Import runner;
        runner.path = {std::string(STD_SEGMENT), "test"};

        return (!tests || find_or_add(runner) != nullptr) && load_imports();
    }

private:
    /** Add a file of the source root as a module, named by its path; null after reporting why it cannot be one. */
    Module *add_entry(const fs::path &file) {
        std::vector<std::string> segments;

        return module_path_of(file, segments) ? add_module(segments, file, true) : nullptr;
    }

    /** Read every module added so far and each module they import, transitively. */
    bool load_imports() {
        for (size_t i = 0; i < _program.modules.size(); i++) {
            read_module(*_program.modules[i]);
        }

        return _ok;
    }

    /**
     * Compute the module path of the entry file from its location under the root; a file whose name does not end in
     * `.cove`, such as a script, is the module `main` of its directory.
     */
    bool module_path_of(const fs::path &file, std::vector<std::string> &segments) {
        const fs::path &root = _dirs.front();
        fs::path rel = file.lexically_relative(root);

        if (rel.empty() || *rel.begin() == "..") {
            error_general("entry file '" + file.string() + "' is not under the source root '" + root.string() + "'");

            return false;
        }

        // An entry file without the extension, such as a script, is named as if it were main.cove beside it (spec 2).
        if (rel.extension() == SOURCE_EXTENSION) {
            rel.replace_extension();
        } else {
            rel.replace_filename(SCRIPT_MODULE);
        }

        for (const fs::path &part : rel) {
            segments.push_back(part.string());

            if (!is_valid_module_segment(segments.back())) {
                error_general("'" + file.string() + "' cannot be a module: '" + segments.back() +
                              "' is not a valid module name segment");

                return false;
            }
        }

        if (segments.front() == STD_SEGMENT) {
            error_general("'" + file.string() + "' cannot be a module: the name 'std' is reserved for system modules");

            return false;
        }

        return true;
    }

    Module *add_module(const std::vector<std::string> &segments, const fs::path &file, bool in_source_root) {
        auto module = std::make_unique<Module>();
        module->index = static_cast<int>(_program.modules.size());
        module->name = join_path(segments, "::");
        module->mangle_prefix = join_path(segments, "__");
        module->in_source_root = in_source_root;
        _file_paths.push_back(file.lexically_normal().string());

        Module *raw = module.get();
        _by_name[module->name] = raw;
        _program.modules.push_back(std::move(module));

        return raw;
    }

    /** Read one module's file and import section, queueing the modules it imports. */
    void read_module(Module &module) {
        const std::string &path = _file_paths[static_cast<size_t>(module.index)];
        module.file = load_source(path);

        if (module.file == nullptr) {
            error_general(unreadable_source(path, path));
            _ok = false;

            return;
        }

        size_t carriage_return = module.file->text.find('\r');

        if (carriage_return != std::string::npos) {
            error(loc_at(*module.file, static_cast<uint32_t>(carriage_return)),
                  "carriage return in a Cove source file, which must use LF line endings, not CRLF (spec 7.1)");
            _ok = false;

            return;
        }

        if (!scan_import_section(*module.file, module.imports)) {
            _ok = false;

            return;
        }

        for (Import &import : module.imports.imports) {
            import.target = resolve_import(module, import);
        }
    }

    /** Find or queue the module an import names. Returns null for C headers and for errors (reported). */
    Module *resolve_import(Module &importer, const Import &import) {
        if (import.kind == ImportKind::CHeader) {
            return nullptr;
        }

        Module *target = find_or_add(import);

        if (target == nullptr) {
            _ok = false;

            return nullptr;
        }

        if (target == &importer) {
            error(import.loc, "module '" + importer.name + "' imports itself");
            _ok = false;

            return nullptr;
        }

        auto has_target = [target](const Import &earlier) { return earlier.target == target; };

        if (std::any_of(importer.imports.imports.begin(), importer.imports.imports.end(), has_target)) {
            error(import.loc, "module '" + target->name + "' is imported more than once");
            _ok = false;

            return nullptr;
        }

        return target;
    }

    /**
     * The file of the module at `stem` (`net/http`) in `dir`: its target file for the build's architecture
     * (`net/http.x86_64.cove`) if that exists, else `net/http.cove`, which may not exist either (spec 2.7). Each path
     * tested goes into `Program::looked_files`.
     */
    fs::path module_file(const fs::path &dir, const std::string &stem) {
        const std::string &arch = _program.target_arch;

        if (!arch.empty()) {
            fs::path target_file = (dir / (stem + "." + arch + std::string(SOURCE_EXTENSION))).lexically_normal();
            _program.looked_files.push_back(target_file.string());

            if (source_exists(target_file.string())) {
                return target_file;
            }
        }

        fs::path file = (dir / (stem + std::string(SOURCE_EXTENSION))).lexically_normal();
        _program.looked_files.push_back(file.string());

        return file;
    }

    /**
     * While the target is unknown (Program::target_problem), a target file of the module at `stem` in `dir`,
     * `<leaf>.<arch>.cove` with no `.` in `<arch>`, the first by name; else "".
     */
    std::string unknown_target_file(const fs::path &dir, const std::string &stem) const {
        fs::path parent = (dir / stem).parent_path();
        std::string leaf = fs::path(stem).filename().string() + ".";
        std::string found;
        std::error_code ec;

        if (!_program.target_arch.empty() || _program.target_problem.empty()) {
            return found;
        }

        for (fs::directory_iterator entry(parent, ec); !ec && entry != fs::directory_iterator(); entry.increment(ec)) {
            std::string name = entry->path().filename().string();
            bool shaped = name.size() > leaf.size() + SOURCE_EXTENSION.size() && name.starts_with(leaf) &&
                          name.ends_with(SOURCE_EXTENSION);
            std::string arch =
                shaped ? name.substr(leaf.size(), name.size() - leaf.size() - SOURCE_EXTENSION.size()) : "";
            std::string file = (parent / name).lexically_normal().string();

            if (!arch.empty() && arch.find('.') == std::string::npos && (found.empty() || file < found)) {
                found = file;
            }
        }

        return found;
    }

    Module *find_or_add(const Import &import) {
        std::string name = import.module_name();

        if (auto it = _by_name.find(name); it != _by_name.end()) {
            return it->second;
        }

        for (const std::string &segment : import.path) {
            if (!is_valid_module_segment(segment)) {
                error(import.loc, "'" + segment + "' is not a valid module name segment");

                return nullptr;
            }
        }

        std::string stem = join_path(import.path, "/");

        // A std module comes only from the system directory, the last one searched (spec 2.6).
        size_t first = import.path.front() == STD_SEGMENT ? _dirs.size() - 1 : 0;
        std::string looked;

        for (size_t i = first; i < _dirs.size(); i++) {
            if (std::string target = unknown_target_file(_dirs[i], stem); !target.empty()) {
                error(import.loc, "Cove cannot tell which file is module '" + name + "': '" + target +
                                      "' is a target file, and the target is unknown, as " + _program.target_problem +
                                      " (spec 2.7)");

                return nullptr;
            }

            fs::path file = module_file(_dirs[i], stem);

            if (source_exists(file.string())) {
                std::string dir = _dirs[i].string();

                if (std::ranges::find(_program.module_dirs, dir) == _program.module_dirs.end()) {
                    _program.module_dirs.push_back(dir);
                }

                return add_module(import.path, file, i == 0);  // _dirs[0] is the source root
            }

            looked += (looked.empty() ? "'" : ", '") + file.string() + "'";
        }

        error(import.loc, "cannot find module '" + name + "' (looked for " + looked + ")");

        return nullptr;
    }

    Program &_program;
    /** The source root, then the library directories, in search order. */
    std::vector<fs::path> _dirs;
    std::unordered_map<std::string, Module *> _by_name;
    std::vector<std::string> _file_paths;
    bool _ok = true;
};

/**
 * Tarjan's strongly connected components over the import graph.
 *
 * Tarjan emits a component only after every component reachable from it, so the output lists dependencies before
 * the modules that import them: a valid build order even with cycles.
 */
class BuildOrder {
public:
    explicit BuildOrder(const Program &program) : _state(program.modules.size()) {}

    std::vector<std::vector<Module *>> compute(const Program &program) {
        for (const auto &module : program.modules) {
            if (_state[static_cast<size_t>(module->index)].index < 0) {
                visit(module.get());
            }
        }

        return std::move(_components);
    }

private:
    struct NodeState {
        int index = -1;
        int lowlink = 0;
        bool on_stack = false;
    };

    void visit(Module *module) {
        NodeState &state = _state[static_cast<size_t>(module->index)];
        state.index = state.lowlink = _counter++;
        state.on_stack = true;
        _stack.push_back(module);

        for (const Import &import : module->imports.imports) {
            Module *dep = import.target;

            if (dep == nullptr) {
                continue;
            }

            NodeState &dep_state = _state[static_cast<size_t>(dep->index)];

            if (dep_state.index < 0) {
                visit(dep);
                state.lowlink = std::min(state.lowlink, dep_state.lowlink);
            } else if (dep_state.on_stack) {
                state.lowlink = std::min(state.lowlink, dep_state.index);
            }
        }

        if (state.lowlink == state.index) {
            pop_component(module);
        }
    }

    void pop_component(Module *root) {
        std::vector<Module *> component;
        Module *member = nullptr;

        do {
            member = _stack.back();
            _stack.pop_back();
            _state[static_cast<size_t>(member->index)].on_stack = false;
            component.push_back(member);
        } while (member != root);

        std::sort(component.begin(), component.end(), [](Module *a, Module *b) { return a->name < b->name; });
        _components.push_back(std::move(component));
    }

    std::vector<NodeState> _state;
    std::vector<Module *> _stack;
    std::vector<std::vector<Module *>> _components;
    int _counter = 0;
};

/** Add to `module.reexports` every module `from` re-exports, directly or not, other than `module` (spec 2.2). */
void add_reexports(Module &module, const Module &from) {
    for (const Import &import : from.imports.imports) {
        bool is_new = import.is_export && import.target != nullptr && import.target != &module &&
                      std::ranges::find(module.reexports, import.target) == module.reexports.end();

        if (is_new) {
            module.reexports.push_back(import.target);
            add_reexports(module, *import.target);
        }
    }
}

/**
 * The directories searched for modules, the source root `root` first, then `library_dirs`; records the root as the
 * first of `program.module_dirs`.
 */
std::vector<fs::path> search_dirs(const std::string &root, const std::vector<std::string> &library_dirs,
                                  Program &program) {
    fs::path root_path = fs::path(root).lexically_normal();

    if (root_path.empty()) {
        root_path = ".";
    }

    program.module_dirs = {root_path.string()};
    std::vector<fs::path> dirs{root_path};
    dirs.insert(dirs.end(), library_dirs.begin(), library_dirs.end());

    return dirs;
}

/** Compute the build order of the loaded modules, each module's component in it and its re-exports (spec 2.2, 2.3). */
void finish_graph(Program &program) {
    program.build_order = BuildOrder(program).compute(program);

    for (size_t k = 0; k < program.build_order.size(); k++) {
        for (Module *module : program.build_order[k]) {
            module->component = k;
        }
    }

    for (const auto &module : program.modules) {
        add_reexports(*module, *module);
    }
}

} // namespace

std::vector<size_t> Program::dependencies(size_t component) const {
    std::vector<size_t> found;

    for (const Module *module : build_order[component]) {
        for (const Import &import : module->imports.imports) {
            size_t target = import.target != nullptr ? import.target->component : component;

            if (target != component && std::ranges::find(found, target) == found.end()) {
                found.push_back(target);
            }
        }
    }

    return found;
}

bool Program::includes_types_of(size_t component, size_t other) const {
    std::vector<size_t> pending{component};
    std::vector<bool> seen(build_order.size());

    while (!pending.empty() && !seen[other]) {
        size_t next = pending.back();
        pending.pop_back();

        if (!seen[next]) {
            seen[next] = true;
            std::ranges::copy(dependencies(next), std::back_inserter(pending));
        }
    }

    return seen[other];
}

void add_imports(std::vector<const Module *> &included, const Module &module) {
    for (const Import &import : module.imports.imports) {
        if (import.target == nullptr) {
            continue;
        }

        std::vector<const Module *> reached{import.target};
        reached.insert(reached.end(), import.target->reexports.begin(), import.target->reexports.end());

        for (const Module *target : reached) {
            if (std::ranges::find(included, target) == included.end()) {
                included.push_back(target);
            }
        }
    }
}

std::vector<CHeaderLine> Program::c_headers(size_t component) const {
    std::vector<CHeaderLine> lines;
    std::vector<bool> walked(build_order.size());

    // A component's dependencies first, so its own headers may rely on theirs, as they do when read (spec 2.4).
    auto walk = [&](auto &self, size_t k) -> void {
        walked[k] = true;

        for (size_t dependency : dependencies(k)) {
            if (!walked[dependency]) {
                self(self, dependency);
            }
        }

        for (const Module *module : build_order[k]) {
            for (const Import &import : module->imports.imports) {
                auto same = [&](const CHeaderLine &seen) { return seen.import->header == import.header; };

                if (import.kind == ImportKind::CHeader && std::ranges::none_of(lines, same)) {
                    lines.push_back({&import, module});
                }
            }
        }
    };

    walk(walk, component);

    return lines;
}

std::vector<LinkItem> Program::link_items() const {
    std::vector<LinkItem> items;

    auto add = [&](const std::vector<std::string> &names, bool is_package) {
        for (const std::string &name : names) {
            LinkItem item{.name = name, .is_package = is_package};

            if (std::ranges::find(items, item) == items.end()) {
                items.push_back(item);
            }
        }
    };

    for (const auto &component : std::views::reverse(build_order)) {
        for (const Module *module : component) {
            for (const Import &import : module->imports.imports) {
                add(import.libs, false);
                add(import.packages, true);
            }
        }
    }

    return items;
}

std::vector<std::string> library_dirs() {
    std::vector<std::string> dirs;
    const char *path = std::getenv("COVE_PATH");
    std::istringstream entries(path != nullptr ? path : "");

    for (std::string entry; std::getline(entries, entry, ':');) {
        if (!entry.empty()) {
            dirs.push_back(fs::absolute(entry).lexically_normal().string());
        }
    }

    const char *home = std::getenv("COVE_HOME");
    std::error_code ec;

    fs::path system = home != nullptr && *home != '\0' ? fs::absolute(home)
                                                       : fs::read_symlink(SELF_EXE, ec).parent_path() / "../lib/cove";

    dirs.push_back(system.lexically_normal().string());

    return dirs;
}

bool load_program(const std::string &entry_path, const std::string &root, const std::vector<std::string> &library_dirs,
                  Program &program) {
    fs::path entry = fs::path(entry_path).lexically_normal();
    std::vector<fs::path> dirs = search_dirs(root.empty() ? entry.parent_path().string() : root, library_dirs, program);

    if (!source_exists(entry.string())) {
        error_general("cannot find entry file '" + entry_path + "'");

        return false;
    }

    if (!ModuleLoader(program, dirs).load(entry)) {
        return false;
    }

    finish_graph(program);

    return true;
}

bool load_tests(const std::vector<std::string> &files, const std::string &root,
                const std::vector<std::string> &library_dirs, Program &program) {
    std::vector<fs::path> dirs = search_dirs(root, library_dirs, program);

    if (!ModuleLoader(program, dirs).load_entries(files, true)) {
        return false;
    }

    finish_graph(program);

    return true;
}

bool load_files(const std::vector<std::string> &files, const std::string &root,
                const std::vector<std::string> &library_dirs, Program &program) {
    std::vector<fs::path> dirs = search_dirs(root, library_dirs, program);

    if (!ModuleLoader(program, dirs).load_entries(files, false)) {
        return false;
    }

    finish_graph(program);

    return true;
}

void print_module_graph(const Program &program, std::ostream &out) {
    out << "modules:\n";

    for (const auto &module : program.modules) {
        out << "  " << module->name << " (" << module->file->path << ")\n";

        for (const Import &import : module->imports.imports) {
            bool c_header = import.kind == ImportKind::CHeader;

            out << (import.is_export ? "    export import " : "    import ")
                << (c_header ? "c \"" + import.header + "\"" : import.module_name());

            auto print_names = [&](const char *keyword, const std::vector<std::string> &names) {
                for (size_t i = 0; i < names.size(); i++) {
                    out << (i == 0 ? std::string(" ") + keyword + " \"" : ", \"") << names[i] << "\"";
                }
            };

            print_names("link", import.libs);
            print_names("pkg", import.packages);
            out << "\n";
        }
    }

    out << "build order:\n";

    for (size_t i = 0; i < program.build_order.size(); i++) {
        const std::vector<Module *> &component = program.build_order[i];
        out << "  " << i + 1 << ".";

        for (const Module *module : component) {
            out << " " << module->name;
        }

        out << (component.size() > 1 ? "  (import cycle)\n" : "\n");
    }
}

} // namespace cove
