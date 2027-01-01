// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include <algorithm>
#include <array>
#include <cerrno>
#include <charconv>
#include <climits>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <malloc.h>
#include <memory>
#include <set>
#include <sstream>
#include <string>
#include <string_view>
#include <sys/file.h>
#include <sys/prctl.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <sys/wait.h>
#include <tuple>
#include <unistd.h>
#include <vector>

#include "backend/cc.h"
#include "backend/emit_c.h"
#include "format/format.h"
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
#include "sema/fixes.h"
#include "sema/index.h"
#include "sema/module_names.h"
#include "sema/names.h"
#include "sema/parameters.h"
#include "sema/query.h"
#include "sema/resolve.h"
#include "sema/tests.h"
#include "sema/unused_imports.h"
#include "support/diag.h"
#include "support/heap.h"
#include "support/source.h"

namespace fs = std::filesystem;

namespace {

/** The usage text up to the options' lines. */
constexpr const char *USAGE = R"(usage: cove [<command> [options] [<file>] [-- program arguments]]
       cove run [options] <file> [program arguments]
       cove query <kind> <name | file:line[:col]> [<file>]
       cove test [--release] [--bench] [--filter TEXT] [--timeout N] [-j N] [--cflag FLAG] [--c-visibility V] [--warn-c-names] [--warn-unused-imports] [-Werror] [--watch]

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
  fmt         rewrite the source files in the layout of docs/conventions.md

options:
)";

/** The usage text after the options' lines (OPTIONS). */
constexpr const char *USAGE_END = R"(
environment:
  COVE_PATH       directories searched for modules after the source root, separated by ':'
  COVE_HOME       the system directory, which holds the std modules (default: <cove's directory>/../lib/cove)
  XDG_CACHE_HOME  where cove keeps its C header cache, and 'cove run' on a file its build (default: ~/.cache)
  PKG_CONFIG      the pkg-config program for 'import c … pkg' (default: pkg-config)
)";

/** Exit status for command-line misuse, the convention of getopt-based tools. */
constexpr int EXIT_USAGE = 2;

/** Exit status when the Cove program has errors or the C compiler fails. */
constexpr int EXIT_COMPILE_ERROR = 1;

/** The C compiler of every build: the clang of the LLVM installation libclang comes from, fixed by the Makefile. */
constexpr const char *CLANG = COVE_CLANG;

/** The C standard to compile generated code as. */
constexpr const char *C_STANDARD_FLAG = "-std=c2x";

/**
 * Makes glibc's headers declare POSIX.1-2008's names and its default BSD and System V additions, which `-std=c2x`
 * hides, but not GNU's (spec 2.4).
 */
constexpr const char *DEFAULT_SOURCE_FLAG = "-D_DEFAULT_SOURCE";

/**
 * Silences the warning that a vector of 32 bytes or more passed by value without AVX changes the ABI, which matters
 * only between objects built with different flags, which one build does not mix (spec 7.11).
 */
constexpr const char *PSABI_FLAG = "-Wno-psabi";

/**
 * Makes clang call the C library's `fmaximum_num` and `fminimum_num`: on x86-64, clang 20's own code for them returns
 * the wrong one of two numbers, and it crashes on the `long double` forms.
 */
constexpr std::array<const char *, 6> MINMAX_NUM_FLAGS = {
    "-fno-builtin-fmaximum_num", "-fno-builtin-fmaximum_numf", "-fno-builtin-fmaximum_numl",
    "-fno-builtin-fminimum_num", "-fno-builtin-fminimum_numf", "-fno-builtin-fminimum_numl"};

/** Link-time optimization for a profile with `lto`; `=auto` is clang's full LTO. */
constexpr const char *LTO_FLAG = "-flto=auto";

/**
 * Debug information, in the compile command, which writes it also under link-time optimization: DWARF 4, whose file
 * table binutils 2.42 reads correctly (sourceware PR 30783), and no columns, which would be the generated C's.
 */
constexpr std::array<const char *, 3> DEBUG_FLAGS = {"-g", "-gdwarf-4", "-gno-column-info"};

/** Compresses the debug sections at link, to about a third of their size; gdb, perf and addr2line read them. */
constexpr const char *COMPRESS_DEBUG_FLAG = "-Wl,--compress-debug-sections=zlib";

/**
 * Binds every shared-library function when the program loads, so the loader makes the GOT read-only (full RELRO)
 * and a missing function stops the program at load; a later `-Wl,-z,lazy` of the user's wins.
 */
constexpr const char *BIND_NOW_FLAG = "-Wl,-z,now";

/** Removes C's `assert`s, std's debug checks among them, for a profile without `asserts`. */
constexpr const char *NDEBUG_FLAG = "-DNDEBUG";

/** Apple's name of the 64-bit Arm architecture in a target triple, `arm64-apple-macos14`. */
constexpr std::string_view ARM64 = "arm64";

/** LLVM's name of that architecture, which names its target files (spec 2.7). */
constexpr std::string_view AARCH64 = "aarch64";

/** LLVM's name of the x86-64 architecture, whose release builds check the `[[cpu]]` copies' gains (spec 7.18). */
constexpr std::string_view X86_64 = "x86_64";

/**
 * The directory for a single file's generated C: the default of `emit` and `build`, and inside `run`'s temporary
 * directory. The executable is named after the file, a valid module name segment, which never contains `-`.
 */
constexpr const char *SINGLE_FILE_C_DIR = "cove-out";

/** The lock's file in that directory: beside the directory, as a project's lock is, it would lie among the sources. */
constexpr const char *SINGLE_FILE_LOCK = "cove-lock";

struct Options {
    std::string command;
    std::string entry;
    std::string root;
    std::string out_dir;
    std::string output;
    std::vector<std::string> cflags;
    std::string c_visibility;
    bool warnings_as_errors = false;
    bool warn_c_names = false;
    bool warn_unused_imports = false;
    bool no_warn_missing_docs = false;
    bool release = false;
    bool no_debug_info = false;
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

    /** `cove check --index`'s --entry: the file to check as the program's entry and to print the index of alone. */
    std::string index_entry;

    /** `cove query`'s kind, one of cove::QUERY_KINDS, and its subject, a name or a place. */
    std::string query_kind;
    std::string query_subject;

    /** `cove check`'s --extract: the selection to answer the extract query for, instead of printing the index. */
    std::string extract;

    /** `--extract`'s --indent: one step of indentation, for the function it writes. */
    std::string indent = "    ";

    /** `cove check`'s --names: the file to answer the names query for, instead of printing the index. */
    std::string names;

    /** `cove fmt`'s --check, --print, --sort-imports, --only-imports and --libraries. */
    cove::FormatRequest format;

    /** `cove check`'s --unsaved: read the editor's unsaved files from stdin and check them, not the saved ones. */
    bool unsaved = false;

    /** From cove::library_dirs(), read before a project command changes directory. */
    std::vector<std::string> library_dirs;

    /** `--watch`: run the command again whenever a watched file changes (docs/build/commands.md, Watching). */
    bool watch = false;

    /** The arguments after `cove`, which `--watch` runs again without itself. */
    std::vector<std::string> command_line;

    /** The index in command_line where the program arguments start, past a `--` that ends the options. */
    size_t program_at = 0;

    /** The indexes in command_line of the options given, `--` included; check_mode_options judges each. */
    std::vector<size_t> given;

    /** The indexes in command_line of `cove query`'s kind and subject. */
    std::vector<size_t> query_at;

    /** From COVE_WATCH_LIST: where the run `--watch` started writes the files it read (write_watch_list), or "". */
    std::string watch_list;
};

/** Which mode of a command an option takes effect in: on a project, on a single file, or both. */
enum class OptionMode : uint8_t { Any, Project, File };

/** An option of the command line: all that parsing, check_mode_options and the usage text know of it. */
struct Option {
    std::string_view name;
    std::string_view value;     // what the usage text calls its value; empty for a flag, which takes none
    std::string_view commands;  // those it takes effect in, separated by spaces, in the order a message names them
    OptionMode mode;            // the mode those commands take it in
    std::string_view hint;      // why it does nothing in the other mode, for `needs a project` or `needs a source file`
    void (*store)(Options &opts, const std::string &value);  // reports a value the option does not take
    std::string_view help;      // its line of the usage text; empty for none
};

/** An option's `store` that sets the flag `Member`. */
template <bool Options::*Member> void set_flag(Options &opts, const std::string & /*value*/) {
    opts.*Member = true;
}

/** An option's `store` that keeps the value in `Member`. */
template <std::string Options::*Member> void set_text(Options &opts, const std::string &value) {
    opts.*Member = value;
}

/** Read `text` into `number`, or report `needs` and the text when it is no whole number above 0. */
template <typename T> void set_number(const std::string &needs, const std::string &text, T &number) {
    auto [end, ec] = std::from_chars(text.data(), text.data() + text.size(), number);

    if (ec != std::errc() || end != text.data() + text.size() || number < 1) {
        cove::error_general(needs + ", not '" + text + "'");
    }
}

