// SPDX-FileCopyrightText: 2026 CERN for the benefit of the SHiP Collaboration
//
// SPDX-License-Identifier: LGPL-3.0-or-later

// sorted_random_test.cpp — unit tests for the exact time generator

#include <catch2/catch_test_macros.hpp>
#include <cstdint>
#include <stdexcept>
#include <utilities/sorted_random.hpp>

namespace {
constexpr std::uint32_t kSeed = 42;
constexpr std::uint32_t kStream = 1;
constexpr std::uint64_t kEvents = 5000;
constexpr std::uint64_t kGroupSize = 10;
}  // namespace

TEST_CASE("sorted_random gives ordered times whatever the cache depth", "[sorted_random]") {
    sorted_random const uncached{kSeed, kStream, 1.0, kEvents, kGroupSize, 0};
    sorted_random const cached{kSeed, kStream, 1.0, kEvents, kGroupSize, 5};
    double previous = 0.0;
    for (std::uint64_t event = 0; event < kEvents; ++event) {
        double const time = uncached.next(event);
        REQUIRE(time >= previous);
        REQUIRE(time < 1.0);
        REQUIRE(cached.next(event) == time);
        previous = time;
    }
}

TEST_CASE("sorted_random limits the cache depth", "[sorted_random]") {
    CHECK_NOTHROW(sorted_random{kSeed, kStream, 1.0, kEvents, kGroupSize, 20});
    CHECK_THROWS_AS((sorted_random{kSeed, kStream, 1.0, kEvents, kGroupSize, 21}),
                    std::invalid_argument);
    CHECK_THROWS_AS((sorted_random{kSeed, kStream, 1.0, kEvents, kGroupSize, -1}),
                    std::invalid_argument);
}
