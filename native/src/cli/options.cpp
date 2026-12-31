#include <io/xiaohua/cli/command.hpp>
#include <set>

namespace io::xiaohua::cli {
Options parse(const std::vector<std::string>& args) {
    Options options;
    std::set<std::string> used;
    bool explicit_action = false;
    auto action = [&](Action next) {
        if (explicit_action) throw UsageError{};
        explicit_action = true;
        options.action = next;
    };
    auto mode = [&](std::string_view value) {
        if (options.mode) throw UsageError{};
        options.mode = configuration::parse_mode(value);
        if (!options.mode) throw UsageError{};
    };
    bool positional = false;
    for (std::size_t i = 0; i < args.size(); ++i) {
        const auto& arg = args[i];
        if (!positional && arg == "--") { positional = true; continue; }
        if (arg.empty()) throw UsageError{};
        if (positional || arg.front() != '-') {
            if (options.words.empty()) action(Action::command);
            options.words.push_back(arg);
            continue;
        }
        auto equal = arg.find('=');
        const auto key = arg.substr(0, equal);
        if (!used.insert(key).second) throw UsageError{};
        if (key == "--config" || key == "--root" || key == "--mode" || key == "--import-config" ||
            key == "--game-host" || key == "--ca-file") {
            std::string value;
            if (equal != arg.npos) value = arg.substr(equal + 1);
            else if (++i < args.size() && !args[i].starts_with('-')) value = args[i];
            if (value.empty() || value.find('\0') != value.npos) throw UsageError{};
            const std::filesystem::path path(std::u8string(value.begin(), value.end()));
            if (key == "--config") {
                options.config = path;
                options.explicit_config = true;
            }
            if (key == "--ca-file") options.ca_file = path;
            if (key == "--game-host") options.game_host = value;
            if (key == "--root") options.root = path;
            if (key == "--mode") mode(value);
            if (key == "--import-config") {
                action(Action::convert);
                options.source = path;
            }
        } else if (equal != arg.npos) throw UsageError{};
        else if (arg == "--init-config") action(Action::initialize);
        else if (arg == "--doctor") action(Action::doctor);
        else if (arg == "--plan") action(Action::plan);
        else if (arg == "--version" || arg == "-v" || arg == "-version") action(Action::version);
        else if (arg == "--help" || arg == "-h" || arg == "-help") action(Action::help);
        else if (arg == "-dispatch") mode("DISPATCH_ONLY");
        else if (arg == "-game") mode("GAME_ONLY");
        else if (arg == "--json") options.json = true;
        else if (arg == "--metrics") options.metrics = true;
        else if (arg == "--include-mail") options.include_mail = true;
        else if (arg == "--include-progress") options.include_progress = true;
        else if (arg != "-noconsole" && arg != "--no-console") throw UsageError{};
    }
    if (options.words == std::vector<std::string>{"serve"}) {
        options.words.clear();
        options.action = Action::serve;
    }
    if ((options.metrics || used.contains("-noconsole") || used.contains("--no-console")) &&
        options.action != Action::serve) throw UsageError{};
    if (options.action == Action::serve && options.json) throw UsageError{};
    if ((options.include_mail || options.include_progress) &&
        (options.words.empty() || options.words.front() != "migrate")) throw UsageError{};
    if (options.include_progress && !options.explicit_config) throw UsageError{};
    const bool joining = !options.words.empty() && options.words.front() == "join";
    if (joining && !options.game_host.empty()) throw UsageError{};
    if (!joining && (!options.ca_file.empty() || !options.game_host.empty()) &&
        (options.words.size() != 8 || (options.words[0] != "play" && options.words[0] != "probe") ||
         options.words[7] != "https")) throw UsageError{};
    if (options.action == Action::command) {
        auto& w = options.words;
        auto n = w.size();
        bool valid = false;
        if (w[0] == "account" && n >= 2) {
            valid = (w[1] == "list" && n <= 4) || (w[1] == "create" && (n == 3 || n == 4)) ||
                    ((w[1] == "show" || w[1] == "enable" || w[1] == "disable" || w[1] == "resetpassword") && n == 3);
        } else if (joining) {
            valid = used.contains("--root") && !options.mode && (n == 3 || n == 4) &&
                    (w[1] == "CN" || w[1] == "OS");
        } else if (w[0] == "demo") {
            valid = n == 2 && used.contains("--root") && !options.explicit_config && !options.mode;
        } else if (w[0] == "player" && n >= 2) {
            valid = (w[1] == "show" && n == 3) || (w[1] == "apply" && n == 4);
        } else if (w[0] == "give" || w[0] == "take") valid = n == 3 || n == 4;
        else if (w[0] == "protocol" && n >= 2) {
            valid = ((w[1] == "verify" || w[1] == "list" || w[1] == "handlers") && n == 2) ||
                    ((w[1] == "show" || w[1] == "encode" || w[1] == "decode") && n == 3);
        } else if (w[0] == "table" || w[0] == "migrate") valid = n == 2 || n == 3;
        else if (w[0] == "probe" || w[0] == "play")
            valid = n == 7 || (n == 8 && (w[7] == "http" || w[7] == "kcp" || w[7] == "https"));
        else if (w[0] == "kcp-ping") valid = n <= 2;
        else if (w[0] == "kcp-packet" || w[0] == "kcp-stream") valid = n == 2;
        else if (w[0] == "backup" || w[0] == "verify-backup") valid = n == 2;
        else if (w[0] == "restore") valid = n == 3;
        else if (w[0] == "check-db") valid = n == 1;
        else if (w[0] == "journal") valid = n == 2 && (w[1] == "status" || w[1] == "wal" || w[1] == "delete");
        if (!valid) throw UsageError{};
    }
    return options;
}
} // namespace io::xiaohua::cli
