// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include "modules/module_graph.h"

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <functional>
#include <map>
#include <ranges>
#include <set>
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

/** The end of a test file's module name (spec 7.8), as find_test_files' `_test.cove`. */
constexpr std::string_view TEST_MODULE_SUFFIX = "_test";

/**
 * Whether a module named `name`, found in the source root or not, is a test file: only in a project's build (spec 7.8).
 */
bool test_module(const Program &program, const std::string &name, bool in_source_root) {
    return program.project_build && in_source_root && name.ends_with(TEST_MODULE_SUFFIX);
}

/** True if `segment` can name a module: an identifier that is not a keyword and has no `__` (spec 3.6). */
bool is_valid_module_segment(const std::string &segment) {
    if (segment.empty() || is_keyword(segment) || segment.find("__") != std::string::npos) {
        return false;
    }

    auto ident_char = [](char c) { return std::isalnum(static_cast<unsigned char>(c)) != 0 || c == '_'; };

    return std::isdigit(static_cast<unsigned char>(segment[0])) == 0 &&
           std::all_of(segment.begin(), segment.end(), ident_char);
}

/** Why the module path `segments` cannot name a module of the source root, or "" when it can (spec 2.6, 3.6). */
std::string path_problem(const std::vector<std::string> &segments) {
    auto invalid = std::ranges::find_if_not(segments, is_valid_module_segment);

    if (invalid != segments.end()) {
        return "'" + *invalid + "' is not a valid module name segment";
    }

    return segments.front() == STD_SEGMENT ? "the name 'std' is reserved for system modules" : "";
}

/**
 * The file of the module at `stem` (`net/http`) in `dir`: its target file for the architecture `arch`
 * (`net/http.x86_64.cove`) if that exists, else `net/http.cove`, which may not exist either (spec 2.7).
 *
 * @param arch - the build's architecture; empty while the target is unknown.
 * @param tested - receives each path tested; null for none.
 */
fs::path module_file(const fs::path &dir, const std::string &stem, const std::string &arch,
                     std::vector<std::string> *tested) {
    if (!arch.empty()) {
        fs::path target_file = (dir / (stem + "." + arch + std::string(SOURCE_EXTENSION))).lexically_normal();

        if (tested != nullptr) {
            tested->push_back(target_file.string());
        }

        if (source_exists(target_file.string())) {
            return target_file;
        }
    }

    fs::path file = (dir / (stem + std::string(SOURCE_EXTENSION))).lexically_normal();

    if (tested != nullptr) {
        tested->push_back(file.string());
    }

    return file;
}

/**
 * While `program`'s target is unknown (Program::target_problem), a target file of the module at `stem` in `dir`,
 * `<leaf>.<arch>.cove` with no `.` in `<arch>`, the first by name; else "".
 */
std::string unknown_target_file(const Program &program, const fs::path &dir, const std::string &stem) {
    fs::path parent = (dir / stem).parent_path();
    std::string leaf = fs::path(stem).filename().string() + ".";
    std::string found;
    std::error_code ec;

    if (!program.target_arch.empty() || program.target_problem.empty()) {
        return found;
    }

    for (fs::directory_iterator entry(parent, ec); !ec && entry != fs::directory_iterator(); entry.increment(ec)) {
        std::string name = entry->path().filename().string();
        bool shaped = name.size() > leaf.size() + SOURCE_EXTENSION.size() && name.starts_with(leaf) &&
                      name.ends_with(SOURCE_EXTENSION);
        std::string arch = shaped ? name.substr(leaf.size(), name.size() - leaf.size() - SOURCE_EXTENSION.size()) : "";
        std::string file = (parent / name).lexically_normal().string();

        if (!arch.empty() && arch.find('.') == std::string::npos && (found.empty() || file < found)) {
            found = file;
        }
    }

    return found;
}

/** What module search finds for one module path (spec 2.6, 2.7). */
struct Located {
    /** The module's file; empty when none is found. */
    fs::path file;

