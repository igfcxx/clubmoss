#include "cli/report/report.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <limits>
#include <string>
#include <system_error>
#include <utility>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <unistd.h>
#endif

#include "cli/errors.hpp"

namespace clubmoss::cli {

namespace {

auto path_text(const std::filesystem::path& path) -> std::string {
    const std::u8string utf8 = path.u8string();
    return std::string(reinterpret_cast<const char*>(utf8.data()), utf8.size());
}

auto make_error(const std::filesystem::path& path, const std::string_view action, const std::string_view reason)
    -> CliError {
    std::string detail{action};
    detail += " '";
    detail += path_text(path);
    detail += "': ";
    detail += reason;
    return cli_error("report-unwritable", std::move(detail));
}

auto elapsed_text(const std::chrono::steady_clock::time_point start) -> std::string {
    const fp elapsed = std::chrono::duration<fp, std::milli>(std::chrono::steady_clock::now() - start).count();
    return format_cli_elapsed_field(elapsed);
}

#ifdef _WIN32

auto temp_name(const std::uint64_t serial) -> std::wstring {
    return L"clubmoss-report-" + std::to_wstring(GetCurrentProcessId()) + L"-" + std::to_wstring(serial) + L".tmp";
}

auto win32_reason(const DWORD code) -> std::string {
    return "Win32 error " + std::to_string(static_cast<unsigned long>(code));
}

auto write_all(const HANDLE handle, const char* data, const std::size_t size) -> DWORD {
    std::size_t offset = 0;
    while (offset < size) {
        const std::size_t remaining = size - offset;
        const DWORD chunk = static_cast<DWORD>(std::min<std::size_t>(
            remaining,
            static_cast<std::size_t>(std::numeric_limits<DWORD>::max())
        ));
        DWORD written = 0;
        if (WriteFile(handle, data + offset, chunk, &written, nullptr) == 0) {
            return GetLastError();
        }
        if (written == 0) {
            return ERROR_WRITE_FAULT;
        }
        offset += written;
    }
    return ERROR_SUCCESS;
}

struct TempFile {
    HANDLE handle{INVALID_HANDLE_VALUE};
    std::filesystem::path path{};

