// SPDX-FileCopyrightText: 2026 CERN for the benefit of the SHiP Collaboration
//
// SPDX-License-Identifier: LGPL-3.0-or-later

// spill_test.cpp — unit tests for the time range hits are expected in

#include <SHiP/shannon/spill.hpp>
#include <catch2/catch_test_macros.hpp>
#include <limits>
#include <stdexcept>

using SHiP::shannon::spill_time_ns;
using SHiP::shannon::SpillWindow;

TEST_CASE("SpillWindow keeps the spill and the tolerance around it", "[spill]") {
    SpillWindow const window{1000.0};

    CHECK(window.contains(0.0));
    CHECK(window.contains(0.5 * spill_time_ns));
    CHECK(window.contains(spill_time_ns + 999.0));
    CHECK(window.contains(-999.0));
    CHECK_FALSE(window.contains(spill_time_ns + 1001.0));
    CHECK_FALSE(window.contains(-1001.0));
}

TEST_CASE("SpillWindow drops hits from late radioactive decays", "[spill]") {
    CHECK_FALSE(SpillWindow{1000.0}.contains(1e13));
}

TEST_CASE("SpillWindow rejects a tolerance it cannot use", "[spill]") {
    CHECK_THROWS_AS(SpillWindow{-1.0}, std::invalid_argument);
    CHECK_THROWS_AS(SpillWindow{std::numeric_limits<double>::quiet_NaN()}, std::invalid_argument);
    CHECK_THROWS_AS(SpillWindow{std::numeric_limits<double>::infinity()}, std::invalid_argument);
}
