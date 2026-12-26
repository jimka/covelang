// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include "sema/libclang.h"

#include <cstdlib>
#include <dlfcn.h>
#include <string>

#include "support/diag.h"

namespace cove {

void *libclang_function(const char *name) {
    static void *library = dlopen(COVE_LIBCLANG, RTLD_LAZY | RTLD_LOCAL);
    void *function = library != nullptr ? dlsym(library, name) : nullptr;

    if (function == nullptr) {
        DiagnosticReport shown;  // on stderr, as cove query's check would hold it back and end without sending it
        error_general("cannot load libclang, which reads C headers for cove: " + std::string(dlerror()));
        std::exit(1);
    }

    return function;
}

} // namespace cove
