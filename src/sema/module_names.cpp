// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include "sema/module_names.h"

#include <algorithm>
#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <memory>
#include <ranges>
#include <sstream>
#include <sys/prctl.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#include "parse/parser.h"
#include "sema/c_headers.h"
#include "sema/collect.h"
#include "sema/fixes.h"
#include "sema/index.h"
#include "support/diag.h"
#include "support/source.h"

namespace cove {

namespace {

/** Field 4 of an `unread` line for a module whose text does not tell the names it may declare. */
constexpr std::string_view UNTOLD = "*";

/** Nanoseconds of a time the system gives, as one number to compare. */
int64_t nanoseconds(const timespec &time) {
    constexpr int64_t PER_SECOND = 1'000'000'000;

    return time.tv_sec * PER_SECOND + time.tv_nsec;
}

/** The parts of `text` between each `separator`. */
std::vector<std::string_view> split(std::string_view text, std::string_view separator) {
    std::vector<std::string_view> parts;

    for (const auto &part : std::views::split(text, separator)) {
        parts.emplace_back(part.begin(), part.end());
    }

    return parts;
}

/**
 * The names `module`'s text may declare, by its tokens, separated by spaces: each identifier outside all brackets or
 * directly in an `enum`'s braces, and each its export lines list; every identifier if the brackets do not match, and
 * UNTOLD if the file, its import section or its tokens cannot be read. Names an import cannot bring are left out.
 */
std::string possible_names(Module &module) {
    ImportSection section;

    if (module.file == nullptr || !scan_import_section(*module.file, section) ||
        (module.tokens.empty() && !lex_module(module) && module.tokens.empty())) {
        return std::string(UNTOLD);
    }

    std::set<std::string_view> all;
    std::set<std::string_view> outside;
    std::string open;  // what closes each open bracket, `e` for an enum's brace
    bool matched = true;
    bool in_enum = false;  // after `enum`, before its brace

    for (const Export &line : section.exports) {
        for (const ExportedName &entry : line.names) {
            outside.insert(entry.name);
        }
    }

    for (const Token &t : module.tokens) {
        if (t.is("(") || t.is("[") || t.is("{")) {
            open += t.is("(") ? ')' : t.is("[") ? ']' : in_enum ? 'e' : '}';
            in_enum = false;
        } else if (t.is(")") || t.is("]") || t.is("}")) {
            matched = matched && !open.empty() && (open.back() == 'e' ? '}' : open.back()) == t.text[0];
            open.resize(open.size() - (open.empty() ? 0 : 1));
        } else if (t.kind == TokenKind::Identifier) {
            all.insert(t.text);

            if (open.find_first_not_of('e') == std::string::npos) {
                outside.insert(t.text);
            }
        } else {
            in_enum = t.is("enum") || (in_enum && !t.is(";"));
        }
    }

    std::string names;

    for (std::string_view name : matched && open.empty() ? outside : all) {
        if (!name.starts_with("_") && name.find("__") == std::string_view::npos) {
            names += (names.empty() ? "" : " ") + std::string(name);
        }
    }

    return names;
}

/** Whether the module `name` of `program`, or one it imports, directly or not, has headers of a package in `packages`. */
bool needs_package(const Program &program, const std::string &name, const std::set<std::string> &packages) {
    auto module = std::ranges::find_if(program.modules, [&](const auto &each) { return each->name == name; });

    return !packages.empty() && std::ranges::any_of(program.modules, [&](const auto &other) {
        return std::ranges::any_of(other->imports.imports, [&](const Import &import) {
            return std::ranges::any_of(import.packages, [&](const std::string &requirement) {
                return packages.contains(requirement_package(requirement));
            });
        }) && program.includes_types_of((*module)->component, other->component);
    });
}

/** The digest of the names of the files in `dir` that a header could include: not Cove's, nor directories. */
std::string header_names_digest(const std::string &dir) {
    std::set<std::string> names;
    std::error_code error;
    std::error_code unread;  // of an entry, as a link that leads nowhere

    for (std::filesystem::directory_iterator at(dir, error), end; !error && at != end; at.increment(error)) {
        if (at->path().extension() != ".cove" && !std::filesystem::is_directory(at->path(), unread)) {
            names.insert(at->path().filename().string());
        }
    }

    return text_digest(join_path({names.begin(), names.end()}, "\n"));
}

} // namespace

bool fits(NameUse use, std::string_view kind) {
    switch (use) {
    case NameUse::Any:
        return true;
    case NameUse::Value:
        return kind != "interface";
    case NameUse::Read:
        return kind != "interface" && !fits(NameUse::Type, kind);
    case NameUse::Callee:
        return kind == "function" || kind == "macro";
    case NameUse::Field:
        return kind == "property";
    case NameUse::Type:
        return kind == "struct" || kind == "enum" || kind == "type";
    case NameUse::Struct:
        return kind == "struct" || kind == "type";
    case NameUse::Head:
        return kind == "struct" || kind == "type" || kind == "interface";
    case NameUse::Trait:
        return kind == "interface";
    }

    return false;
}

bool read_declarations(Program &program, CReader &reader) {
    bool ok = true;

    // Before the headers, so that a file the supported C rejects stops the build first (spec 7.1).
    for (const auto &module : program.modules) {
        ok = lex_module(*module) && ok;
    }

    if (!ok || !reader.read()) {
        return false;
    }

    // Each module's `#if` lines are decided just before they are first read, as libclang keeps one C file's parse at a
    // time, which the parser's questions about the module then use again (spec 2.4).
    for (const auto &module : program.modules) {
        if (!reader.decide_lines(*module)) {
            ok = false;
            continue;
        }

        ok = bind_import_modules(*module) && ok;
        ModuleTypeOracle oracle(program, *module, reader);
        ok = parse_module_declarations(*module, oracle) && ok;
    }

    return ok && collect_declarations(program);
}

const std::string &ModuleNames::lines() {
    if (_read) {
        return _lines;
    }

    _read = true;
    _modules = importable_modules(_program);
    std::vector<const Module *> loaded;
    std::set<std::string> own;
    std::vector<std::string> libraries;
    std::vector<std::string> unloaded;

    for (const auto &module : _program.modules) {
        if (module->in_source_root) {
            loaded.push_back(module.get());
            own.insert(module->name);
        }
    }

    for (const auto &[name, module] : _modules) {
        if (!module.in_source_root) {
            libraries.push_back(name);
        } else if (!own.contains(name) && (_program.project_build || name.find("::") == std::string::npos)) {
            unloaded.push_back(name);
        }
    }

    _lines = read(libraries) + read(unloaded);

    if (_program.names_bound) {
        std::ostringstream out;
        write_names(_program, loaded, out);
        _lines += out.str();
    }

    for (std::string_view line : split(_lines, "\n")) {
        if (line.starts_with("export\t") || line.starts_with("module\t") || line.starts_with("unread\t")) {
            Fields f = split(line, "\t");

            if (f[0] == "export") {
                _exports.emplace(f[2], f);
            } else if (f[0] == "module") {
                _names.emplace(f[1], f[2]);
            } else {
                _unread.push_back(f);
            }
        }
    }

    return _lines;
}

std::vector<std::string> ModuleNames::declaring(const std::string &name, NameUse use, bool in_test_file) {
    lines();
    std::vector<std::pair<size_t, std::string>> found;  // each with its number of segments, by which they sort
    auto [first, last] = _exports.equal_range(name);

    for (const Fields &exported : std::ranges::subrange(first, last) | std::views::values) {
        std::string module(_names.at(exported[1]));

        if (fits(use, exported[3]) && (in_test_file || !_modules.at(module).test_file)) {
            found.emplace_back(split(module, "::").size(), module);
        }
    }

    std::ranges::sort(found);
    auto names = found | std::views::values;

    return {names.begin(), names.end()};
}

std::string ModuleNames::unread_note(const std::string &name, bool in_test_file) {
    lines();
    std::vector<const Fields *> found;

    for (const Fields &unread : _unread) {
        bool may = unread[3] == UNTOLD ? !_untold_given : std::ranges::count(split(unread[3], " "), name) > 0;

        if (may && (in_test_file || !_modules.at(std::string(unread[1])).test_file)) {
            found.push_back(&unread);
        }
    }

    if (found.empty()) {
        return "";
    }

    _untold_given = _untold_given || std::ranges::any_of(found, [](const Fields *f) { return (*f)[3] == UNTOLD; });
    std::string text = "'" + name + "' may be declared in module '" + std::string((*found[0])[1]) +
                       "', which Cove cannot read: " + std::string(split((*found[0])[4], "; ")[0]);

    if (size_t more = found.size() - 1; more > 0) {
        text += "; " + std::to_string(more) + " more such module" + (more == 1 ? "" : "s") +
                ", see 'cove check --names'";
    }

    return text;
}

bool ModuleNames::write(const std::string &file, std::ostream &out) {
    std::error_code error;
    auto asking = std::ranges::find_if(_program.modules, [&](const auto &module) {
        return std::filesystem::equivalent(module->file->path, file, error);
    });

    if (asking == _program.modules.end()) {
        error_general("cannot tell how '" + file + "' reaches the modules' names: " + why_unread(_program, file));

        return false;
    }

    out << lines();

    for (const auto &[path, name] : std::map(_names.begin(), _names.end())) {
        std::optional<NameReach> reach = reach_name(**asking, std::string(name), "*");

        if (reach && ((*asking)->is_test_module || !_modules.at(std::string(name)).test_file)) {
            Edit edit = reach->edits.empty() ? Edit{} : reach->edits[0];
            out << "reach\t" << path << '\t' << reach->qualifier << '\t' << edit.at.offset << '\t'
                << escaped_field(edit.text) << '\n';
        }
    }

    return true;
}

/** The lines of `modules`, sorted paths: the kept ones, while every stamp is the same, else read now and kept. */
std::string ModuleNames::read(const std::vector<std::string> &modules) {
    if (modules.empty()) {
        return "";
    }

    // The source root's modules are named from the directory cove runs in. Every project shares the libraries' list,
    // as its stamps tell what else a project's own files change in it.
    std::string key = (_modules.at(modules[0]).in_source_root ? std::filesystem::current_path().string() : "") + '\n' +
                      join_path(_program.search_dirs, "\n") + "\n\n" +
                      (_program.strict_c_visibility ? "strict\n" : "transitive\n") + join_path(modules, "\n") + "\n";

    for (size_t i = 0; i < _cmd.cflags.size(); i++) {
        key += _cmd.cflags[i] == _c_dir ? "" : "\n" + _cmd.cflags[i];  // no header is there, and each file has its own
    }

    const char *path = std::getenv("CPATH");  // searched for headers too; the header cache's key holds the others
    key += path == nullptr ? "" : std::string("\n") + path;

    std::string text;
    size_t end = 0;  // of the stamps, a line each, before an empty line

    auto same = [this](std::string_view line) {
        size_t subject = line.find('\t', line.find('\t') + 1) + 1;

        return stamp(line.substr(0, line.find('\t')), std::string(line.substr(subject))) == line;
    };

    if (_program.c_reader->read_kept(key, text)) {
        end = text.find("\n\n");

        if (std::ranges::all_of(split(std::string_view(text).substr(0, end), "\n"), same)) {
            return text.substr(end + 2);
        }
    }

    std::string file = make_temp_file("names", true);
    pid_t parent = getpid();
    pid_t child = file.empty() ? -1 : fork();

    if (child == 0) {
        send(modules, file, parent);
    }

    std::string why = child < 0 ? std::string("Cove cannot start its reading: ") + std::strerror(errno) : "";
    int status = 0;

    if (child > 0 && (waitpid(child, &status, 0) != child || status != 0)) {
        why = "its reading ended with " + ending_text(status);
    }

    if (why.empty()) {
        text = take_log(file);
        _program.c_reader->keep(key, text);

        return text.substr(text.find("\n\n") + 2);
    }

    std::string lines;

    for (const std::string &module : modules) {
        lines += unread_line(module, std::string(UNTOLD), why);
    }

    return lines;
}

/**
 * In the child process of read: list `modules`, write the stamps, an empty line and the lines to `file` and end, with
 * status 0 once the file is written.
 *
 * @param parent - the check's process, which the child does not outlive.
 */
void ModuleNames::send(const std::vector<std::string> &modules, const std::string &file, pid_t parent) {
    if (prctl(PR_SET_PDEATHSIG, SIGKILL) != 0 || getppid() != parent) {
        _exit(1);
    }

    // The check's own diagnostics stay the parent's: what this reading reports only says which modules fail.
    set_diagnostics_quiet(true);
    set_warnings_as_errors(false);
    postpone_diagnostics({});

    timespec now{};
    clock_gettime(CLOCK_REALTIME_COARSE, &now);  // the clock of files' times
    _reading_since = nanoseconds(now);

    std::string lines;
    std::set<std::string> stamps;
    list(modules, lines, stamps);
    _exit(write_file(file, join_path({stamps.begin(), stamps.end()}, "\n") + "\n\n" + lines) ? 0 : 1);
}

/**
 * Give `cmd` the compile flags of each package that `listed` needs and the check does not use, and stamp them.
 *
 * @param why - receives the first line of why the first package without flags has none.
 * @returns the names of the packages without flags.
 */
std::set<std::string> ModuleNames::add_packages(const Program &listed, CcCommand &cmd, std::set<std::string> &stamps,
                                                std::string &why) const {
    std::set<std::string> missing;

    for (const LinkItem &item : listed.link_items()) {
        auto used = [&](const LinkItem &own) { return own.is_package && own.requirements == item.requirements; };

        if (item.is_package && std::ranges::none_of(_program.link_items(), used)) {
            PackageFlags flags = cmd.package_flags(item, false);
            cmd.cflags.insert(cmd.cflags.end(), flags.cflags.begin(), flags.cflags.end());
            stamps.insert(stamp("package", join_path(item.requirements, "\t")));

            if (!flags.why.empty()) {
                why = missing.empty() ? flags.why.substr(0, flags.why.find('\n')) : why;
                missing.insert(item.name);
            }
        }
    }

    return missing;
}

/**
 * Load `modules`, sorted, into `listed` and read what they declare, with the check's flags and settings.
 *
 * @param stamps - receives the stamps of what the reading depends on, also when it fails.
 * @param missing - receives the packages without flags, for which nothing past the import sections is read.
 * @param why - receives why the reading failed, if a package is missing or an error says it.
 * @returns whether it succeeded.
 */
bool ModuleNames::read_modules(std::span<const std::string> modules, Program &listed, std::set<std::string> &stamps,
                               std::set<std::string> &missing, std::string &why) const {
    forget_reported_errors();  // a repeated error is not counted, and would pass for success
    forget_stopping_error();
    int before = error_count();
    listed.target_triple = _program.target_triple;
    listed.target_arch = _program.target_arch;
    listed.target_problem = _program.target_problem;
    listed.strict_c_visibility = _program.strict_c_visibility;
    listed.project_build = _program.project_build;
    std::set<std::vector<std::string>> paths;

    for (const std::string &module : modules) {
        std::vector<std::string_view> segments = split(module, "::");
        paths.emplace(segments.begin(), segments.end());
    }

    CcCommand cmd = _cmd;
    const std::vector<std::string> &dirs = _program.search_dirs;
    bool ok = load_modules(paths, dirs[0], {dirs.begin() + 1, dirs.end()}, listed);

    for (const std::string &dir : listed.module_dirs) {
        cmd.cflags.insert(cmd.cflags.end(), {"-I", dir});
    }

    if (ok) {
        missing = add_packages(listed, cmd, stamps, why);
    }

    std::string c_dir = _c_dir + "/names";  // apart from the check's own, whose C file libclang may be reading
    CReader reader(listed, cmd.cflags, c_dir);
    listed.c_reader = &reader;
    ok = ok && missing.empty() && read_declarations(listed, reader) && error_count() == before;
    reader.save();

    stamps.insert(stamp("lookups", reader.lookups()));

    // A directory's stamp tells of a header made in it later; cove itself writes in these two.
    std::set<std::string> files = files_read(listed);
    files.merge(reader.unknown_lookup_dirs());
    files.erase(_c_dir);
    files.erase(c_dir);

    for (const std::string &file : files) {
        stamps.insert(stamp("file", file));
    }

    stop_since(before);
    why = why.empty() ? std::string(stopping_error()) : why;

    return ok;
}

/**
 * Add the lines of `modules`, sorted, to `lines` and their stamps to `stamps`: read together as a program, or, if that
 * fails, in two parts, and so on down to one module, which gets an `unread` line.
 */
void ModuleNames::list(std::span<const std::string> modules, std::string &lines, std::set<std::string> &stamps) const {
    auto listed = std::make_unique<Program>();
    std::set<std::string> missing;
    std::string why;

    if (read_modules(modules, *listed, stamps, missing, why)) {
        std::vector<const Module *> asked;  // without those they import

        for (const auto &module : listed->modules) {
            if (std::ranges::binary_search(modules, module->name)) {
                asked.push_back(module.get());
            }
        }

        std::ostringstream out;
        write_names(*listed, asked, out);
        lines += out.str();
    } else if (modules.size() == 1) {
        lines += unread_line(modules[0],
                             listed->modules.empty() ? std::string(UNTOLD) : possible_names(*listed->modules[0]), why);
    } else {
        // Those that need no missing package first, so that it costs them one more reading at most.
        std::vector<std::string> parted(modules.begin(), modules.end());
        auto spared = [&](const std::string &name) { return !needs_package(*listed, name, missing); };
        size_t first = parted.size() - std::ranges::stable_partition(parted, spared).size();
        first = first == 0 || first == parted.size() ? parted.size() / 2 : first;
        listed.reset();  // its memory, before the parts are read
        list(std::span(parted).first(first), lines, stamps);
        list(std::span(parted).subspan(first), lines, stamps);
    }
}

/**
 * The stamp line of `subject`, by its kind: a `file`, the requirements of a `package`, separated by tabs, or the
 * `lookups` of C headers (CReader::lookups). It holds the kind, what tells whether the subject changed, and `subject`:
 * lookups by what they find, a directory by its files' names (header_names_digest), a file by its size and time, by the
 * digest of the editor's unsaved text, or by `-` for one that does not exist, a package by the digest of the compile
 * flags it has or why it has none.
 */
std::string ModuleNames::stamp(std::string_view kind, const std::string &subject) const {
    std::string state = "-";
    struct stat info{};

    if (kind == "lookups") {
        state = _program.c_reader->found(subject);
    } else if (kind == "package") {
        LinkItem item;
        item.name = requirement_package(subject.substr(0, subject.find('\t')));
        item.is_package = true;

        for (std::string_view requirement : split(subject, "\t")) {
            item.requirements.emplace_back(requirement);
        }

        PackageFlags flags = _cmd.package_flags(item, false);
        state = text_digest(join_path(flags.cflags, "\n") + "\n\n" + flags.why);
    } else if (const std::string *unsaved = unsaved_text(subject)) {
        state = text_digest(*unsaved);
    } else if (stat(subject.c_str(), &info) == 0) {
        int64_t changed = nanoseconds(info.st_mtim);
        state = changed >= _reading_since ? "changed"
                : S_ISDIR(info.st_mode)   ? header_names_digest(subject)
                                          : std::to_string(info.st_size) + " " + std::to_string(changed);
    }

    return std::string(kind) + '\t' + state + '\t' + subject;
}

/** The `unread` line of `module`, which may declare `names` and cannot be read because of `why`. */
std::string ModuleNames::unread_line(const std::string &module, const std::string &names, const std::string &why) const {
    return "unread\t" + module + '\t' + _modules.at(module).file + '\t' + names + '\t' + escaped_field(why) + '\n';
}

} // namespace cove
