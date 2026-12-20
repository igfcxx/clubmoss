#include <doctest.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <utility>
#include <vector>

#include "_test_evaluation_helpers.hpp"
#include "_test_fixture_helpers.hpp"
#include "_test_search_helpers.hpp"
#include "core/calibration.hpp"
#include "core/config.hpp"
#include "core/errors.hpp"
#include "core/layout.hpp"
#include "core/problem.hpp"
#include "core/ranking.hpp"
#include "core/run.hpp"
#include "core/search.hpp"
#include "core/types.hpp"

namespace {

using namespace clubmoss;
using namespace clubmoss::testing;

auto complete_run_request() -> RunRequest {
    return RunRequest{
        .features = evaluation_features(),
        .config = six_layout_config(),
        .params = make_search_params(18, 3, 42),
    };
}

} // anonymous namespace

TEST_SUITE("run") {

    TEST_CASE("run produces a complete result from raw bilingual inputs") {
        const RunRequest request = complete_run_request();
        auto result = run(request);
        REQUIRE(result.has_value());

        const auto problem = build_problem(request.features, request.config);
        REQUIRE(problem.has_value());
        const auto calibration = calibrate(*problem);
        REQUIRE(calibration.has_value());

        CHECK_EQ(result->config().engine().population_size(), 6uz);
        CHECK_EQ(result->params().seed, 42ULL);
        CHECK_EQ(result->calibration(), *calibration);
        CHECK_EQ(result->baseline().layout, Layout::qwerty());
        CHECK(result->baseline().evaluation.feasible);
        CHECK_EQ(
            result->baseline().evaluation,
            evaluate(*problem, result->calibration(), Layout::qwerty()).value()
        );
        CHECK_LE(result->ranked_candidates().size(), request.params.top_k);
        CHECK_EQ(result->search().evaluations_used, result->stats().search_evaluations);
        CHECK_EQ(result->stats().calibration_evaluations, calibration->evaluations_used);
        CHECK_GE(result->stats().validation_problem_ms, 0.0);
        CHECK_GE(result->stats().calibration_ms, 0.0);
        CHECK_GE(result->stats().baseline_ms, 0.0);
        CHECK_GE(result->stats().search_ms, 0.0);
        CHECK_GE(result->stats().ranking_finalization_ms, 0.0);
        CHECK_GE(result->stats().total_ms, 0.0);
    }

}
