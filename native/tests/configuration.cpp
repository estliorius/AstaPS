#include "private_directory.hpp"
#include <io/xiaohua/configuration/configuration.hpp>

#include <algorithm>
#include <chrono>
#include <fstream>
#include <future>
#include <iostream>
#include <memory>
#include <stdexcept>

#include <archive.h>
#include <archive_entry.h>

namespace {
namespace fs = std::filesystem;
namespace cfg = io::xiaohua::configuration;
using cfg::Mode;
using nlohmann::json;

void require(bool condition, const char* reason) {
    if (!condition) throw std::runtime_error(reason);
}

struct Sandbox {
    fs::path root = fs::temp_directory_path() /
        ("astaps-config-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    fs::path file = root / "config.json";

    Sandbox() { require(io::xiaohua::test::create_private_directory(root), "create test directory"); }
    ~Sandbox() {
        std::error_code ec;
        fs::remove_all(root, ec);
    }

    void write(std::string_view text) const {
        std::ofstream output(file, std::ios::binary);
        output << text;
        output.close();
        require(!output.fail(), "write test fixture");
    }

    std::string read() const {
        std::ifstream input(file, std::ios::binary);
        require(input.good(), "open test fixture");
        return {std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
    }

    json inspect(bool doctor = true, std::optional<Mode> mode = std::nullopt) const {
        return cfg::inspect(root, "config.json", mode, doctor);
    }
};

bool has(const json& report, std::string_view code) {
    const auto& values = report.at("findings");
    return std::any_of(values.begin(), values.end(), [&](const json& issue) {
        return issue.at("code").get_ref<const std::string&>() == code;
    });
}

void initialize() {
    Sandbox dir;
    require(cfg::parse_mode("game_only") == Mode::GAME_ONLY && !cfg::parse_mode("game"), "CLI mode spelling");
    require(has(dir.inspect(), "CONFIG_MISSING"), "doctor needs input");
    require(has(dir.inspect(false), "USING_DEFAULTS") && fs::is_empty(dir.root), "read-only default plan");
    auto create = [&] { return cfg::initialize(dir.file, Mode::GAME_ONLY); };
    auto first = std::async(std::launch::async, create);
    auto second = std::async(std::launch::async, create);
    auto a = first.get(), b = second.get();
    if (!a.at("ok").get<bool>()) std::swap(a, b);
    require(a == json{{"ok", true}, {"action", "CONFIG_CREATED"}}, "single create winner");
    require(b == json{{"ok", false}, {"error", "CONFIG_EXISTS"}}, "single create loser");
    require(std::distance(fs::directory_iterator(dir.root), fs::directory_iterator{}) == 1, "remove staged files");
#ifndef _WIN32
    auto permissions = fs::status(dir.file).permissions();
    require((permissions & fs::perms::mask) == (fs::perms::owner_read | fs::perms::owner_write), "private mode");
    auto link = dir.root / "link";
    fs::create_symlink("absent", link);
    require(cfg::initialize(link).at("error") == "CONFIG_EXISTS" && fs::is_symlink(link), "dangling symlink");
#endif
    auto settings = cfg::load(dir.file);
    const auto& dispatch = settings.at("server").at("dispatch");
    require(dispatch == json({{"regions", json::array()}}), "fresh native instance needs no dispatch secrets");
    require(!settings.contains("databaseInfo") && !settings.contains("folderStructure") &&
            !settings.at("server").contains("threadPools") && settings.at("native").at("playerConsole") == true,
            "native configuration has no dormant legacy sections");
    require(json::parse(dir.read()) == settings, "native config fully specified and reproducible on disk");
    require(settings["server"]["runMode"] == "GAME_ONLY" && settings["version"] == cfg::current_version, "mode");
    require(settings["native"]["database"] == "astaps.sqlite3" && settings["native"]["metrics"] == false,
            "native defaults");
    require(dir.inspect().at("ok") == true, "native defaults pass doctor");
    require(dir.inspect(false).at("stages") == json::array({"DATABASE", "SERVICES", "GAME_DATA", "SERVER_INSTANCES",
                                                           "GAME_LISTENER", "MONITORS"}), "native plan");
    const auto second_file = dir.root / "second.json";
    require(cfg::initialize(second_file).at("ok") == true, "independent configuration");
    auto copy = cfg::load(second_file);
    require(copy.at("server").at("runMode") == "HYBRID" && copy.at("native") == settings.at("native"),
            "fresh installations have stable operator settings");
    require(cfg::initialize(dir.root / "missing" / "file").at("error") == "CONFIG_CREATE_FAILED", "missing parent");
}

void migration() {
    Sandbox dir;
    dir.write(R"({
      // Old Gson-style field names and strings
      server: {runMode:'DISPATCH_ONLY', plugin:{keep:null}, game:{
        enableConsole: false, joinOptions:{welcomeMessage:'欢迎', welcomeEmotes:[]},
        gameOptions:{questOptions:false, mapFogEnabled:false}
      }, dispatch:{regions:[{Name:"demo",Ip:"127.0.0.1",Port:22001,extension:9}]},
      threadPools:{enabled:false,pools:{DATABASE_ITEM:{coreThreads:9},CUSTOM:{queueCapacity:0}}}},
      custom: [null,{"disabled":false}]
    })");
    auto before = dir.read();
    auto report = dir.inspect();
    require(report.at("ok") == true && has(report, "CONFIG_MIGRATION") && dir.read() == before, "migration preview");
    auto settings = cfg::load(dir.file, Mode::GAME_ONLY);
    auto saved = json::parse(dir.read());
    const auto& server = saved.at("server");
    require(saved.at("version") == cfg::current_version && !saved.contains("native"), "legacy upgrade");
    require(server.at("runMode") == "DISPATCH_ONLY" && settings["server"]["runMode"] == "GAME_ONLY", "override");
    const auto& game = server.at("game");
    require(game.at("enableConsole") == false && game.at("gameOptions").at("mapFogEnabled") == false, "opt-outs");
    require(game.at("gameOptions").at("questing").at("enabled") == false
            && !game.at("gameOptions").contains("questOptions"), "quest alias");
    require(game.at("joinOptions").at("welcomeEmotes").empty()
            && game.at("joinOptions").at("welcomeMessage") == "欢迎", "UTF-8 and empty array");
    require(server.at("plugin").at("keep").is_null() && saved.at("custom")[0].is_null()
            && server.at("dispatch").at("regions")[0].at("extension") == 9, "extension fields");
    const auto& pools = server.at("threadPools").at("pools");
    require(pools.at("DATABASE_ITEM").at("coreThreads") == 9 && pools.at("DATABASE_GROUP").at("maxThreads") == -1
            && pools.at("CUSTOM").at("queueCapacity") == 0, "pool upgrade");
    const auto& keys = saved.at("server").at("dispatch");
    require(keys.at("encryptionKey").get<std::string>().size() == 44 &&
            keys.at("encryptionKey") != keys.at("dispatchKey"), "legacy upgrades retain independent keys");
    require(cfg::load(dir.file) == saved, "idempotent migration");

    dir.write(R"({"version":18,"server":{"http":{"startImmediately":true}}})");
    before = dir.read();
    auto steps = dir.inspect(false).at("stages");
    auto listener = std::find(steps.begin(), steps.end(), "HTTP_LISTENERS");
    require(listener < std::find(steps.begin(), steps.end(), "GAME_DATA"), "legacy early listener");
    require(cfg::load(dir.file)["server"]["http"]["startImmediately"] == true && dir.read() == before, "no rewrite");
#ifndef _WIN32
    auto link = dir.root / "symlink";
    fs::create_symlink(dir.file.filename(), link);
    dir.write("{}");
    fs::permissions(dir.file, fs::perms::owner_read);
    require(cfg::load(link)["version"] == cfg::current_version && dir.read() == "{}", "read-only upgrade");
    auto mode = fs::perms::owner_read | fs::perms::owner_write | fs::perms::group_read;
    fs::permissions(dir.file, mode);
    auto upgraded = cfg::load(link);
    require(upgraded == json::parse(dir.read()), "upgrade relative link");
    require(fs::is_symlink(link) && (fs::status(dir.file).permissions() & fs::perms::mask) == mode, "link and mode");
#endif
}

void conversion() {
    Sandbox dir;
    dir.write(R"({
        version:17, plugin:{keep:null},
        server:{runMode:"DISPATCH_ONLY", http:{
            bindAddress:"0.0.0.0", bindPort:18088, encryption:{useEncryption:true,keystore:"legacy.p12"}
        }, game:{bindAddress:"::",bindPort:12101}, dispatch:{
            regions:[{Name:"local",Ip:"localhost",Port:12101,extra:true}]
        }}
    })");
    auto original = dir.read();
    bool rejected = false;
    try {
        (void)cfg::load_native(dir.file, Mode::GAME_ONLY);
    } catch (const std::runtime_error&) {
        rejected = true;
    }
    require(rejected && dir.read() == original, "native runtime rejects legacy settings before migration");
    auto target = dir.root / "converted.json";
    auto created = cfg::convert(dir.file, target);
    require(created.at("ok") == true && dir.read() == original, "non-destructive import");
    auto saved = cfg::load_native(target);
    const auto& server = saved.at("server");
    require(saved.at("plugin").at("keep").is_null() && server.at("dispatch").at("regions")[0].at("extra") == true,
            "preserve imported extension data");
    require(server.at("runMode") == "DISPATCH_ONLY" && server.at("game").at("bindPort") == 12101
            && server.at("http").at("bindPort") == 18088, "preserve imported mode and ports");
    require(server.at("http").at("encryption").at("useEncryption") == false
            && server.at("http").at("bindAddress") == "127.0.0.1"
            && server.at("game").at("bindAddress") == "127.0.0.1", "convert legacy TLS to loopback only");
    require(cfg::inspect(dir.root, target, {}, true).at("ok") == true, "import passes native doctor");
    require(cfg::convert(dir.file, target, Mode::HYBRID).at("error") == "CONFIG_EXISTS"
            && cfg::load(target) == saved, "refuse to overwrite destination");
    require(cfg::convert(dir.file, dir.file).at("error") == "CONFIG_EXISTS" && dir.read() == original,
            "refuse to import in place");
    auto other = dir.root / "other.json";
    require(cfg::convert(dir.file, other, Mode::GAME_ONLY).at("ok") == true
            && cfg::load(other)["server"]["runMode"] == "GAME_ONLY", "override on import");
    for (auto bad : {"{version:19}", "{native:{}}", "{server:{http:{bindPort:70000}}}",
                     "{server:{dispatch:{regions:[{Name:'missing host'}]}}}", "{version:18,version:17}"}) {
        dir.write(bad);
        auto absent = dir.root / "absent.json";
        require(cfg::convert(dir.file, absent).at("error") == "CONFIG_INVALID"
                && !fs::exists(absent) && dir.read() == bad, "reject invalid import");
    }
}

void invalid_documents() {
    Sandbox dir;
    for (auto bad : {"", "{", "null", "[]", "{version:null}", "{version:-1}", "{version:2147483648}",
                     "{version:18.1}", "{version:17.0000000000000000000001}", "{version:true}", "{version:18}{}",
                     R"({"version":18,"ver\u0073ion":17})", "{plugin:{x:1,x:2}}",
                     "{server:{game:{gameOptions:{questOptions:false,questing:true}}}}"}) {
        dir.write(bad);
        require(has(dir.inspect(false), "CONFIG_INVALID"), "reject ambiguous document");
        bool rejected = false;
        try {
            (void)cfg::load(dir.file);
        } catch (const std::runtime_error&) {
            rejected = true;
        }
        require(rejected && dir.read() == bad, "reject invalid migration");
    }
    dir.write("{version:99}");
    require(has(dir.inspect(false), "CONFIG_NEWER"), "future version");
    bool future = false;
    try {
        (void)cfg::load(dir.file);
    } catch (const std::runtime_error&) {
        future = true;
    }
    require(future && dir.read() == "{version:99}", "no downgrade");
    dir.write("{version:'18.0',server:{runMode:'hybrid'}}");
    require(has(dir.inspect(false, Mode::GAME_ONLY), "MODE_INVALID"), "override cannot hide invalid file mode");
    dir.write("{plugin:" + std::string(101, '[') + "1" + std::string(101, ']') + "}");
    require(has(dir.inspect(false), "CONFIG_INVALID"), "depth bound");
}

void diagnosis() {
    Sandbox dir;
    dir.write(R"({"version":99, "databaseInfo":{
        "server":{"connectionUri":"secret://bad","collection":""},"game":{"connectionUri":"mongodb://secret:secret@"}},
        "server":{"runMode":"DISPATCH_ONLY","http":{"bindPort":1111,"webConsole":{"enabled":true},
            "encryption":{"useEncryption":true,"keystore":"secret"}},
        "game":{"watchdog":{"databaseCheckIntervalSeconds":-1}},
        "threadPools":{"pools":{"secret":{"coreThreads":50,"maxThreads":2}}},
        "dispatch":{"regions":[null,{"Name":"","Ip":"","Port":65536}]}}})");
    auto report = dir.inspect();
    for (auto code : {"CONFIG_NEWER", "MONGO_URI", "MONGO_DATABASE", "KEYSTORE_MISSING", "CONSOLE_PASSWORD",
                      "PORT_CONFLICT", "PORT_RANGE", "REGION_HOST", "REGION_NAME", "REGION_INVALID",
                      "WATCHDOG_INTERVAL", "POOL_SIZE"}) require(has(report, code), code);
    require(report.dump().find("secret") == std::string::npos
            && cfg::format_report(report).find("secret") == std::string::npos, "redacted report");
    dir.write("{server:{http:{startImmediately:3,bindPort:1.5},game:null,dispatch:{regions:[]}}}");
    report = dir.inspect(true, Mode::DISPATCH_ONLY);
    for (auto code : {"EXPECTED_INTEGER", "EXPECTED_OBJECT", "EXPECTED_BOOLEAN", "REGIONS_REQUIRED"}) {
        require(has(report, code), code);
    }
    dir.write("{version:18,native:{database:'missing/db',metrics:1},server:{http:{bindAddress:'0.0.0.0',"
              "bindPort:22101}}}");
    report = dir.inspect();
    for (auto code : {"TLS_REQUIRED", "PORT_CONFLICT", "DATABASE_PATH", "EXPECTED_BOOLEAN"}) {
        require(has(report, code), code);
    }
    dir.write("{version:18,native:{workers:65,queueSize:0,sessionHours:721,rules:'missing.json'}}");
    report = dir.inspect();
    require(has(report, "RULES_FILE") && has(report, "NATIVE_RANGE") && report.at("findings").size() == 4,
            "native tuning limits");
    dir.write("{version:18,native:{},server:{http:{encryption:{useEncryption:true}}}}");
    require(has(dir.inspect(true, Mode::GAME_ONLY), "TLS_FILE"), "TLS requires PEM files for game too");
    dir.write("{version:18,native:{allowPlaintext:true},server:{http:{bindAddress:'0.0.0.0'}}}");
    require(dir.inspect(true, Mode::DISPATCH_ONLY).at("ok") == true, "explicit proxy opt-in");
}