/** `--indent`'s `store`. */
void set_indent(Options &opts, const std::string &value) {
    int spaces = 1;

    if (value != "tab") {
        set_number("'--indent' needs a number of spaces or 'tab'", value, spaces);
    }

    opts.indent = value == "tab" ? "\t" : std::string(static_cast<size_t>(std::max(spaces, 1)), ' ');
}

/** `--c-visibility`'s `store`. */
void set_visibility(Options &opts, const std::string &value) {
    opts.c_visibility = value;

    if (value != "strict" && value != "transitive") {
        cove::error_general("'--c-visibility' needs 'strict' or 'transitive', not '" + value + "'");
    }
}

/** `--cc`'s `store`: its value is taken, so that the error names the option rather than the value as a file. */
void reject_cc(Options & /*opts*/, const std::string & /*value*/) {
    cove::error_general("the option '--cc' is gone: Cove builds with '" + std::string(CLANG) +
                        "', the clang of the LLVM installation its libclang comes from (docs/build.md)");
}

/** Every option (docs/build/commands.md, Options), in the order the usage text lists them. */
constexpr auto OPTIONS = std::to_array<Option>({
    {"--release", "", "deps emit check build run test query fmt", OptionMode::Project,
     "a single file has no profiles; '--cflag -O2' builds one optimized", set_flag<&Options::release>,
     "build the project's release profile instead of debug"},
    {"--no-debug-info", "", "build run test", OptionMode::Any, "", set_flag<&Options::no_debug_info>,
     "leave out debug information, whatever the profile's debug_info says"},
    {"--root", "DIR", "deps emit check build run query fmt", OptionMode::File, "a project's sources are in source/",
     set_text<&Options::root>,
     "single file: source root; module names are paths relative to it (default: the file's directory)"},
    {"-d", "DIR", "emit build", OptionMode::File, "a project's generated C goes to build/<profile>/c",
     set_text<&Options::out_dir>,
     "single file: directory for generated C (default: cove-out)"},
    {"-o", "FILE", "build", OptionMode::File, "a project's executable is build/<profile>/<name>",
     set_text<&Options::output>,
     "single file: executable to write (default: the file's name without .cove)"},
    {"--cflag", "FLAG", "deps emit check build run test query fmt", OptionMode::Any, "",
     [](Options &opts, const std::string &flag) { opts.cflags.push_back(flag); },
     "extra C compiler flag, for each compile and the link; repeatable"},
    {"--c-visibility", "V", "emit check build run test query fmt", OptionMode::Any, "", set_visibility,
     "what a source module's C header makes visible: strict (default) or transitive (spec 2.4)"},
    {"--warn-c-names", "", "emit check build run test query", OptionMode::Any, "", set_flag<&Options::warn_c_names>,
     "warn at each use of a C name in the source's modules, listed names excepted"},
    {"--warn-unused-imports", "", "emit check build run test query", OptionMode::Any, "",
     set_flag<&Options::warn_unused_imports>,
     "warn at each import, list entry or { * } the source's modules do not use"},
    {"--no-warn-missing-docs", "", "check", OptionMode::Any, "", set_flag<&Options::no_warn_missing_docs>,
     "check: no warnings at the functions of the source's modules without a doc comment"},
    {"-j", "N", "build run test", OptionMode::Any, "",
     [](Options &opts, const std::string &text) { set_number("'-j' needs a positive number", text, opts.jobs); },
     "compile N C files at once in a build, run or test (default: one per core)"},
    {"-Werror", "", "emit check build run test query", OptionMode::Any, "", set_flag<&Options::warnings_as_errors>,
     "make cove's warnings errors (for the C compiler's, use --cflag -Werror)"},
    {"--filter", "TEXT", "test", OptionMode::Any, "", set_text<&Options::filter>,
     "test: only the tests whose module::name contains TEXT, or is exactly TEXT"},
    {"--timeout", "N", "test", OptionMode::Any, "",
     [](Options &opts, const std::string &text) {
         set_number("'--timeout' needs a positive number of seconds", text, opts.timeout);
     },
     "test: seconds each test may run (default: 10)"},
    {"--bench", "", "test", OptionMode::Any, "",
     [](Options &opts, const std::string &) { opts.bench = opts.release = true; },
     "test: run the [[bench]] functions instead, release profile, one at a time, no timeout"},
    {"--tests", "", "check", OptionMode::Project, "a single file has no test files", set_flag<&Options::tests>,
     "check: the project's test build (its *_test.cove files) instead of its program"},
    {"--index", "", "check", OptionMode::Any, "",
     [](Options &opts, const std::string &) { opts.index = &std::cout; },
     "check: also print the program's editor index on stdout and fixes on stderr (docs/build.md)"},
    {"--extract", "K:B:E:FILE", "check", OptionMode::Any, "", set_text<&Options::extract>,
     "check: print the edits that extract bytes B to E of FILE as K: variable, function or inline (docs/build.md)"},
    {"--indent", "N", "check", OptionMode::Any, "", set_indent,
     "check --extract: indent the new function's body by N spaces, or by a 'tab' (default: 4)"},
    {"--names", "FILE", "check", OptionMode::Any, "", set_text<&Options::names>,
     "check: print what each module an import could name declares, and how FILE reaches it (docs/build.md)"},
    {"--entry", "FILE", "check", OptionMode::Any, "", set_text<&Options::index_entry>,
     "check --index: check FILE as the program's entry, and print the index of its names alone (docs/build.md)"},
    {"--check", "", "fmt", OptionMode::Any, "",
     [](Options &opts, const std::string &) { opts.format.check = true; },
     "fmt: write nothing; list the files that would change, and fail if any would"},
    {"--print", "FILE", "fmt", OptionMode::Any, "",
     [](Options &opts, const std::string &file) { opts.format.print = file; },
     "fmt: write nothing; print FILE's formatted text"},
    {"--sort-imports", "", "fmt", OptionMode::Any, "",
     [](Options &opts, const std::string &) { opts.format.imports = cove::ImportOrder::Sort; },
     "fmt: also sort each file's imports"},
    {"--only-imports", "", "fmt", OptionMode::Any, "",
     [](Options &opts, const std::string &) { opts.format.imports = cove::ImportOrder::Only; },
     "fmt: sort each file's imports and change nothing else, also where the code below them does not parse"},
    {"--libraries", "", "fmt", OptionMode::Any, "",
     [](Options &opts, const std::string &) { opts.format.libraries = true; },
     "fmt: also format the modules read from COVE_PATH and the system directory"},
    {"--unsaved", "", "check query fmt", OptionMode::Any, "", set_flag<&Options::unsaved>,
     "check, query, fmt: read unsaved files from stdin, '<bytes> <path>' then the text, and use them instead of the "
     "saved files"},
    {"--watch", "", "build run test check", OptionMode::Project, "a single file is not watched",
     set_flag<&Options::watch>,
     "build, run, test, check in a project: run again whenever cove.project, a source file or a file the last run "
     "read changes"},
    {"--", "", "run", OptionMode::Any, "", nullptr, ""},  // parse_options ends the options there
    {"--cc", "CC", "", OptionMode::Any, "", reject_cc, ""},
});

/** The text `cove help` prints. */
std::string usage() {
    // The column where the options' descriptions start, two blanks after most names, and the least room before one.
    constexpr size_t NAME_WIDTH = 18;
    constexpr size_t GAP = 2;
    std::string text = USAGE;

    for (const Option &option : OPTIONS) {
        std::string name = std::string(option.name) + (option.value.empty() ? "" : " ") + std::string(option.value);
        name.resize(std::max(NAME_WIDTH, name.size() + GAP), ' ');
        text += option.help.empty() ? "" : "  " + name + std::string(option.help) + "\n";
    }

    return text + USAGE_END;
}

