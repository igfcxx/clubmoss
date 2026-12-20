#include <doctest.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <string>
#include <string_view>

#include "_test_fixture_helpers.hpp"
#include "core/calibration.hpp"
#include "core/digest.hpp"
#include "core/errors.hpp"
#include "core/problem.hpp"
#include "core/search.hpp"

namespace {

using namespace clubmoss;
using namespace clubmoss::testing;

auto replace_value(std::vector<std::string>& values, const std::string& from, const std::string& to) -> void {
    const auto found = std::ranges::find(values, from);
    REQUIRE(found != values.end());
    *found = to;
}

auto all_zero_hex(const std::string& text) -> bool {
    return std::ranges::all_of(text, [](const char c) { return c == '0'; });
}

} // anonymous namespace

TEST_SUITE("problem") {

    TEST_CASE("SHA-256 matches published vectors and streaming matches one-shot input") {
        CHECK_EQ(
            sha256("").to_hex(),
            "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855"
        );
        CHECK_EQ(
            sha256("abc").to_hex(),
            "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"
        );
        CHECK_EQ(
            sha256("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq").to_hex(),
            "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1"
        );
        CHECK_EQ(
            sha256("The quick brown fox jumps over the lazy dog").to_hex(),
            "d7a8fbb307d7809469ca9abcb0082e4f8d5651e46d3cdb762d02d0bf37c9e592"
        );

        Sha256 incremental;
        incremental.update("a");
        incremental.update("b");
        incremental.update("c");
        CHECK_EQ(incremental.finish().to_hex(), sha256("abc").to_hex());

        // Exercise the 55/56/63/64-byte padding boundaries and multi-block updates.
        for (const uz length : {55uz, 56uz, 63uz, 64uz, 65uz, 128uz}) {
            std::string text(length, 'a');
            Sha256 first;
            first.update(text.substr(0, length / 2));
            first.update(text.substr(length / 2));
            CHECK_EQ(first.finish(), sha256(text));
        }

        Sha256 repeated;
        const std::string block(1000, 'a');
        for (int i = 0; i < 1000; ++i) {
            repeated.update(block);
        }
        CHECK_EQ(
            repeated.finish().to_hex(),
            "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0"
        );

        const Digest256 digest = sha256("abc");
        CHECK_EQ(digest.to_hex().size(), 64uz);
        CHECK_EQ(Digest256{}.to_hex(), std::string(64, '0'));
        CHECK_EQ(sha256(std::string_view{"abc"}), sha256("abc"));
        CHECK_NE(sha256("abc"), sha256("abd"));

        const std::array<std::uint8_t, 3> bytes{'a', 'b', 'c'};
        CHECK_EQ(sha256(std::span<const std::uint8_t>{bytes}), sha256("abc"));
    }

    TEST_CASE("a valid bilingual problem is produced atomically with derived identity") {
        const auto first = build_problem(valid_features(), valid_config_draft());
        REQUIRE(first.has_value());
        const auto second = build_problem(valid_features(), valid_config_draft());
        REQUIRE(second.has_value());

        CHECK(first->config().layout().accepts(Layout::qwerty()));
        CHECK_EQ(first->corpus().chinese().language(), Language::Chinese);
        CHECK_EQ(first->corpus().english().language(), Language::English);
        CHECK_EQ(first->corpus().chinese().char_totals().retained_occurrences, 5uz);
        CHECK_EQ(first->corpus().english().char_totals().retained_occurrences, 5uz);
        CHECK_EQ(first->corpus().english().pair_totals().retained_occurrences, 4uz);
        CHECK_EQ(first->config().engine().population_size(), 16uz);
        CHECK_EQ(first->calibration_domain_id(), second->calibration_domain_id());
        CHECK_EQ(first->calibration_domain_id().value, second->calibration_domain_id().value);
        CHECK_EQ(first->calibration_domain_id().to_hex().size(), 64uz);
        CHECK_FALSE(all_zero_hex(first->calibration_domain_id().to_hex()));
        CHECK_EQ(
            first->calibration_domain_id().to_hex(),
            first->calibration_domain_id().value.to_hex()
        );
        CHECK_EQ(
            first->calibration_domain_id(),
            compute_calibration_domain_id(
                first->config().layout(),
                first->corpus(),
                first->config().metric()
            )
        );
        CHECK_EQ(CALIBRATION_POLICY.seed, CALIBRATION_SEED);
        CHECK_EQ(CALIBRATION_POLICY.algorithm_version, CALIBRATION_ALGORITHM_VERSION);
        CHECK_EQ(CALIBRATION_POLICY.numeric_policy_version, NUMERIC_POLICY_VERSION);
        CHECK_EQ(CALIBRATION_POLICY.evaluation_budget, CALIBRATION_EVALUATION_BUDGET);
    }

    TEST_CASE("calibration domain identity excludes weights, veto limits, engine and search parameters") {
        const auto base = build_problem(valid_features(), valid_config_draft());
        REQUIRE(base.has_value());

        ConfigDraft changed = valid_config_draft();
        changed.weights.weights = {{{0.0, 2.0, 3.0}, {4.0, 0.5, 0.0}}};
        changed.limits.finger_use_limits[0] = 0.3;
        changed.limits.finger_mov_limits[9] = 0.9;
        changed.limits.hand_use_imbalance_limit = 0.1;
        changed.limits.hand_mov_imbalance_limit = 0.2;
        changed.limits.allowed_pain_level = 4;
        changed.limits.top_k_ngrams = 1;
        changed.engine = EngineConfigDraft{
            .population_size = 999,
            .max_epochs = 77,
            .epoch_stagnation_limit = 5,
            .max_restarts = 3,
        };
        const auto changed_problem = build_problem(valid_features(), changed);
        REQUIRE(changed_problem.has_value());
        CHECK_EQ(changed_problem->calibration_domain_id(), base->calibration_domain_id());
        CHECK_NE(
            changed_problem->config().weights().at(Language::English, MetricId::KeyCost),
            base->config().weights().at(Language::English, MetricId::KeyCost)
        );

        // Search parameters are not an input to problem identity at all.
        SearchParams params{};
        params.seed = 987654321;
        params.evaluation_budget = 1;
        params.top_k = 1;
        params.flaw_penalty = 42.0;
        params.time_limit_ms = 5;
        CHECK_EQ(
            compute_calibration_domain_id(
                base->config().layout(),
                base->corpus(),
                base->config().metric()
            ),
            base->calibration_domain_id()
        );
    }

    TEST_CASE("calibration domain identity changes with layout constraints, corpus content or metric parameters") {
        const auto base = build_problem(valid_features(), valid_config_draft());
        REQUIRE(base.has_value());

        SUBCASE("a different accepted layout constraint") {
            ConfigDraft other = valid_config_draft();
            other.layout.fixed_keys.erase(other.layout.fixed_keys.begin() + 1);
            other.layout.zones = {
                ZoneDraft{
                    .positions = {19, 20, 21, 22, 23},
                    .values = {";", "C", "V", "X", "Z"},
                },
                ZoneDraft{
                    .positions = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 24, 25, 26},
                    .values = {
                        "A", "B", "D", "E", "F", "G", "H", "I", "J", "K", "L",
                        "M", "N", "O", "P", "Q", "R", "S", "T", "U", "W", "Y",
                    },
                },
            };
            const auto result = build_problem(valid_features(), other);
            REQUIRE(result.has_value());
            CHECK(result->config().layout().accepts(Layout::qwerty()));
            CHECK_NE(result->calibration_domain_id(), base->calibration_domain_id());
        }

        SUBCASE("a changed english character count") {
            BilingualFeatures features = valid_features();
            auto& entries = features.english.char_counts.entries;
            const auto entry = std::ranges::find_if(entries, [](const CharCountDraft& item) {
                return item.key == "E";
            });
            REQUIRE(entry != entries.end());
            entry->count = 2;
            features.english.char_counts.total_occurrences = 6;
            features.english.char_counts.retained_occurrences = 6;
            const auto result = build_problem(features, valid_config_draft());
            REQUIRE(result.has_value());
            CHECK_NE(result->calibration_domain_id(), base->calibration_domain_id());
        }

        SUBCASE("a changed chinese pair count table") {
            BilingualFeatures features = valid_features();
            features.chinese.pair_counts.entries[0].count = 2;
            features.chinese.pair_counts.total_occurrences = 6;
            features.chinese.pair_counts.retained_occurrences = 6;
            const auto result = build_problem(features, valid_config_draft());
            REQUIRE(result.has_value());
            CHECK_NE(result->calibration_domain_id(), base->calibration_domain_id());
        }

        SUBCASE("a changed metric parameter") {
            ConfigDraft metric = valid_config_draft();
            metric.metric.key_costs[0] += 0.5;
            const auto result = build_problem(valid_features(), metric);
            REQUIRE(result.has_value());
            CHECK_NE(result->calibration_domain_id(), base->calibration_domain_id());

            ConfigDraft pain = valid_config_draft();
            pain.metric.pain_levels[0][3] = 2;
            const auto pain_result = build_problem(valid_features(), pain);
            REQUIRE(pain_result.has_value());
            CHECK_NE(pain_result->calibration_domain_id(), base->calibration_domain_id());

            ConfigDraft coordinate = valid_config_draft();
            coordinate.metric.coordinates[0][0] += 0.25;
            const auto coordinate_result = build_problem(valid_features(), coordinate);
            REQUIRE(coordinate_result.has_value());
            CHECK_NE(coordinate_result->calibration_domain_id(), base->calibration_domain_id());
        }

        SUBCASE("negative zero is canonicalized to positive zero") {
            ConfigDraft positive = valid_config_draft();
            positive.metric.key_costs[11] = 0.0;
            positive.metric.coordinates[0] = {0.0, 0.0};
            ConfigDraft negative = positive;
            negative.metric.key_costs[11] = -0.0;
            negative.metric.coordinates[0] = {-0.0, -0.0};
            const auto positive_result = build_problem(valid_features(), positive);
            const auto negative_result = build_problem(valid_features(), negative);
            REQUIRE(positive_result.has_value());
            REQUIRE(negative_result.has_value());
            CHECK_EQ(negative_result->calibration_domain_id(), positive_result->calibration_domain_id());
        }
    }

    TEST_CASE("calibration policy versions, seed and budget are bound into the identity") {
        const auto problem = build_problem(valid_features(), valid_config_draft());
        REQUIRE(problem.has_value());
        const CalibrationDomainId base = problem->calibration_domain_id();
        const auto& layout = problem->config().layout();
        const auto& corpus = problem->corpus();
        const auto& metric = problem->config().metric();
        CHECK_EQ(compute_calibration_domain_id(layout, corpus, metric, CALIBRATION_POLICY), base);

        CalibrationPolicy changed = CALIBRATION_POLICY;
        changed.algorithm_version += 1;
        CHECK_NE(compute_calibration_domain_id(layout, corpus, metric, changed), base);
        changed = CALIBRATION_POLICY;
        changed.numeric_policy_version += 1;
        CHECK_NE(compute_calibration_domain_id(layout, corpus, metric, changed), base);
        changed = CALIBRATION_POLICY;
        changed.seed += 1;
        CHECK_NE(compute_calibration_domain_id(layout, corpus, metric, changed), base);
        changed = CALIBRATION_POLICY;
        changed.evaluation_budget += 1;
        CHECK_NE(compute_calibration_domain_id(layout, corpus, metric, changed), base);
    }

    TEST_CASE("problem construction reports feature errors before configuration or baseline errors") {
        BilingualFeatures bad_features = valid_features();
        bad_features.chinese.bigram_counts.entries.clear();
        ConfigDraft bad_config = valid_config_draft();
        bad_config.metric.key_costs[0] = -1.0;
        const auto feature_result = build_problem(bad_features, bad_config);
        REQUIRE_FALSE(feature_result.has_value());
        CHECK_EQ(feature_result.error().category, CoreErrorCategory::InvalidFeatures);
        CHECK_EQ(feature_result.error().code, CoreErrorCode::EmptyTable);
        CHECK_EQ(feature_result.error().context.language, Language::Chinese);
        CHECK_EQ(feature_result.error().context.table, CorpusTable::Bigram);

        const auto config_result = build_problem(valid_features(), bad_config);
        REQUIRE_FALSE(config_result.has_value());
        CHECK_EQ(config_result.error().category, CoreErrorCategory::InvalidConfig);
        CHECK_EQ(config_result.error().code, CoreErrorCode::OutOfRange);
        CHECK_EQ(config_result.error().context.field_path, "metric.key_costs[0]");
    }

    TEST_CASE("build_config accepts a structurally valid layout that does not accept QWERTY") {
        ConfigDraft draft = valid_config_draft();
        draft.layout.fixed_keys[1].val = "A";
        replace_value(draft.layout.zones[1].values, "A", ";");
        CHECK(build_config(draft).has_value());
        CHECK_FALSE(build_config(draft)->layout().accepts(Layout::qwerty()));

        const auto result = build_problem(valid_features(), draft);
        REQUIRE_FALSE(result.has_value());
        CHECK_EQ(result.error().category, CoreErrorCategory::InvalidBaseline);
        CHECK_EQ(result.error().code, CoreErrorCode::BaselineRejected);
        CHECK_EQ(result.error().context.position, KeyPos::from_index(19));
        REQUIRE(result.error().context.value.has_value());
        CHECK_EQ(result.error().context.value->raw(), ';');
    }

    TEST_CASE("a baseline violating a mutable zone is rejected as a baseline structure error") {
        ConfigDraft draft = valid_config_draft();
        replace_value(draft.layout.zones[0].values, "Z", "Y");
        replace_value(draft.layout.zones[1].values, "Y", "Z");
        CHECK(build_config(draft).has_value());

        const auto result = build_problem(valid_features(), draft);
        REQUIRE_FALSE(result.has_value());
        CHECK_EQ(result.error().category, CoreErrorCategory::InvalidBaseline);
        CHECK_EQ(result.error().code, CoreErrorCode::BaselineRejected);
        CHECK_EQ(result.error().context.zone_index, 0uz);
        CHECK_EQ(result.error().context.position, KeyPos::from_index(5));
        REQUIRE(result.error().context.value.has_value());
        CHECK_EQ(result.error().context.value->raw(), 'Y');
    }

}
