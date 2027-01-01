export module probe.cli.args;

import std;

export namespace probe::cli {

auto run(const std::vector<std::string>& args) -> int {
    if (args.size() > 1 && args[1] == "--version") {
        std::println("probe-cli 1.0");
        return 0;
    }
    std::println("probe-cli: no command");
    return 2;
}

}