/** Take the option at `args[i]`, moving `i` to its value if it has one; false after reporting what is wrong with it. */
bool take_option(const std::vector<std::string> &args, size_t &i, Options &opts) {
    const std::string &name = args[i];
    const auto *option = std::ranges::find(OPTIONS, name, &Option::name);
    int errors = cove::error_count();

    if (option == OPTIONS.end()) {
        cove::error_general("unknown option '" + name + "'");
    } else if (!option->value.empty() && ++i >= args.size()) {
        cove::error_general("option '" + name + "' needs a value");
    } else {
        option->store(opts, option->value.empty() ? "" : args[i]);
    }

    return cove::error_count() == errors;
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
        bool option = arg.size() > 1 && arg[0] == '-';

        if (option) {
            opts.given.push_back(i);
        }

        if (arg == "--") {
            opts.program_args.assign(args.begin() + static_cast<long>(i) + 1, args.end());
            opts.program_at = i;

            break;
        }

        if (option) {
            if (!take_option(args, i, opts)) {
                return false;
            }
        } else if (opts.command == "query" && opts.query_subject.empty()) {
            (opts.query_kind.empty() ? opts.query_kind : opts.query_subject) = arg;
            opts.query_at.push_back(i);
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

/** Whether `word` is one of the words of `list`, separated by spaces. */
bool has_word(std::string_view list, const std::string &word) {
    return std::ranges::count(cove::split_command(std::string(list)), word) > 0;
}

/** `items` as a sentence names them: `a`, `a and b`, `a, b and c`. */
std::string join_list(const std::vector<std::string> &items) {
    std::string text;

    for (size_t i = 0; i < items.size(); i++) {
        text += (i == 0 ? "" : i + 1 == items.size() ? " and " : ", ") + items[i];
    }

    return text;
}

/**
 * Why the option `name` does nothing for `command` in this mode, or "": the commands it belongs to, or, when it is one
 * of the command's in the other mode, that it needs that mode and why.
 */
std::string option_misuse(const std::string &name, const std::string &command, bool project_mode) {
    const Option &option = *std::ranges::find(OPTIONS, name, &Option::name);
    bool mode = option.mode == OptionMode::Any || (option.mode == OptionMode::Project) == project_mode;

    if (has_word(option.commands, command)) {
        return mode ? ""
                    : "'" + name + "' needs " + (project_mode ? "a source file; " : "a project; ") +
                          std::string(option.hint);
    }

    std::vector<std::string> commands;

    for (const std::string &listed : cove::split_command(std::string(option.commands))) {
        commands.push_back("'cove " + listed + "'");
    }

    return "'" + name + "' belongs to " + join_list(commands);
}

/**
 * Reject a command line that does not fit the command and its mode: an option that does nothing there (option_misuse),
 * a query without a kind and a subject, a file given to `test` or `clean`, and options that exclude each other.
 * Returns false after reporting the first problem.
 */
bool check_mode_options(const Options &opts, bool project_mode) {
    std::string message;
    bool query = opts.command == "query";

    if (query && opts.query_subject.empty()) {
        message = "'query' needs a kind and a subject: cove query <kind> <name or file:line[:col]> [<file>]";
    } else if (query && std::ranges::find(cove::QUERY_KINDS, opts.query_kind) == cove::QUERY_KINDS.end()) {
        message = "unknown query kind '" + opts.query_kind +
                  "'; the kinds are def, show, refs, callers, callees, impls and outline";
    } else if (opts.command == "test" && !opts.entry.empty()) {
        message = "'test' takes no file; it tests the project's *_test.cove files, and --filter selects among them";
    } else if (opts.command == "clean" && !opts.entry.empty()) {
        message = "'clean' takes no file; it removes the project's build directory";
    }

    for (size_t i = 0; message.empty() && i < opts.given.size(); i++) {
        message = option_misuse(opts.command_line[opts.given[i]], opts.command, project_mode);
    }

    if (message.empty() && !opts.extract.empty() && opts.index != nullptr) {
        message = "'--extract' replaces '--index'";
    } else if (message.empty() && !opts.names.empty() && (opts.index != nullptr || !opts.extract.empty())) {
        message = "'--names' replaces '--index' and '--extract'";
    } else if (message.empty() && !opts.index_entry.empty() && opts.index == nullptr) {
        message = "'--entry' needs '--index'";
    } else if (message.empty() && !opts.index_entry.empty() && opts.tests) {
        message = "'--entry' replaces the program that '--tests' checks";
    } else if (message.empty() && opts.watch && opts.unsaved) {
        message = "'--watch' checks the saved files on each change; it takes no '--unsaved'";
    } else if (message.empty() && opts.format.check && !opts.format.print.empty()) {
        message = "'--check' and '--print' exclude each other";
    } else if (message.empty() && opts.command == "fmt" && opts.unsaved && opts.format.print.empty()) {
        message = "'cove fmt --unsaved' needs '--print FILE': it never writes a file the editor has not saved";
    }

    if (!message.empty()) {
        cove::error_general(message);
    }

    return message.empty();
}

/**
 * A package's flags: from its `[pkg.<name>]` table if `project` has one, which checks no version, else from pkg-config,
 * given every requirement of the package. Reports nothing.
 *
 * @param link - whether to ask for the link flags too.
 * @returns the flags, or why pkg-config could not give them, naming each requirement with a version.
 */
cove::PackageFlags package_flags(const cove::LinkItem &package, const cove::Project &project, bool link) {
    const std::string &name = package.name;
    auto table = project.packages.find(name);
    cove::PackageFlags flags;

    if (table != project.packages.end()) {
        return {.cflags = table->second.cflags, .ldflags = table->second.ldflags, .said = "", .why = ""};
    }

    if (cove::pkg_config("--cflags", package.requirements, flags.cflags, flags.said, flags.why) &&
        (!link || cove::pkg_config("--libs", package.requirements, flags.ldflags, flags.said, flags.why))) {
        return flags;
    }

    std::vector<std::string> versioned;

    for (const std::string &requirement : package.requirements) {
        if (requirement != name) {
            versioned.push_back("'" + requirement + "'");
        }
    }

    std::string requirements = versioned.empty() ? "" : " for " + join_list(versioned);
    std::string version = versioned.empty()      ? ""
                          : versioned.size() == 1 ? " in a version that meets it"
                                                  : " in a version that meets them all";
    flags.why += "cannot get the flags of package '" + name + "' from pkg-config" + requirements +
                 "; install its development files" + version + ", or give its flags in a [pkg." + name +
                 "] table in cove.project";

    return flags;
}

/** Append `package`'s flags to `cmd`, showing what pkg-config said; false after reporting why there are none. */
bool add_package_flags(const cove::LinkItem &package, cove::CcCommand &cmd) {
    cove::PackageFlags flags = cmd.package_flags(package, true);
    std::fputs(flags.said.c_str(), stderr);
    std::istringstream problems(flags.why);

    for (std::string problem; std::getline(problems, problem);) {
        cove::error_general(problem);
    }

    cmd.cflags.insert(cmd.cflags.end(), flags.cflags.begin(), flags.cflags.end());
    cmd.ldflags.insert(cmd.ldflags.end(), flags.ldflags.begin(), flags.ldflags.end());

    return flags.why.empty();
}

/** The settings of a single file, which has no cove.project. */
cove::Project file_project() {
    cove::Project project;
    project.debug = {};

    return project;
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
 * Build the compiler command for generated C, with CLANG: `-std=c2x`, `-D_DEFAULT_SOURCE` and `-Wno-psabi`, then the
 * project's flags, the profile's, then the command line's.
 *
 * @param opts - the command line; its --no-debug-info wins over the profile's `debug_info`.
 * @param profile - the selected profile's settings, debug or release; with `debug_info`, `-g -gdwarf-4
 * -gno-column-info` goes before the package and user flags of the compile command, and the link compresses the debug
 * sections; with `lto`, `-flto=auto` goes before them in both commands; without `asserts`, `-DNDEBUG` as well, in the
 * compile command only. Every link starts with -Wl,-z,now, after -flto=auto and the compression flag and before the
 * user's link flags: [build]'s ldflags, the profile's, then each --cflag, as -L and -fsanitize=… must reach the link.
 * @param c_dir - the generated C's directory, searched for its headers.
 * @param program - the loaded program: each of its module_dirs is searched for C headers, and its link_items() are
 * linked before the project's libs, a package by its link flags, and a package's compile flags go before the user's.
 * @param cmd - receives the command.
 * @returns false after reporting that a package's flags could not be found, or that they change the C compiler's
 * target from the one whose target files the import pre-pass picked (spec 2.7).
 */
bool make_cc_command(const Options &opts, const cove::Project &project, const cove::Profile &profile,
                     const std::string &c_dir, const cove::Program &program, cove::CcCommand &cmd) {
    cmd = {.cc = {CLANG}, .cflags = {C_STANDARD_FLAG, DEFAULT_SOURCE_FLAG, PSABI_FLAG},
           .ldflags = {BIND_NOW_FLAG},
           .package_flags = [project](const cove::LinkItem &package, bool link) {
               return package_flags(package, project, link);
           }};
    cmd.cflags.insert(cmd.cflags.end(), MINMAX_NUM_FLAGS.begin(), MINMAX_NUM_FLAGS.end());
    cmd.cflags.insert(cmd.cflags.end(), {"-I", c_dir});

    cmd.ldflags.insert(cmd.ldflags.end(), project.ldflags.begin(), project.ldflags.end());
    cmd.ldflags.insert(cmd.ldflags.end(), profile.ldflags.begin(), profile.ldflags.end());
    cmd.ldflags.insert(cmd.ldflags.end(), opts.cflags.begin(), opts.cflags.end());

    for (const std::string &dir : program.module_dirs) {
        cmd.cflags.insert(cmd.cflags.end(), {"-I", dir});
    }

    // Before the package and user flags too, so that a later -g… of the user's wins; libclang never sees them.
    if (!opts.no_debug_info && profile.debug_info) {
        cmd.cflags.insert(cmd.cflags.end(), DEBUG_FLAGS.begin(), DEBUG_FLAGS.end());
        cmd.ldflags.insert(cmd.ldflags.begin(), COMPRESS_DEBUG_FLAG);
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

    size_t before_packages = cmd.cflags.size();

    for (const cove::LinkItem &item : program.link_items()) {
        if (item.is_package && !add_package_flags(item, cmd)) {
            return false;
        }

        if (!item.is_package) {
            cmd.ldflags.push_back("-l" + item.name);
        }
    }

    bool package_cflags = cmd.cflags.size() > before_packages;
    std::vector<std::string> user = user_cflags(opts, project, profile);
    cmd.cflags.insert(cmd.cflags.end(), user.begin(), user.end());

    // The packages' flags are known only after the pre-pass, which picked target files by the target without them.
    std::string problem;
    std::string triple = package_cflags && !program.target_triple.empty()
                             ? cove::c_target(cmd.cflags, problem)
                             : program.target_triple;

    if (!triple.empty() && triple != program.target_triple) {
        cove::error_general("the compile flags of the program's packages change the C compiler's target from '" +
                            program.target_triple + "' to '" + triple + "', but target files were picked for '" +
                            program.target_triple + "'; give the target in cflags (spec 2.7)");

        return false;
    }

    for (const std::string &lib : project.libs) {
        cmd.ldflags.push_back("-l" + lib);
    }

    // The math functions are part of the C standard library, but glibc ships them in a separate libm.
    cmd.ldflags.emplace_back("-lm");

    return true;
}

/**
 * Raise the soft limit of the stack, which Linux reads as the stack grows, so that every stage can recurse as deep as
 * the parser lets a program nest (NESTING_LIMIT). Returns the limit before, for the caller to set again, as the programs
 * cove starts inherit it.
 */
rlimit deepen_stack() {
    // The room Linux keeps free below the stack; a sanitized build uses up to about 8 KB for a level.
    constexpr rlim_t DEEP_STACK = 128UL << 20;
    rlimit limit{};
    getrlimit(RLIMIT_STACK, &limit);
    rlimit deep = limit;
    deep.rlim_cur = std::max(limit.rlim_cur, std::min(DEEP_STACK, limit.rlim_max));
    setrlimit(RLIMIT_STACK, &deep);

    return limit;
}

/**
 * Lex every module, read the C headers, drop the lines each module's `#if`s skip and parse its declarations, collect,
 * parse the file-scope expressions and the bodies, resolve and type-check every module, asking
 * libclang a Cove enum's underlying type when it is first needed, report the names resolution could not place, asking
 * libclang about those no header declares, print the C and write it into `c_dir`, which settles the names in macro
 * calls' arguments, then find the unused imports for the warning or the index that asks, and in `cove check` warn at the
 * functions without a doc comment. Each stage runs only if the previous one succeeded, except that `check_only` goes on past
 * function bodies with a syntax error, that a name's finding stops only the printing, and that the warnings at
 * functions need only the resolved names.
 *
 * @param opts - the command line, of which these change what runs:
 * `check` goes on past syntax errors in function bodies, and writes no C;
 * `--index` writes the editor index to `opts.index` once name resolution succeeded;
 * `--extract` answers its request on stdout then, in place of the index;
 * `--names` prints the names of the modules for its file once the declarations are read, which is all the run does;
 * `fmt` formats once the bodies are parsed, which is all the run does.
 * @param cmd - the C compiler's command: libclang answers every question about C with its flags.
 */
bool generate_c(cove::Program &program, const Options &opts, const cove::CcCommand &cmd, const std::string &c_dir,
                std::vector<std::string> &c_files) {
    const rlimit shallow = deepen_stack();
    bool check_only = opts.command == "check";  // go on past a body's syntax error, and write no C
    bool format = opts.command == "fmt";        // stop once the bodies are parsed
    bool ok = true;
    cove::CReader reader(program, cmd.cflags, c_dir);
    cove::ModuleNames module_names(program, cmd, c_dir);
    program.c_reader = &reader;
    program.module_names = &module_names;

    // libclang's answers are kept whatever the result, as the checks of an edited program ask them again.
    auto done = [&](bool result) {
        program.c_reader = nullptr;
        program.module_names = nullptr;

        reader.save();
        setrlimit(RLIMIT_STACK, &shallow);

        return result;
    };

    bool declared = cove::read_declarations(program, reader);

    if (!opts.names.empty()) {
        return done(module_names.write(opts.names, std::cout) && declared);
    }

    if (!declared) {
        return done(false);
    }

    // Like the `__` errors, a mark's error stops no stage: the later stages' errors are reported too.
    bool marked = format || cove::collect_tests(program);

    // The file-scope expressions, once every module's type names are known (spec 2.3).
    for (const auto &module : program.modules) {
        cove::ModuleTypeOracle oracle(*module, reader);
        ok = cove::parse_module_expressions(*module, oracle) && ok;
    }

    if (!ok) {
        return done(false);
    }

    for (const auto &module : program.modules) {
        cove::ModuleTypeOracle oracle(*module, reader);
        ok = cove::parse_module_bodies(*module, oracle, check_only) && ok;
    }

    // `cove fmt`: the marks are complete once the bodies are parsed (Module::token_marks).
    if (format) {
        program.formatted = ok && cove::error_count() == 0;

        return done(program.formatted && cove::format_program(program, opts.format));
    }

    cove::forget_stopping_error();  // `cove check`, whose note reads it, goes on past a body's syntax error

    // Some errors, such as identifiers containing `__`, are reported without stopping their stage. `cove check` goes
    // on past a function body with a syntax error, to report the other bodies' errors too.
    bool resolved = (ok || check_only) && cove::resolve_names(program);

    ok = resolved && cove::check_types(program) && marked;

    if (resolved) {
        cove::report_names(program);
    }

    ok = ok && cove::error_count() == 0;

    // Printing settles how C uses the function-like macros' names in macro calls' arguments, which the imports'
    // judgement and the index read (spec 2.4).
    ok = ok && (check_only ? cove::settle_macro_calls(program) : cove::emit_program(program, c_dir, c_files));

    // Imports are judged only after a check without errors, when the warning or the editor asks (warn_unused_imports).
    bool clean = ok;
    std::vector<cove::UnusedImport> unused;

    if (clean && ((opts.index != nullptr && !program.index_for_query) || program.warn_unused_imports)) {
        unused = cove::find_unused_imports(program);
    }

    for (size_t i = 0; program.warn_unused_imports && i < unused.size(); i++) {
        cove::warning(unused[i].loc, cove::unused_import_message(unused[i]) + " (warn_unused_imports)");
    }

    // A missing doc comment is one whatever errors the check found, so the warnings stay while the user types.
    if (program.warn_missing_docs && resolved) {
        cove::warn_missing_docs(program);
    }

    // -Werror makes those warnings errors.
    ok = ok && cove::error_count() == 0;

    reader.free_parses();  // printing asked the last question about a macro call, and the index is a check's peak

    // `cove check --index` or `--extract`: what resolution and type checking found, also when they reported errors.
    if (resolved && !opts.extract.empty()) {
        ok = cove::write_extract(program, opts.extract, opts.indent, std::cout) && ok;
    } else if (opts.index != nullptr && resolved) {
        cove::write_index(program, cmd.cflags, *opts.index, clean ? &unused : nullptr);
        program.indexed = true;
    }

    return done(ok);
}

/** Where a command works, chosen once, before the program is loaded (choose_target). */
struct BuildTarget {
    std::string c_dir;            // the generated C's directory, also where libclang reads each module's C file from
    std::string obj_dir;
    std::string exe;              // the executable, or "" for a command that compiles nothing
    int lock = -1;                // the directories' lock (lock_build), or -1 for a command that writes no C
    std::string run_dir;          // for `cove run` on a file, its directory in the cache home, or ""
    std::uintmax_t run_size = 0;  // the bytes run_dir held before the build (count_run_growth)
    std::string temp_dir;         // without a run_dir, the temporary one, removed before the program starts, or ""
};

/** What the steps after the C is written read (build_target, run_built), so that none of them reads the Program. */
struct BuildOutput {
    cove::CcCommand cmd;
    std::vector<std::string> c_files;
    std::vector<std::array<std::string, 4>> debug_names;     // Program::debug_names
    std::vector<cove::CpuCopy> cpu_copies;                   // Program::cpu_copies
    std::vector<std::unique_ptr<cove::SourceFile>> files;    // those the copies' places are in, once free_program ran
    std::vector<std::string> tests;                          // those `cove test` runs, as `module::name`
};

/**
 * Write `exe`'s names file, `<exe>.cove-names`, from `names` (Program::debug_names): the Cove name and definition line
 * of each function, copy and instance it defines, which the debugger scripts and the profile converter show
 * (docs/editors.md, docs/profiling.md). Every build of an executable writes it, since both name functions from the
 * symbol table, which every build has, with or without debug information.
 *
 * @returns false after reporting that the file cannot be written.
 */
bool write_debug_names(const std::vector<std::array<std::string, 4>> &names, const std::string &exe) {
    std::set<std::array<std::string, 4>> lines(names.begin(), names.end());
    std::string text;

    for (const auto &[kind, c_name, cove_name, line] : lines) {
        text += kind + "\t" + c_name + "\t" + cove_name + "\t" + line + "\n";
    }

    return cove::write_file(exe + ".cove-names", text);
}

/** Free `program` and give its memory back to the system, keeping its files in `output`. */
void free_program(std::unique_ptr<cove::Program> &program, BuildOutput &output) {
    for (const auto &module : program->modules) {
        output.files.push_back(std::move(module->file));
    }

    program.reset();
    malloc_trim(0);  // free alone keeps the pages of small blocks; 0: keep no spare bytes at the end of the heap
}

/**
 * Build `target`'s executable from `output`, compiling only what changed, write its names file and check what its
 * `[[cpu]]` copies gain; false after reporting why not. Every command that builds goes through here. A `program` is
 * freed once compilers run, whose memory adds to its own; a build that compiles nothing takes no time for it.
 */
bool build_target(const Options &opts, const BuildTarget &target, BuildOutput &output,
                  std::unique_ptr<cove::Program> &program) {
    // The compilers hold the lock too, so the next build waits for those that a killed cove leaves behind.
    fcntl(target.lock, F_SETFD, 0);
    bool compiled = cove::compile_incrementally(output.cmd, output.c_files, target.obj_dir, target.exe, opts.jobs,
                                                [&] { free_program(program, output); });
    fcntl(target.lock, F_SETFD, FD_CLOEXEC);

    return compiled && write_debug_names(output.debug_names, target.exe) &&
           cove::check_cpu_gains(output.cmd, output.cpu_copies, target.exe);
}

/**
 * Run a project's program in `start_dir`, where cove was started, so that relative paths in its arguments work, giving
 * up the build's lock once it has started.
 *
 * @returns its exit status, or EXIT_COMPILE_ERROR after reporting why it could not be started.
 */
int run_executable(const Options &opts, const BuildTarget &target, const fs::path &start_dir) {
    std::error_code ec;
    std::string exe = fs::absolute(target.exe).string();
    std::vector<std::string> argv = {exe};
    argv.insert(argv.end(), opts.program_args.begin(), opts.program_args.end());
    fs::current_path(start_dir, ec);

    pid_t pid = cove::start_process(argv, "");
    int status = 0;
    close(target.lock);

    if (pid < 0 || waitpid(pid, &status, 0) < 0) {
        cove::error_general("cannot run '" + exe + "': " + cove::start_failure());

        return EXIT_COMPILE_ERROR;
    }

    return cove::exit_status(status);
}

/** The bytes of all that `dir` holds and the newest modification time in it. */
std::pair<std::uintmax_t, time_t> measure_dir(const fs::path &dir) {
    std::pair<std::uintmax_t, time_t> sum;
    std::error_code ec;

    for (fs::recursive_directory_iterator at(dir, ec), end; !ec && at != end; at.increment(ec)) {
        struct stat info{};
        lstat(at->path().c_str(), &info);  // a file gone meanwhile counts as empty
        sum = {sum.first + static_cast<std::uintmax_t>(info.st_size), std::max(sum.second, info.st_mtime)};
    }

    return sum;
}

/**
 * Remove script directories of `root` that no run holds when all sum to more than CACHE_LIMIT, until CACHE_KEEP is left:
 * first those whose script is gone, then those used longest ago. Their lock files stay, as a run may be waiting on one.
 *
 * @returns the bytes left.
 */
std::uintmax_t prune_run_dirs(const fs::path &root) {
    std::vector<std::tuple<bool, time_t, std::uintmax_t, std::string>> dirs;  // sorted, in the order to remove
    std::uintmax_t total = 0;
    std::error_code ec;

    for (fs::directory_iterator at(root, ec), end; !ec && at != end; at.increment(ec)) {
        std::error_code unknown;  // set when the system cannot tell whether a file exists

        if (at->is_directory(unknown)) {
            std::string script;
            bool gone = cove::read_file(at->path() / "script", script) && !fs::exists(script, unknown) && !unknown;
            auto [size, used] = measure_dir(at->path());
            dirs.emplace_back(!gone, used, size, at->path());
            total += size;
        }
    }

    std::uintmax_t keep = total > cove::CACHE_LIMIT ? cove::CACHE_KEEP : total;
    std::ranges::sort(dirs);

    for (size_t i = 0; i < dirs.size() && total > keep; ++i) {
        const auto &[exists, used, size, dir] = dirs[i];
        int lock = open((dir + ".lock").c_str(), O_RDWR | O_CREAT | O_CLOEXEC, S_IRUSR | S_IWUSR);

        if (flock(lock, LOCK_EX | LOCK_NB) == 0 && fs::remove_all(dir, ec) != static_cast<std::uintmax_t>(-1)) {
            total -= size;
        }

        close(lock);
    }

    return total;
}

/**
 * The directory where `cove run` builds `entry`, kept so that the next run compiles only what changed:
 * `<cache home>/cove/run/<digest of entry's absolute path>`, with its `bin` directory created (cache_home).
 *
 * @param entry - the source file, as the command line names it.
 * @param lock - for a run: receives the directory's lock (lock_build), and that path is written to its file `script`,
 * whose time is then the last run's, for prune_run_dirs. Null for a check, which takes no lock.
 * @returns the directory, or "" when there is no cache home, the directory cannot be locked or created or it is on a
 * file system mounted `noexec`, from which the program could not run.
 */
std::string run_build_dir(const std::string &entry, int *lock) {
    std::string home = cove::cache_home();

    if (home.empty()) {
        return "";
    }

    std::string script = fs::absolute(entry).lexically_normal();
    fs::path path = fs::path(home) / "cove" / "run" / cove::text_digest(script);

    if (lock != nullptr && (*lock = cove::lock_build(path.string() + ".lock", false)) < 0) {
        return "";
    }

    std::error_code ec;
    fs::create_directories(path / "bin", ec);

    // Written also when it is there, as its time is the last run's.
    bool noted = lock == nullptr || (std::ofstream(path / "script", std::ios::binary) << script).flush();

    struct statvfs mount{};
    bool noexec = statvfs(path.c_str(), &mount) == 0 && (mount.f_flag & ST_NOEXEC) != 0;

    return ec || noexec || !noted ? "" : path.string();
}

/**
 * Create a new temporary directory with a `bin` directory, where `cove run` builds; "" after reporting it cannot and
 * why, also for a temporary directory that does not exist.
 */
std::string make_temp_build_dir() {
    std::error_code ec;
    std::string pattern = (fs::temp_directory_path(ec) / "cove-run-XXXXXX").string();

    if (ec || mkdtemp(pattern.data()) == nullptr || !fs::create_directory(fs::path(pattern) / "bin", ec)) {
        cove::error_general("cannot create a temporary directory: " + (ec ? ec.message() : std::strerror(errno)));

        return "";
    }

    return pattern;
}

/**
 * Add what the run directory `dir` grew by from `size` bytes to the size that its parent holds in its file `size` for
 * all of them, and prune_run_dirs when that passes CACHE_LIMIT or no size is there. Other runs that count wait until
 * cove ends.
 */
void count_run_growth(const fs::path &dir, std::uintmax_t size) {
    std::uintmax_t growth = measure_dir(dir).first - size;  // 0 when nothing was compiled; less than 0 wraps
    fs::path root = dir.parent_path();
    std::uintmax_t total = 0;

    if (growth == 0) {
        return;
    }

    cove::lock_build(root / "size.lock", false);
    bool known = static_cast<bool>(std::ifstream(root / "size") >> total);
    total = known && total + growth <= cove::CACHE_LIMIT ? total + growth : prune_run_dirs(root);
    std::ofstream(root / "size") << total << '\n';
}

/**
 * `cove run` on a file: replace cove with the program, which gets the file's path as argv[0] and the program arguments
 * after it. Returns, with EXIT_COMPILE_ERROR, only when that fails.
 */
int exec_script(const Options &opts, const BuildTarget &target, const cove::CcCommand &cmd) {
    std::vector<std::string> argv = {opts.entry};
    argv.insert(argv.end(), opts.program_args.begin(), opts.program_args.end());
    auto sanitizes = [](const std::string &flag) { return flag.starts_with("-fsanitize="); };
    cove::exec_program(target.exe, argv, target.temp_dir, std::ranges::any_of(cmd.ldflags, sanitizes));

    return EXIT_COMPILE_ERROR;
}

/** The directory of a project's executable, C and objects, relative to the project directory. */
std::string project_dir(const Options &opts) {
    bool tests = opts.command == "test" || opts.tests;

    return std::string("build/") + (opts.release ? "release" : "debug") + (tests ? "-test" : "");
}

/** Whether `cove build` may write `exe` for the file `entry`; false after reporting what it would replace. */
bool may_write(const std::string &exe, const std::string &entry) {
    std::error_code ec;

    // A module directory named like the file (`app/` beside `app.cove`) is where the executable would go, and a file
    // without .cove, such as a script, is its own default executable name.
    std::string replaced = fs::is_directory(exe, ec)          ? "a directory"
                           : fs::equivalent(exe, entry, ec) ? "the source file"
                                                            : "";

    if (!replaced.empty()) {
        cove::error_general("the executable '" + exe + "' would replace " + replaced + "; name it with -o");
    }

    return replaced.empty();
}

/** Set `target` for `cove run` on a file: its directory in the cache home (run_build_dir), else a temporary one. */
bool choose_run_target(const std::string &entry, BuildTarget &target) {
    target.run_dir = run_build_dir(entry, &target.lock);
    target.run_size = measure_dir(target.run_dir).first;
    target.temp_dir = target.run_dir.empty() ? make_temp_build_dir() : "";
    std::string dir = target.run_dir + target.temp_dir;
    target.c_dir = dir + "/c";
    target.obj_dir = dir + "/obj";
    target.exe = dir + "/bin/" + fs::path(entry).stem().string();

    return !dir.empty();
}

/**
 * Choose where the command works, and for one that writes C take the lock of that place, waiting for the build that
 * holds it. So it runs before the program is loaded: a build that waited reads the files as they are then. A check
 * takes no lock.
 *
 * @returns false after reporting why it cannot.
 */
bool choose_target(const Options &opts, const cove::Project &project, BuildTarget &target) {
    const std::string &entry = opts.index_entry.empty() ? opts.entry : opts.index_entry;
    bool writes = has_word("emit build run test", opts.command);
    std::string dir = project_dir(opts);
    std::string lock = dir + ".lock";
    std::error_code ec;

    if (opts.entry.empty()) {
        target.c_dir = dir + "/c";
        target.obj_dir = dir + "/obj";
        target.exe = writes && opts.command != "emit" ? dir + "/" + project.name : "";
    } else if (!fs::exists(entry, ec) && !cove::source_exists(entry)) {
        return true;  // load reports a file that is not there, which gets no directory
    } else if (opts.command == "run") {
        return choose_run_target(opts.entry, target);
    } else {
        // A check reads its headers in the C directory `cove run` builds in, so that it writes nothing beside the file.
        std::string run_dir = writes ? "" : run_build_dir(opts.entry, nullptr);
        std::string exe = opts.output.empty() ? fs::path(opts.entry).stem().string() : opts.output;
        target.c_dir = !run_dir.empty() ? run_dir + "/c" : opts.out_dir.empty() ? SINGLE_FILE_C_DIR : opts.out_dir;
        target.obj_dir = target.c_dir + "/obj";
        target.exe = opts.command == "build" ? exe : "";
        lock = target.c_dir + "/" + SINGLE_FILE_LOCK;
    }

    if (opts.command == "build" && !opts.entry.empty() && !may_write(target.exe, opts.entry)) {
        return false;
    }

    target.lock = writes ? cove::lock_build(lock) : -1;

    return !writes || target.lock >= 0;
}

/**
 * Report each [[test]] and [[bench]] mark in the files of the source root that the test build `program` does not
 * load, on the lines the C compiler keeps there (spec 7.8): only the files whose text holds a mark are loaded, with
 * what they import, into a program of their own, and their `#if` lines decided as their own build would, after the
 * headers that program reads with its command, in `<c_dir>/unloaded`.
 *
 * @returns false after reporting a mark, a file that does not lex, or that the files' imports do not load, so that
 * Cove cannot tell whether their marks are compiled.
 */
bool check_unloaded_files(const Options &opts, const cove::Project &project, const cove::Profile &profile,
                          cove::Program &program, const std::string &c_dir) {
    bool ok = true;
    std::vector<std::string> files = cove::marked_unloaded_files(program, ok);
    cove::Program scan;
    cove::CcCommand cmd;

    if (files.empty()) {
        return ok;
    }

    static_cast<cove::BuildSettings &>(scan) = program;

    bool loaded = cove::load_files(files, "source", opts.library_dirs, scan);

    // What the scan read or looked for is part of this run's watch list (write_watch_list).
    program.looked_files.insert(program.looked_files.end(), scan.looked_files.begin(), scan.looked_files.end());

    if (!loaded) {
        std::vector<std::string> quoted;

        for (const std::string &file : files) {
            quoted.push_back("'" + file + "'");
        }

        cove::error_general("cove test cannot tell whether the [[test]] and [[bench]] marks of " + join_list(quoted) +
                            " are compiled: the test build does not load these files, and their '#if' lines need "
                            "their imports (spec 7.8)");

        return false;
    }

    bool lexed = true;

    for (const auto &module : scan.modules) {
        lexed = cove::lex_module(*module) && lexed;
    }

    std::string scan_dir = c_dir + "/unloaded";
    bool commanded = lexed && make_cc_command(opts, project, profile, scan_dir, scan, cmd);
    cove::CReader reader(scan, cmd.cflags, scan_dir);

    // Which lines a module's `#if`s keep depends on its headers; every module is decided, to report each one's errors.
    bool conditional = std::ranges::any_of(scan.modules, [](auto &each) { return !each->directive_lines.empty(); });
    bool readable = commanded && (!conditional || reader.read());
    bool decided = readable;

    for (const auto &module : scan.modules) {
        decided = (!readable || reader.decide_lines(*module)) && decided;
    }

    reader.save();
    program.preprocessed_files.merge(cove::files_read(scan));

    return decided && cove::report_unloaded_marks(scan, files) && ok;
}

/** The tests that --filter and --bench select, into `names`; false after reporting that there are none. */
bool select_names(const Options &opts, const cove::Program &program, std::vector<std::string> &names) {
    names = cove::select_tests(program, opts.filter, opts.bench);

    if (names.empty()) {
        std::string kind = opts.bench ? "bench" : "test";
        cove::error_general(cove::select_tests(program, "", opts.bench).empty()
                                ? "no [[" + kind + "]] functions found"
                                : "no " + kind + " matches '" + opts.filter + "'");
    }

    return !names.empty();
}

/** Run what build_target built, as far as the command asks (spec 7.8 for `cove test`); the exit status. */
int run_built(const Options &opts, const BuildTarget &target, const BuildOutput &output, const fs::path &start_dir) {
    if (opts.command == "run") {
        return opts.entry.empty() ? run_executable(opts, target, start_dir) : exec_script(opts, target, output.cmd);
    }

    if (opts.command != "test") {
        return 0;
    }

    // UINT_MAX means no limit: run_tests keeps the child's alarm from wrapping around.
    unsigned timeout = opts.timeout != 0 ? opts.timeout : opts.bench ? UINT_MAX : cove::DEFAULT_TEST_TIMEOUT;
    int jobs = opts.bench ? 1 : opts.jobs;

    return cove::run_tests(target.exe, output.tests, jobs, timeout, opts.bench) ? 0 : EXIT_COMPILE_ERROR;
}

/**
 * The architecture of the target triple `triple` (c_target), which picks target files (spec 2.7): its first part,
 * `aarch64` for `aarch64-linux-gnu`, with ARM64 read as AARCH64; "" for an empty triple.
 */
std::string triple_arch(const std::string &triple) {
    std::string arch = triple.substr(0, triple.find('-'));

    return arch == ARM64 ? std::string(AARCH64) : arch;
}

/**
 * Load what a command works on: the test files for `test` and `check --tests`, else the program from its entry file,
 * or from `--entry`'s in its place.
 */
bool load(const Options &opts, cove::Program &program) {
    bool in_project = opts.entry.empty();

    if (opts.command == "test" || opts.tests) {
        std::vector<std::string> files;

        if (!cove::find_test_files("source", files, program.source_files)) {
            return false;
        }

        if (files.empty()) {
            cove::error_general("no *_test.cove files in source/");

            return false;
        }

        return cove::load_tests(files, "source", opts.library_dirs, program);
    }

    // `cove fmt` in a project: every module of source/, each parsed as its own build parses it (spec 7.9), and every
    // file of source/, for format_program to name those no module is in.
    if (opts.command == "fmt" && in_project) {
        std::vector<std::string> tests;

        if (!cove::find_test_files("source", tests, program.source_files)) {
            return false;
        }

        bool loaded = cove::load_source_root("source", opts.library_dirs, program);

        for (const auto &module : program.modules) {
            module->is_test_file = module->is_test_module;
        }

        return loaded;
    }

    const std::string main = in_project ? "source/main.cove" : opts.entry;

    return cove::load_program(opts.index_entry.empty() ? main : opts.index_entry,
                              in_project ? "source" : opts.root, opts.library_dirs, program);
}

/**
 * Run the front end of a command on a project or a single file: ask libclang for the target, choose where the command
 * works, load `program`, then print its module graph or check it and write its C.
 *
 * @param project - the project in the current directory, or file_project's for the single file `opts.entry`.
 * @param output - receives what the build needs.
 * @returns false after reporting why the command goes no further.
 */
bool generate_program(const Options &opts, const cove::Project &project, BuildTarget &target, cove::Program &program,
                      BuildOutput &output) {
    bool tests = opts.command == "test" || opts.tests;
    cove::set_warnings_as_errors(opts.warnings_as_errors);

    // The command line wins over the project; a single file has only the command line.
    const std::string &visibility = !opts.c_visibility.empty() ? opts.c_visibility : project.c_visibility;

    program.strict_c_visibility = visibility != "transitive";

    // Either the command line or the project turns the warnings on; nothing turns the project's off.
    program.warn_c_names = opts.warn_c_names || project.warn_c_names;
    program.warn_unused_imports = opts.warn_unused_imports || project.warn_unused_imports;

    // `cove check` alone warns at these, unless the command line or the project turns the warnings off.
    program.warn_missing_docs = opts.command == "check" && project.warn_missing_docs && !opts.no_warn_missing_docs;

    // Only a project has test files (spec 7.8).
    program.project_build = opts.entry.empty();
    program.index_entry_only = !opts.index_entry.empty();
    program.index_for_query = !opts.query_kind.empty();

    // The target picks target files in the pre-pass, so it is asked with the user's flags, before the packages' are
    // known (make_cc_command).
    const cove::Profile &profile = selected_profile(opts, project);
    program.target_triple = cove::c_target(user_cflags(opts, project, profile), program.target_problem);
    program.target_arch = triple_arch(program.target_triple);

    // `cove check --unsaved` reads the editor's texts before anything is loaded, so that the modules take them.
    if ((opts.unsaved && !cove::read_unsaved(std::cin)) ||
        (opts.command != "deps" && !choose_target(opts, project, target)) || !load(opts, program) ||
        cove::error_count() > 0) {
        cove::stop_since(0);  // the pre-pass stops at any error

        return false;
    }

    if (opts.command == "deps") {
        cove::print_module_graph(program, std::cout);

        return true;
    }

    // Sorting imports reads nothing below them.
    if (opts.format.imports == cove::ImportOrder::Only) {
        program.formatted = true;

        return cove::format_program(program, opts.format);
    }

    program.mocks.hooks = tests && !opts.release;
    program.keep_cpu_copies = opts.release && program.target_arch == X86_64;

    if (!make_cc_command(opts, project, profile, target.c_dir, program, output.cmd)) {
        return false;
    }

    // The marks of the files a test build does not load are reported whatever the build found.
    bool generated = generate_c(program, opts, output.cmd, target.c_dir, output.c_files);
    bool unloaded = !tests || check_unloaded_files(opts, project, profile, program, target.c_dir);

    for (const auto &module : program.modules) {
        for (const auto &[name, meaning] : module->c_meanings) {
            const cove::CHeaderLine *line = meaning.value.line;

            if (line != nullptr && line->import->libs.empty() && line->import->packages.empty()) {
                output.cmd.unlinked.try_emplace(name, line->import->loc, line->import->header);
            }
        }
    }

    output.debug_names = std::move(program.debug_names);
    output.cpu_copies = std::move(program.cpu_copies);

    return generated && unloaded && (opts.command != "test" || select_names(opts, program, output.tests));
}

/**
 * Write the file at `path` that `--watch` watches after this run (docs/build/commands.md, Watching): the files
 * `program` read or looked for (files_read), one per line, sorted.
 *
 * @returns false after reporting that the file could not be written.
 */
bool write_watch_list(const cove::Program &program, const std::string &path) {
    std::string text;

    for (const std::string &file : cove::files_read(program)) {
        text += file + "\n";
    }

    std::error_code ignored;
    fs::create_directories(fs::path(path).parent_path(), ignored);

    return cove::write_file(path, text);
}

#if !__has_feature(address_sanitizer)
/** The program run_program loaded, unless a build freed it: the process's exit takes its memory back at once. */
cove::Program *g_kept_program = nullptr;
#endif

/**
 * Run a command on a project or a single file: the front end (generate_program), write_watch_list for a run `--watch`
 * started, then the build and what it built. A program the build did not free (free_program) is not freed, as the
 * process's exit takes its memory back faster than its destructors would, except under AddressSanitizer, whose leak
 * check at exit would otherwise miss what those destructors fail to free.
 *
 * @param start_dir - where `cove run` runs a project's program.
 */
int run_program(const Options &opts, const cove::Project &project, const fs::path &start_dir) {
    auto program = std::make_unique<cove::Program>();
    BuildTarget target;
    BuildOutput output;
    cove::set_fixes(opts.index == &std::cout);
    bool ok = generate_program(opts, project, target, *program, output);

    // `cove check --index` that printed none says which error stopped it, which an editor shows (docs/build.md).
    if (opts.index == &std::cout && !program->indexed) {
        std::string stop = cove::stopping_error();

        std::cerr << "cove: note: no index: "
                  << (stop.empty() ? "Cove cannot tell which error stopped the check" : stop) << '\n';
    }

    // `cove fmt` that stopped before formatting says why nothing changed.
    if (opts.command == "fmt" && !program->formatted) {
        bool only = opts.format.imports == cove::ImportOrder::Only;
        std::cerr << (only ? "cove: note: no imports are sorted: cove fmt --only-imports needs every import read and "
                             "its module found\n"
                           : "cove: note: nothing is formatted: cove fmt needs a program that parses\n");
    }

    ok = (opts.watch_list.empty() || write_watch_list(*program, opts.watch_list)) && ok;
    ok = ok && (target.exe.empty() || build_target(opts, target, output, program));

    if (!target.run_dir.empty()) {
        count_run_growth(target.run_dir, target.run_size);
    }

    int status = ok ? run_built(opts, target, output, start_dir) : EXIT_COMPILE_ERROR;

    if (!target.temp_dir.empty()) {
        std::error_code ignored;
        fs::remove_all(target.temp_dir, ignored);
    }

#if !__has_feature(address_sanitizer)
    g_kept_program = program.release();
#endif

    return status;
}

/**
 * The checks `cove query` runs, each whether it is the test build: the program's, for a project when
 * `source/main.cove` exists, it has no test files or they cannot be found, and the project's test build when it has
 * some or they cannot be found, which that build then reports.
 *
 * @param in_project - whether the query is of the project in the current directory, not of a single file.
 */
std::vector<bool> query_builds(bool in_project) {
    std::vector<std::string> test_files;
    std::vector<std::string> source_files;
    std::vector<bool> builds;
    std::string unread;
    cove::DiagnosticReport report(&unread);  // the test build walks again, and reports what the walk finds
    bool walked = !in_project || cove::find_test_files("source", test_files, source_files);

    // The program's check also with no test build, which then says what is missing.
    if (!in_project || !walked || test_files.empty() || cove::source_exists("source/main.cove")) {
        builds.push_back(false);
    }

    if (in_project && (!walked || !test_files.empty())) {
        builds.push_back(true);
    }

    return builds;
}

/** The characters a word may hold to need no quotes in a shell; any other makes shell_word quote it. */
constexpr std::string_view SHELL_PLAIN = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_./=:,+@%-";

/** `word` as a POSIX shell reads it back: itself when it needs no quotes, else in `"…"` with `"\$` and `` ` `` escaped. */
std::string shell_word(const std::string &word) {
    if (!word.empty() && word.find_first_not_of(SHELL_PLAIN) == std::string::npos) {
        return word;
    }

    std::string quoted = "\"";

    for (char c : word) {
        quoted += std::string_view("\"\\$`").find(c) != std::string_view::npos ? std::string("\\") + c : std::string(1, c);
    }

    return quoted + "\"";
}

/**
 * The command a check of `cove query` stands for, as the user would run it: the query's command line with `query
 * <kind> <subject>` replaced by `check`, and `--tests` added for the test build, each word quoted for the shell.
 */
std::string check_command(const Options &opts, bool tests) {
    std::string command = "cove check";

    for (size_t i = 1; i < opts.command_line.size(); i++) {
        if (std::ranges::find(opts.query_at, i) == opts.query_at.end()) {
            command += " " + shell_word(opts.command_line[i]);
        }
    }

    return command + (tests ? " --tests" : "");
}

/** A check `cove query` ran (query_builds): what it held back and what it gave. */
struct QueryBuild {
    /** Its command, as the user would run it (check_command). */
    std::string command;

    /** Its index, empty unless name resolution has run. */
    std::string index;

    /** The text of the diagnostics it reported. */
    std::string held;

    /** How many errors it counted. */
    int errors = 0;

    /** Its child process, which runs the check (send_check). */
    pid_t pid = -1;

    /** The unnamed temporary file the child writes its results to, which take_results reads. */
    std::string results;

    /** The unnamed temporary file the child's stderr goes to, and its text, which take_results reads. */
    std::string stderr_file;
    std::string log;
};

/** End a query's check, in its child process, after writing to stderr that it could not `what` and errno's reason. */
[[noreturn]] void check_failed(const QueryBuild &build, const std::string &what) {
    std::string reason = std::strerror(errno);
    std::cerr << "cove: error: '" << build.command << "' could not " << what << ": " << reason << '\n';
    _exit(EXIT_COMPILE_ERROR);  // not exit, which may be what called it (send_check)
}

/**
 * Run `build`'s check in its child process and send its results: run_program with its stderr in `build.stderr_file` and
 * the index written to `build.results`, then write there the diagnostics the check held back and a last line, `<errors>
 * <index bytes>`, and end the process, with status 0 once the file is written (take_results reads it). It writes them
 * where the process ends, so that a check that an error on stderr ends early, as without libclang (libclang_function),
 * sends what it found before.
 *
 * @param parent - the query's process, which the child does not outlive, so that killing the query ends its checks.
 */
[[noreturn]] void send_check(Options opts, const cove::Project &project, const fs::path &start_dir,
                             const QueryBuild &build, pid_t parent) {
    int log = open(build.stderr_file.c_str(), O_WRONLY | O_TRUNC | O_CLOEXEC);

    // The query's stderr stays until the log replaces it, so that a reason written before then is seen.
    if (prctl(PR_SET_PDEATHSIG, SIGKILL) != 0 || getppid() != parent || log < 0 || dup2(log, STDERR_FILENO) < 0) {
        check_failed(build, "start");
    }

    close(log);

    static std::ofstream results(build.results, std::ios::binary);
    static std::string held;
    static bool finished = false;  // else the error that ended the check is on stderr, uncounted
    static const QueryBuild &sent = build;
    static const pid_t child = getpid();  // which the names' reading, a process of its own, is not (ModuleNames::send)
    opts.index = &results;
    cove::DiagnosticReport report(&held);

    std::atexit([] {
        std::streamoff indexed = results.tellp();

        if (getpid() == child &&
            !(results << held << '\n' << cove::shown_error_count() + (finished ? 0 : 1) << ' ' << indexed).flush()) {
            check_failed(sent, "send its results");
        }
    });

    run_program(opts, project, start_dir);
    finished = true;
    std::exit(0);
}

/**
 * Take the results of `build`'s check from its child (send_check): wait for the child to end, then read its stderr and
 * its results, setting the check's log, index, error count and held diagnostics.
 *
 * @param status - receives the child's status, as waitpid gives it.
 * @returns whether the child exited, with 0 or an error's status, and its results are whole.
 */
bool take_results(QueryBuild &build, int &status) {
    bool exited = waitpid(build.pid, &status, 0) == build.pid &&
                  (status == 0 || cove::exit_status(status) == EXIT_COMPILE_ERROR);
    build.log = cove::take_log(build.stderr_file);
    build.index = cove::take_log(build.results);
    size_t last = build.index.rfind('\n');
    size_t indexed = 0;
    std::istringstream counts(last != std::string::npos ? build.index.substr(last + 1) : "");

    if (!exited || !(counts >> build.errors >> indexed) || indexed > last) {
        return false;
    }

    build.held = build.index.substr(indexed, last - indexed);
    build.index.resize(indexed);

    return true;
}

/**
 * `cove query` (docs/build/queries.md): run `query_builds`' checks quietly and side by side, each in a child process
 * (send_check), then read their results in order (take_results), and answer from their indexes.
 * The diagnostics of each check that counted an error go to stderr first, then what the checks wrote there, and a
 * note after the answer names that check; when none gives an index, those diagnostics are the output.
 *
 * @param project - the project in the current directory, or file_project's for the single file `opts.entry`.
 * @param start_dir - where cove was started, which a relative file in the subject is taken from.
 */
int run_query(Options opts, const cove::Project &project, const fs::path &start_dir) {
    std::vector<QueryBuild> builds;
    const Options query = opts;

    // Once for both checks, as load_source keeps the texts; unreadable text ends the query, as it ends a check.
    if (opts.unsaved && !cove::read_unsaved(std::cin)) {
        return EXIT_COMPILE_ERROR;
    }

    opts.unsaved = false;
    std::vector<bool> tests_builds = query_builds(opts.entry.empty());
    opts.command = "check";
    pid_t parent = getpid();

    // Side by side, each in a process of its own, which keeps its program and its diagnostics' state to itself.
    for (bool tests : tests_builds) {
        std::fflush(nullptr);
        QueryBuild &build = builds.emplace_back();
        build.command = check_command(query, tests);
        build.results = cove::make_temp_file("query", true);
        build.stderr_file = cove::make_temp_file("query", true);
        opts.tests = tests;
        build.pid = build.results.empty() || build.stderr_file.empty() ? -1 : fork();

        if (build.pid == 0) {
            send_check(opts, project, start_dir, build, parent);
        }

        if (build.pid < 0) {
            cove::error_general("cannot start '" + build.command + "': " + std::strerror(errno));

            return EXIT_COMPILE_ERROR;
        }
    }

    bool whole = true;

    // Every child is waited for, also after one that ended badly.
    for (QueryBuild &build : builds) {
        int status = 0;

        if (!take_results(build, status)) {
            std::cerr << std::exchange(build.log, "");
            cove::error_general("'" + build.command + "' ended with " + cove::ending_text(status) +
                                " before it sent its results, so there is no answer");
            whole = false;
        }
    }

    if (!whole) {
        return EXIT_COMPILE_ERROR;
    }

    std::vector<std::string> checks;
    std::vector<std::string> stopped;
    std::vector<std::string_view> indexes;
    bool none = std::ranges::all_of(builds, [](const QueryBuild &build) { return build.index.empty(); });

    for (const QueryBuild &build : builds) {
        checks.push_back(build.command);
        indexes.push_back(build.index);

        if (build.index.empty()) {
            stopped.push_back(build.command);
        }

        // With no index, every build's diagnostics are the output (docs/build/queries.md).
        if (build.errors > 0 || none) {
            std::cerr << build.held;
        }
    }

    // What the checks wrote to stderr themselves, once where it is the same, as that libclang cannot be loaded.
    for (auto build = builds.begin(); build != builds.end(); ++build) {
        std::cerr << (std::find_if(builds.begin(), build, [&](auto &other) { return other.log == build->log; }) == build
                          ? build->log
                          : "");
    }

    if (none) {
        bool held = std::ranges::any_of(builds, [](const QueryBuild &build) { return !(build.held + build.log).empty(); });

        if (!held) {
            cove::error_general("'" + checks.front() + "' stopped before name resolution and reported nothing, so "
                                "there is nothing to query");
        }

        return EXIT_COMPILE_ERROR;
    }

    // A subject that names nothing is an error, which the notes still follow: a check's errors may be why.
    bool answered = cove::answer_query({opts.query_kind, opts.query_subject, start_dir.string(), checks, stopped},
                                       indexes, std::cout);

    for (const QueryBuild &build : builds) {
        std::string errors = std::to_string(build.errors) + (build.errors == 1 ? " error" : " errors");

        if (build.errors > 0) {
            std::cout << "note: '" << build.command << "' "
                      << (!build.index.empty() ? "found " + errors + ", shown on stderr, so answers may be incomplete\n"
                                               : "stopped before name resolution with " + errors +
                                                     ", shown on stderr, so no answer comes from it\n");
        }
    }

    return answered ? 0 : EXIT_COMPILE_ERROR;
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
        if (opts.command_line[i] != "--watch" || std::ranges::find(opts.given, i) == opts.given.end()) {
            args.push_back(opts.command_line[i]);
        }
    }

    if (run) {
        args[0] = "build";
    }

    return {.args = args, .program_dir = run ? project_dir(opts) : "", .program_args = opts.program_args,
            .start_dir = start_dir.string()};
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

    return opts.command == "query" ? run_query(opts, project, start_dir) : run_program(opts, project, start_dir);
}

/** Run the command that `args`, the command line's words, give; the exit status. */
int run_command(std::vector<std::string> args) {
    if (!args.empty() && (args[0] == "help" || args[0] == "-h" || args[0] == "--help")) {
        std::cout << usage();

        return 0;
    }

    if (args.empty() && !cove::find_project_dir().empty()) {
        args = {"build"};
    }

    Options opts;

    // For the run `--watch` started only: neither the programs nor the tests this run starts see it.
    if (const char *list = std::getenv(cove::WATCH_LIST_VARIABLE); list != nullptr) {
        opts.watch_list = list;
        unsetenv(cove::WATCH_LIST_VARIABLE);
    }

    bool known_command = !args.empty() && (args[0] == "deps" || args[0] == "emit" || args[0] == "build" ||
                                           args[0] == "run" || args[0] == "init" || args[0] == "clean" ||
                                           args[0] == "test" || args[0] == "check" || args[0] == "query" ||
                                           args[0] == "fmt");

    if (!known_command || !parse_options(args, opts)) {
        std::cerr << usage();

        return EXIT_USAGE;
    }

    // Before init too, which no option belongs to.
    bool project_mode = opts.command == "clean" || opts.entry.empty();

    if (!check_mode_options(opts, project_mode)) {
        return EXIT_USAGE;
    }

    if (opts.command == "init") {
        return cove::init_project(opts.entry) ? 0 : EXIT_COMPILE_ERROR;
    }

    // A list typed in an editor, which no project or file holds.
    if (constexpr std::string_view PARAMETERS = "parameters:"; opts.extract.starts_with(PARAMETERS)) {
        cove::write_parameters(opts.extract.substr(PARAMETERS.size()), std::cout);

        return 0;
    }

    opts.library_dirs = cove::library_dirs();

    if (project_mode) {
        return run_project(opts);
    }

    cove::Project project = file_project();

    return opts.command == "query" ? run_query(opts, project, fs::current_path()) : run_program(opts, project, {});
}

} // namespace

int main(int argc, char **argv) {
    cove::use_huge_pages();
    cove::DiagnosticReport report;
    int status = run_command({argv + 1, argv + argc});

    // Of all that any command printed: the C stream, which std::cout writes to, remembers a failure.
    if (std::cout.flush(); std::ferror(stdout) != 0) {
        cove::error_general("cannot write to stdout");
        status = std::max(status, EXIT_COMPILE_ERROR);
    }

    return status;
}
