#pragma once

#include <io/xiaohua/domain/rule_data.hpp>
#include <io/xiaohua/protocol/connection.hpp>
#include <io/xiaohua/protocol/entry.hpp>

#include <openssl/crypto.h>
#include <openssl/evp.h>
#include <openssl/rand.h>

#include <array>
#include <optional>

namespace io::xiaohua::protocol::entry {
using domain::Json;
using domain::Error;
using Clock = Connections::Clock;
using Fingerprint = std::array<unsigned char, 32>;

inline Fingerprint digest(std::string_view value) {
    Fingerprint result{};
    unsigned length = 0;
    if (EVP_Digest(value.data(), value.size(), result.data(), &length, EVP_sha256(), nullptr) != 1 ||
        length != result.size()) throw std::runtime_error("Session binding unavailable");
    return result;
}

// The bearer is checked on every packet by the transport, including this
// one. This short-lived nonce identifies an attempt within that session.
// It cannot be used as an account credential or in place of the bearer.
struct Ticket {
    Fingerprint proof;
    Clock::time_point expires;

    static std::string generate() {
        constexpr std::string_view alphabet = "0123456789abcdef";
        std::array<unsigned char, 32> bytes{};
        if (RAND_bytes(bytes.data(), static_cast<int>(bytes.size())) != 1)
            throw std::runtime_error("Entry ticket unavailable");
        std::string value = "local.";
        value.reserve(value.size() + 2 * bytes.size());
        for (const auto byte : bytes) {
            value.push_back(alphabet[byte >> 4]);
            value.push_back(alphabet[byte & 15]);
        }
        return value;
    }

    void verify(const Json& login, Clock::time_point now) const {
        if (now >= expires) throw Error("ENTRY_TICKET_EXPIRED");
        if (!login.contains("token")) throw Error("ENTRY_TICKET_REQUIRED");
        const auto& value = login.at("token").get_ref<const std::string&>();
        if (value.size() != 70 || !value.starts_with("local.")) throw Error("INVALID_ENTRY_TICKET");
        const auto supplied = digest(value);
        if (CRYPTO_memcmp(proof.data(), supplied.data(), proof.size()) != 0) throw Error("INVALID_ENTRY_TICKET");
    }
};

inline Json select(const Json& discovery, Access session, const Json& input) {
    // No raw account token, SDK fields, device data or security material.
    domain::rule_data::fields(input, {"auth_appid", "client_version", "channel_id", "sub_channel_id"},
                              {"uid", "account_uid"});
    if (input.at("auth_appid") != application) throw Error("UNKNOWN_APPLICATION");
    if (input.at("client_version") != discovery.at("version")) throw Error("CLIENT_VERSION_MISMATCH");
    if ((input.contains("uid") && input.at("uid") != session.uid) ||
        (input.contains("account_uid") && input.at("account_uid") != std::to_string(session.account)))
        throw Error("UID_MISMATCH");
    const auto edition = profile(static_cast<unsigned>(domain::positive(input.at("channel_id"))));
    const auto& editions = discovery.at("editions");
    if (!*edition || !editions.contains(edition)) throw Error("UNKNOWN_EDITION");
    const auto& regions = editions.at(edition);
    const auto slot = static_cast<std::size_t>(domain::positive(input.at("sub_channel_id")) - 1);
    if (slot >= regions.size()) throw Error("REGION_UNAVAILABLE");
    return {{"edition", edition}, {"region", regions.at(slot).at("name")}, {"version", discovery.at("version")}};
}

inline Json reply(Access session, const Json& request, std::uint32_t scene_token, const std::string& ticket) {
    return {{"game_biz", application}, {"auth_appid", application}, {"uid", session.uid},
            {"account_uid", std::to_string(session.account)}, {"tag", scene_token},
            {"client_version", request.at("client_version")}, {"channel_id", request.at("channel_id")},
            {"sub_channel_id", request.at("sub_channel_id")}, {"token", ticket}};
}
} // namespace io::xiaohua::protocol::entry
