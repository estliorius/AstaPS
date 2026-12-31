#include <io/xiaohua/protocol/registry.hpp>
#include "schema.hpp"
#include <limits>
#include <google/protobuf/descriptor.pb.h>
#include <google/protobuf/descriptor_database.h>
#include <google/protobuf/dynamic_message.h>
#include <google/protobuf/util/json_util.h>
#include <zlib.h>
#include <stdexcept>
#include <unordered_map>

namespace io::xiaohua::protocol {
namespace pb = google::protobuf;
using json = nlohmann::json;

struct Registry::Impl {
    pb::SimpleDescriptorDatabase database;
    pb::DescriptorPool pool{&database};
    pb::DynamicMessageFactory factory{&pool};
    std::unordered_map<std::string_view, std::uint16_t> by_name;
    std::unordered_map<std::uint16_t, std::string_view> by_id;
    std::vector<std::string> files;

    Impl() {
        std::string bytes(schema::original_size(), '\0');
        const auto compressed = schema::compressed();
        if (bytes.size() > std::numeric_limits<uLongf>::max() || compressed.size() > std::numeric_limits<uLong>::max())
            throw std::runtime_error("oversized embedded protocol schema");
        uLongf length = static_cast<uLongf>(bytes.size());
        if (uncompress(reinterpret_cast<Bytef*>(bytes.data()), &length, compressed.data(),
                       static_cast<uLong>(compressed.size())) != Z_OK ||
            length != bytes.size()) {
            throw std::runtime_error("invalid embedded protocol schema");
        }
        pb::FileDescriptorSet archive;
        if (!archive.ParseFromString(bytes)) throw std::runtime_error("invalid descriptor archive");
        files.reserve(archive.file_size());
        for (const auto& file : archive.file()) {
            files.push_back(file.name());
            if (!database.Add(file)) throw std::runtime_error("duplicate descriptor");
        }
        for (auto [number, name] : schema::commands()) {
            by_name.emplace(name, number);
            by_id.emplace(number, name);
        }
    }

    const pb::Descriptor* descriptor(std::string_view name) const {
        if (name.empty() || name.size() > 160 || name.find_first_not_of(
            "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_") != std::string_view::npos) {
            throw std::invalid_argument("invalid message name");
        }
        auto desc = pool.FindMessageTypeByName("io.xiaohua.protocol." + std::string(name));
        if (!desc) throw std::invalid_argument("unknown message");
        return desc;
    }

    std::unique_ptr<pb::Message> message(std::string_view name) {
        auto prototype = factory.GetPrototype(descriptor(name));
        if (!prototype) throw std::runtime_error("missing message prototype");
        return std::unique_ptr<pb::Message>(prototype->New());
    }
};

Registry::Registry() : impl_(std::make_unique<Impl>()) {}
Registry::~Registry() = default;
std::size_t Registry::file_count() const noexcept { return impl_->files.size(); }
std::size_t Registry::command_count() const noexcept { return impl_->by_id.size(); }

std::optional<std::uint16_t> Registry::id(std::string_view type) const {
    const auto it = impl_->by_name.find(type);
    if (it == impl_->by_name.end()) return {};
    return it->second;
}

std::optional<std::string_view> Registry::name(std::uint16_t opcode) const {
    const auto it = impl_->by_id.find(opcode);
    if (it == impl_->by_id.end()) return {};
    return it->second;
}

json Registry::list() const {
    json result = json::array();
    for (auto [opcode, name] : schema::commands()) result.push_back({{"opcode", opcode}, {"name", name}});
    return result;
}

json Registry::describe(std::string_view type) const {
    const auto* desc = impl_->descriptor(type);
    json fields = json::array();
    for (int i = 0; i < desc->field_count(); ++i) {
        const auto* f = desc->field(i);
        fields.push_back({{"name", std::string(f->name())}, {"number", f->number()},
                          {"type", f->message_type() ? std::string(f->message_type()->full_name()) :
                                f->enum_type() ? std::string(f->enum_type()->full_name()) : std::string(f->type_name())},
                          {"repeated", f->is_repeated()}, {"map", f->is_map()}});
    }
    json result{{"name", std::string(desc->full_name())}, {"fields", std::move(fields)}};
    if (auto opcode = id(type)) result["opcode"] = *opcode;
    return result;
}

std::string Registry::encode(std::string_view type, const json& document) const {
    auto message = impl_->message(type);
    if (!document.is_object() || !pb::util::JsonStringToMessage(document.dump(), message.get()).ok() ||
        message->ByteSizeLong() > max_body_bytes) {
        throw std::invalid_argument("invalid protobuf document");
    }
    return message->SerializeAsString();
}

json Registry::decode(std::string_view type, std::string_view wire) const {
    auto message = impl_->message(type);
    if (wire.size() > max_body_bytes || !message->ParseFromArray(wire.data(), static_cast<int>(wire.size()))) {
        throw std::invalid_argument("invalid protobuf payload");
    }
    std::string result;
    pb::util::JsonPrintOptions options;
    options.preserve_proto_field_names = true;
    if (!pb::util::MessageToJsonString(*message, &result, options).ok()) {
        throw std::invalid_argument("invalid protobuf fields");
    }
    return json::parse(result);
}

void Registry::verify_all() const {
    for (const auto& file : impl_->files) {
        if (!impl_->pool.FindFileByName(file)) throw std::runtime_error("invalid protocol file " + file);
    }
    for (auto [opcode, type] : schema::commands()) {
        if (name(opcode) != type || id(type) != opcode || !impl_->descriptor(type)) {
            throw std::runtime_error("inconsistent command index");
        }
    }
}
} // namespace io::xiaohua::protocol
