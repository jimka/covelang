// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#pragma once

#include <cstdint>
#include <map>
#include <ostream>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "backend/cc.h"
#include "modules/module_graph.h"
#include "program.h"

// The names an import could bring (docs/build/editor-index.md, Names): what each module that an import could name
// declares, read with the compiler's own first stages when an unknown name or `cove check --names` first asks.

namespace cove {

/** What a name is used as, which decides the kinds of declaration that can stand there (fits). */
enum class NameUse : uint8_t {
    Value,  // in an expression
    Type,   // where a type is needed
    Head,   // the first name before `::`
    Trait,  // an impl's trait, or a bound
};

/** Whether a declaration of the index kind `kind` (symbol_kind) can stand where `use` is. */
bool fits(NameUse use, std::string_view kind);

/**
 * The first stages of every check: lex every module, drop the lines its `#if`s skip, read the C headers with each
 * module's preprocessor lines, parse the declarations and collect them. Each stage runs only if the one before
 * succeeded.
 *
 * @param cmd - the C compiler's command, whose flags decide the `#if` lines.
 * @param c_dir - the directory that keeps the answers about those lines.
 * @returns false after reporting the errors of the stage that stopped it.
 */
bool read_declarations(Program &program, CReader &reader, const CcCommand &cmd, const std::string &c_dir);

/**
 * What the modules an import could name in a check's program declare, read when first asked.
 *
 * The modules outside the source root and those of the source root that the check did not load are two lists, each read
 * as a program of its own in a child process and kept beside the shared header cache, with the stamps of the files it
 * was read from; the check's own program answers for the source root's modules it loaded. Of a single file's source
 * root, only the modules directly in it are listed.
 */
class ModuleNames {
public:
    /** For the check of `program`, whose command is `cmd` and whose generated C goes to `c_dir`; reads nothing. */
    ModuleNames(Program &program, const CcCommand &cmd, std::string c_dir)
        : _program(program), _cmd(cmd), _c_dir(std::move(c_dir)) {}

    /**
     * The `module`, `export`, `cdecl`, `doc` and `span` lines of every listed module, and an `unread` line for each
     * that Cove cannot read; the check's own modules only once their names are bound (Program::names_bound).
     */
    const std::string &lines();

    /** The modules that declare `name` as something that fits `use`, fewest segments first, then by path. */
    std::vector<std::string> declaring(const std::string &name, NameUse use, bool in_test_file);

    /**
     * What a note says when modules that Cove cannot read may declare `name`: the first of them and how many more; ""
     * for none. A module whose text does not tell its names is given by the first such note only.
     */
    std::string unread_note(const std::string &name, bool in_test_file);

    /**
     * For `cove check --names`: write lines() to `out`, then for each module of theirs a `reach` line, how `file` comes
     * to write a name of the module (docs/build/editor-index.md, Names), but for one it has no way to.
     *
     * @returns false after reporting that no module of the check's program is in `file`.
     */
    bool write(const std::string &file, std::ostream &out);

private:
    /** A line's fields, the first its kind, as views of `_lines`. */
    using Fields = std::vector<std::string_view>;

    std::string read(const std::vector<std::string> &modules);
    [[noreturn]] void send(const std::vector<std::string> &modules, const std::string &file, pid_t parent);
    void list(std::span<const std::string> modules, std::string &lines, std::set<std::string> &stamps) const;
    bool read_modules(std::span<const std::string> modules, Program &listed, std::set<std::string> &stamps,
                      std::set<std::string> &missing, std::string &why) const;
    std::set<std::string> add_packages(const Program &listed, CcCommand &cmd, std::set<std::string> &stamps,
                                       std::string &why) const;
    std::string stamp(std::string_view kind, const std::string &subject) const;
    std::string unread_line(const std::string &module, const std::string &names, const std::string &why) const;

    Program &_program;
    const CcCommand &_cmd;
    std::string _c_dir;

    /** Every module an import could name, once lines() has asked. */
    std::map<std::string, Importable> _modules;

    std::string _lines;
    bool _read = false;

    /** The `export` lines by name, the `unread` lines in order, and each module's name by its file. */
    std::unordered_multimap<std::string_view, Fields> _exports;
    std::vector<Fields> _unread;
    std::unordered_map<std::string_view, std::string_view> _names;

    /** Whether unread_note has given the modules whose text does not tell their names. */
    bool _untold_given = false;

    /** In the child: when it started to read, in nanoseconds; a file changed since gets a stamp nothing matches. */
    int64_t _reading_since = INT64_MAX;
};

} // namespace cove
