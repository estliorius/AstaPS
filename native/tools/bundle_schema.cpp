// Adapt the existing public message schema without changing any wire numbers.
// Generation is deterministic and only runs when the schema or index changes.
#include <google/protobuf/descriptor.pb.h>
#include <zlib.h>

#include <algorithm>
#include <charconv>
#include <fstream>
#include <iostream>
#include <limits>
#include <map>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
namespace pb = google::protobuf;
constexpr auto package = "io.xiaohua.protocol";

void qualify(std::string* name) {
    if (name->empty() || name->front() != '.') {
        throw std::runtime_error("expected an absolute protobuf type name");
    }
    name->insert(1, std::string(package) + ".");
}

void qualify(pb::DescriptorProto& type) {
    for (auto& field : *type.mutable_field()) {
        if (field.has_type_name()) qualify(field.mutable_type_name());
    }
    for (auto& nested : *type.mutable_nested_type()) qualify(nested);
}

void build(const char* archive, const char* index, const char* output) {
    std::ifstream stream(archive, std::ios::binary);
    pb::FileDescriptorSet files;
    if (!stream || !files.ParseFromIstream(&stream) || files.file_size() == 0) {
        throw std::runtime_error("cannot read the server descriptor archive");
    }
    std::set<std::string> types;
    for (auto& file : *files.mutable_file()) {
        if (!file.package().empty() || file.extension_size() || file.service_size()) {
            throw std::runtime_error("unsupported descriptor layout");
        }
        file.set_package(package);
        file.mutable_options()->set_java_package(package);
        for (auto& type : *file.mutable_message_type()) {
            qualify(type);
            if (!types.insert(type.name()).second) throw std::runtime_error("duplicate top-level message");
        }
    }
    std::map<unsigned int, std::string> commands;
    std::ifstream table(index);
    std::string row;
    while (std::getline(table, row)) {
        if (!row.empty() && row.back() == '\r') row.pop_back();
        unsigned int id = 0;
        const auto [end, ec] = std::from_chars(row.data(), row.data() + row.size(), id);
        if (ec != std::errc{} || end == row.data() + row.size() || *end != '\t' || !id || id > 65535) {
            throw std::runtime_error("malformed command number");
        }
        const std::string name(end + 1);
        if (!types.erase(name) || !commands.emplace(id, name).second ||
            name.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_") != std::string::npos) {
            throw std::runtime_error("unknown or repeated command " + name);
        }
    }
    if (!table.eof() || commands.empty()) throw std::runtime_error("cannot read the protocol index");
    const auto bytes = files.SerializeAsString();
    if (bytes.size() > std::numeric_limits<uLong>::max()) throw std::runtime_error("oversized descriptor archive");
    const auto length = static_cast<uLong>(bytes.size());
    auto len = compressBound(length);
    std::vector<unsigned char> compressed(len);
    if (compress2(compressed.data(), &len, reinterpret_cast<const Bytef*>(bytes.data()), length,
                  Z_BEST_COMPRESSION) != Z_OK) {
        throw std::runtime_error("cannot compress descriptor archive");
    }
    std::ofstream out;
    out.exceptions(std::ios::badbit | std::ios::failbit);
    out.open(output, std::ios::binary);
    out << "#include \"schema.hpp\"\nnamespace io::xiaohua::protocol::schema {\n"
           "std::span<const Command> commands() {\nstatic constexpr Command table[] = {\n";
    for (const auto& [id, name] : commands) out << "{" << id << ",\"" << name << "\"},\n";
    out << "}; return table; }\nstd::size_t original_size() { return " << bytes.size() << "; }\n"
           "std::span<const unsigned char> compressed() {\nstatic constexpr unsigned char data[] = {\n";
    for (unsigned long i = 0; i < len; ++i) {
        out << static_cast<unsigned int>(compressed[i]) << ',';
        if (i % 32 == 31) out << '\n';
    }
    out << "}; return data; }\n}\n";
    out.close();
    std::cout << files.file_size() << " definitions, " << commands.size() << " commands, " << len
              << " embedded bytes\n";
}
} // namespace

int main(int argc, char** argv) {
    if (argc != 4) return 2;
    try {
        build(argv[1], argv[2], argv[3]);
        return 0;
    } catch (const std::exception& ex) {
        std::cerr << "Schema generation failed: " << ex.what() << '\n';
        return 1;
    }
}
