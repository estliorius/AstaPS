#include "detail.hpp"
#include "publication.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cctype>
#include <fstream>
#include <limits>
#include <set>
#include <stdexcept>
#include <vector>

namespace io::xiaohua::configuration {
namespace fs = std::filesystem;
using nlohmann::json;

std::string_view mode_name(Mode mode) {
    switch (mode) {
        case Mode::HYBRID: return "HYBRID";
        case Mode::GAME_ONLY: return "GAME_ONLY";
        case Mode::DISPATCH_ONLY: return "DISPATCH_ONLY";
    }
    throw std::invalid_argument("Invalid mode");
}

std::optional<Mode> parse_mode(std::string_view name) {
    auto upper = std::string(name);
    for (auto& ch : upper) ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
    for (auto value : {Mode::HYBRID, Mode::GAME_ONLY, Mode::DISPATCH_ONLY}) {
        if (mode_name(value) == upper) return value;
    }
    return std::nullopt;
}

namespace {

[[noreturn]] void invalid() {
    throw std::runtime_error("Invalid configuration");
}

// Parse Java's intValueExact forms ("18", "18.0", "18e0") without ever
// converting a fractional version into an integer by floating-point rounding.
std::optional<int> exact_integer(std::string_view token) {
    bool negative = token.starts_with('-');
    if (negative || token.starts_with('+')) token.remove_prefix(1);
    auto e = token.find_first_of("eE");
    int exponent = 0;
    if (e != token.npos) {
        auto power = token.substr(e + 1);
        if (power.starts_with('+')) {
            power.remove_prefix(1);
            if (power.starts_with('-')) return std::nullopt;
        }
        auto [end, ec] = std::from_chars(power.data(), power.data() + power.size(), exponent);
        if (ec != std::errc{} || end != power.data() + power.size()) return std::nullopt;
        token = token.substr(0, e);
    }

    std::string digits(token);
    auto dot = digits.find('.');
    std::int64_t scale = exponent;
    if (dot != digits.npos) {
        scale -= static_cast<std::int64_t>(digits.size() - dot - 1);
        digits.erase(dot, 1);
    }
    if (digits.empty() || digits.find_first_not_of("0123456789") != digits.npos) return std::nullopt;
    auto first = digits.find_first_not_of('0');
    if (first == digits.npos) return 0;
    digits.erase(0, first);
    while (scale < 0 && digits.ends_with('0')) {
        digits.pop_back();
        ++scale;
    }
    if (scale < 0 || scale > 9 || digits.size() + static_cast<std::size_t>(scale) > 10) return std::nullopt;
    digits.append(static_cast<std::size_t>(scale), '0');
    if (negative) digits.insert(digits.begin(), '-');
    int result = 0;
    auto [end, ec] = std::from_chars(digits.data(), digits.data() + digits.size(), result);
    if (ec != std::errc{} || end != digits.data() + digits.size()) return std::nullopt;
    return result;
}

// Preserve the common lenient Gson syntax in existing deployments. Translate
// comments, single quotes and bare names outside strings, leaving JSON structure
// and all escape/UTF-8 checking to the JSON parser.
std::string normalize(std::string_view input) {
    if (input.find('\0') != input.npos) invalid();
    if (input.starts_with("\xef\xbb\xbf")) input.remove_prefix(3);
    std::string output;
    output.reserve(input.size());
    constexpr std::string_view delimiters = "{}[],: \r\n\t/#\"'";
    for (std::size_t i = 0; i < input.size();) {
        char ch = input[i++];
        if (ch == '"' || ch == '\'') {
            output += '"';
            bool closed = false;
            while (i < input.size()) {
                char c = input[i++];
                if (c == ch) {
                    closed = true;
                    break;
                }
                if (c == '\\') {
                    if (i == input.size()) invalid();
                    c = input[i++];
                    if (c != '\'') output += '\\';
                } else if (c == '"') {
                    output += '\\';
                }
                output += c;
            }
            if (!closed) invalid();
            output += '"';
        } else if (ch == '#' || (ch == '/' && i < input.size() && input[i] == '/')) {
            i = input.find_first_of("\r\n", i);
            output += ' ';
        } else if (ch == '/' && i < input.size() && input[i] == '*') {
            auto end = input.find("*/", i + 1);
            if (end == input.npos) invalid();
            i = end + 2;
            output += ' ';
        } else if (delimiters.find(ch) != delimiters.npos) {
            output += ch;
        } else {
            auto start = i - 1;
            i = input.find_first_of(delimiters, i);
            auto token = input.substr(start, i - start);
            if ((ch >= '0' && ch <= '9') || ch == '-') {
                // Detect a fractional numeric token too close to an integer to
                // survive json's conversion to double (especially version).
                if (token.find_first_of(".eE") != token.npos) {
                    double number = 0;
                    auto [end, ec] = std::from_chars(token.data(), token.data() + token.size(), number);
                    if (ec != std::errc{} || end != token.data() + token.size()) invalid();
                    if (number >= std::numeric_limits<int>::min() && number <= std::numeric_limits<int>::max()
                        && std::trunc(number) == number && !exact_integer(token)) invalid();
                }
                output += token;
            } else if (token == "true" || token == "false" || token == "null") {
                output += token;
            } else {
                output += json(token).dump();
            }
        }
    }
    return output;
}

void normalize_quests(json& doc) {
    auto* options = &doc;
    for (auto key : {"server", "game", "gameOptions"}) {
        auto next = options->find(key);
        if (next == options->end() || !next->is_object()) return;
        options = &*next;
    }
    if (auto old = options->find("questOptions"); old != options->end()) {
        if (options->contains("questing")) invalid();
        (*options)["questing"] = std::move(*old);
        options->erase(old);
    }
    if (auto quest = options->find("questing"); quest != options->end() && quest->is_boolean()) {
        *quest = {{"enabled", quest->get<bool>()}};
    }
}

void migrate(const fs::path& target, const detail::Stamp& before, const json& settings) {
    // Read-only configurations still get a complete, upgraded in-memory view.
    std::error_code ec;
    auto actual = fs::canonical(target, ec);
    if (ec) return;
    detail::StagedFile file(actual);
    if (file.write(settings.dump(2) + "\n", &before)) file.replace(actual, before);
}

json publish(const fs::path& target, const json& settings) {
    const json exists = {{"ok", false}, {"error", "CONFIG_EXISTS"}};
    const json failure = {{"ok", false}, {"error", "CONFIG_CREATE_FAILED"}};
    try {
        std::error_code ec;
        if (fs::exists(fs::symlink_status(target, ec))) return exists;
        detail::StagedFile file(target);
        if (!file.write(settings.dump(2) + "\n")) return failure;
        switch (file.publish(target)) {
            case detail::Publish::exists: return exists;
            case detail::Publish::created: return {{"ok", true}, {"action", "CONFIG_CREATED"}};
            case detail::Publish::failed: return failure;
        }
    } catch (const std::exception&) {
        return failure;
    }
    return failure;
}

void validate_header(const json& settings) {
    if (settings.at("version").get<int>() > current_version) {
        throw std::runtime_error("Unsupported configuration version");
    }
    if (auto server = settings.find("server"); server != settings.end()) {
        if (!server->is_object()) invalid();
        if (auto run = server->find("runMode"); run != server->end()) {
            if (!run->is_string()) invalid();
            const auto& value = run->get_ref<const std::string&>();
            const auto mode = parse_mode(value);
            if (!mode || value != mode_name(*mode)) invalid();
        }
    }
}

} // namespace

std::optional<int> detail::integer(const json& value) {
    if (value.is_string()) return exact_integer(value.get_ref<const std::string&>());
    if (value.is_number()) return exact_integer(value.dump());
    return std::nullopt;
}

json detail::read_document(const fs::path& path) {
    std::error_code ec;
    if (!fs::is_regular_file(path, ec)) invalid();
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    auto size = file.tellg();
    if (size <= 0) invalid();
    std::string text(static_cast<std::size_t>(size), '\0');
    if (!file.seekg(0).read(text.data(), size) || file.peek() != std::char_traits<char>::eof()) invalid();

    using Event = json::parse_event_t;
    std::vector<std::set<std::string>> keys;
    auto check = [&](int depth, Event event, json& parsed) {
        if (depth > 100 && event != Event::key) invalid();
        if (event == Event::object_start) keys.emplace_back();
        if (event == Event::key && !keys.back().insert(parsed.get<std::string>()).second) invalid();
        if (event == Event::object_end) keys.pop_back();
        return true;
    };

    try {
        auto document = json::parse(normalize(text), check);
        if (!document.is_object()) invalid();
        auto version = document.contains("version") ? integer(document["version"]) : std::optional<int>{0};
        if (!version || *version < 0) invalid();
        document["version"] = *version;
        normalize_quests(document);
        return document;
    } catch (const json::exception&) {
        invalid(); // Never surface parser diagnostics containing operator settings.
    }
}

json initialize(const fs::path& target, Mode mode) {
    try {
        auto settings = json::object();
        detail::fill_defaults(settings, true);
        settings["server"]["runMode"] = mode_name(mode);
        return publish(target, settings);
    } catch (const std::exception&) {
        return {{"ok", false}, {"error", "CONFIG_CREATE_FAILED"}};
    }
}

json initialize_example(const fs::path& directory, const json& rules) {
    auto settings = json::object();
    detail::fill_defaults(settings, true);
    settings["native"]["rules"] = "rules.json";
    auto result = publish(directory / "rules.json", rules);
    if (!result.at("ok").get<bool>()) return result;
    return publish(directory / "config.json", settings);
}

json convert(const fs::path& source, const fs::path& target, std::optional<Mode> override_mode) {
    try {
        auto settings = detail::read_document(source);
        validate_header(settings);
        if (settings.contains("native")) invalid();
        settings["native"] = json::object();
        detail::fill_defaults(settings, false);
        auto& server = settings["server"];
        if (override_mode) server["runMode"] = mode_name(*override_mode);
        for (auto key : {"game", "http", "dispatch"}) server[key]["bindAddress"] = "127.0.0.1";
        // A legacy PKCS#12 keystore cannot be used as a native PEM key pair.
        // Disable TLS only on this new, loopback-only copy.
        server["http"]["encryption"]["useEncryption"] = false;
        auto directory = target.has_parent_path() ? target.parent_path() : fs::path(".");
        if (!detail::valid_import(directory, settings)) invalid();
        return publish(target, settings);
    } catch (const std::exception&) {
        return {{"ok", false}, {"error", "CONFIG_INVALID"}};
    }
}

namespace {

json load_settings(const fs::path& target, std::optional<Mode> override_mode, bool require_native, bool write_back = true) {
    detail::Stamp before{};
    if (!detail::snapshot(target, before)) invalid();
    auto settings = detail::read_document(target);
    validate_header(settings);
    if (require_native && (!settings.contains("native") || !settings.at("native").is_object())) {
        throw std::runtime_error("NATIVE_CONFIG_REQUIRED");
    }
    const int version = settings.at("version").get<int>();
    detail::fill_defaults(settings, false);
    if (write_back && version < current_version) {
        try {
            migrate(target, before, settings);
        } catch (const std::runtime_error&) {
            // Retain migrated settings in memory when staging isn't permitted.
        }
    }
    if (override_mode) settings["server"]["runMode"] = mode_name(*override_mode);
    return settings;
}

} // namespace

json load(const fs::path& target, std::optional<Mode> override_mode) {
    return load_settings(target, override_mode, false);
}

json load_native(const fs::path& target, std::optional<Mode> override_mode) {
    return load_settings(target, override_mode, true);
}

json preview_native(const fs::path& target, std::optional<Mode> override_mode) {
    return load_settings(target, override_mode, true, false);
}

} // namespace io::xiaohua::configuration
