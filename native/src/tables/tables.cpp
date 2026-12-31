#include <io/xiaohua/tables/tables.hpp>

#include <archive.h>
#include <archive_entry.h>
#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstdint>
#include <fstream>
#include <map>
#include <memory>
#include <set>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>
#include <locale.h>

namespace io::xiaohua::tables {
namespace {
namespace fs = std::filesystem;
using nlohmann::json;
using View = std::string_view;
using Sink = std::function<void(View)>;

bool ends_with(View name, View suffix) {
    if (name.size() < suffix.size()) return false;
    return std::equal(suffix.begin(), suffix.end(), name.end() - suffix.size(), [](char a, char b) {
        return a == (b >= 'A' && b <= 'Z' ? b + ('a' - 'A') : b);
    });
}

std::string filename(const fs::path& file) {
    const auto text = file.filename().u8string();
    return {text.begin(), text.end()};
}

// Reject overlong sequences, UTF-16 surrogates and values beyond U+10FFFF.
// Validate complete physical lines, so a split read cannot cut a code point.
bool valid_text(View text) {
    const auto* bytes = reinterpret_cast<const unsigned char*>(text.data());
    for (std::size_t i = 0; i < text.size();) {
        unsigned first = bytes[i++];
        if (!first) return false;
        if (first < 0x80) continue;
        if (first < 0xc2 || first > 0xf4) return false;
        unsigned count = first < 0xe0 ? 1 : first < 0xf0 ? 2 : 3;
        if (text.size() - i < count) return false;
        if ((first == 0xe0 && bytes[i] < 0xa0) || (first == 0xed && bytes[i] >= 0xa0) ||
            (first == 0xf0 && bytes[i] < 0x90) || (first == 0xf4 && bytes[i] >= 0x90)) return false;
        while (count--) if ((bytes[i++] & 0xc0) != 0x80) return false;
    }
    return true;
}

void validate_path(View path) {
    if (path.empty() || path.size() > 4096 || !valid_text(path) ||
        path.find_first_of("\\:") != View::npos || path.ends_with('/')) {
        throw std::invalid_argument("invalid ZIP path");
    }
    while (!path.empty()) {
        const auto slash = path.find('/');
        const auto part = path.substr(0, slash);
        if (part.empty() || part == "." || part == "..") throw std::invalid_argument("unsafe ZIP path");
        if (slash == View::npos) break;
        path.remove_prefix(slash + 1);
    }
}

bool matches(View path, View entry) {
    for (int depth = 0; depth <= 2; ++depth) {
        if (path == entry) return true;
        auto slash = path.find('/');
        if (slash == View::npos) break;
        path.remove_prefix(slash + 1);
    }
    return false;
}

// libarchive decodes UTF-8 filenames using the caller's LC_CTYPE. Avoid a
// process-wide locale change when another thread is reading configuration.
struct ZipLocale {
#ifdef _WIN32
    std::string previous;
    int mode = -1;
    ZipLocale() {
        const auto* current = ::setlocale(LC_CTYPE, nullptr);
        if (current) previous = current;
        mode = _configthreadlocale(_ENABLE_PER_THREAD_LOCALE);
        if (mode == -1) throw std::runtime_error("thread locale unavailable");
        if (!::setlocale(LC_CTYPE, ".UTF8")) {
            _configthreadlocale(mode);
            throw std::runtime_error("UTF-8 locale unavailable");
        }
    }
    ~ZipLocale() {
        if (!previous.empty()) ::setlocale(LC_CTYPE, previous.c_str());
        _configthreadlocale(mode);
    }
#else
    locale_t locale = ::newlocale(LC_CTYPE_MASK, "C.UTF-8", nullptr);
    locale_t previous = nullptr;
    ZipLocale() {
        if (!locale) locale = ::newlocale(LC_CTYPE_MASK, "en_US.UTF-8", nullptr);
        if (locale) previous = ::uselocale(locale);
    }
    ~ZipLocale() {
        if (previous) ::uselocale(previous);
        if (locale) ::freelocale(locale);
    }
#endif
    ZipLocale(const ZipLocale&) = delete;
    ZipLocale& operator=(const ZipLocale&) = delete;
};

void zip_bytes(const fs::path& file, View entry, std::size_t limit, const Sink& sink) {
    validate_path(entry);
    ZipLocale locale;
    std::unique_ptr<archive, decltype(&archive_read_free)> reader(archive_read_new(), archive_read_free);
    archive* zip = reader.get();
    if (!zip || archive_read_support_format_zip_seekable(zip) != ARCHIVE_OK) {
        throw std::invalid_argument("ZIP reader unavailable");
    }
#ifdef _WIN32
    if (archive_read_set_format_option(zip, "zip", "hdrcharset", "UTF-8") != ARCHIVE_OK)
        throw std::invalid_argument("ZIP UTF-8 decoding unavailable");
    const int opened = archive_read_open_filename_w(zip, file.c_str(), 16384);
#else
    const int opened = archive_read_open_filename(zip, file.c_str(), 16384);
#endif
    if (opened != ARCHIVE_OK) throw std::invalid_argument("cannot open ZIP");

    std::set<std::string, std::less<>> paths;
    std::size_t names_left = 8U << 20;
    bool found = false;
    archive_entry* item = nullptr;
    for (;;) {
        const int status = archive_read_next_header(zip, &item);
        if (status == ARCHIVE_EOF) break;
        if (status != ARCHIVE_OK) throw std::invalid_argument("invalid ZIP header");
        const auto type = archive_entry_filetype(item);
        if ((type != AE_IFREG && type != AE_IFDIR) || archive_entry_hardlink(item) ||
            archive_entry_symlink(item) || archive_entry_is_encrypted(item)) {
            throw std::invalid_argument("unsupported ZIP entry");
        }
        auto name = archive_entry_pathname_utf8(item);
        if (!name) name = archive_entry_pathname(item);
        if (!name) throw std::invalid_argument("invalid ZIP name");
        View path(name);
        if (type == AE_IFDIR && path.ends_with('/')) path.remove_suffix(1);
        validate_path(path);
        if (paths.size() >= 65536 || path.size() > names_left) throw std::invalid_argument("ZIP index too large");
        names_left -= path.size();
        if (!paths.emplace(path).second) throw std::invalid_argument("duplicate ZIP path");
        if (type == AE_IFDIR || !matches(path, entry)) {
            if (archive_read_data_skip(zip) != ARCHIVE_OK) throw std::invalid_argument("invalid ZIP member");
            continue;
        }
        if (found) throw std::invalid_argument("ambiguous ZIP entry");
        found = true;
        const auto size = archive_entry_size(item);
        if (!archive_entry_size_is_set(item) || size < 0 || std::uint64_t(size) > limit) {
            throw std::invalid_argument("invalid ZIP entry size");
        }
        std::size_t remaining = static_cast<std::size_t>(size);
        std::array<char, 16384> block{};
        for (;;) {
            const auto n = archive_read_data(zip, block.data(), block.size());
            if (!n) break;
            if (n < 0 || std::size_t(n) > remaining) throw std::invalid_argument("invalid ZIP payload");
            remaining -= std::size_t(n);
            sink({block.data(), std::size_t(n)});
        }
        if (remaining) throw std::invalid_argument("truncated ZIP entry");
    }
    if (!found) throw std::invalid_argument("missing ZIP entry");
}

void bytes(const fs::path& file, View entry, std::size_t limit, const Sink& sink) {
    std::error_code ec;
    if (file.native().find('\0') != fs::path::string_type::npos || !fs::is_regular_file(file, ec)) {
        throw std::invalid_argument("missing table file");
    }
    const bool zip = ends_with(filename(file), ".zip");
    if (zip != !entry.empty()) throw std::invalid_argument("expected an entry only for ZIP input");
    if (fs::file_size(file, ec) > (zip ? 256U << 20 : limit) || ec) throw std::invalid_argument("file too large");
    if (zip) return zip_bytes(file, entry, limit, sink);
    std::ifstream input(file, std::ios::binary);
    std::array<char, 16384> block{};
    while (input) {
        input.read(block.data(), block.size());
        const auto n = static_cast<std::size_t>(input.gcount());
        if (n > limit) throw std::invalid_argument("file too large");
        limit -= n;
        if (n) sink({block.data(), n});
    }
    if (!input.eof() || input.bad()) throw std::invalid_argument("cannot read table");
}

// Small inputs can expand into many sparse slots or copies of a long header.
struct Budget {
    std::size_t nodes = 1'000'000;
    std::size_t keys = 32U << 20;
    void charge(std::size_t count, std::size_t length = 0) {
        if (count > nodes || length > keys) throw std::invalid_argument("table expansion limit exceeded");
        nodes -= count;
        keys -= length;
    }
};

json parse_json(View text, Budget& budget) {
    if (text.find('\0') != View::npos) throw std::invalid_argument("NUL in JSON");
    using Event = json::parse_event_t;
    std::vector<std::set<std::string, std::less<>>> fields;
    return json::parse(text, [&](int depth, Event event, json& value) {
        if (depth > 48) throw std::invalid_argument("JSON nesting limit exceeded");
        if (event == Event::array_start || event == Event::object_start || event == Event::value) {
            budget.charge(1);
        }
        if (event == Event::object_start) fields.emplace_back();
        if (event == Event::key && !fields.back().insert(value.get_ref<const std::string&>()).second) {
            throw std::invalid_argument("duplicate JSON key");
        }
        if (event == Event::object_end) fields.pop_back();
        return true;
    });
}

View trim(View text) {
    while (text.starts_with(' ')) text.remove_prefix(1);
    while (text.ends_with(' ')) text.remove_suffix(1);
    return text;
}

template<class T>
bool number(View text, T& result) {
    const auto end = text.data() + text.size();
    const auto parsed = std::from_chars(text.data(), end, result);
    return parsed.ec == std::errc{} && parsed.ptr == end;
}

// Spreadsheet exports may write an integer ID as 9.007199254740993E15.
// Move the decimal point as text before allowing conversion to double.
json decimal(View text, View original) {
    const bool negative = text.starts_with('-');
    if (negative || text.starts_with('+')) text.remove_prefix(1);
    const auto e = text.find_first_of("eE");
    auto digits = text.substr(0, e);
    int exponent = 0;
    if (e != View::npos) {
        auto power = text.substr(e + 1);
        if (power.starts_with('+')) power.remove_prefix(1);
        if (!number(power, exponent) || exponent < -1000000 || exponent > 1000000) return std::string(original);
    }
    const auto dot = digits.find('.');
    std::string value(digits);
    if (dot != View::npos) {
        exponent -= static_cast<int>(digits.size() - dot - 1);
        value.erase(dot, 1);
    }
    if (value.empty() || value.find_first_not_of("0123456789") != View::npos) return std::string(original);
    const auto first = value.find_first_not_of('0');
    if (first == View::npos) return 0;
    value.erase(0, first);
    while (exponent < 0 && value.back() == '0') {
        value.pop_back();
        ++exponent;
    }
    if (exponent < 0) {
        double result{};
        if (number(text, result) && std::isfinite(result)) return negative ? -result : result;
    } else if (value.size() + exponent <= 20) {
        value.append(exponent, '0');
        std::uint64_t result{};
        if (number(value, result)) {
            if (!negative) return result;
            if (result <= std::uint64_t(INT64_MAX)) return -static_cast<std::int64_t>(result);
            if (result == std::uint64_t(INT64_MAX) + 1) return INT64_MIN;
        }
    }
    // Preserve the original spelling when a JSON number would lose the ID.
    return std::string(original);
}

json cell(View raw, bool tsj, Budget& budget) {
    const auto text = trim(raw);
    if (tsj && (text.starts_with('[') || text.starts_with('{') || text.starts_with('"'))) {
        return parse_json(text, budget);
    }
    if (text == "true") return true;
    if (text == "false") return false;
    if (text == "null") return nullptr;
    if (!text.empty() && ((text.front() >= '0' && text.front() <= '9') || text.front() == '-' ||
                          text.front() == '+' || text.front() == '.')) {
        std::int64_t integer{};
        if (number(text, integer)) return integer;
        return decimal(text, raw);
    }
    return std::string(raw);
}

struct Part {
    View name;
    std::size_t index = View::npos;
};
using Path = std::vector<Part>;

Path column(View name, bool tsj, std::size_t slots) {
    if (name.empty()) return {};
    if (tsj) return {{name}};
    Path path;
    for (;;) {
        if (path.size() >= 128) throw std::invalid_argument("TSV path too deep");
        const auto dot = name.find('.');
        auto key = name.substr(0, dot);
        if (key.empty()) throw std::invalid_argument("empty TSV path segment");
        auto digits = key;
        if (digits.starts_with('+') || digits.starts_with('-')) digits.remove_prefix(1);
        if (!path.empty() && !digits.empty() && digits.find_first_not_of("0123456789") == View::npos) {
            std::size_t index{};
            if (key.starts_with('-') || !number(digits, index) || index >= slots) return {};
            while (digits.size() > 1 && digits.front() == '0') digits.remove_prefix(1);
            path.push_back({digits, index});
        } else {
            path.push_back({key});
        }
        if (dot == View::npos) return path;
        name.remove_prefix(dot + 1);
    }
}

// This trie is discarded after header validation. Paths then point directly
// into the immutable header, in source order for duplicate assignments.
struct Layout {
    enum class Kind { unset, field, list, leaf } kind = Kind::unset;
    std::map<View, Layout> children;
    std::size_t extent = 0;