void endpoints() {
    Sandbox dir;
    json data = {{"version", 18}};
    auto mongo = [&](const char* uri) {
        data["databaseInfo"]["game"]["connectionUri"] = uri;
        dir.write(data.dump());
        return !has(dir.inspect(), "MONGO_URI");
    };
    for (auto uri : {"mongodb://local:1,localhost:65535,[::1]:27017/db", "mongodb://mongo_service/",
                     "mongodb://user:p%40ss,word@host:27017", "mongodb://%2Ftmp%2Fmongodb-27017.sock",
                     "mongodb+srv://example.invalid/db?retryWrites=true"}) require(mongo(uri), "valid seed list");
    for (auto uri : {"mongodb://host:70000", "mongodb://host:0", "mongodb://host:", "mongodb://host:-1",
                     "mongodb://host:2147483648", "mongodb://host:abc", "mongodb://host:27017,second:70000",
                     "mongodb://host,,second", "mongodb://host,", "mongodb://[::1]:65536/", "mongodb://[::1",
                     "mongodb://::1:27017", "mongodb://:27017", "mongodb://host with spaces",
                     "mongodb+srv://host:27017", "mongodb+srv://one,two"}) require(!mongo(uri), "invalid seed list");
    auto ws = [&](const char* uri) {
        data["server"]["dispatch"]["dispatchUrl"] = uri;
        dir.write(data.dump());
        return !has(dir.inspect(true, Mode::GAME_ONLY), "DISPATCH_URL");
    };
    for (auto uri : {"ws://127.0.0.1:1111", "wss://[::1]/path?key=value", "ws://astaps-run"}) {
        require(ws(uri), "valid WebSocket URL");
    }
    for (auto uri : {"ws://:1111", "ws://localhost:0", "wss://localhost:70000", "ws://host:x", "ws://host:",
                     "ws://bad host/", "ws://host/#fragment", "http://host"}) require(!ws(uri), "invalid WebSocket");
}

