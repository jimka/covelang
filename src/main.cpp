#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <string>
#include <vector>

#include "backend/cc.h"
#include "backend/emit_c.h"
#include "modules/module_graph.h"
#include "parse/parser.h"
#include "sema/check.h"
#include "sema/collect.h"
#include "sema/resolve.h"
#include "support/diag.h"

namespace fs = std::filesystem;

namespace {

constexpr const char *USAGE = R"(usage: cove <command> [options] <file.cove> [-- program arguments]

commands:
  deps    print the module graph and build order (runs only the import pre-pass)
  emit    write the generated C files
  build   generate C and compile it into an executable
  run     build in a temporary directory and run; arguments after -- go to the program

options:
  --root DIR      source root; module names are paths relative to it (default: the file's directory)
  -d DIR          directory for generated C (default: cove-out)
  -o FILE         executable to write (default: the file's name without .cove)
  --cc CMD        C compiler (default: $CC, else cc)
  --cflag FLAG    extra C compiler flag; repeatable
  -Werror         make cove's warnings errors (for the C compiler's, use --cflag -Werror)
)";

/** Exit status for command-line misuse, the convention of getopt-based tools. */
constexpr int EXIT_USAGE = 2;

/** Exit status when the Cove program has errors or the C compiler fails. */
constexpr int EXIT_COMPILE_ERROR = 1;

/** The C standard to compile generated code as. `c2x` is accepted both by C23 compilers and by older ones. */
constexpr const char *C_STANDARD_FLAG = "-std=c2x";

struct Options {
    std::string command;
    std::string entry;
    std::string root;
    std::string out_dir = "cove-out";
    std::string output;
    std::string cc;
    std::vector<std::string> cflags;
    bool warnings_as_errors = false;
    std::vector<std::string> program_args;
};

/** Store the value of an option that takes one, advancing `i`. Returns false if the value is missing. */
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

    for (size_t i = 1; i < args.size(); i++) {
        const std::string &arg = args[i];
        bool takes_value = arg == "--root" || arg == "-d" || arg == "-o" || arg == "--cc" || arg == "--cflag";

        if (arg == "--") {
            opts.program_args.assign(args.begin() + static_cast<long>(i) + 1, args.end());

            break;
        }

        if (takes_value) {
            if (!take_option_value(args, i, opts)) {
                return false;
            }
        } else if (arg == "-Werror") {
            opts.warnings_as_errors = true;
        } else if (arg.size() > 1 && arg[0] == '-') {
            cove::error_general("unknown option '" + arg + "'");

            return false;
        } else if (opts.entry.empty()) {
            opts.entry = arg;
        } else {
            cove::error_general("unexpected argument '" + arg + "'");

            return false;
        }
    }

    return !opts.entry.empty();
}

/** Parse, collect, resolve and type-check every module. Each stage runs only if the previous one succeeded. */
bool run_frontend(cove::Program &program) {
    bool ok = true;

    for (const auto &module : program.modules) {
        ok = cove::parse_module_declarations(*module) && ok;
    }

    if (!ok || !cove::collect_declarations(program)) {
        return false;
    }

    for (const auto &module : program.modules) {
        cove::ModuleTypeOracle oracle(*module);
        ok = cove::parse_module_bodies(*module, oracle) && ok;
    }

    // Some errors, such as identifiers containing `__`, are reported without stopping their stage.
    return ok && cove::resolve_names(program) && cove::check_types(program) && cove::error_count() == 0;
}

/** Compile and link the generated C into `exe`. */
bool compile_c(const Options &opts, const cove::Program &program, const std::vector<std::string> &c_files,
               const std::string &out_dir, const std::string &exe) {
    const char *env_cc = std::getenv("CC");
    std::string cc = !opts.cc.empty() ? opts.cc : env_cc != nullptr && *env_cc != '\0' ? env_cc : "cc";
    std::vector<std::string> argv = cove::split_command(cc);

    argv.insert(argv.end(), {C_STANDARD_FLAG, "-I", out_dir, "-I", program.root});
    argv.insert(argv.end(), opts.cflags.begin(), opts.cflags.end());
    argv.insert(argv.end(), c_files.begin(), c_files.end());

    // The math functions are part of the C standard library, but glibc ships them in a separate libm.
    argv.insert(argv.end(), {"-o", exe, "-lm"});

    int status = cove::run_process(argv);

    if (status != 0) {
        cove::error_general("C compiler '" + cc + "' failed" + (status < 0 ? " to start" : ""));

        return false;
    }

    return true;
}

/** Generate C into `out_dir` and, if `exe` is not empty, compile it. */
bool build(const Options &opts, cove::Program &program, const std::string &out_dir, const std::string &exe) {
    if (!run_frontend(program)) {
        return false;
    }

    std::vector<std::string> c_files;

    if (!cove::emit_program(program, out_dir, c_files)) {
        return false;
    }

    return exe.empty() || compile_c(opts, program, c_files, out_dir, exe);
}

std::string default_executable(const Options &opts) {
    return opts.output.empty() ? fs::path(opts.entry).stem().string() : opts.output;
}

/** Build in a fresh temporary directory, run the program, and return its exit status. */
int build_and_run(const Options &opts, cove::Program &program) {
    std::string pattern = (fs::temp_directory_path() / "cove-run-XXXXXX").string();

    if (mkdtemp(pattern.data()) == nullptr) {
        cove::error_general("cannot create a temporary directory");

        return EXIT_COMPILE_ERROR;
    }

    fs::path dir(pattern);
    std::string exe = (dir / fs::path(opts.entry).stem()).string();
    int status = EXIT_COMPILE_ERROR;

    if (build(opts, program, (dir / "c").string(), exe)) {
        std::vector<std::string> argv = {exe};
        argv.insert(argv.end(), opts.program_args.begin(), opts.program_args.end());
        status = cove::run_process(argv);
    }

    std::error_code ignored;
    fs::remove_all(dir, ignored);

    return status;
}

int run_command(const Options &opts) {
    cove::set_warnings_as_errors(opts.warnings_as_errors);
    cove::Program program;

    if (!cove::load_program(opts.entry, opts.root, program) || cove::error_count() > 0) {
        return EXIT_COMPILE_ERROR;
    }

    if (opts.command == "deps") {
        cove::print_module_graph(program, std::cout);

        return 0;
    }

    if (opts.command == "run") {
        return build_and_run(opts, program);
    }

    std::string exe = opts.command == "build" ? default_executable(opts) : "";

    return build(opts, program, opts.out_dir, exe) ? 0 : EXIT_COMPILE_ERROR;
}

} // namespace

int main(int argc, char **argv) {
    std::vector<std::string> args(argv + 1, argv + argc);

    if (!args.empty() && (args[0] == "help" || args[0] == "-h" || args[0] == "--help")) {
        std::cout << USAGE;

        return 0;
    }

    Options opts;
    bool known_command = !args.empty() && (args[0] == "deps" || args[0] == "emit" || args[0] == "build" || args[0] == "run");

    if (!known_command || !parse_options(args, opts)) {
        std::cerr << USAGE;

        return EXIT_USAGE;
    }

    return run_command(opts);
}
