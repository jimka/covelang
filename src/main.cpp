// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include <algorithm>
#include <array>
#include <charconv>
#include <climits>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <set>
#include <sstream>
#include <string>
#include <string_view>
#include <sys/statvfs.h>
#include <vector>

#include "backend/c_probe.h"
#include "backend/cc.h"
#include "backend/emit_c.h"
#include "modules/module_graph.h"
#include "parse/parser.h"
#include "project/init.h"
#include "project/project.h"
#include "project/test_runner.h"
#include "project/watch.h"
#include "sema/c_headers.h"
#include "sema/check.h"
#include "sema/collect.h"
#include "sema/extract.h"
#include "sema/index.h"
#include "sema/names.h"
#include "sema/query.h"
#include "sema/resolve.h"
#include "sema/tests.h"
#include "sema/unused_imports.h"
#include "support/diag.h"
#include "support/source.h"

namespace fs = std::filesystem;

namespace {

constexpr const char *USAGE = R"(usage: cove [<command> [options] [<file>] [-- program arguments]]
       cove run [options] <file> [program arguments]
       cove query <kind> <name | file:line[:col]> [<file>]
       cove test [--release] [--bench] [--filter TEXT] [--timeout N] [-j N] [--cc CMD] [--cflag FLAG] [--c-visibility V] [--warn-c-names] [--warn-unused-imports] [-Werror] [--watch]

Without a file, a command works on the project (cove.project, which `cove init` creates) in this
directory or a parent, and bare `cove` builds it.

commands:
  init [DIR]  create a project in DIR (default: the current directory)
  deps        print the module graph and build order (runs only the import pre-pass)
  emit        write the generated C files
  check       report the errors and warnings emit would, writing no C (for editors)
  build       generate C and compile it into an executable
  run         build and run; with a file, every argument after it goes to the program (a script's #! line)
  clean       remove the project's build directory
  test        build the project's *_test.cove files and run each [[test]] in a process of its own
  query       answer def, show, refs, callers, callees, impls or outline about a name or place (docs/build.md)

options:
  --release         build the project's release profile instead of debug
  --no-debug-info   leave out debug information, whatever the profile's debug_info says
  --root DIR        single file: source root; module names are paths relative to it (default: the file's directory)
  -d DIR            single file: directory for generated C (default: cove-out)
  -o FILE           single file: executable to write (default: the file's name without .cove)
  --cc CMD          C compiler (default: the project's cc, else $CC, else cc)
  --cflag FLAG      extra C compiler flag; repeatable; --target=<triple> also picks target files (spec 2.7)
  --c-visibility V  what a source module's C header makes visible: strict (default) or transitive (spec 2.4)
  --warn-c-names    warn at each use of a C name in the source's modules, listed names excepted
  --warn-unused-imports  warn at each import, list entry or { * } the source's modules do not use
  -j N              compile N C files at once in a project or for 'run' on a file (default: one per core)
  -Werror           make cove's warnings errors (for the C compiler's, use --cflag -Werror)
  --filter TEXT     test: only the tests whose module::name contains TEXT, or is exactly TEXT
  --timeout N       test: seconds each test may run (default: 10)
  --bench           test: run the [[bench]] functions instead, release profile, one at a time, no timeout
  --tests           check: the project's test build (its *_test.cove files) instead of its program
  --index           check: also print the editor index of the checked program on stdout (docs/build.md)
  --extract K:B:E:FILE  check: print what extracting bytes B to E of FILE as K, variable or function, needs (docs/build.md)
  --unsaved         check, query: read unsaved files from stdin, '<bytes> <path>' then the text, and use them instead of the saved files
  --watch           build, run, test, check in a project: run again whenever a source, std or cove.project file changes

environment:
  COVE_PATH       directories searched for modules after the source root, separated by ':'
  COVE_HOME       the system directory, which holds the std modules (default: <cove's directory>/../lib/cove)
  XDG_CACHE_HOME  where 'cove run' on a file keeps its build (default: ~/.cache)
  PKG_CONFIG      the pkg-config program for 'import c … pkg' (default: pkg-config)
)";

/** Exit status for command-line misuse, the convention of getopt-based tools. */
constexpr int EXIT_USAGE = 2;

/** Exit status when the Cove program has errors or the C compiler fails. */
constexpr int EXIT_COMPILE_ERROR = 1;

/** The C standard to compile generated code as. `c2x` is accepted both by C23 compilers and by older ones. */
constexpr const char *C_STANDARD_FLAG = "-std=c2x";

/**
 * Silences gcc's warning that a vector of 32 bytes or more passed by value without AVX changes the ABI, which matters
 * only between objects built with different flags, which one build does not mix (spec 7.11).
 */
constexpr const char *PSABI_FLAG = "-Wno-psabi";

/**
 * Link-time optimization for a profile with `lto`; `=auto` runs the link's jobs in parallel, and gcc and clang both
 * accept it.
 */
constexpr const char *LTO_FLAG = "-flto=auto";

/**
 * Debug information, in both commands, since gcc's link-time optimization writes it at link: DWARF 4, whose file table
 * binutils 2.42 reads correctly (sourceware PR 30783), and no columns, which would be the generated C's.
 */
constexpr std::array<const char *, 3> DEBUG_FLAGS = {"-g", "-gdwarf-4", "-gno-column-info"};

/** Compresses the debug sections at link, to about a third of their size; gdb, perf and addr2line read them. */
constexpr const char *COMPRESS_DEBUG_FLAG = "-Wl,--compress-debug-sections=zlib";

/** Removes C's `assert`s, std's debug checks among them, for a profile without `asserts`. */
constexpr const char *NDEBUG_FLAG = "-DNDEBUG";

/** The architecture cove was built for: libclang's default target, so the default for target files (spec 2.7). */
#if defined(__x86_64__)
constexpr std::string_view HOST_ARCH = "x86_64";
#elif defined(__aarch64__)
constexpr std::string_view HOST_ARCH = "aarch64";
#else
constexpr std::string_view HOST_ARCH;
#endif

/** clang's flag that names the target triple, `--target=aarch64-linux-gnu`, as libclang reads it too. */
constexpr std::string_view TARGET_FLAG = "--target=";

/** The older spelling of TARGET_FLAG, with the triple as the next flag: `-target aarch64-linux-gnu`. */
constexpr std::string_view LEGACY_TARGET_FLAG = "-target";

/**
 * The directory for a single file's generated C: the default of `emit` and `build`, and inside `run`'s temporary
 * directory. The executable is named after the file, a valid module name segment, which never contains `-`.
 */
constexpr const char *SINGLE_FILE_C_DIR = "cove-out";

struct Options {
    std::string command;
    std::string entry;
    std::string root;
    std::string out_dir;
    std::string output;
    std::string cc;
    std::vector<std::string> cflags;
    std::string c_visibility;
    bool warnings_as_errors = false;
    bool warn_c_names = false;
    bool warn_unused_imports = false;
    bool release = false;
    bool debug_info = true;
    int jobs = 0;
    std::vector<std::string> program_args;

    /** `cove test`'s --bench, --filter, and its --timeout in seconds, 0 when not given. */
    bool bench = false;
    std::string filter;
    unsigned timeout = 0;

    /** `cove check`'s --tests: check the test build instead of the program. */
    bool tests = false;

    /** `cove check`'s --index: where the editor index goes after the checks, stdout or `cove query`'s string. */
    std::ostream *index = nullptr;

    /** `cove query`'s kind, one of cove::QUERY_KINDS, and its subject, a name or a place. */
    std::string query_kind;
    std::string query_subject;

    /** `cove check`'s --extract: the selection to answer the extract query for, instead of printing the index. */
    std::string extract;

    /** `cove check`'s --unsaved: read the editor's unsaved files from stdin and check them, not the saved ones. */
    bool unsaved = false;

    /** From cove::library_dirs(), read before a project command changes directory. */
    std::vector<std::string> library_dirs;

    /** `--watch`: run the command again whenever a watched file changes (docs/build.md, Watching). */
    bool watch = false;

    /** The arguments after `cove`, which `--watch` runs again without itself. */
    std::vector<std::string> command_line;

    /** The indexes in command_line of the arguments parse_options took as the `--watch` flag. */
    std::vector<size_t> watch_flags;

    /** The index in command_line where the program arguments start, past a `--` that ends the options. */
    size_t program_at = 0;
};

/** Store the value of an option that takes one, advancing `i`. Returns false if the value is missing or invalid. */
bool take_option_value(const std::vector<std::string> &args, size_t &i, Options &opts) {
    const std::string &option = args[i];

    if (i + 1 >= args.size()) {
        cove::error_general("option '" + option + "' needs a value");

        return false;
    }

    const std::string &value = args[++i];

    if (option == "--root") {
        opts.root = value;
    } else if (option == "-d") {
        opts.out_dir = value;
    } else if (option == "-o") {
        opts.output = value;
    } else if (option == "--cc") {
        opts.cc = value;
    } else if (option == "-j") {
        auto [end, ec] = std::from_chars(value.data(), value.data() + value.size(), opts.jobs);

        if (ec != std::errc() || end != value.data() + value.size() || opts.jobs < 1) {
            cove::error_general("'-j' needs a positive number, not '" + value + "'");

            return false;
        }
    } else if (option == "--timeout") {
        auto [end, ec] = std::from_chars(value.data(), value.data() + value.size(), opts.timeout);

        if (ec != std::errc() || end != value.data() + value.size() || opts.timeout < 1) {
            cove::error_general("'--timeout' needs a positive number of seconds, not '" + value + "'");

            return false;
        }
    } else if (option == "--filter") {
        opts.filter = value;
    } else if (option == "--extract") {
        opts.extract = value;
    } else if (option == "--c-visibility") {
        if (value != "strict" && value != "transitive") {
            cove::error_general("'--c-visibility' needs 'strict' or 'transitive', not '" + value + "'");

            return false;
        }

        opts.c_visibility = value;
    } else {
        opts.cflags.push_back(value);
    }

    return true;
}

bool parse_options(const std::vector<std::string> &args, Options &opts) {
    if (args.empty()) {
        return false;
    }

    opts.command = args[0];
    opts.command_line = args;
    opts.program_at = args.size();

    for (size_t i = 1; i < args.size(); i++) {
        const std::string &arg = args[i];

        bool takes_value = arg == "--root" || arg == "-d" || arg == "-o" || arg == "--cc" || arg == "--cflag" ||
                           arg == "-j" || arg == "--c-visibility" || arg == "--filter" || arg == "--timeout" ||
                           arg == "--extract";

        if (arg == "--") {
            opts.program_args.assign(args.begin() + static_cast<long>(i) + 1, args.end());
            opts.program_at = i;

            break;
        }

        if (takes_value) {
            if (!take_option_value(args, i, opts)) {
                return false;
            }
        } else if (arg == "-Werror") {
            opts.warnings_as_errors = true;
        } else if (arg == "--tests") {
            opts.tests = true;
        } else if (arg == "--index") {
            opts.index = &std::cout;
        } else if (arg == "--unsaved") {
            opts.unsaved = true;
        } else if (arg == "--watch") {
            opts.watch = true;
            opts.watch_flags.push_back(i);
        } else if (arg == "--release") {
            opts.release = true;
        } else if (arg == "--bench") {
            // Benchmarks measure optimized code, so --bench builds the release profile.
            opts.bench = true;
            opts.release = true;
        } else if (arg == "--no-debug-info") {
            opts.debug_info = false;
        } else if (arg == "--warn-c-names") {
            opts.warn_c_names = true;
        } else if (arg == "--warn-unused-imports") {
            opts.warn_unused_imports = true;
        } else if (arg.size() > 1 && arg[0] == '-') {
            cove::error_general("unknown option '" + arg + "'");

            return false;
        } else if (opts.command == "query" && opts.query_subject.empty()) {
            (opts.query_kind.empty() ? opts.query_kind : opts.query_subject) = arg;
        } else if (opts.entry.empty()) {
            opts.entry = arg;

            // `cove run FILE`: the rest is the program's, `--` included, as an interpreter passes a script's arguments.
            if (opts.command == "run") {
                opts.program_args.assign(args.begin() + static_cast<long>(i) + 1, args.end());
                opts.program_at = i + 1;

                break;
            }
        } else {
            cove::error_general("unexpected argument '" + arg + "'");

            return false;
        }
    }

    return true;
}

/** Reject the options that do not fit the mode. Returns false after reporting the first one. */
bool check_mode_options(const Options &opts, bool project_mode) {
    std::string message;

    bool is_test = opts.command == "test";
    bool query = opts.command == "query";

    if (query && opts.query_subject.empty()) {
        message = "'query' needs a kind and a subject: cove query <kind> <name or file:line[:col]> [<file>]";
    } else if (query && std::ranges::find(cove::QUERY_KINDS, opts.query_kind) == cove::QUERY_KINDS.end()) {
        message = "unknown query kind '" + opts.query_kind +
                  "'; the kinds are def, show, refs, callers, callees, impls and outline";
    } else if (is_test && !opts.entry.empty()) {
        message = "'test' takes no file; it tests the project's *_test.cove files, and --filter selects among them";
    } else if (is_test && !opts.program_args.empty()) {
        message = "'test' passes no arguments to tests; nothing may follow --";
    } else if (!is_test && (!opts.filter.empty() || opts.timeout != 0 || opts.bench)) {
        message = "'--filter', '--timeout' and '--bench' belong to 'cove test'";
    } else if (opts.tests && opts.command != "check") {
        message = "'--tests' belongs to 'cove check'";
    } else if (opts.tests && !project_mode) {
        message = "'--tests' needs a project; a single file has no test files";
    } else if (opts.index != nullptr && opts.command != "check") {
        message = "'--index' belongs to 'cove check'";
    } else if (!opts.extract.empty() && opts.command != "check") {
        message = "'--extract' belongs to 'cove check'";
    } else if (!opts.extract.empty() && opts.index != nullptr) {
        message = "'--extract' replaces '--index'";
    } else if (opts.unsaved && opts.command != "check" && !query) {
        message = "'--unsaved' belongs to 'cove check' and 'cove query'";
    } else if (opts.watch && opts.command != "build" && opts.command != "run" && opts.command != "test" &&
               opts.command != "check") {
        message = "'--watch' belongs to 'build', 'run', 'test' and 'check'";
    } else if (opts.watch && opts.unsaved) {
        message = "'--watch' checks the saved files on each change; it takes no '--unsaved'";
    } else if (opts.watch && !project_mode) {
        message = "'--watch' needs a project; a single file is not watched";
    } else if (opts.command == "clean" && !opts.entry.empty()) {
        message = "'clean' takes no file; it removes the project's build directory";
    } else if (!project_mode && opts.release) {
        message = "'--release' needs a project; a single file has no profiles";
    } else if (project_mode && !opts.output.empty()) {
        message = "'-o' needs a source file; a project's executable is build/<profile>/<name>";
    } else if (project_mode && !opts.out_dir.empty()) {
        message = "'-d' needs a source file; a project's generated C goes to build/<profile>/c";
    } else if (project_mode && !opts.root.empty()) {
        message = "'--root' needs a source file; a project's sources are in source/";
    }

    if (!message.empty()) {
        cove::error_general(message);
    }

    return message.empty();
}

/**
 * Append package `name`'s flags: from its `[pkg.<name>]` table if `project` has one, else from pkg-config.
 *
 * @param cflags - receives the package's compile flags.
 * @param libs - receives the package's link flags.
 * @returns false after reporting that pkg-config could not give the flags.
 */
bool add_package_flags(const std::string &name, const cove::Project &project, std::vector<std::string> &cflags,
                       std::vector<std::string> &libs) {
    auto table = project.packages.find(name);

    if (table != project.packages.end()) {
        cflags.insert(cflags.end(), table->second.cflags.begin(), table->second.cflags.end());
        libs.insert(libs.end(), table->second.ldflags.begin(), table->second.ldflags.end());

        return true;
    }

    if (cove::pkg_config("--cflags", name, cflags) && cove::pkg_config("--libs", name, libs)) {
        return true;
    }

    cove::error_general("cannot get the flags of package '" + name +
                        "' from pkg-config; install its development files, or give its flags in a [pkg." + name +
                        "] table in cove.project");

    return false;
}

/** The project's profile that the command line selects: release with `--release`, else debug. */
const cove::Profile &selected_profile(const Options &opts, const cove::Project &project) {
    return opts.release ? project.release : project.debug;
}

/** The user's C flags in the C compiler's order: `[build] cflags`, the profile's `cflags`, then each `--cflag`. */
std::vector<std::string> user_cflags(const Options &opts, const cove::Project &project, const cove::Profile &profile) {
    std::vector<std::string> flags = project.cflags;
    flags.insert(flags.end(), profile.cflags.begin(), profile.cflags.end());
    flags.insert(flags.end(), opts.cflags.begin(), opts.cflags.end());

    return flags;
}

/**
 * Build the compiler command for generated C: `-std=c2x` and `-Wno-psabi`, then the project's flags, the profile's,
 * then the command line's.
 *
 * @param opts - the command line; its --cc wins over the project's cc, which wins over $CC, and --no-debug-info over
 * the profile's `debug_info`.
 * @param profile - the selected profile's settings, debug or release; with `debug_info`, `-g -gdwarf-4
 * -gno-column-info` goes before the package and user flags of both commands, and the link also compresses the debug
 * sections; with `lto`, `-flto=auto` goes there too; without `asserts`, `-DNDEBUG` as well, in the compile command only.
 * @param c_dir - the generated C's directory, searched for its headers.
 * @param program - the loaded program: each of its module_dirs is searched for C headers, and its link_items() are
 * linked before the project's libs, a package by its link flags, and a package's compile flags go before the user's.
 * @param cmd - receives the command.
 * @returns false after reporting that a package's flags could not be found.
 */
bool make_cc_command(const Options &opts, const cove::Project &project, const cove::Profile &profile,
                     const std::string &c_dir, const cove::Program &program, cove::CcCommand &cmd) {
    const char *env_cc = std::getenv("CC");

    std::string cc = !opts.cc.empty()                         ? opts.cc
                     : !project.cc.empty()                    ? project.cc
                     : env_cc != nullptr && *env_cc != '\0' ? env_cc
                                                              : "cc";

    cmd = {.cc = cove::split_command(cc),
           .cflags = {C_STANDARD_FLAG, PSABI_FLAG, "-I", c_dir},
           .ldflags = project.ldflags};
    cmd.ldflags.insert(cmd.ldflags.end(), profile.ldflags.begin(), profile.ldflags.end());

    for (const std::string &dir : program.module_dirs) {
        cmd.cflags.insert(cmd.cflags.end(), {"-I", dir});
    }

    // Before the package and user flags too, so that a later -g… of the user's wins; libclang never sees them.
    if (opts.debug_info && profile.debug_info) {
        cmd.cflags.insert(cmd.cflags.end(), DEBUG_FLAGS.begin(), DEBUG_FLAGS.end());
        cmd.ldflags.insert(cmd.ldflags.begin(), COMPRESS_DEBUG_FLAG);
        cmd.ldflags.insert(cmd.ldflags.begin(), DEBUG_FLAGS.begin(), DEBUG_FLAGS.end());
    }

    // Before the package and user flags, so that a later -flto=… or -fno-lto of the user's wins.
    if (profile.lto) {
        cmd.cflags.emplace_back(LTO_FLAG);
        cmd.ldflags.insert(cmd.ldflags.begin(), LTO_FLAG);
    }

    // Before the package and user flags as well, so that a later -UNDEBUG or -DNDEBUG of the user's wins.
    if (!profile.asserts) {
        cmd.cflags.emplace_back(NDEBUG_FLAG);
    }

    for (const cove::LinkItem &item : program.link_items()) {
        if (item.is_package && !add_package_flags(item.name, project, cmd.cflags, cmd.ldflags)) {
            return false;
        }

        if (!item.is_package) {
            cmd.ldflags.push_back("-l" + item.name);
        }
    }

    std::vector<std::string> user = user_cflags(opts, project, profile);
    cmd.cflags.insert(cmd.cflags.end(), user.begin(), user.end());

    for (const std::string &lib : project.libs) {
        cmd.ldflags.push_back("-l" + lib);
    }

    // The math functions are part of the C standard library, but glibc ships them in a separate libm.
    cmd.ldflags.emplace_back("-lm");

    return true;
}

/**
 * Lex every module, drop the lines the C compiler's `#if`s skip, read the C headers with each module's preprocessor
 * lines, then parse the declarations, collect, parse the file-scope expressions, parse the bodies, resolve and
 * type-check every module, asking the C compiler the underlying type of each enum without a fixed one first, then
 * report the names resolution could not place, asking the C compiler about those no
 * header declares, then find the unused imports for the warning or the index that asks, then print the C and write it
 * into `c_dir`. Each stage runs only if the previous one succeeded, except that `check_only` goes on past function
 * bodies with a syntax error, and that a name's finding stops only the printing.
 *
 * @param cmd - the C compiler's command: libclang reads the C headers with its flags, and the compiler answers for the
 * names no header declares and for the enums' underlying types.
 * @param check_only - for `cove check`: recover from syntax errors in function bodies, and write no C.
 * @param index - for `cove check --index`: where to write the editor index once name resolution succeeded; null for
 * none.
 * @param extract - for `cove check --extract`: the request to answer on stdout, in place of the index, once name
 * resolution succeeded; empty for none.
 */
bool generate_c(cove::Program &program, const cove::CcCommand &cmd, const std::string &c_dir,
                std::vector<std::string> &c_files, bool check_only, std::ostream *index, const std::string &extract) {
    bool ok = true;
    cove::CReader reader(program, cmd.cflags, c_dir);
    program.c_reader = &reader;

    // libclang's answers are kept whatever the result, as the checks of an edited program ask them again.
    auto done = [&](bool result) {
        program.c_reader = nullptr;

        return reader.save() && result;
    };

    // Before the headers, which are read with each module's own preprocessor lines.
    for (const auto &module : program.modules) {
        ok = cove::lex_module(*module) && ok;
    }

    // The C compiler decides the lines `#if` keeps before anything reads them, libclang included (spec 2.4).
    if (!ok || !cove::decide_conditionals(program, cmd, c_dir) || !reader.read()) {
        return done(false);
    }

    // The parser reads a macro call as the C Cove prints there sees it, after the file's own lines above it (spec 2.4).
    for (const auto &module : program.modules) {
        cove::find_hoisted_lines(*module);
        ok = cove::bind_import_modules(*module) && ok;
        cove::ModuleTypeOracle oracle(program, *module, reader);
        ok = cove::parse_module_declarations(*module, oracle) && ok;
    }

    if (!ok || !cove::collect_declarations(program) || !cove::collect_tests(program)) {
        return done(false);
    }

    // The file-scope expressions, once every module's type names are known (spec 2.3).
    for (const auto &module : program.modules) {
        cove::ModuleTypeOracle oracle(program, *module, reader);
        ok = cove::parse_module_expressions(*module, oracle) && ok;
    }

    if (!ok) {
        return done(false);
    }

    for (const auto &module : program.modules) {
        cove::ModuleTypeOracle oracle(program, *module, reader);
        ok = cove::parse_module_bodies(*module, oracle, check_only) && ok;
    }

    // Some errors, such as identifiers containing `__`, are reported without stopping their stage. `cove check` goes
    // on past a function body with a syntax error, to report the other bodies' errors too.
    bool resolved = (ok || check_only) && cove::resolve_names(program);

    // The C compiler decides the underlying type of each enum without a fixed one, which type checking reads (spec 7.4).
    std::set<std::string> enum_answers;
    auto enum_types = [&](const std::vector<cove::EnumQuestion> &questions) {
        return cove::probe_enum_types(program, cmd, c_dir, questions, enum_answers);
    };
    ok = resolved && cove::check_types(program, enum_types);

    // The names nothing the frontend reads declares go to the C compiler, once type checking has dropped those a
    // destructuring discards (spec 2.4, 6.3).
    if (resolved) {
        std::vector<std::vector<std::string>> names = cove::unknown_names(program);
        std::vector<std::unordered_map<std::string, cove::CAnswer>> answers;
        std::string problem;

        if (!names.empty()) {
            answers = cove::probe_c_names(program, cmd, c_dir, names, problem);
        }

        cove::report_names(program, answers, problem);
    }

    ok = ok && cove::error_count() == 0;

    // Imports are judged only after a check without errors, when the warning or the index asks (warn_unused_imports).
    bool clean = ok;
    std::vector<cove::UnusedImport> unused;

    if (clean && (index != nullptr || program.warn_unused_imports)) {
        unused = cove::find_unused_imports(program);
    }

    for (size_t i = 0; program.warn_unused_imports && i < unused.size(); i++) {
        cove::warning(unused[i].loc, cove::unused_import_message(unused[i]) + " (warn_unused_imports)");
    }

    // -Werror makes those warnings errors.
    ok = ok && cove::error_count() == 0;

    // `cove check --index` or `--extract`: what resolution and type checking found, also when they reported errors.
    if (resolved && !extract.empty()) {
        ok = cove::write_extract(program, extract, std::cout) && ok;
    } else if (index != nullptr && resolved) {
        cove::write_index(program, *index, clean ? &unused : nullptr);
    }

    return done(ok && cove::emit_program(program, check_only ? "" : c_dir, c_files));
}

/**
 * Write `exe`'s names file, `<exe>.cove-names`, from `program.debug_names`: the Cove name and definition line of each
 * function, copy and instance it defines, which the debugger scripts and the profile converter show (docs/editors.md,
 * docs/profiling.md). Every build of an executable writes it, since both name functions from the symbol table, which
 * every build has, with or without debug information.
 *
 * @returns false after reporting that the file cannot be written.
 */
bool write_debug_names(const cove::Program &program, const std::string &exe) {
    std::set<std::array<std::string, 4>> lines(program.debug_names.begin(), program.debug_names.end());
    std::string text;

    for (const auto &[kind, c_name, cove_name, line] : lines) {
        text += kind + "\t" + c_name + "\t" + cove_name + "\t" + line + "\n";
    }

    return cove::write_file(exe + ".cove-names", text);
}

/** Generate C into `out_dir` and, if `exe` is not empty, compile it. */
bool build(const Options &opts, cove::Program &program, const std::string &out_dir, const std::string &exe) {
    std::vector<std::string> c_files;
    cove::CcCommand cmd;

    if (!make_cc_command(opts, cove::Project{}, cove::Profile{}, out_dir, program, cmd) ||
        !generate_c(program, cmd, out_dir, c_files, opts.command == "check", opts.index, opts.extract)) {
        return false;
    }

    return exe.empty() ||
           (cove::compile_and_link(cmd, c_files, exe) && write_debug_names(program, exe));
}

/** Run an executable with the program arguments and return its exit status. */
int run_executable(const std::string &exe, const Options &opts) {
    std::vector<std::string> argv = {exe};
    argv.insert(argv.end(), opts.program_args.begin(), opts.program_args.end());

    return cove::run_process(argv);
}

/**
 * The directory where `cove run` builds `entry`, kept so that the next run compiles only what changed:
 * `<cache home>/cove/run/<digest of entry's absolute path>`, with its `bin` directory created, the cache home being
 * `$XDG_CACHE_HOME`, else `$HOME/.cache`, each only if absolute, as the XDG base directory rules say.
 *
 * @param entry - the source file, as the command line names it.
 * @returns the directory, or "" when neither variable is absolute, the directory cannot be created or it is on a file
 * system mounted `noexec`, from which the program could not run.
 */
std::string run_build_dir(const std::string &entry) {
    for (const auto &[variable, dir] : {std::pair{"XDG_CACHE_HOME", ""}, {"HOME", ".cache"}}) {
        const char *base = std::getenv(variable);

        if (base != nullptr && fs::path(base).is_absolute()) {
            std::string name = cove::text_digest(fs::absolute(entry).lexically_normal().string());
            fs::path path = fs::path(base) / dir / "cove" / "run" / name;
            std::error_code ec;
            fs::create_directories(path / "bin", ec);
            struct statvfs mount{};
            bool noexec = statvfs(path.c_str(), &mount) == 0 && (mount.f_flag & ST_NOEXEC) != 0;

            return ec || noexec ? "" : path.string();
        }
    }

    return "";
}

/** Create a new temporary directory with a `bin` directory, where `cove run` builds; "" after reporting it cannot. */
std::string make_temp_build_dir() {
    std::string pattern = (fs::temp_directory_path() / "cove-run-XXXXXX").string();
    std::error_code ec;

    if (mkdtemp(pattern.data()) == nullptr || !fs::create_directory(fs::path(pattern) / "bin", ec)) {
        cove::error_general("cannot create a temporary directory");

        return "";
    }

    return pattern;
}

/**
 * `cove run` on a file: build it in run_build_dir, compiling only what changed, or else in a temporary directory, then
 * replace cove with the program, which gets the file's path as argv[0] and the program arguments after it.
 *
 * @returns EXIT_COMPILE_ERROR when the build or the exec fails; otherwise it does not return.
 */
int build_and_run(const Options &opts, cove::Program &program) {
    std::string dir = run_build_dir(opts.entry);
    std::string temp_dir;

    // A cache directory that cannot be locked, on a file system without flock, is not used either.
    if (dir.empty() || !cove::lock_build(dir, false)) {
        temp_dir = make_temp_build_dir();
        dir = temp_dir;
    }

    if (dir.empty()) {
        return EXIT_COMPILE_ERROR;
    }

    std::string exe = dir + "/bin/" + fs::path(opts.entry).stem().string();
    std::vector<std::string> c_files;
    cove::CcCommand cmd;
    bool ok = make_cc_command(opts, cove::Project{}, cove::Profile{}, dir + "/c", program, cmd);

    // As in `cove build`'s single compiler call, the --cflags reach the link too, such as -L or -fsanitize=address.
    cmd.ldflags.insert(cmd.ldflags.begin(), opts.cflags.begin(), opts.cflags.end());

    if (ok && generate_c(program, cmd, dir + "/c", c_files, false, nullptr, {}) &&
        cove::compile_incrementally(cmd, c_files, dir + "/obj", exe, opts.jobs) &&
        write_debug_names(program, exe)) {
        std::vector<std::string> argv = {opts.entry};
        argv.insert(argv.end(), opts.program_args.begin(), opts.program_args.end());
        cove::exec_program(exe, argv, temp_dir);
    }

    std::error_code ignored;

    if (!temp_dir.empty()) {
        fs::remove_all(temp_dir, ignored);
    }

    return EXIT_COMPILE_ERROR;
}

/** The directory of the selected profile's executable and generated C, relative to the project directory. */
std::string profile_dir(const Options &opts) {
    return opts.release ? "build/release" : "build/debug";
}

/** Run a project's build output as far as the command asks; the program runs in `start_dir`. */
int build_project(const Options &opts, const cove::Project &project, cove::Program &program,
                  const fs::path &start_dir) {
    std::string out = profile_dir(opts);
    std::string exe = out + "/" + project.name;
    const cove::Profile &profile = selected_profile(opts, project);
    std::vector<std::string> c_files;
    cove::CcCommand cmd;

    if (!make_cc_command(opts, project, profile, out + "/c", program, cmd) ||
        !generate_c(program, cmd, out + "/c", c_files, opts.command == "check", opts.index, opts.extract)) {
        return EXIT_COMPILE_ERROR;
    }

    if (opts.command == "emit" || opts.command == "check") {
        return 0;
    }

    if (!cove::compile_incrementally(cmd, c_files, out + "/obj", exe, opts.jobs) ||
        !write_debug_names(program, exe)) {
        return EXIT_COMPILE_ERROR;
    }

    if (opts.command == "build") {
        return 0;
    }

    // The program runs in the directory cove was started from, so relative paths in its arguments work.
    std::error_code ec;
    exe = fs::absolute(exe).string();
    fs::current_path(start_dir, ec);

    return run_executable(exe, opts);
}

/**
 * `cove test`: build the test files into one program in `build/<profile>-test`, then run the selected tests (spec 7.8).
 * `cove check --tests`: only the checks, which take no lock and write nothing but the C header and C names caches.
 *
 * @returns 0 if a test was selected and none failed.
 */
int test_project(const Options &opts, const cove::Project &project, cove::Program &program) {
    std::string out = opts.release ? "build/release-test" : "build/debug-test";
    std::string exe = out + "/" + project.name;
    const cove::Profile &profile = selected_profile(opts, project);
    std::vector<std::string> c_files;
    cove::CcCommand cmd;
    bool check = opts.command == "check";  // `cove check --tests`: the test build's checks, with no lock and no output
    program.mocks.hooks = !opts.release;

    if ((!check && !cove::lock_build(out)) ||
        !make_cc_command(opts, project, profile, out + "/c", program, cmd) ||
        !generate_c(program, cmd, out + "/c", c_files, check, opts.index, opts.extract)) {
        return EXIT_COMPILE_ERROR;
    }

    if (check) {
        return 0;
    }

    std::vector<const cove::Symbol *> tests = cove::select_tests(program, opts.filter, opts.bench);

    if (tests.empty()) {
        std::string kind = opts.bench ? "bench" : "test";
        cove::error_general(cove::select_tests(program, "", opts.bench).empty()
                                ? "no [[" + kind + "]] functions found"
                                : "no " + kind + " matches '" + opts.filter + "'");

        return EXIT_COMPILE_ERROR;
    }

    // UINT_MAX means no limit: run_tests keeps the child's alarm from wrapping around.
    unsigned timeout = opts.timeout != 0 ? opts.timeout : opts.bench ? UINT_MAX : cove::DEFAULT_TEST_TIMEOUT;
    bool built = cove::compile_incrementally(cmd, c_files, out + "/obj", exe, opts.jobs) &&
                 write_debug_names(program, exe);
    int jobs = opts.bench ? 1 : opts.jobs;

    return built && cove::run_tests(exe, tests, jobs, timeout, opts.bench) ? 0 : EXIT_COMPILE_ERROR;
}

/**
 * The architecture the build targets, which picks target files (spec 2.7): the first part of the triple that the last
 * `--target=<triple>` or `-target <triple>` in `flags` names (`aarch64` for `aarch64-linux-gnu`), else HOST_ARCH.
 *
 * @param flags - the user's C flags, as user_cflags orders them.
 * @returns the architecture's name, or "" on a host HOST_ARCH does not name when no flag gives one.
 */
std::string target_arch(const std::vector<std::string> &flags) {
    std::string triple;

    for (size_t i = 0; i < flags.size(); i++) {
        if (flags[i].starts_with(TARGET_FLAG)) {
            triple = flags[i].substr(TARGET_FLAG.size());
        } else if (flags[i] == LEGACY_TARGET_FLAG && i + 1 < flags.size()) {
            triple = flags[++i];
        }
    }

    return triple.empty() ? std::string(HOST_ARCH) : triple.substr(0, triple.find('-'));
}

/**
 * Load what a command works on: the test files for `test` and `check --tests`, else the program from its entry file.
 *
 * @param project - the project in the current directory, or null for the single file `opts.entry`.
 */
bool load(const Options &opts, const cove::Project *project, cove::Program &program) {
    if (opts.command == "test" || opts.tests) {
        std::vector<std::string> files;

        return cove::find_test_files("source", files, program.source_files) &&
               cove::load_tests(files, "source", opts.library_dirs, program);
    }

    return project != nullptr ? cove::load_program("source/main.cove", "source", opts.library_dirs, program)
                              : cove::load_program(opts.entry, opts.root, opts.library_dirs, program);
}

/**
 * Run a command on a project or a single file: load the program, then print its module graph or build it.
 *
 * @param project - the project in the current directory, or null for the single file `opts.entry`.
 * @param start_dir - where `cove run` runs a project's program.
 */
int run_program(const Options &opts, const cove::Project *project, const fs::path &start_dir) {
    cove::set_warnings_as_errors(opts.warnings_as_errors);
    cove::Program program;
    int errors_before = cove::error_count();  // a query's first check may have counted some

    // The command line wins over the project; a single file has only the command line.
    const std::string &visibility =
        !opts.c_visibility.empty() || project == nullptr ? opts.c_visibility : project->c_visibility;

    program.strict_c_visibility = visibility != "transitive";

    // Either the command line or the project turns the warnings on; nothing turns the project's off.
    program.warn_c_names = opts.warn_c_names || (project != nullptr && project->warn_c_names);
    program.warn_unused_imports = opts.warn_unused_imports || (project != nullptr && project->warn_unused_imports);

    program.target_arch =
        target_arch(project != nullptr ? user_cflags(opts, *project, selected_profile(opts, *project)) : opts.cflags);

    // `cove check --unsaved` reads the editor's texts before anything is loaded, so that the modules take them.
    if ((opts.unsaved && !cove::read_unsaved(std::cin)) || !load(opts, project, program) ||
        cove::error_count() > errors_before) {
        return EXIT_COMPILE_ERROR;
    }

    if (opts.command == "deps") {
        cove::print_module_graph(program, std::cout);

        return 0;
    }

    if (opts.command == "test" || opts.tests) {
        return test_project(opts, *project, program);
    }

    if (project != nullptr) {
        return build_project(opts, *project, program, start_dir);
    }

    if (opts.command == "run") {
        return build_and_run(opts, program);
    }

    // A single file's check reads its headers in the C directory `cove run` builds in, keeping the header cache there,
    // so that it writes nothing beside the file.
    std::string run_dir = opts.command == "check" ? run_build_dir(opts.entry) : "";

    std::string exe;

    if (opts.command == "build") {
        exe = opts.output.empty() ? fs::path(opts.entry).stem().string() : opts.output;
    }

    // A module directory named like the file (`app/` beside `app.cove`) is where the executable would go.
    if (!exe.empty() && fs::is_directory(exe)) {
        cove::error_general("the executable '" + exe + "' would replace a directory; name it with -o");

        return EXIT_COMPILE_ERROR;
    }

    // A file without .cove, such as a script, is its own default executable name.
    std::error_code ec;

    if (!exe.empty() && fs::equivalent(exe, opts.entry, ec)) {
        cove::error_general("the executable '" + exe + "' would replace the source file; name it with -o");

        return EXIT_COMPILE_ERROR;
    }

    std::string out_dir = !run_dir.empty() ? run_dir + "/c" : opts.out_dir.empty() ? SINGLE_FILE_C_DIR : opts.out_dir;

    return build(opts, program, out_dir, exe) ? 0 : EXIT_COMPILE_ERROR;
}

/**
 * The checks `cove query` runs, each whether it is the test build: the program's, for a project when
 * `source/main.cove` exists or it has no test files, and the project's test build when it has some. Run while quiet.
 *
 * @param project - the project in the current directory, or null for a single file.
 */
std::vector<bool> query_builds(const cove::Project *project) {
    std::vector<std::string> test_files;
    std::vector<std::string> source_files;
    std::vector<bool> builds;
    bool has_tests = project != nullptr && cove::find_test_files("source", test_files, source_files);

    // The program's check also with no test build, which then says what is missing.
    if (project == nullptr || fs::exists("source/main.cove") || !has_tests) {
        builds.push_back(false);
    }

    if (has_tests) {
        builds.push_back(true);
    }

    return builds;
}

/**
 * `cove query` (docs/build.md, Queries): run `query_builds`' checks quietly, each writing its index into one string,
 * then answer from it; when none gives an index, show the diagnostics of the first that reported any.
 *
 * @param project - the project in the current directory, or null for the single file `opts.entry`.
 * @param start_dir - where cove was started, which a relative file in the subject is taken from.
 */
int run_query(Options opts, const cove::Project *project, const fs::path &start_dir) {
    std::ostringstream index;
    std::string stopped;  // the diagnostics of the first check that reported any

    // Once for both checks, as load_source keeps the texts; unreadable text ends the query, as it ends a check.
    if (opts.unsaved && !cove::read_unsaved(std::cin)) {
        return EXIT_COMPILE_ERROR;
    }

    opts.unsaved = false;
    cove::set_diagnostics_quiet(true);
    std::vector<bool> builds = query_builds(project);

    // After find_test_files, whose "no test files" is no error of the check.
    int errors_before = cove::error_count();
    cove::take_held_diagnostics();
    opts.command = "check";
    opts.index = &index;

    std::vector<std::string> checks;     // each build's command, as the user would run it
    std::vector<std::string> unindexed;  // the builds whose check printed no index

    // An error is reported once per file address, which the first check's freed files may pass on to the second's.
    for (bool tests : builds) {
        checks.push_back(tests ? "cove check --tests" : project != nullptr ? "cove check" : "cove check " + opts.entry);
        opts.tests = tests;
        cove::forget_reported_errors();
        std::streampos before = index.tellp();
        run_program(opts, project, start_dir);
        std::string held = cove::take_held_diagnostics();
        stopped = stopped.empty() ? held : stopped;

        if (index.tellp() == before) {
            unindexed.push_back(checks.back());
        }
    }

    cove::set_diagnostics_quiet(false);

    if (index.str().empty() && !stopped.empty()) {
        std::cerr << stopped;

        return EXIT_COMPILE_ERROR;
    }

    if (index.str().empty()) {
        cove::error_general("the check stopped before name resolution, so there is nothing to query; run 'cove check' "
                            "to see why");

        return EXIT_COMPILE_ERROR;
    }

    if (!cove::answer_query({opts.query_kind, opts.query_subject, start_dir.string(), checks, unindexed}, index.str(),
                            std::cout)) {
        return EXIT_COMPILE_ERROR;
    }

    if (cove::error_count() > errors_before) {
        std::cout << "note: the check found errors, so answers may be incomplete; run 'cove check' to see them\n";
    }

    return 0;
}

/**
 * What `--watch` runs on each change: the command line without the arguments taken as the `--watch` flag, so that one
 * that is an option's value or a program argument stays; for `run`, `build` without the program arguments, as the
 * watcher starts the program itself.
 *
 * @param start_dir - where cove was started, where `cove run`'s program runs.
 */
cove::WatchCommand watch_command(const Options &opts, const fs::path &start_dir) {
    bool run = opts.command == "run";
    std::vector<std::string> args;

    for (size_t i = 0; i < (run ? opts.program_at : opts.command_line.size()); i++) {
        if (std::ranges::find(opts.watch_flags, i) == opts.watch_flags.end()) {
            args.push_back(opts.command_line[i]);
        }
    }

    if (run) {
        args[0] = "build";
    }

    std::vector<std::string> roots = {"source"};
    roots.insert(roots.end(), opts.library_dirs.begin(), opts.library_dirs.end());

    return {.args = args, .roots = roots, .program_dir = run ? profile_dir(opts) : "",
            .program_args = opts.program_args, .start_dir = start_dir.string()};
}

/** Run a project command from the directory of the project found at or above the current one. */
int run_project(const Options &opts) {
    std::string dir = cove::find_project_dir();
    std::error_code ec;
    fs::path start_dir = fs::current_path(ec);
    cove::Project project;

    if (dir.empty()) {
        cove::error_general("no cove.project found in this directory or any parent; run 'cove init' to create one, "
                            "or name a source file");

        return EXIT_COMPILE_ERROR;
    }

    // Every path is relative to the project directory, so diagnostics and output do not depend on the cwd.
    fs::current_path(dir, ec);

    if (ec) {
        cove::error_general("cannot enter '" + dir + "': " + ec.message());

        return EXIT_COMPILE_ERROR;
    }

    if (opts.command == "clean") {
        fs::remove_all("build", ec);

        if (ec) {
            cove::error_general("cannot remove 'build': " + ec.message());
        }

        return ec ? EXIT_COMPILE_ERROR : 0;
    }

    // The watcher reads no cove.project before the first run: each run reports a broken one, fixed while watching.
    if (opts.watch) {
        return cove::watch_project(watch_command(opts, start_dir)) ? 0 : EXIT_COMPILE_ERROR;
    }

    if (!cove::load_project(project)) {
        return EXIT_COMPILE_ERROR;
    }

    return opts.command == "query" ? run_query(opts, &project, start_dir) : run_program(opts, &project, start_dir);
}

} // namespace

int main(int argc, char **argv) {
    std::vector<std::string> args(argv + 1, argv + argc);

    if (!args.empty() && (args[0] == "help" || args[0] == "-h" || args[0] == "--help")) {
        std::cout << USAGE;

        return 0;
    }

    if (args.empty() && !cove::find_project_dir().empty()) {
        args = {"build"};
    }

    Options opts;

    bool known_command = !args.empty() && (args[0] == "deps" || args[0] == "emit" || args[0] == "build" ||
                                           args[0] == "run" || args[0] == "init" || args[0] == "clean" ||
                                           args[0] == "test" || args[0] == "check" || args[0] == "query");

    if (!known_command || !parse_options(args, opts)) {
        std::cerr << USAGE;

        return EXIT_USAGE;
    }

    if (opts.command == "init") {
        return cove::init_project(opts.entry) ? 0 : EXIT_COMPILE_ERROR;
    }

    bool project_mode = opts.command == "clean" || opts.entry.empty();

    if (!check_mode_options(opts, project_mode)) {
        return EXIT_USAGE;
    }

    opts.library_dirs = cove::library_dirs();

    if (project_mode) {
        return run_project(opts);
    }

    return opts.command == "query" ? run_query(opts, nullptr, fs::current_path()) : run_program(opts, nullptr, {});
}