void resources() {
    Sandbox dir;
    auto path = dir.root / "resources";
    require(has(cfg::inspect_resources(path), "RESOURCES_REQUIRED"), "missing directory");
    fs::create_directories(path / "ExcelBinOutput");
    fs::create_directories(path / "BinOutput");
    auto report = cfg::inspect_resources(path);
    require(report.at("ok") == true && has(report, "RESOURCES_OPTIONAL"), "optional assets");
    auto zip = dir.root / "bundle.ZIP";
    std::unique_ptr<archive, decltype(&archive_write_free)> writer(archive_write_new(), archive_write_free);
    require(writer && archive_write_set_format_zip(writer.get()) == ARCHIVE_OK
            && archive_write_open_filename(writer.get(), zip.string().c_str()) == ARCHIVE_OK, "create zip");
    for (auto name : {"BinOutput", "ExcelBinOutput", "Server", "ScriptSceneData"}) {
        std::unique_ptr<archive_entry, decltype(&archive_entry_free)> entry(archive_entry_new(), archive_entry_free);
        auto member = std::string("assets/release/") + name + "/one.json";
        archive_entry_set_pathname(entry.get(), member.c_str());
        archive_entry_set_filetype(entry.get(), AE_IFREG);
        archive_entry_set_size(entry.get(), 2);
        require(archive_write_header(writer.get(), entry.get()) == ARCHIVE_OK
                && archive_write_data(writer.get(), "{}", 2) == 2, "zip member");
    }
    require(archive_write_close(writer.get()) == ARCHIVE_OK, "finalize zip");
    dir.write("{version:18,folderStructure:{resources:'bundle.ZIP'}}");
    require(dir.inspect().at("findings").empty(), "wrapped zip");
    require(!fs::exists(dir.root / "assets") && fs::remove(zip), "no extraction or open handles");
    std::ofstream(zip) << "invalid";
    require(has(dir.inspect(), "RESOURCES_INVALID"), "corrupt ZIP");
}
} // namespace

int main() {
    try {
        initialize();
        migration();
        conversion();
        invalid_documents();
        diagnosis();
        endpoints();
        resources();
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "Configuration test failed: " << e.what() << '\n';
        return 1;
    }
}
