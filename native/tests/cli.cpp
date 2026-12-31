#include <io/xiaohua/cli/command.hpp>
#include <stdexcept>

using namespace io::xiaohua::cli;
int main() {
    using Mode = io::xiaohua::configuration::Mode;
    auto check = [](bool ok) { if (!ok) throw std::runtime_error("command parsing failed"); };
    check(parse({"probe", "OS", "local", "127.0.0.1", "8088", "22101", "test"}).words.size() == 7);
    check(parse({"probe", "CN", "local", "127.0.0.1", "8088", "22101", "test", "kcp"}).words.size() == 8);
    check(parse({"play", "OS", "local", "127.0.0.1", "8088", "22101", "test"}).words.size() == 7);
    check(parse({"play", "CN", "local", "127.0.0.1", "8088", "22101", "test", "kcp"}).words.size() == 8);
    check(parse({"--root=demo", "join", "CN", "local-user"}).words.size() == 3);
    check(parse({"join", "OS", "local-user", "west", "--root=demo", "--ca-file=test.pem"}).ca_file == "test.pem");
    const auto encrypted = parse({"probe", "OS", "remote", "example.test", "8088", "22101", "demo",
                                  "https", "--game-host", "game.example.test", "--ca-file=roots.pem"});
    check(encrypted.game_host == "game.example.test" && encrypted.ca_file == "roots.pem");
    check(parse({"kcp-stream","22101"}).words.size() == 2);
    check(parse({}).action == Action::serve);
    check(parse({"serve","--metrics"}).metrics);
    check(parse({"-dispatch","-noconsole"}).mode == Mode::DISPATCH_ONLY);
    check(parse({"--mode=game_only","--init-config"}).mode == Mode::GAME_ONLY);
    auto custom = parse({"--doctor","--config","用户名.json","--root=/srv/asta","--json"});
    check(custom.json && custom.config == std::filesystem::path(u8"用户名.json") && custom.root == "/srv/asta");
    check(!parse({"migrate", "export"}).explicit_config);
    check(parse({"migrate", "export", "--config=config.json"}).explicit_config);
    check(!parse({"migrate", "export"}).include_mail);
    check(parse({"--include-mail", "migrate", "export", "new.db"}).include_mail);
    check(parse({"--config", "test.json", "migrate", "export", "--include-progress"}).include_progress);
    auto convert = parse({"--import-config=old.json","--config=new.json"});
    check(convert.source == "old.json" && convert.action == Action::convert);
    auto cmd = parse({"--root","some path","account","create","student","7000","--json"});
    check(cmd.words.size() == 4 && cmd.words[1] == "create" && cmd.json);
    for (const auto& bad : std::vector<std::vector<std::string>>{
            {"probe", "CN", "local", "127.0.0.1", "8088", "22101", "test", "kcp", "--ca-file=x"},
            {"play", "CN", "local", "127.0.0.1", "8088", "22101", "test", "http", "--game-host=x"},
            {"--ca-file", "file.pem", "serve"}, {"--game-host", "example.test", "account", "list"},
            {"join", "CN", "user"}, {"--root=demo", "join"}, {"--root=demo", "join", "OS"},
            {"--root=demo", "join", "other", "user"}, {"--root=demo", "join", "CN", "user", "east", "extra"},
            {"--root=demo", "join", "CN", "user", "--mode=HYBRID"},
            {"--root=demo", "join", "CN", "user", "--game-host=127.0.0.1"},
            {"probe"}, {"probe", "CN", "local", "127.0.0.1", "8088", "22101"},
            {"probe", "OS", "local", "127.0.0.1", "8088", "22101", "test", "unknown"},
            {"play"}, {"play", "CN", "local", "127.0.0.1", "8088", "22101"},
            {"play", "OS", "local", "127.0.0.1", "8088", "22101", "test", "password"},
            {"--init-config","--plan"},{"--doctr"},{"--config"},{"--mode=console"},{"-game","-dispatch"},
            {"migrate", "export", "--include-progress"}, {"--include-progress", "--config=x", "serve"},
            {"--config=x", "--include-progress", "migrate", "export", "--include-progress"},
            {"--include-mail"}, {"--include-mail","serve"}, {"--include-mail","account","list"},
            {"--include-mail","migrate","--include-mail","export"},{"migrate","export","--include-mail=true"},
            {"--root=first","--root=second"},{"--json"},{"--doctor","--metrics"},{"--help","serve"},
            {"--mode=HYBRID","--mode=DISPATCH_ONLY"},{"--root","--doctor"},{"--config="},
            {"--doctor=help"},{"--init-config","--version"},{"account","create"},{"protocol","verify","ignored"},
            {"player","apply","1"},{"demo","user"},{"--root=example","demo"},{"--root=example","--config=other","demo","x"},{"backup"},{"journal"},{"journal","off"},{"journal","wal","now"},{"migrate"},{"account","show","1","2"},{"serve","more"}}) {
        try { parse(bad); } catch (const UsageError&) { continue; }
        throw std::runtime_error("accepted malformed command");
    }
}
