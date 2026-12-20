#pragma once

#include <string>
#include <utility>

namespace clubmoss::cli {

/// CLI-owned failure with a stable category token and a human-readable location detail.
struct CliError {
    std::string category;
    std::string detail;
};

[[nodiscard]] inline auto cli_error(std::string category, std::string detail) -> CliError {
    return CliError{.category = std::move(category), .detail = std::move(detail)};
}

} // namespace clubmoss::cli
