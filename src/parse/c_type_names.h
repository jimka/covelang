#pragma once

#include <string_view>

namespace cove {

/**
 * True if `name` is a typedef name from the C standard library.
 *
 * Stopgap: `import c` will read headers through libclang (spec 2.4, architecture stage 6). Until then the parser
 * needs to know common C typedef names to tell declarations from expressions, so this fixed list stands in.
 */
bool is_known_c_type_name(std::string_view name);

} // namespace cove
