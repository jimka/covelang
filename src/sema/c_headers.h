#pragma once

#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "sema/types.h"

namespace cove {

struct Program;

/**
 * What the frontend knows of the declarations in the program's `import c` headers (spec 2.4), read through libclang.
 * A name missing here has unknown type: a macro, a name from a header reached only through `#include`, or a C type
 * the frontend does not model.
 */
struct CDeclarations {
    /** Typedef names, with the types they denote. The parser reads these names as type names. */
    std::unordered_map<std::string, const SemType *> typedefs;

    /**
     * Functions, variables and enumeration constants, with their types. A name a header also defines as a macro is
     * left out.
     */
    std::unordered_map<std::string, const SemType *> values;

    /** Names a header defines as macros: a C struct member by such a name is C, as `sa_handler` is in POSIX. */
    std::unordered_set<std::string> macros;
};

/**
 * Read the declarations of every header named by `import c` into `program.c_declarations`, parsing them once as one
 * C file, in the order `cove_types.h` includes them. Struct and union members go into the tags of `program.types`.
 * Does nothing if no module imports a header.
 *
 * @param cflags - the C compiler's flags, so libclang sees the same include directories and macros.
 * @param c_dir - the directory of `cove_types.h`, where a quoted header is searched first, as the C compiler does.
 * @returns false after reporting libclang's errors, such as a header that is not found.
 */
bool read_c_headers(Program &program, const std::vector<std::string> &cflags, const std::string &c_dir);

} // namespace cove