    ~TempFile() {
        if (handle != INVALID_HANDLE_VALUE) {
            CloseHandle(handle);
        }
        if (not path.empty()) {
            DeleteFileW(path.c_str());
        }
    }
};

auto write_file(
    const std::filesystem::path& destination,
    const ReportDocument& document,
    const std::chrono::steady_clock::time_point start
) -> std::expected<void, CliError> {
    const std::filesystem::path parent =
        destination.parent_path().empty() ? std::filesystem::path{L"."} : destination.parent_path();
    const DWORD parent_attributes = GetFileAttributesW(parent.c_str());
    if (parent_attributes == INVALID_FILE_ATTRIBUTES) {
        return std::unexpected(make_error(
            parent,
            "report destination directory is unavailable",
            win32_reason(GetLastError())
        ));
    }
    if ((parent_attributes & FILE_ATTRIBUTE_DIRECTORY) == 0) {
        return std::unexpected(make_error(parent, "report destination parent is not a directory", "not a directory"));
    }
    const DWORD destination_attributes = GetFileAttributesW(destination.c_str());
    if (destination_attributes != INVALID_FILE_ATTRIBUTES
        and (destination_attributes & FILE_ATTRIBUTE_DIRECTORY) != 0) {
        return std::unexpected(make_error(destination, "report destination is a directory", "is a directory"));
    }
    if (destination.filename().empty()) {
        return std::unexpected(make_error(destination, "report destination has no file name", "invalid path"));
    }

    static std::atomic<std::uint64_t> serial{0};
    HANDLE handle = INVALID_HANDLE_VALUE;
    std::filesystem::path temp_path;
    DWORD last_error = ERROR_SUCCESS;
    for (int attempt = 0; attempt < 1024; ++attempt) {
        const std::uint64_t value = serial.fetch_add(1, std::memory_order_relaxed);
        std::filesystem::path candidate = parent / temp_name(value);
        handle = CreateFileW(
            candidate.c_str(),
            GENERIC_WRITE,
            0,
            nullptr,
            CREATE_NEW,
            FILE_ATTRIBUTE_NORMAL,
            nullptr
        );
        if (handle != INVALID_HANDLE_VALUE) {
            temp_path = std::move(candidate);
            last_error = ERROR_SUCCESS;
            break;
        }
        last_error = GetLastError();
        if (last_error != ERROR_FILE_EXISTS and last_error != ERROR_ALREADY_EXISTS) {
            return std::unexpected(make_error(
                candidate,
                "cannot create report temp file in",
                win32_reason(last_error)
            ));
        }
    }
    if (handle == INVALID_HANDLE_VALUE) {
        return std::unexpected(make_error(
            parent,
            "cannot allocate a unique report temp file",
            win32_reason(last_error)
        ));
    }

    TempFile temp{.handle = handle, .path = std::move(temp_path)};
    DWORD error = write_all(temp.handle, document.text.data(), document.text.size());
    if (error != ERROR_SUCCESS) {
        return std::unexpected(make_error(temp.path, "cannot write report temp file", win32_reason(error)));
    }
    if (FlushFileBuffers(temp.handle) == 0) {
        error = GetLastError();
        return std::unexpected(make_error(temp.path, "cannot flush report temp file", win32_reason(error)));
    }

    LARGE_INTEGER offset{};
    offset.QuadPart = static_cast<LONGLONG>(document.cli_elapsed_offset);
    if (SetFilePointerEx(temp.handle, offset, nullptr, FILE_BEGIN) == 0) {
        error = GetLastError();
        return std::unexpected(make_error(temp.path, "cannot seek to the elapsed field in", win32_reason(error)));
    }
    // Acceptance boundary: sample after the complete body is written and flushed. Patching this
    // self-referential field, the final flush, close, and atomic replace happen afterward.
    const std::string elapsed = elapsed_text(start);
    error = write_all(temp.handle, elapsed.data(), elapsed.size());
    if (error != ERROR_SUCCESS) {
        return std::unexpected(make_error(temp.path, "cannot write the elapsed field in", win32_reason(error)));
    }
    if (FlushFileBuffers(temp.handle) == 0) {
        error = GetLastError();
        return std::unexpected(make_error(temp.path, "cannot flush the elapsed field in", win32_reason(error)));
    }
    if (CloseHandle(temp.handle) == 0) {
        error = GetLastError();
        temp.handle = INVALID_HANDLE_VALUE;
        return std::unexpected(make_error(temp.path, "cannot close report temp file", win32_reason(error)));
    }
    temp.handle = INVALID_HANDLE_VALUE;
    if (MoveFileExW(temp.path.c_str(), destination.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) == 0) {
        error = GetLastError();
        return std::unexpected(make_error(
            destination,
            "cannot replace report destination atomically",
            win32_reason(error)
        ));
    }
    temp.path.clear();
    return {};
}

#else

auto errno_reason(const int error) -> std::string {
    return std::string{std::strerror(error)} + " (errno " + std::to_string(error) + ")";
}

auto write_all(const int descriptor, const char* data, const std::size_t size) -> int {
    std::size_t offset = 0;
    while (offset < size) {
        const ssize_t written = ::write(descriptor, data + offset, size - offset);
        if (written < 0) {
            if (errno == EINTR) {
                continue;
            }
            return errno;
        }
        if (written == 0) {
            return EIO;
        }
        offset += static_cast<std::size_t>(written);
    }
    return 0;
}

auto write_at(const int descriptor, const char* data, const std::size_t size, const std::size_t offset) -> int {
    std::size_t written_total = 0;
    while (written_total < size) {
        const ssize_t written = ::pwrite(
            descriptor,
            data + written_total,
            size - written_total,
            static_cast<off_t>(offset + written_total)
        );
        if (written < 0) {
            if (errno == EINTR) {
                continue;
            }
            return errno;
        }
        if (written == 0) {
            return EIO;
        }
        written_total += static_cast<std::size_t>(written);
    }
    return 0;
}

struct TempFile {
    int descriptor{-1};
    std::filesystem::path path{};

