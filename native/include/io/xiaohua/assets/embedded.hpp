#pragma once

#include <string_view>

namespace io::xiaohua::assets {
// Byte arrays are generated only from the files named explicitly in CMake.
// No request path is ever converted to a file-system path.
std::string_view console_html();
std::string_view console_css();
std::string_view console_js();
std::string_view example_rules();
} // namespace io::xiaohua::assets
