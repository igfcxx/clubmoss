#include <doctest.h>
#include <windows.h>

#include <cstdlib>

import std;
import probe.cli.args;

namespace {

auto test_executable() -> std::filesystem::path {
    std::vector<wchar_t> buffer(32768);
    const DWORD length = GetModuleFileNameW(nullptr, buffer.data(), static_cast<DWORD>(buffer.size()));
    return std::filesystem::path{std::wstring{buffer.data(), length}};
}

auto cli_executable() -> std::filesystem::path {
    return test_executable().parent_path() / L"probe_cli.exe";
}

}

TEST_CASE("e2e test calls the linked CLI support module directly") {
    CHECK(probe::cli::run({"probe_cli", "--version"}) == 0);
}

TEST_CASE("the CLI executable sits next to the e2e test and launches") {
    const std::filesystem::path exe = cli_executable();
    REQUIRE(std::filesystem::exists(exe));
    const std::string command = "\"" + exe.string() + "\" --version";
    CHECK(std::system(command.c_str()) == 0);
}
