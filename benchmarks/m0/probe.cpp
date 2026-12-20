// Benchmark-only stage probe for M0. It links unmodified core and CLI adapter sources and times
// existing calls around one complete workload. It is not a product target and its absolute
// timings are supporting stage attribution only; the release CLI is the primary measurement.

#include <chrono>
#include <cstdint>
#include <exception>
#include <expected>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <limits>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

#include "cli/args/args.hpp"
#include "cli/errors.hpp"
#include "cli/io/decoders.hpp"
#include "cli/io/toml.hpp"
#include "cli/report/report.hpp"
#include "core/digest.hpp"
#include "core/errors.hpp"
#include "core/run.hpp"
#include "core/search.hpp"

namespace {

using namespace clubmoss;
using namespace clubmoss::cli;

using ProbeClock = std::chrono::steady_clock;

auto elapsed_ms(ProbeClock::time_point begin, ProbeClock::time_point end) -> double {
    return std::chrono::duration<double, std::milli>(end - begin).count();
}

/// Mirrors the CLI's local UTF-8-to-native path adapter without moving production code.
auto path_from_utf8(const std::string& text) -> std::filesystem::path {
#ifdef _WIN32
    if (text.empty()) {
        return {};
    }
    if (text.size() > static_cast<std::size_t>(std::numeric_limits<int>::max())) {
        throw std::runtime_error("path argument is too long");
    }
    const int utf8_length = static_cast<int>(text.size());
    const int length = MultiByteToWideChar(
        CP_UTF8,
        MB_ERR_INVALID_CHARS,
        text.data(),
        utf8_length,
        nullptr,
        0
    );
    if (length <= 0) {
        throw std::runtime_error("path argument is not valid UTF-8");
    }
    std::wstring wide(static_cast<std::size_t>(length), L'\0');
    if (MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(), utf8_length, wide.data(), length) != length) {
        throw std::runtime_error("path argument is not valid UTF-8");
    }
    return std::filesystem::path{wide};
#else
    return std::filesystem::path{text};
#endif
}

auto positive_elapsed_ms(ProbeClock::time_point begin, ProbeClock::time_point end) -> double {
    const double value = elapsed_ms(begin, end);
    return value < 0.0 ? 0.0 : value;
}

/// Mirrors the local `read_file` helper in `src/cli/main.cpp`.
auto read_file(const std::string& path) -> std::optional<std::string> {
    std::ifstream input(path_from_utf8(path), std::ios::binary);
    if (not input) {
        return std::nullopt;
    }
    std::ostringstream contents;
    contents << input.rdbuf();
    if (input.bad()) {
        return std::nullopt;
    }
    return contents.str();
}

/// Mirrors the CLI's time-limit hook setup. The M0 workload omits the limit, so hooks stay empty.
auto make_search_hooks(const SearchParams& params) -> RunHooks {
    RunHooks hooks{};
    if (params.time_limit_ms.has_value()) {
        hooks.monotonic_clock_ms = []() -> fp {
            const auto elapsed = ProbeClock::now().time_since_epoch();
            return std::chrono::duration_cast<std::chrono::duration<fp, std::milli>>(elapsed).count();
        };
    }
    return hooks;
}

template <typename T>
auto append_number(std::ostream& out, bool& first, const char* key, T value) -> void {
    if (not first) {
        out << ',';
    }
    first = false;
    out << '"' << key << "\":" << value;
}

struct ProbeMeasurements {
    double arg_parse_ms{};
    double config_read_ms{};
    double features_read_ms{};
    double config_hash_ms{};
    double features_hash_ms{};
    double config_parse_ms{};
    double features_parse_ms{};
    double config_decode_ms{};
    double features_decode_ms{};
    double run_call_ms{};
    double report_build_ms{};
    double report_write_ms{};
    double probe_total_ms{};
    std::size_t config_bytes{};
    std::size_t features_bytes{};
    std::size_t report_text_bytes{};
};

