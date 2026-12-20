#pragma once

#include <doctest.h>

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

namespace clubmoss::testing {

struct CliResult {
    int exit_code{-1};
    std::string stdout_text;
    std::string stderr_text;
};

inline auto executable_path() -> std::filesystem::path {
    std::vector<wchar_t> buffer(32768);
    const DWORD length = GetModuleFileNameW(nullptr, buffer.data(), static_cast<DWORD>(buffer.size()));
    if (length == 0 or length == buffer.size()) {
        throw std::runtime_error("cannot resolve the test executable path");
    }
    return std::filesystem::path{std::wstring{buffer.data(), length}};
}

/// Workspace-local scratch root. The test sandbox may deny access to the system temp
/// directory, so every process-local temporary file lives under the test binary's build tree.
inline auto temp_root() -> const std::filesystem::path& {
    static const std::filesystem::path root = [] {
        const std::filesystem::path path = executable_path().parent_path() / L"e2e-tmp";
        std::error_code error;
        std::filesystem::create_directories(path, error);
        if (error) {
            throw std::runtime_error("cannot create the workspace-local test temp root");
        }
        return path;
    }();
    return root;
}

inline auto cli_executable() -> std::filesystem::path {
    return executable_path().parent_path() / L"clubmoss.exe";
}

inline auto read_text_file(const std::filesystem::path& path) -> std::string {
    std::ifstream input{path, std::ios::binary};
    if (not input) {
        throw std::runtime_error("cannot open test input file");
    }
    return std::string{std::istreambuf_iterator<char>{input}, std::istreambuf_iterator<char>{}};
}

inline auto write_text_file(const std::filesystem::path& path, const std::string_view text) -> void {
    std::ofstream output{path, std::ios::binary | std::ios::trunc};
    if (not output) {
        throw std::runtime_error("cannot open test output file");
    }
    output.write(text.data(), static_cast<std::streamsize>(text.size()));
    if (not output) {
        throw std::runtime_error("cannot write test file");
    }
}

inline auto make_temp_directory() -> std::filesystem::path {
    static unsigned counter = 0;
    const std::filesystem::path path = temp_root()
        / ("clubmoss-e2e-" + std::to_string(GetCurrentProcessId()) + "-" + std::to_string(counter++));
    std::error_code error;
    std::filesystem::create_directories(path, error);
    if (error) {
        throw std::runtime_error("cannot create a test temp directory");
    }
    return path;
}

class TempDirectory {
public:
    TempDirectory() : path_{make_temp_directory()} {}

    ~TempDirectory() {
        std::error_code ignored;
        std::filesystem::remove_all(path_, ignored);
    }

    TempDirectory(const TempDirectory&) = delete;
    auto operator=(const TempDirectory&) -> TempDirectory& = delete;
    TempDirectory(TempDirectory&&) = delete;
    auto operator=(TempDirectory&&) -> TempDirectory& = delete;

    auto path() const -> const std::filesystem::path& {
        return path_;
    }

private:
    std::filesystem::path path_;
};

inline auto quote_windows_argument(const std::wstring_view argument) -> std::wstring {
    std::wstring quoted{L"\""};
    std::size_t backslashes = 0;
    for (const wchar_t character : argument) {
        if (character == L'\\') {
            ++backslashes;
        } else if (character == L'"') {
            quoted.append(backslashes * 2 + 1, L'\\');
            quoted.push_back(L'"');
            backslashes = 0;
        } else {
            quoted.append(backslashes, L'\\');
            backslashes = 0;
            quoted.push_back(character);
        }
    }
    quoted.append(backslashes * 2, L'\\');
    quoted.push_back(L'"');
    return quoted;
}

inline auto create_capture_file(wchar_t (&path)[MAX_PATH]) -> HANDLE {
    const std::wstring directory = temp_root().wstring();
    if (directory.size() >= MAX_PATH
        or GetTempFileNameW(directory.c_str(), L"clm", 0, path) == 0) {
        throw std::runtime_error("cannot create a capture file");
    }
    const HANDLE handle = CreateFileW(
        path,
        GENERIC_READ | GENERIC_WRITE,
        FILE_SHARE_READ | FILE_SHARE_WRITE,
        nullptr,
        OPEN_EXISTING,
        FILE_ATTRIBUTE_TEMPORARY,
        nullptr
    );
    if (handle == INVALID_HANDLE_VALUE) {
        DeleteFileW(path);
        throw std::runtime_error("cannot open a capture file");
    }
    SetHandleInformation(handle, HANDLE_FLAG_INHERIT, HANDLE_FLAG_INHERIT);
    return handle;
}

inline auto run_cli(const std::vector<std::wstring>& arguments) -> CliResult {
    std::wstring command_line = quote_windows_argument(cli_executable().wstring());
    for (const std::wstring& argument : arguments) {
        command_line.push_back(L' ');
        command_line += quote_windows_argument(argument);
    }

    wchar_t stdout_path[MAX_PATH]{};
    wchar_t stderr_path[MAX_PATH]{};
    const HANDLE stdout_handle = create_capture_file(stdout_path);
    HANDLE stderr_handle = INVALID_HANDLE_VALUE;
    try {
        stderr_handle = create_capture_file(stderr_path);
    } catch (...) {
        CloseHandle(stdout_handle);
        DeleteFileW(stdout_path);
        throw;
    }

    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    startup.dwFlags = STARTF_USESTDHANDLES;
    startup.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
    startup.hStdOutput = stdout_handle;
    startup.hStdError = stderr_handle;
    PROCESS_INFORMATION process{};
    const BOOL created = CreateProcessW(
        nullptr,
        command_line.data(),
        nullptr,
        nullptr,
        TRUE,
        CREATE_NO_WINDOW,
        nullptr,
        nullptr,
        &startup,
        &process
    );
    if (not created) {
        CloseHandle(stdout_handle);
        CloseHandle(stderr_handle);
        DeleteFileW(stdout_path);
        DeleteFileW(stderr_path);
        throw std::runtime_error("cannot start clubmoss");
    }

    const DWORD wait_result = WaitForSingleObject(process.hProcess, 60000);
    int exit_code = -2;
    if (wait_result == WAIT_OBJECT_0) {
        DWORD code = 0;
        if (GetExitCodeProcess(process.hProcess, &code) != 0) {
            exit_code = static_cast<int>(code);
        }
    } else {
        TerminateProcess(process.hProcess, 2);
        WaitForSingleObject(process.hProcess, 1000);
    }
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
    CloseHandle(stdout_handle);
    CloseHandle(stderr_handle);

    CliResult result;
    result.exit_code = exit_code;
    std::ifstream stdout_input{std::filesystem::path{stdout_path}, std::ios::binary};
    result.stdout_text.assign(
        std::istreambuf_iterator<char>{stdout_input},
        std::istreambuf_iterator<char>{}
    );
    std::ifstream stderr_input{std::filesystem::path{stderr_path}, std::ios::binary};
    result.stderr_text.assign(
        std::istreambuf_iterator<char>{stderr_input},
        std::istreambuf_iterator<char>{}
    );
    for (std::string* text : {&result.stdout_text, &result.stderr_text}) {
        for (std::size_t position = text->find("\r\n"); position != std::string::npos;
             position = text->find("\r\n", position)) {
            text->erase(position, 1);
        }
    }
    DeleteFileW(stdout_path);
    DeleteFileW(stderr_path);
    return result;
}

} // namespace clubmoss::testing