    /** The index in the search directories of the one holding the file. */
    size_t dir = 0;

    /** A target file that leaves the module's file unknown, while the target is unknown; else empty. */
    std::string unknown_target;

    /** Each file tried, quoted and separated by commas, for the "cannot find" error. */
    std::string looked;
};

/**
 * Search `dirs` for the module at `path`, whose segments are valid: the first directory, only the last one, the system
 * directory, for `std::…`, where a target file leaves the file unknown or where the module's file exists.
 *
 * @param dirs - the source root, then the library directories, in search order.
 * @param tested - receives each path module_file tests; null for none.
 */
Located locate(const Program &program, const std::vector<fs::path> &dirs, const std::vector<std::string> &path,
               std::vector<std::string> *tested) {
    Located found;
    std::string stem = join_path(path, "/");

    // A std module comes only from the system directory, the last one searched (spec 2.6).
    for (size_t i = path.front() == STD_SEGMENT ? dirs.size() - 1 : 0; i < dirs.size(); i++) {
        found.unknown_target = unknown_target_file(program, dirs[i], stem);

        if (!found.unknown_target.empty()) {
            return found;
        }

        fs::path file = module_file(dirs[i], stem, program.target_arch, tested);

        if (source_exists(file.string())) {
            found.file = file;
            found.dir = i;

            return found;
        }

        found.looked += (found.looked.empty() ? "'" : ", '") + file.string() + "'";
    }

    return found;
}

/**
 * Add the module path of the file at `relative` under a search directory to `paths`, if it ends in `.cove`: a target
 * file of the architecture `arch` gives its module's path (spec 2.7).
 */
void add_candidate(fs::path relative, const std::string &arch, std::set<std::vector<std::string>> &paths) {
    if (relative.extension().string() != SOURCE_EXTENSION) {
        return;
    }

    relative.replace_extension();

    if (!arch.empty() && relative.extension().string() == "." + arch) {
        relative.replace_extension();
    }

    std::vector<std::string> path;

    for (const fs::path &part : relative) {
        path.push_back(part.string());
    }

    paths.insert(std::move(path));
}

/**
 * The module paths of the `.cove` files under each of `dirs`, walked, and unsaved (read_unsaved), for the architecture
 * `arch`, an unsaved one below each directory the walk enters. Links are followed, as module search follows them, so a
 * directory two paths reach gives its modules, unsaved ones included, under both; a directory whose name cannot be a
 * module segment is not entered, since no module is under it, nor one that already holds the entry, by its canonical
 * path, so that a link back to a parent ends.
 */