auto print_result(const ProbeMeasurements& measurements, const RunStats& stats) -> void {
    std::ostringstream out;
    out << std::setprecision(17);
    bool first = true;
    out << '{';
    append_number(out, first, "probe_schema", 1);
    append_number(out, first, "arg_parse_ms", measurements.arg_parse_ms);
    append_number(out, first, "config_read_ms", measurements.config_read_ms);
    append_number(out, first, "features_read_ms", measurements.features_read_ms);
    append_number(out, first, "config_hash_ms", measurements.config_hash_ms);
    append_number(out, first, "features_hash_ms", measurements.features_hash_ms);
    append_number(out, first, "config_parse_ms", measurements.config_parse_ms);
    append_number(out, first, "features_parse_ms", measurements.features_parse_ms);
    append_number(out, first, "config_decode_ms", measurements.config_decode_ms);
    append_number(out, first, "features_decode_ms", measurements.features_decode_ms);
    append_number(out, first, "run_call_ms", measurements.run_call_ms);
    append_number(out, first, "report_build_ms", measurements.report_build_ms);
    append_number(out, first, "report_write_ms", measurements.report_write_ms);
    append_number(out, first, "probe_total_ms", measurements.probe_total_ms);
    append_number(out, first, "config_bytes", measurements.config_bytes);
    append_number(out, first, "features_bytes", measurements.features_bytes);
    append_number(out, first, "report_text_bytes", measurements.report_text_bytes);
    append_number(out, first, "calibration_evaluations", stats.calibration_evaluations);
    append_number(out, first, "search_evaluations", stats.search_evaluations);
    if (not first) {
        out << ',';
    }
    out << "\"run_stats\":{";
    bool nested_first = true;
    append_number(out, nested_first, "validation_problem_ms", stats.validation_problem_ms);
    append_number(out, nested_first, "calibration_ms", stats.calibration_ms);
    append_number(out, nested_first, "baseline_ms", stats.baseline_ms);
    append_number(out, nested_first, "search_ms", stats.search_ms);
    append_number(out, nested_first, "ranking_finalization_ms", stats.ranking_finalization_ms);
    append_number(out, nested_first, "total_ms", stats.total_ms);
    out << "}}\n";
    std::cout << out.str();
}

} // anonymous namespace

