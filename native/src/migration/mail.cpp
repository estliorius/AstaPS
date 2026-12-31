#include "mail.hpp"
#include <io/xiaohua/domain/economy.hpp>

namespace io::xiaohua::migration::detail {
namespace {
// The source stores longs but the mail packet has unsigned 32-bit timestamps.
std::int64_t seconds(const Json& value) {
    if (!value.is_object()) return domain::number(value, 0, UINT32_MAX);
    if (value.contains("$numberInt")) return integer(value);
    check(value.size() == 1 && value.contains("$numberLong") && value.at("$numberLong").is_string(),
          "INVALID_MAIL_TIME");
    const auto& digits = value.at("$numberLong").get_ref<const std::string&>();
    std::uint32_t result{};
    const auto [end, ec] = std::from_chars(digits.data(), digits.data() + digits.size(), result);
    check(ec == std::errc{} && end == digits.data() + digits.size() && digits == std::to_string(result),
          "INVALID_MAIL_TIME");
    return result;
}

Json attachments(const Json& entries, const std::map<Id, bool>& equipment, const Json& rules) {
    check(entries.is_array() && entries.size() <= 128, "INVALID_MAIL_ITEMS");
    auto items = Json::object();
    for (const auto& entry : entries) {
        const auto id = integer(entry.at("itemId"), 1);
        const auto known = equipment.find(id);
        check(known != equipment.end() && !known->second && integer(entry.at("itemLevel")) == 1,
              "UNSUPPORTED_MAIL_ITEM");
        const auto count = integer(entry.at("itemCount"), 1);
        const auto key = std::to_string(id);
        const auto previous = items.value(key, 0);
        check(count <= INT32_MAX - previous, "STACK_OVERFLOW");
        items[key] = previous + count;
    }
    domain::economy::validate_bundle(items, rules, true);
    return items;
}
} // namespace

Delivery delivery(const Json& row, const std::map<Id, bool>& equipment, const Json& rules, std::int64_t now) {
    using Status = Delivery::Status;
    const auto expires = seconds(row.at("expireTime"));
    if (expires <= now) return {Status::expired, nullptr};
    const auto box = integer(row.at("stateValue"));
    if (box == 3) return {Status::gift, nullptr};
    check(box == 1, "UNSUPPORTED_MAILBOX");
    const auto sent = seconds(row.at("sendTime"));
    check(sent <= now && sent < expires, "INVALID_MAIL_TIME");
    // A missing claim marker cannot safely be interpreted as unclaimed.
    check(row.contains("isRead") && row.at("isRead").is_boolean() &&
          row.contains("isAttachmentGot") && row.at("isAttachmentGot").is_boolean(), "INVALID_MAIL_FLAGS");
    const auto& body = row.at("mailContent");
    return {Status::inbox, {
        {"title", domain::text(body.at("title"), 100)}, {"content", domain::text(body.at("content"), 2048, true)},
        {"sender", domain::text(body.at("sender"), 48)}, {"read", row.at("isRead")},
        {"claimed", row.at("isAttachmentGot")}, {"starred", integer(row.at("importance"), 0, 1) == 1},
        {"sentAt", sent}, {"expiresAt", expires}, {"items", attachments(row.at("itemList"), equipment, rules)}
    }};
}
} // namespace io::xiaohua::migration::detail