std::set<std::vector<std::string>> module_candidates(const std::vector<fs::path> &dirs, const std::string &arch) {
    std::set<std::vector<std::string>> paths;
    auto options = fs::directory_options::follow_directory_symlink | fs::directory_options::skip_permission_denied;
    std::vector<std::string> unsaved = unsaved_paths();  // canonical paths

    // Each unsaved file under the canonical directory `held`, which the walk reaches as `relative`.
    auto add_unsaved = [&](const fs::path &held, const fs::path &relative) {
        for (const std::string &file : unsaved) {
            fs::path under = fs::path(file).lexically_relative(held);

            if (!under.empty() && *under.begin() != "..") {
                add_candidate(relative / under, arch, paths);
            }
        }
    };

    for (const fs::path &dir : dirs) {
        std::error_code ec;
        std::error_code ignored;  // a broken link is neither a directory nor a file
        fs::path inside = fs::weakly_canonical(dir, ignored);
        std::vector<fs::path> holding = {inside};  // the canonical paths of the directories that hold the entry
        add_unsaved(inside, {});

        for (fs::recursive_directory_iterator entry(dir, options, ec), end; !ec && entry != end; entry.increment(ec)) {
            holding.resize(static_cast<size_t>(entry.depth()) + 1);

            if (!entry->is_directory(ignored)) {
                add_candidate(entry->path().lexically_relative(dir), arch, paths);
            } else if (fs::path target = fs::canonical(entry->path(), ignored);
                       !is_valid_module_segment(entry->path().filename().string()) ||
                       std::ranges::find(holding, target) != holding.end()) {
                entry.disable_recursion_pending();
            } else {
                holding.push_back(target);
                add_unsaved(target, entry->path().lexically_relative(dir));
            }
        }
    }

    return paths;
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

    /**
     * Load the module of each of `paths` by module search, so that a module's target file stands for it (spec 2.7), and
     * what they import, transitively.
     */
    bool load_modules(const std::set<std::vector<std::string>> &paths) {
        for (const std::vector<std::string> &path : paths) {
            Import import;
            import.path = path;

            if (find_or_add(import) == nullptr) {
                return false;
            }
        }

        if (_program.modules.empty()) {
            error_general("no module in '" + _dirs.front().string() + "'");

            return false;
        }

        _program.entry = _program.modules.front().get();

        return load_imports();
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
        }

        std::string problem = path_problem(segments);

        if (!problem.empty()) {
            error_general("'" + file.string() + "' cannot be a module: " + problem);
        }

        return problem.empty();
    }

    Module *add_module(const std::vector<std::string> &segments, const fs::path &file, bool in_source_root) {
        auto module = std::make_unique<Module>();
        module->index = static_cast<int>(_program.modules.size());
        module->name = join_path(segments, "::");
        module->mangle_prefix = join_path(segments, "__");
        module->in_source_root = in_source_root;
        module->is_test_module = test_module(_program, module->name, in_source_root);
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

        Located found = locate(_program, _dirs, import.path, &_program.looked_files);

        if (!found.unknown_target.empty()) {
            error(import.loc, "Cove cannot tell which file is module '" + name + "': '" + found.unknown_target +
                                  "' is a target file, and the target is unknown, as " + _program.target_problem +
                                  " (spec 2.7)");

            return nullptr;
        }

        if (found.file.empty()) {
            error(import.loc, "cannot find module '" + name + "' (looked for " + found.looked + ")");

            return nullptr;
        }

        std::string dir = _dirs[found.dir].string();

        if (std::ranges::find(_program.module_dirs, dir) == _program.module_dirs.end()) {
            _program.module_dirs.push_back(dir);
        }

        return add_module(import.path, found.file, found.dir == 0);  // _dirs[0] is the source root
    }

    Program &_program;
    /** The source root, then the library directories, in search order. */
    std::vector<fs::path> _dirs;
    std::unordered_map<std::string, Module *> _by_name;
    std::vector<std::string> _file_paths;
    bool _ok = true;
};

/** The modules `module` imports, by module_place, so that the order of its import lines means nothing (spec 2.4). */
std::vector<Module *> imported_modules(const Module &module) {
    std::vector<Module *> found;

    for (const Import &import : module.imports.imports) {
        if (import.target != nullptr) {
            found.push_back(import.target);
        }
    }

    std::ranges::sort(found, {}, [](const Module *each) { return module_place(each->name); });

    return found;
}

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

        for (Module *dep : imported_modules(*module)) {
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

        std::ranges::sort(component, {}, [](const Module *each) { return module_place(each->name); });
        _components.push_back(std::move(component));
    }

    std::vector<NodeState> _state;
    std::vector<Module *> _stack;
    std::vector<std::vector<Module *>> _components;
    int _counter = 0;
};

/**
 * Add to `module.reexports` every module whose import line in `from` an export line names, directly or not, other than
 * `module` (spec 2.2).
 */
void add_reexports(Module &module, const Module &from) {
    for (const Import &import : from.imports.imports) {
        bool is_new = import.passes_any() && import.target != nullptr && import.target != &module &&
                      std::ranges::find(module.reexports, import.target) == module.reexports.end();

        if (is_new) {
            module.reexports.push_back(import.target);
            add_reexports(module, *import.target);
        }
    }
}

