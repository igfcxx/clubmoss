#include "core/search.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <limits>
#include <optional>
#include <set>
#include <utility>
#include <vector>

#include "core/config.hpp"
#include "core/errors.hpp"
#include "core/evaluation.hpp"
#include "core/layout.hpp"
#include "core/problem.hpp"
#include "core/ranking.hpp"
#include "core/types.hpp"

namespace clubmoss {

namespace {

constexpr std::uint64_t SPLITMIX_GAMMA = 0x9E3779B97F4A7C15ULL;

auto mix64(std::uint64_t value) noexcept -> std::uint64_t {
    value = (value ^ (value >> 30)) * 0xBF58476D1CE4E5B9ULL;
    value = (value ^ (value >> 27)) * 0x94D049BB133111EBULL;
    return value ^ (value >> 31);
}

/// SplitMix64 stream with rejection-sampled bounded draws, so modulo bias never enters layout choices.
class SearchRng {
public:
    explicit SearchRng(std::uint64_t seed) noexcept : state_(seed) {}

    auto next() noexcept -> std::uint64_t {
        state_ += SPLITMIX_GAMMA;
        return mix64(state_);
    }

    /// Precondition: `bound > 0`.
    auto below(const uz bound) noexcept -> uz {
        const auto divisor = static_cast<std::uint64_t>(bound);
        const std::uint64_t threshold = (0 - divisor) % divisor;
        for (;;) {
            const std::uint64_t value = next();
            if (value >= threshold) {
                return static_cast<uz>(value % divisor);
            }
        }
    }

private:
    std::uint64_t state_;
};

auto checked_multiply(const uz left, const uz right) -> std::optional<uz> {
    if (left != 0 and right > std::numeric_limits<uz>::max() / left) {
        return std::nullopt;
    }
    return left * right;
}

/// @return The number of legal layouts, or `nullopt` when the product does not fit in `uz`.
auto legal_space_size(const LayoutPlan& plan) -> std::optional<uz> {
    std::optional<uz> total = 1uz;
    for (const Zone& zone : plan.zones()) {
        std::optional<uz> factorial = 1uz;
        for (uz factor = 2; factor <= zone.positions.size(); ++factor) {
            factorial = checked_multiply(*factorial, factor);
            if (not factorial.has_value()) {
                return std::nullopt;
            }
        }
        total = checked_multiply(*total, *factorial);
        if (not total.has_value()) {
            return std::nullopt;
        }
    }
    return total;
}

/// Draws one layout by Fisher-Yates shuffling every zone independently from the seeded stream.
auto random_layout(const LayoutPlan& plan, SearchRng& rng) -> Layout {
    std::array<KeyVal, KEY_COUNT> values{};
    for (const Key& key : plan.fixed_keys()) {
        values[key.pos.index()] = key.val;
    }
    for (const Zone& zone : plan.zones()) {
        std::vector<KeyVal> shuffled = zone.values;
        for (uz index = shuffled.size(); index > 1; --index) {
            const uz chosen = rng.below(index);
            std::swap(shuffled[index - 1], shuffled[chosen]);
        }
        for (uz index = 0; index < zone.positions.size(); ++index) {
            values[zone.positions[index].index()] = shuffled[index];
        }
    }
    return *Layout::from_values(values);
}

/// Enumerates the legal space in mixed-radix `next_permutation` order over normalized zones.
auto enumerate_layouts(const LayoutPlan& plan) -> std::vector<Layout> {
    std::vector<Layout> layouts;
    std::array<KeyVal, KEY_COUNT> base{};
    for (const Key& key : plan.fixed_keys()) {
        base[key.pos.index()] = key.val;
    }

    const auto place = [&](this auto&& self, const uz zone_index) -> void {
        if (zone_index == plan.zones().size()) {
            layouts.push_back(*Layout::from_values(base));
            return;
        }
        const Zone& zone = plan.zones()[zone_index];
        std::vector<KeyVal> permutation = zone.values;
        do {
            for (uz index = 0; index < zone.positions.size(); ++index) {
                base[zone.positions[index].index()] = permutation[index];
            }
            self(zone_index + 1);
        } while (std::next_permutation(permutation.begin(), permutation.end()));
    };
    place(0);
    return layouts;
}

/// Enumerates a small space completely; a large space gets at most `mu` unique random layouts and a
/// bounded number of attempts, mirroring legacy initialization without unbounded retries.
auto initial_layouts(const LayoutPlan& plan, const uz mu, SearchRng& rng) -> std::vector<Layout> {
    if (const auto size = legal_space_size(plan); size.has_value() and *size <= mu) {
        return enumerate_layouts(plan);
    }

    const uz attempt_limit =
        mu > std::numeric_limits<uz>::max() / 4 ? std::numeric_limits<uz>::max() : mu * 4;
    std::vector<Layout> layouts;
    layouts.reserve(mu);
    std::set<std::array<char, KEY_COUNT>> seen;
    for (uz attempt = 0; attempt < attempt_limit and layouts.size() < mu; ++attempt) {
        Layout layout = random_layout(plan, rng);
        if (seen.insert(layout.raw_values()).second) {
            layouts.push_back(std::move(layout));
        }
    }
    return layouts;
}

/// Precondition: `plan.zones()` is not empty.
auto mutate_layout(const Layout& layout, const LayoutPlan& plan, SearchRng& rng) -> Layout {
    const std::vector<Zone>& zones = plan.zones();
    uz total_positions = 0;
    for (const Zone& zone : zones) {
        total_positions += zone.positions.size();
    }

    uz pick = rng.below(total_positions);
    const Zone* selected = &zones.back();
    for (const Zone& zone : zones) {
        if (pick < zone.positions.size()) {
            selected = &zone;
            break;
        }
        pick -= zone.positions.size();
    }

    const uz count = selected->positions.size();
    const uz first = rng.below(count);
    uz second = rng.below(count - 1);
    if (second >= first) {
        ++second;
    }

    std::array<KeyVal, KEY_COUNT> values = layout.values();
    std::swap(
        values[selected->positions[first].index()],
        values[selected->positions[second].index()]
    );
    return *Layout::from_values(values);
}

auto search_loss(const Evaluation& evaluation, const fp flaw_penalty) noexcept -> fp {
    return evaluation.total_score + flaw_penalty * static_cast<fp>(evaluation.violation_count);
}

auto search_internal_error() -> CoreError {
    return CoreError{
        .category = CoreErrorCategory::InternalError,
        .code = CoreErrorCode::InternalInvariantViolation,
        .context = ErrorContext{.field_path = "search"},
    };
}

} // anonymous namespace

auto search(
    const Problem& problem,
    const Calibration& calibration,
    const SearchParams& params,
    const RunHooks& hooks
) -> std::expected<SearchOutcome, CoreError> {
    if (calibration.domain_id != problem.calibration_domain_id()) {
        return std::unexpected(CoreError{
            .category = CoreErrorCategory::CalibrationMismatch,
            .code = CoreErrorCode::CalibrationDomainMismatch,
            .context = ErrorContext{.field_path = "calibration"},
        });
    }
    if (auto valid = validate_search_params(params); not valid.has_value()) {
        return std::unexpected(std::move(valid.error()));
    }
    static_cast<void>(hooks);

    const Config& config = problem.config();
    const LayoutPlan& plan = config.layout();
    const uz population_size = config.engine().population_size();
    const uz budget = params.evaluation_budget;
    const fp flaw_penalty = params.flaw_penalty;

    SearchRng rng(params.seed);
    SearchSummary summary;
    std::vector<EvaluatedCandidate> archive;
    std::set<std::array<char, KEY_COUNT>> archived_layouts;
    ArchiveStats archive_stats;

    const auto insert_archive = [&](const EvaluatedCandidate& candidate) -> void {
        if (archived_layouts.insert(candidate.layout.raw_values()).second) {
            archive.push_back(candidate);
            ++archive_stats.inserted_count;
        } else {
            ++archive_stats.duplicate_count;
        }
    };

    const auto evaluate_layout = [&](const Layout& layout)
        -> std::expected<EvaluatedCandidate, CoreError> {
        auto evaluation = evaluate(problem, calibration, layout);
        if (not evaluation.has_value()) {
            return std::unexpected(std::move(evaluation.error()));
        }
        ++summary.evaluations_used;
        return EvaluatedCandidate{
            .layout = layout,
            .evaluation = std::move(*evaluation),
        };
    };

    const auto selection_before = [flaw_penalty](const EvaluatedCandidate& left, const EvaluatedCandidate& right) {
        const fp left_loss = search_loss(left.evaluation, flaw_penalty);
        const fp right_loss = search_loss(right.evaluation, flaw_penalty);
        if (left_loss < right_loss) {
            return true;
        }
        if (right_loss < left_loss) {
            return false;
        }
        return left.layout < right.layout;
    };

    const std::vector<Layout> drafts = initial_layouts(plan, population_size, rng);
    std::vector<EvaluatedCandidate> parents;
    parents.reserve(std::min(drafts.size(), budget));
    for (const Layout& draft : drafts) {
        if (summary.evaluations_used >= budget) {
            break;
        }
        auto candidate = evaluate_layout(draft);
        if (not candidate.has_value()) {
            return std::unexpected(std::move(candidate.error()));
        }
        insert_archive(*candidate);
        parents.push_back(std::move(*candidate));
    }
    std::ranges::sort(parents, selection_before);
    if (parents.size() > population_size) {
        parents.erase(
            parents.begin() + static_cast<std::ptrdiff_t>(population_size),
            parents.end()
        );
    }

    if (parents.empty() and budget > 0) {
        return std::unexpected(search_internal_error());
    }

    if (summary.evaluations_used >= budget) {
        summary.stop_reason = StopReason::BudgetExhausted;
    } else if (plan.zones().empty()) {
        summary.stop_reason = StopReason::SearchSpaceExhausted;
    } else {
        summary.stop_reason = StopReason::BudgetExhausted;
        while (summary.evaluations_used < budget) {
            const uz wanted = parents.size();
            std::vector<Layout> child_drafts;
            child_drafts.reserve(wanted);
            for (uz index = 0; index < wanted; ++index) {
                child_drafts.push_back(mutate_layout(parents[index].layout, plan, rng));
            }

            const uz funded = std::min(wanted, budget - summary.evaluations_used);
            std::vector<EvaluatedCandidate> children;
            children.reserve(funded);
            for (uz index = 0; index < funded; ++index) {
                auto child = evaluate_layout(child_drafts[index]);
                if (not child.has_value()) {
                    return std::unexpected(std::move(child.error()));
                }
                insert_archive(*child);
                children.push_back(std::move(*child));
            }

            // Elitist (mu + lambda) selection: both parents and the funded children compete on
            // search loss, equal-loss layouts use full ASCII order, and content-duplicate layouts
            // keep only their first (lowest-loss) copy.
            std::vector<EvaluatedCandidate> merged;
            merged.reserve(parents.size() + children.size());
            for (const EvaluatedCandidate& parent : parents) {
                merged.push_back(parent);
            }
            for (EvaluatedCandidate& child : children) {
                merged.push_back(std::move(child));
            }
            std::ranges::sort(merged, selection_before);
            std::vector<EvaluatedCandidate> next;
            next.reserve(std::min(population_size, merged.size()));
            for (EvaluatedCandidate& candidate : merged) {
                if (not next.empty() and next.back().layout == candidate.layout) {
                    continue;
                }
                next.push_back(std::move(candidate));
                if (next.size() >= population_size) {
                    break;
                }
            }
            parents = std::move(next);

            if (funded < wanted) {
                summary.stop_reason = StopReason::BudgetExhausted;
                break;
            }
            ++summary.epochs;
        }
    }

    SearchOutcome outcome;
    std::vector<EvaluatedCandidate> feasible;
    feasible.reserve(archive.size());
    for (const EvaluatedCandidate& candidate : archive) {
        if (candidate.evaluation.feasible) {
            feasible.push_back(candidate);
        }
    }
    std::ranges::sort(feasible, [](const EvaluatedCandidate& left, const EvaluatedCandidate& right) {
        return rank_before(left, right);
    });
    if (feasible.size() > params.top_k) {
        feasible.erase(
            feasible.begin() + static_cast<std::ptrdiff_t>(params.top_k),
            feasible.end()
        );
    }
    outcome.feasible_top_k = std::move(feasible);
    outcome.archive = std::move(archive);
    if (not outcome.archive.empty()) {
        fp best = search_loss(outcome.archive.front().evaluation, flaw_penalty);
        for (const EvaluatedCandidate& candidate : outcome.archive) {
            const fp loss = search_loss(candidate.evaluation, flaw_penalty);
            if (loss < best) {
                best = loss;
            }
        }
        summary.best_loss = best;
    }
    summary.archive_stats = archive_stats;
    outcome.summary = summary;
    return outcome;
}

} // namespace clubmoss
