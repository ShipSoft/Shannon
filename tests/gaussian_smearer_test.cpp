// SPDX-FileCopyrightText: 2026 CERN for the benefit of the SHiP Collaboration
//
// SPDX-License-Identifier: LGPL-3.0-or-later

// gaussian_smearer_test.cpp — unit tests for the placeholder smearing model

#include <SHiP/RecHit.hpp>
#include <SHiP/SimHit.hpp>
#include <SHiP/random/philox_rng.hpp>
#include <SHiP/shannon/detectors/gaussian_smearer.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>
#include <cmath>
#include <cstdint>

using Catch::Matchers::WithinAbs;
using SHiP::random::PhiloxRng;
using SHiP::shannon::GaussianSmearer;

namespace {

constexpr std::uint32_t seed = 42;
constexpr std::uint32_t stream = 7;

SHiP::SimHit makeHit() {
    return {.detector_id = 3,
            .geometry_node_id = 17,
            .track_id = 5,
            .pdg_code = 11,
            .position = {10.0, -20.0, 300.0},
            .momentum = {0.1, 0.2, 3.0},
            .energy_deposit = 0.004,
            .time = 12.5,
            .path_length = 1.5};
}

}  // namespace

TEST_CASE("GaussianSmearer changes only x and y", "[gaussian_smearer]") {
    auto const sim_hit = makeHit();
    PhiloxRng rng{seed, stream, 0};

    auto const smeared = GaussianSmearer{}.smear(sim_hit, rng);

    auto expected = SHiP::from_sim_hit(sim_hit);
    expected.position[0] = smeared.position[0];
    expected.position[1] = smeared.position[1];
    CHECK(smeared == expected);
}

TEST_CASE("GaussianSmearer draws x, then y, from the generator", "[gaussian_smearer]") {
    auto const sim_hit = makeHit();
    PhiloxRng rng{seed, stream, 0};
    PhiloxRng twin{seed, stream, 0};

    auto const smeared = GaussianSmearer{0.3, 0.7}.smear(sim_hit, rng);

    CHECK(smeared.position[0] == sim_hit.position[0] + twin.gaussian(0.0, 0.3));
    CHECK(smeared.position[1] == sim_hit.position[1] + twin.gaussian(0.0, 0.7));
}

TEST_CASE("GaussianSmearer with zero widths keeps the position", "[gaussian_smearer]") {
    auto const sim_hit = makeHit();
    PhiloxRng rng{seed, stream, 0};

    auto const smeared = GaussianSmearer{0.0, 0.0}.smear(sim_hit, rng);

    CHECK(smeared.position == sim_hit.position);
}

TEST_CASE("GaussianSmearer spreads x and y by their widths", "[gaussian_smearer]") {
    constexpr int n = 100'000;
    constexpr double sigma_x = 0.1;
    constexpr double sigma_y = 0.4;
    auto const sim_hit = makeHit();
    GaussianSmearer const smearer{sigma_x, sigma_y};
    PhiloxRng rng{seed, stream, 0};

    double sum_x = 0;
    double sum_y = 0;
    double sum_xx = 0;
    double sum_yy = 0;
    for (int i = 0; i < n; ++i) {
        auto const smeared = smearer.smear(sim_hit, rng);
        double const dx = smeared.position[0] - sim_hit.position[0];
        double const dy = smeared.position[1] - sim_hit.position[1];
        sum_x += dx;
        sum_y += dy;
        sum_xx += dx * dx;
        sum_yy += dy * dy;
    }

    // Five standard errors of the mean and of the standard deviation.
    double const mean_x = sum_x / n;
    double const mean_y = sum_y / n;
    double const std_x = std::sqrt((sum_xx / n) - (mean_x * mean_x));
    double const std_y = std::sqrt((sum_yy / n) - (mean_y * mean_y));
    CHECK_THAT(mean_x, WithinAbs(0.0, 5 * sigma_x / std::sqrt(n)));
    CHECK_THAT(mean_y, WithinAbs(0.0, 5 * sigma_y / std::sqrt(n)));
    CHECK_THAT(std_x, WithinAbs(sigma_x, 5 * sigma_x / std::sqrt(2.0 * n)));
    CHECK_THAT(std_y, WithinAbs(sigma_y, 5 * sigma_y / std::sqrt(2.0 * n)));
}