/**
 * The directories searched for modules, the source root `root` first, then `library_dirs`; records them as
 * `program.search_dirs`, and the root as the first of `program.module_dirs`.
 */
std::vector<fs::path> search_dirs(const std::string &root, const std::vector<std::string> &library_dirs,
                                  Program &program) {
    fs::path root_path = fs::path(root).lexically_normal();

    if (root_path.empty()) {
        root_path = ".";
    }

    program.module_dirs = {root_path.string()};
    program.search_dirs = {root_path.string()};
    program.search_dirs.insert(program.search_dirs.end(), library_dirs.begin(), library_dirs.end());

    return {program.search_dirs.begin(), program.search_dirs.end()};
}

/** Program::dependencies of `component`, whose modules and those they import have their components. */
std::vector<size_t> dependencies_of(const Program &program, size_t component) {
    std::vector<size_t> found;

    for (const Module *module : program.build_order[component]) {
        for (const Module *target : imported_modules(*module)) {
            if (target->component != component && std::ranges::find(found, target->component) == found.end()) {
                found.push_back(target->component);
            }
        }
    }

    std::ranges::sort(found, {}, [&](size_t k) { return module_place(program.build_order[k].front()->name); });

    return found;
}

/**
 * Put the module directories in search order. Compute the build order, each module's component in it, what each one
 * imports and reaches (Program::dependencies, reached_components) and each module's re-exports (spec 2.2, 2.3).
 */
void finish_graph(Program &program) {
    std::ranges::sort(program.module_dirs, {},
                      [&](const std::string &dir) { return std::ranges::find(program.search_dirs, dir); });

    program.build_order = BuildOrder(program).compute(program);

    for (size_t k = 0; k < program.build_order.size(); k++) {
        for (Module *module : program.build_order[k]) {
            module->component = k;
        }

        // A component's dependencies come before it, so their components and what each reaches are known.
        program.dependencies.push_back(dependencies_of(program, k));
        std::vector<bool> &reached = program.reached_components.emplace_back(program.build_order.size());
        reached[k] = true;

        for (size_t dependency : program.dependencies[k]) {
            for (size_t i = 0; i <= dependency; i++) {
                reached[i] = reached[i] || program.reached_components[dependency][i];
            }
        }
    }

    for (const auto &module : program.modules) {
        add_reexports(*module, *module);
    }
}

} // namespace

