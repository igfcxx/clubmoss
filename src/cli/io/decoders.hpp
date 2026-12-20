#pragma once

#include <expected>

#include "cli/errors.hpp"
#include "cli/io/toml.hpp"
#include "core/config.hpp"
#include "core/corpus.hpp"

namespace clubmoss::cli {

/// Strictly decodes the feature document's shape into raw drafts. Semantic validation belongs to core.
[[nodiscard]] auto decode_features(const TomlTable& document) -> std::expected<BilingualFeatures, CliError>;

/// Strictly decodes the five configuration sections into raw drafts. No field has a hidden default.
[[nodiscard]] auto decode_config(const TomlTable& document) -> std::expected<ConfigDraft, CliError>;

} // namespace clubmoss::cli
