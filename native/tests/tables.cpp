#include <io/xiaohua/tables/tables.hpp>

#include <archive.h>
#include <archive_entry.h>
#include <chrono>
#include <fstream>
#include <iostream>
#include <iterator>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
namespace fs = std::filesystem;
namespace tables = io::xiaohua::tables;
using nlohmann::json;

void require(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}

template<class F>
void rejects(F run, std::string_view message) {
    try {
        run();
    } catch (const std::invalid_argument& e) {
        if (std::string_view(e.what()).find(message) != std::string_view::npos) return;
        throw std::runtime_error(std::string("unexpected error: ") + e.what());
    }
    throw std::runtime_error("accepted invalid input: " + std::string(message));
}

struct Member {
    std::string name;
    std::string data;
    bool link = false;
};

struct Directory {
    fs::path path = fs::temp_directory_path() /
        ("astaps-tables-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));

    Directory() { require(fs::create_directory(path), "create temporary directory"); }
    ~Directory() {
        std::error_code ec;
        fs::remove_all(path, ec);
    }

    fs::path write(std::string_view name, std::string_view content) const {
        const auto file = path / name;
        std::ofstream out(file, std::ios::binary);
        out << content;
        out.close();
        require(!out.fail(), "write fixture");
        return file;
    }

    fs::path zip(const std::vector<Member>& members, bool store = false) const {
        const auto file = path / "resources.ZIP";
        std::unique_ptr<archive, decltype(&archive_write_free)> zip(archive_write_new(), archive_write_free);
        require(zip && archive_write_set_format_zip(zip.get()) == ARCHIVE_OK, "new ZIP");
#ifdef _WIN32
        // Tag UTF-8 explicitly. The Windows machine's ANSI code page need not match
        // the execution character set of this translation unit.
        require(archive_write_set_format_option(zip.get(), "zip", "hdrcharset", "UTF-8") == ARCHIVE_OK,
                "select ZIP UTF-8 encoding");
#endif
        if (store) require(archive_write_zip_set_compression_store(zip.get()) == ARCHIVE_OK, "store ZIP");
#ifdef _WIN32
        require(archive_write_open_filename_w(zip.get(), file.c_str()) == ARCHIVE_OK, "open ZIP");
#else
        require(archive_write_open_filename(zip.get(), file.c_str()) == ARCHIVE_OK, "open ZIP");
#endif
        for (const auto& member : members) {
            std::unique_ptr<archive_entry, decltype(&archive_entry_free)> item(archive_entry_new(), archive_entry_free);
#ifdef _WIN32
            archive_entry_set_pathname_utf8(item.get(), member.name.c_str());
#else
            archive_entry_set_pathname(item.get(), member.name.c_str());
#endif
            archive_entry_set_filetype(item.get(), member.link ? AE_IFLNK : AE_IFREG);
            archive_entry_set_perm(item.get(), 0644);
            if (member.link) archive_entry_set_symlink(item.get(), "elsewhere");
            archive_entry_set_size(item.get(), member.data.size());
            require(archive_write_header(zip.get(), item.get()) == ARCHIVE_OK, "write ZIP header");
            if (!member.data.empty()) {
                require(archive_write_data(zip.get(), member.data.data(), member.data.size()) ==
                        static_cast<la_ssize_t>(member.data.size()), "write ZIP data");
            }
        }
        require(archive_write_close(zip.get()) == ARCHIVE_OK, "finalize ZIP");
        return file;
    }
};

void tsv(const Directory& dir) {
    require(tables::read(dir.write("empty.tsv", "")) == json::array(), "empty TSV");
    auto file = dir.write("tree.TsV",
        "\xef\xbb\xbf# sample\r\n  // skip\r\n"
        "id\titems.01.id\titems.1.name\tids.1\tids.01\tlabel\tflag\tvalues.2.1\tnote\r"
        "9007199254740993\t 9007199254740993.0 \t物品\t1\t2\t keep \ttrue\t0.125\t\r\n"
        "-9.007199254740993E15\t3\ttwo\t9\t\t\tfalse\t\tA#B");
    auto rows = tables::read(file);
    require(rows.size() == 2, "TSV row order");
    require(rows.at(0) == json::parse(R"({
        "id":9007199254740993, "items":[null,{"id":9007199254740993,"name":"物品"}],
        "ids":[null,2], "label":" keep ", "flag":true, "values":[null,null,[null,0.125]]
    })"), "nested TSV values");
    require(rows.at(1) == json::parse(R"({
        "id":-9007199254740993, "items":[null,{"id":3,"name":"two"}],
        "ids":[null,9], "flag":false, "note":"A#B"
    })"), "duplicate path retains previous nonempty cell");
    std::vector<std::size_t> numbers;
    tables::for_each_row(file, [&](auto index, const json& row) {
        require(row == rows.at(numbers.size()), "streaming row");
        numbers.push_back(index);
    });
    require(numbers == std::vector<std::size_t>{4, 5}, "physical line numbers");

    auto sparse = dir.write("sparse.tsv", "a.2147483646\ta.-1\ta.1\tb.65536\tid\n1\t2\t3\t4\t5");
    require(tables::read(sparse) == json::parse(R"([{"a":[null,3],"id":5}])"), "bounded indices");
    auto values = dir.write("values.tsv", "n\n-9223372036854775808.0\n18446744073709551615\n"
                             "18446744073709551616\n1e-2\n-1.25\n-7.00E+2\n123abc\n");
    require(tables::read(values) == json::parse(R"([
        {"n":-9223372036854775808},{"n":18446744073709551615},{"n":"18446744073709551616"},
        {"n":0.01},{"n":-1.25},{"n":-700},{"n":"123abc"}])"), "scalar inference");

    // Force CRLF and a 3-byte scalar across distinct block boundaries.
    const auto boundary = dir.write("large.tsv", "#" + std::string(16382, 'x') + "\r\nid\n" +
                                    std::string(16379, 'a') + "字\n");
    bool seen = false;
    tables::for_each_row(boundary, [&](auto index, const json& row) {
        require(index == 3 && row.at("id") == std::string(16379, 'a') + "字", "block boundary");
        seen = true;
    });
    require(seen, "missing final row");
}

void documents(const Directory& dir) {
    auto file = dir.write("values.TSJ", "key\tvalues\tlabel\tnested.key\n"
                          "7\t{\"1\":3,\"01\":2}\t\"012\"\t[null,true,2]\n"
                          "8\t[broken]\tignored\t[]\n"
                          "9\t[]\t spaced \tnull\n");
    require(tables::read(file) == json::parse(R"([
        {"key":7,"values":{"1":3,"01":2},"label":"012","nested.key":[null,true,2]},
        null, {"key":9,"values":[],"label":" spaced ","nested.key":null}
    ])"), "TSJ JSON values and null rows");
    require(tables::read(dir.write("rules.json", "\xef\xbb\xbf{\"world\":{\"scenes\":{}}}")) ==
            json::parse(R"({"world":{"scenes":{}}})"), "JSON object");
    require(tables::read(dir.write("array", "[1,2,null]")) == json::array({1, 2, nullptr}), "JSON array");
    rejects([&] { tables::read(dir.write("bad.json", "[{\"n\":2,\"\\u006e\":3}]")); }, "duplicate");
    rejects([&] { tables::read(dir.write("bad.json", "[1] x")); }, "invalid JSON");
    rejects([&] { tables::read(dir.write("bad.json", "true")); }, "array or object");
    rejects([&] { tables::read(dir.write("bad.json", std::string(50, '[') + std::string(50, ']'))); }, "nesting");
    rejects([&] { tables::read(dir.write("bad.json", std::string("{}\0x", 4))); }, "NUL");
}

void invalid(const Directory& dir) {
    rejects([&] { tables::read(dir.path / "missing"); }, "missing");
    rejects([&] { tables::read(dir.write("bad.tsv", "id\n\xed\xa0\x80")); }, "UTF-8 at line 2");
    rejects([&] { tables::read(dir.write("bad.tsv", "id\n\xf0\x9f")); }, "UTF-8 at line 2");
    rejects([&] { tables::read(dir.write("bad.tsv", "a\ta.1\n")); }, "conflicting");
    rejects([&] { tables::read(dir.write("bad.tsv", "a.1\ta.b\n")); }, "conflicting");
    rejects([&] { tables::read(dir.write("bad.tsv", "a.65535\tb.1\n")); }, "sparse");
    rejects([&] { tables::read(dir.write("bad.tsv", "a..b\n")); }, "empty TSV");
    rejects([&] { tables::read(dir.write("bad.tsv", std::string(16385, '\t'))); }, "columns");
    rejects([&] { tables::read(dir.write("bad.tsv", std::string((1U << 20) + 1, 'a'))); }, "line too long");
    std::string path = "id";
    for (int i = 0; i < 128; ++i) path += ".x";
    rejects([&] { tables::read(dir.write("bad.tsv", path)); }, "too deep");
    auto file = dir.write("ok.tsv", "id\n1");
    require(tables::read(file, {}, 4).size() == 1, "exact byte limit");
    rejects([&] { tables::read(file, {}, 3); }, "too large");
    rejects([&] { tables::read(file, "entry"); }, "only for ZIP");
    std::string sparse = "item.65535\n";
    for (int i = 0; i < 16; ++i) sparse += "1\n";
    auto large = dir.write("sparse.tsv", sparse);
    std::size_t count = 0;
    rejects([&] {
        tables::for_each_row(large, [&](std::size_t, json row) {
            require(row.at("item").size() == 65536, "maximum valid index");
            ++count;
        });
    }, "expansion limit");
    require(count == 15, "reject expansion before delivering excess row");
}

void archives(const Directory& dir) {
    const Member game{"release/data/ExcelBinOutput/items.tsv", "id\n1\n"};
    auto zip = dir.zip({game, {"release/data/规则.json", "{\"ok\":true}"}, {"ignored", "text"}});
    require(tables::read(zip, "ExcelBinOutput/items.tsv") == json::parse(R"([{"id":1}])"), "ZIP root");
    require(tables::read(zip, "release/data/规则.json") == json{{"ok",true}}, "UTF-8 ZIP member");
    rejects([&] { tables::read(zip, "items.tsv"); }, "missing ZIP");
    rejects([&] { tables::read(zip); }, "only for ZIP");
    rejects([&] { tables::read(zip, "ExcelBinOutput/items.tsv", 4); }, "size");
    for (auto path : {"../bad", "/abs", "dir/../file", "dir/./file", "dir//file", "C:/root", "a\\b"}) {
        rejects([&] { tables::read(zip, path); }, "ZIP path");
    }
    auto attempt = [&](Member other) { tables::read(dir.zip({game, other}), "ExcelBinOutput/items.tsv"); };
    rejects([&] { attempt({"ExcelBinOutput/items.tsv","id\n2"}); }, "ambiguous");
    rejects([&] { attempt(game); }, "duplicate");
    rejects([&] { attempt({"link", "", true}); }, "unsupported");
    rejects([&] { attempt({"../other", "unsafe"}); }, "unsafe");
    dir.zip({game}, true);
    {
        std::ifstream in(zip, std::ios::binary);
        std::string content{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
        in.close();
        const auto offset = content.find(game.data);
        require(offset != std::string::npos, "locate stored ZIP member");
        content[offset] = 'x';
        dir.write("resources.ZIP", content);
    }
    rejects([&] { tables::read(zip, "ExcelBinOutput/items.tsv"); }, "ZIP");
    rejects([&] { tables::read(dir.write("broken.zip", "not a zip"), "rules.json"); }, "ZIP");
    require(std::distance(fs::directory_iterator(dir.path), fs::directory_iterator{}) == 2, "no extraction");
}
} // namespace

int main() {
    try {
        tsv(Directory{});
        documents(Directory{});
        invalid(Directory{});
        archives(Directory{});
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
