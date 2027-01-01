import std;
import probe.cli.args;

auto main(int argc, char** argv) -> int {
    std::vector<std::string> args;
    for (int index = 0; index < argc; ++index) {
        args.emplace_back(argv[index]);
    }
    return probe::cli::run(args);
}