bool Program::includes_types_of(size_t component, size_t other) const {
    return reached_components[component][other];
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

        for (size_t dependency : dependencies[k]) {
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

    auto add = [&](const std::vector<std::string> &texts, bool is_package) {
        for (const std::string &text : texts) {
            std::string name = is_package ? requirement_package(text) : text;
            auto item = std::ranges::find_if(
                items, [&](const LinkItem &i) { return i.name == name && i.is_package == is_package; });

            if (item == items.end()) {
                item = items.insert(items.end(), LinkItem{.name = name, .requirements = {}, .is_package = is_package});
            }

            if (is_package && std::ranges::count(item->requirements, text) == 0) {
                item->requirements.push_back(text);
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

bool load_source_root(const std::string &root, const std::vector<std::string> &library_dirs, Program &program) {
    std::set<std::vector<std::string>> paths = module_candidates({fs::path(root)}, program.target_arch);
    std::erase_if(paths, [](const std::vector<std::string> &path) { return !path_problem(path).empty(); });

    return load_modules(paths, root, library_dirs, program);
}

bool load_modules(const std::set<std::vector<std::string>> &paths, const std::string &root,
                  const std::vector<std::string> &library_dirs, Program &program) {
    std::vector<fs::path> dirs = search_dirs(root, library_dirs, program);

    if (!ModuleLoader(program, dirs).load_modules(paths)) {
        return false;
    }

    finish_graph(program);

    return true;
}

std::set<std::string> files_read(const Program &program) {
    std::set<std::string> files(program.looked_files.begin(), program.looked_files.end());
    files.insert(program.preprocessed_files.begin(), program.preprocessed_files.end());

    for (const auto &module : program.modules) {
        if (module->file != nullptr) {
            files.insert(module->file->path);
        }
    }

    for (const Context &context : program.c_contexts | std::views::values) {
        files.insert(context.files.begin(), context.files.end());
    }

    for (const auto &file : program.scanned_files) {
        files.insert(file->path);
    }

    return files;
}

std::string why_unread(const Program &program, const std::string &file) {
    const std::string &root = program.search_dirs.front();
    fs::path rel = fs::weakly_canonical(file).lexically_relative(fs::weakly_canonical(root));
    std::vector<std::string> segments;

    if (rel.empty() || *rel.begin() == "..") {
        return "it is not under the source root '" + root + "'";
    }

    if (rel.extension() != SOURCE_EXTENSION) {
        return "it is not a '" + std::string(SOURCE_EXTENSION) + "' file";
    }

    rel.replace_extension();

    // A source root module's other file is its generic or another target's file (spec 2.7): `fast.cove` or
    // `fast.riscv64.cove`; a module of another directory, such as std's, is not one of them.
    for (const fs::path &name : {rel, fs::path(rel).replace_extension()}) {
        std::string module_name = join_path(std::vector<std::string>(name.begin(), name.end()), "::");

        for (const auto &module : program.modules) {
            if (module->in_source_root && module->name == module_name) {
                return "module '" + module_name + "' of this run is '" + module->file->path + "' (spec 2.7)";
            }
        }
    }

    for (const fs::path &part : rel) {
        segments.push_back(part.string());
    }

    std::string problem = path_problem(segments);

    return problem.empty() ? "no module of this run is in it" : problem;
}

std::map<std::string, Importable> importable_modules(const Program &program) {
    std::vector<fs::path> dirs(program.search_dirs.begin(), program.search_dirs.end());
    std::map<std::string, Importable> found;

    // The first file of a name wins: a loaded module is what an import of its name binds (find_or_add).
    auto add = [&](const std::string &name, const std::string &file, bool in_root) {
        found.emplace(name, Importable{.file = file, .test_file = test_module(program, name, in_root),
                                       .in_source_root = in_root});
    };

    for (const auto &module : program.modules) {
        add(module->name, module->file->path, module->in_source_root);
    }

    // A single file of std has its directory as the source root, which holds std's files under other names.
    std::error_code ignored;
    fs::path in_std = fs::weakly_canonical(dirs.front(), ignored)
                          .lexically_relative(fs::weakly_canonical(dirs.back() / STD_SEGMENT, ignored));
    bool root_in_std = !in_std.empty() && *in_std.begin() != "..";

    for (const std::vector<std::string> &path : module_candidates(dirs, program.target_arch)) {
        Located at = std::ranges::all_of(path, is_valid_module_segment) ? locate(program, dirs, path, nullptr)
                                                                         : Located{};

        if (!at.file.empty() && (at.dir != 0 || !root_in_std)) {
            add(join_path(path, "::"), at.file.string(), at.dir == 0);
        }
    }

    return found;
}

void print_module_graph(const Program &program, std::ostream &out) {
    out << "modules:\n";

    for (const auto &module : program.modules) {
        out << "  " << module->name << " (" << module->file->path << ")\n";

        for (const Import &import : module->imports.imports) {
            bool c_header = import.kind == ImportKind::CHeader;

            out << "    import " << (c_header ? "c \"" + import.header + "\"" : import.module_name());

            auto print_names = [&](const char *keyword, const std::vector<std::string> &names) {
                for (size_t i = 0; i < names.size(); i++) {
                    out << (i == 0 ? std::string(" ") + keyword + " \"" : ", \"") << names[i] << "\"";
                }
            };

            print_names("link", import.libs);
            print_names("pkg", import.packages);
            out << "\n";
        }

        for (const Export &line : module->imports.exports) {
            out << "    " << line.text() << "\n";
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
