#pragma once
#include <io/xiaohua/domain/values.hpp>
#include <openssl/evp.h>

namespace io::xiaohua::protocol::binary {
// Protobuf's JSON mapping uses standard base64 for bytes. Input here always
// comes from decoding an already bounded frame, not from parsing raw HTTP.
inline std::string bytes(const domain::Json& value, std::size_t limit, const char* error) {
    if (!value.is_string()) throw domain::Error(error);
    const auto& encoded = value.get_ref<const std::string&>();
    if (encoded.empty()) return {};
    if (encoded.size() > 4 * ((limit + 2) / 3) || encoded.size() % 4 != 0) throw domain::Error(error);
    std::string decoded(3 * (encoded.size() / 4), '\0');
    const int n = EVP_DecodeBlock(reinterpret_cast<unsigned char*>(decoded.data()),
                                  reinterpret_cast<const unsigned char*>(encoded.data()),
                                  static_cast<int>(encoded.size()));
    const int padding = encoded.ends_with("==") ? 2 : encoded.ends_with('=') ? 1 : 0;
    if (n <= padding || static_cast<std::size_t>(n - padding) > limit) throw domain::Error(error);
    decoded.resize(static_cast<std::size_t>(n - padding));
    return decoded;
}

inline std::string base64(std::string_view data) {
    if (data.empty()) return {};
    if (data.size() > 1U << 20) throw domain::Error("BATCH_TOO_LARGE");
    std::string encoded(4 * ((data.size() + 2) / 3) + 1, '\0');
    const int n = EVP_EncodeBlock(reinterpret_cast<unsigned char*>(encoded.data()),
                                  reinterpret_cast<const unsigned char*>(data.data()), static_cast<int>(data.size()));
    if (n <= 0) throw domain::Error("INVALID_BINARY");
    encoded.resize(static_cast<std::size_t>(n));
    return encoded;
}
} // namespace io::xiaohua::protocol::binary
