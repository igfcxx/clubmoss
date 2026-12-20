#pragma once

#include <chrono>
#include <cstddef>
#include <expected>
#include <filesystem>
#include <string>

#include "cli/args/args.hpp"
#include "cli/errors.hpp"
#include "core/digest.hpp"
#include "core/run.hpp"

namespace clubmoss::cli {

/// Fixed byte width reserved for the CLI elapsed field so it can be patched in the temp file
/// after the complete report body has been written.
inline constexpr std::size_t CLI_ELAPSED_FIELD_WIDTH = 32;

/// Adapter-owned facts that are not part of the core `RunResult`.
struct ReportContext {
    std::string config_path{};
    std::string features_path{};
    Digest256 config_sha256{};
    Digest256 features_sha256{};
    SearchOptionSources sources{};
};

struct ReportDocument {
    std::string text;
    std::size_t cli_elapsed_offset{};
};

/// Serializes `result` and `context` into the stable `format_version = 1` TOML layout.
/// `cli_elapsed_ms` holds a valid fixed-width placeholder until the writer patches it.
[[nodiscard]] auto build_report(const RunResult& result, const ReportContext& context) -> ReportDocument;

/// Formats a nonnegative millisecond value as a right-aligned fixed-width TOML float field.
[[nodiscard]] auto format_cli_elapsed_field(fp elapsed_ms) -> std::string;

/// Writes the report to a unique temp file in the destination directory and flushes the complete
/// body. Samples elapsed time there, then patches that field, flushes/closes the file, and replaces
/// the destination atomically. The patch, final flush, close, and replace are excluded from the
/// sampled value (lead-approved acceptance boundary for this self-measurement). On failure the
/// destination is untouched and the temp file is removed.
[[nodiscard]] auto write_report_atomically(
    const std::filesystem::path& destination,
    const ReportDocument& document,
    std::chrono::steady_clock::time_point start
) -> std::expected<void, CliError>;

} // namespace clubmoss::cli