auto main(int argc, char** argv) -> int {
    const ProbeClock::time_point probe_start = ProbeClock::now();
    try {
        const ProbeClock::time_point args_start = ProbeClock::now();
        auto parsed = parse_args(argc, argv);
        const ProbeClock::time_point args_end = ProbeClock::now();
        if (not parsed.has_value()) {
            std::cerr << "probe: " << parsed.error().category << ": " << parsed.error().detail << "\n";
            return 1;
        }
        if (parsed->help or not parsed->config_path.has_value() or not parsed->features_path.has_value()
            or not parsed->report_path.has_value()) {
            std::cerr << "probe: expected --config, --features and --report\n";
            return 1;
        }

        const std::string& config_path = *parsed->config_path;
        const std::string& features_path = *parsed->features_path;
        const std::string& report_path = *parsed->report_path;

        const ProbeClock::time_point config_read_start = ProbeClock::now();
        auto config_text = read_file(config_path);
        const ProbeClock::time_point config_read_end = ProbeClock::now();
        const ProbeClock::time_point features_read_start = ProbeClock::now();
        auto features_text = read_file(features_path);
        const ProbeClock::time_point features_read_end = ProbeClock::now();
        if (not config_text.has_value() or not features_text.has_value()) {
            std::cerr << "probe: input-unreadable\n";
            return 1;
        }

        const ProbeClock::time_point config_hash_start = ProbeClock::now();
        const Digest256 config_digest = sha256(std::string_view{*config_text});
        const ProbeClock::time_point config_hash_end = ProbeClock::now();
        const ProbeClock::time_point features_hash_start = ProbeClock::now();
        const Digest256 features_digest = sha256(std::string_view{*features_text});
        const ProbeClock::time_point features_hash_end = ProbeClock::now();

        const ProbeClock::time_point config_parse_start = ProbeClock::now();
        auto config_document = parse_toml(*config_text);
        const ProbeClock::time_point config_parse_end = ProbeClock::now();
        const ProbeClock::time_point features_parse_start = ProbeClock::now();
        auto features_document = parse_toml(*features_text);
        const ProbeClock::time_point features_parse_end = ProbeClock::now();
        if (not config_document.has_value() or not features_document.has_value()) {
            std::cerr << "probe: toml-syntax\n";
            return 1;
        }

        const ProbeClock::time_point config_decode_start = ProbeClock::now();
        auto config_draft = decode_config(*config_document);
        const ProbeClock::time_point config_decode_end = ProbeClock::now();
        const ProbeClock::time_point features_decode_start = ProbeClock::now();
        auto features_draft = decode_features(*features_document);
        const ProbeClock::time_point features_decode_end = ProbeClock::now();
        if (not config_draft.has_value() or not features_draft.has_value()) {
            std::cerr << "probe: field-shape\n";
            return 1;
        }

        RunRequest request{
            .features = std::move(*features_draft),
            .config = std::move(*config_draft),
            .params = parsed->search,
        };
        const ProbeClock::time_point run_start = ProbeClock::now();
        auto result = run(request, make_search_hooks(request.params));
        const ProbeClock::time_point run_end = ProbeClock::now();
        if (not result.has_value()) {
            std::cerr << "probe: core error " << to_string(result.error().code) << "\n";
            return 1;
        }

        ReportContext context{
            .config_path = config_path,
            .features_path = features_path,
            .config_sha256 = config_digest,
            .features_sha256 = features_digest,
            .sources = parsed->sources,
        };
        const ProbeClock::time_point build_start = ProbeClock::now();
        const ReportDocument document = build_report(*result, context);
        const ProbeClock::time_point build_end = ProbeClock::now();
        const ProbeClock::time_point write_start = ProbeClock::now();
        auto written = write_report_atomically(path_from_utf8(report_path), document, probe_start);
        const ProbeClock::time_point write_end = ProbeClock::now();
        if (not written.has_value()) {
            std::cerr << "probe: " << written.error().category << ": " << written.error().detail << "\n";
            return 1;
        }
        const ProbeClock::time_point probe_end = ProbeClock::now();

        const ProbeMeasurements measurements{
            .arg_parse_ms = positive_elapsed_ms(args_start, args_end),
            .config_read_ms = positive_elapsed_ms(config_read_start, config_read_end),
            .features_read_ms = positive_elapsed_ms(features_read_start, features_read_end),
            .config_hash_ms = positive_elapsed_ms(config_hash_start, config_hash_end),
            .features_hash_ms = positive_elapsed_ms(features_hash_start, features_hash_end),
            .config_parse_ms = positive_elapsed_ms(config_parse_start, config_parse_end),
            .features_parse_ms = positive_elapsed_ms(features_parse_start, features_parse_end),
            .config_decode_ms = positive_elapsed_ms(config_decode_start, config_decode_end),
            .features_decode_ms = positive_elapsed_ms(features_decode_start, features_decode_end),
            .run_call_ms = positive_elapsed_ms(run_start, run_end),
            .report_build_ms = positive_elapsed_ms(build_start, build_end),
            .report_write_ms = positive_elapsed_ms(write_start, write_end),
            .probe_total_ms = positive_elapsed_ms(probe_start, probe_end),
            .config_bytes = config_text->size(),
            .features_bytes = features_text->size(),
            .report_text_bytes = document.text.size(),
        };
        print_result(measurements, result->stats());
        return 0;
    } catch (const std::exception& exception) {
        std::cerr << "probe: internal-error: " << exception.what() << "\n";
        return 1;
    } catch (...) {
        std::cerr << "probe: internal-error: unknown exception\n";
        return 1;
    }
}