    ~TempFile() {
        if (descriptor >= 0) {
            ::close(descriptor);
        }
        if (not path.empty()) {
            ::unlink(path.c_str());
        }
    }
};

auto write_file(
    const std::filesystem::path& destination,
    const ReportDocument& document,
    const std::chrono::steady_clock::time_point start
) -> std::expected<void, CliError> {
    const std::filesystem::path parent =
        destination.parent_path().empty() ? std::filesystem::path{"."} : destination.parent_path();
    std::error_code status_error;
    if (not std::filesystem::is_directory(parent, status_error)) {
        return std::unexpected(make_error(
            parent,
            "report destination directory is unavailable",
            status_error.message()
        ));
    }
    if (std::filesystem::is_directory(destination, status_error)) {
        return std::unexpected(make_error(destination, "report destination is a directory", "is a directory"));
    }
    if (destination.filename().empty()) {
        return std::unexpected(make_error(destination, "report destination has no file name", "invalid path"));
    }

    static std::atomic<std::uint64_t> serial{0};
    int descriptor = -1;
    std::filesystem::path temp_path;
    int last_error = 0;
    for (int attempt = 0; attempt < 1024; ++attempt) {
        const std::uint64_t value = serial.fetch_add(1, std::memory_order_relaxed);
        const std::string name = "clubmoss-report-" + std::to_string(::getpid()) + "-" + std::to_string(value) + ".tmp";
        std::filesystem::path candidate = parent / name;
        descriptor = ::open(candidate.c_str(), O_WRONLY | O_CREAT | O_EXCL, 0600);
        if (descriptor >= 0) {
            temp_path = std::move(candidate);
            last_error = 0;
            break;
        }
        last_error = errno;
        if (last_error != EEXIST) {
            return std::unexpected(make_error(
                candidate,
                "cannot create report temp file in",
                errno_reason(last_error)
            ));
        }
    }
    if (descriptor < 0) {
        return std::unexpected(make_error(
            parent,
            "cannot allocate a unique report temp file",
            errno_reason(last_error)
        ));
    }

    TempFile temp{.descriptor = descriptor, .path = std::move(temp_path)};
    int error = write_all(temp.descriptor, document.text.data(), document.text.size());
    if (error != 0) {
        return std::unexpected(make_error(temp.path, "cannot write report temp file", errno_reason(error)));
    }
    if (::fsync(temp.descriptor) != 0) {
        error = errno;
        return std::unexpected(make_error(temp.path, "cannot flush report temp file", errno_reason(error)));
    }
    // Acceptance boundary: sample after the complete body is written and flushed. Patching this
    // self-referential field, the final flush, close, and atomic replace happen afterward.
    const std::string elapsed = elapsed_text(start);
    error = write_at(temp.descriptor, elapsed.data(), elapsed.size(), document.cli_elapsed_offset);
    if (error != 0) {
        return std::unexpected(make_error(temp.path, "cannot write the elapsed field in", errno_reason(error)));
    }
    if (::fsync(temp.descriptor) != 0) {
        error = errno;
        return std::unexpected(make_error(temp.path, "cannot flush the elapsed field in", errno_reason(error)));
    }
    if (::close(temp.descriptor) != 0) {
        error = errno;
        temp.descriptor = -1;
        return std::unexpected(make_error(temp.path, "cannot close report temp file", errno_reason(error)));
    }
    temp.descriptor = -1;
    if (::rename(temp.path.c_str(), destination.c_str()) != 0) {
        error = errno;
        return std::unexpected(make_error(
            destination,
            "cannot replace report destination atomically",
            errno_reason(error)
        ));
    }
    temp.path.clear();
    return {};
}

#endif

} // anonymous namespace

auto write_report_atomically(
    const std::filesystem::path& destination,
    const ReportDocument& document,
    const std::chrono::steady_clock::time_point start
) -> std::expected<void, CliError> {
    if (document.cli_elapsed_offset + CLI_ELAPSED_FIELD_WIDTH > document.text.size()) {
        return std::unexpected(cli_error("internal-error", "report document has no elapsed field"));
    }
    return write_file(destination, document, start);
}

} // namespace clubmoss::cli