    void expect(Kind required) {
        if (kind != Kind::unset && kind != required) throw std::invalid_argument("conflicting TSV paths");
        kind = required;
    }

    void add(const Path& path, std::size_t& slots) {
        if (path.empty()) return;
        auto* node = this;
        for (const auto& part : path) {
            if (part.index == View::npos) node->expect(Kind::field);
            else {
                node->expect(Kind::list);
                if (part.index >= node->extent) {
                    auto extra = part.index + 1 - node->extent;
                    if (extra > slots) throw std::invalid_argument("TSV sparse array limit exceeded");
                    slots -= extra;
                    node->extent += extra;
                }
            }
            node = &node->children[part.name];
        }
        node->expect(Kind::leaf);
    }
};

void assign(json& row, const Path& path, json value, Budget& budget) {
    json* node = &row;
    for (const auto& part : path) {
        if (part.index != View::npos) {
            if (part.index >= node->size()) budget.charge(part.index + 1 - node->size());
            node = &(*node)[part.index];
        } else {
            if (!node->contains(part.name)) budget.charge(1, part.name.size());
            node = &(*node)[std::string(part.name)];
        }
    }
    *node = std::move(value);
}

template<class Visitor>
void split(View line, Visitor visit) {
    std::size_t i = 0;
    while (!line.empty()) {
        if (i >= 16384) throw std::invalid_argument("too many table columns");
        const auto tab = line.find('\t');
        visit(i++, line.substr(0, tab));
        if (tab == View::npos) break;
        line.remove_prefix(tab + 1);
    }
}

std::vector<Path> bind_header(View header, bool tsj) {
    const auto columns = std::count(header.begin(), header.end(), '\t') + (header.ends_with('\t') ? 0 : 1);
    const auto max_slots = std::max<std::size_t>(65536, 8 * columns);
    auto slots = max_slots;
    Layout shape;
    std::vector<Path> plan;
    std::size_t remaining_parts = 65536;
    split(header, [&](std::size_t, View name) {
        auto path = column(name, tsj, max_slots);
        if (path.size() > remaining_parts) throw std::invalid_argument("too many TSV path segments");
        remaining_parts -= path.size();
        shape.add(path, slots);
        plan.push_back(std::move(path));
    });
    return plan;
}

enum class Format { tsv, tsj, document };

Format format(const fs::path& file, View entry) {
    const auto name = entry.empty() ? filename(file) : std::string(entry);
    if (ends_with(name, ".tsv")) return Format::tsv;
    if (ends_with(name, ".tsj")) return Format::tsj;
    return Format::document;
}

} // namespace

void for_each_row(const fs::path& file, const RowHandler& consume, View entry, std::size_t limit) {
    const auto kind = format(file, entry);
    if (kind == Format::document || !consume) throw std::invalid_argument("expected TSV/TSJ and row handler");
    const bool tsj = kind == Format::tsj;
    Budget budget;
    std::string header;
    std::vector<Path> plan;
    std::size_t line_number = 0;
    auto decode = [&](View line) {
        if (++line_number == 1 && line.starts_with("\xef\xbb\xbf")) line.remove_prefix(3);
        if (!valid_text(line)) throw std::invalid_argument("invalid UTF-8 at line " + std::to_string(line_number));
        if (line.empty() || trim(line).starts_with('#') || trim(line).starts_with("//")) return;
        if (header.empty()) {
            header = line;
            plan = bind_header(header, tsj);
            return;
        }
        budget.charge(1);
        auto row = json::object();
        try {
            split(line, [&](std::size_t i, View text) {
                if (i >= plan.size() || plan[i].empty() || text.empty()) return;
                assign(row, plan[i], cell(text, tsj, budget), budget);
            });
        } catch (const json::exception&) {
            if (!tsj) throw;
            row = nullptr; // A malformed TSJ value retains its row's position.
        }
        consume(line_number, std::move(row));
    };

    std::string line;
    bool after_cr = false;
    bytes(file, entry, limit, [&](View block) {
        while (!block.empty()) {
            if (after_cr && block.starts_with('\n')) block.remove_prefix(1);
            after_cr = false;
            const auto end = block.find_first_of("\r\n");
            auto part = block.substr(0, end);
            if (line.size() + part.size() > (1U << 20)) throw std::invalid_argument("table line too long");
            line.append(part);
            if (end == View::npos) break;
            after_cr = block[end] == '\r';
            block.remove_prefix(end + 1);
            decode(line);
            line.clear();
        }
    });
    if (!line.empty()) decode(line);
}

json read(const fs::path& file, View entry, std::size_t limit) {
    if (format(file, entry) != Format::document) {
        auto rows = json::array();
        for_each_row(file, [&](std::size_t, json row) { rows.push_back(std::move(row)); }, entry, limit);
        return rows;
    }
    std::string data;
    bytes(file, entry, limit, [&](View block) { data.append(block); });
    Budget budget;
    try {
        auto result = parse_json(data, budget);
        if (!result.is_array() && !result.is_object()) throw std::invalid_argument("expected JSON array or object");
        return result;
    } catch (const json::exception&) {
        throw std::invalid_argument("invalid JSON document");
    }
}

} // namespace io::xiaohua::tables
