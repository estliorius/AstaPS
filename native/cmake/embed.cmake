file(READ "${INPUT}" bytes HEX)
string(REGEX REPLACE "(..)" "0x\\1," values "${bytes}")
# Avoid the literal and line length limits of MSVC, including UTF-8 content.
string(REPEAT "0x..," 20 row)
string(REGEX REPLACE "(${row})" "\\1\n" values "${values}")
file(WRITE "${OUTPUT}" "#include <io/xiaohua/assets/embedded.hpp>
namespace io::xiaohua::assets {
std::string_view ${SYMBOL}() {
    static constexpr unsigned char data[] = {
${values}
    };
    return {reinterpret_cast<const char*>(data), sizeof(data)};
}
}
")
