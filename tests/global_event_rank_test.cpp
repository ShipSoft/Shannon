// SPDX-FileCopyrightText: 2026 CERN for the benefit of the SHiP Collaboration
//
// SPDX-License-Identifier: LGPL-3.0-or-later

// global_event_rank_test.cpp — unit tests for ranking events of merged inputs

#include <catch2/catch_test_macros.hpp>
#include <cstdint>
#include <set>
#include <stdexcept>
#include <utilities/global_event_rank.hpp>
#include <vector>

TEST_CASE("global_event_rank is the event number for a single job", "[global_event_rank]") {
    global_event_rank const rank{{{.n_written = 3, .n_processed = 5}}};
    CHECK(rank.n_entries() == 3);
    CHECK(rank.n_events() == 5);
    // Filtered events leave gaps: entries need not hold consecutive numbers.
    CHECK(rank(0, 0) == 0);
    CHECK(rank(1, 2) == 2);
    CHECK(rank(2, 4) == 4);
}

TEST_CASE("global_event_rank offsets the event numbers of later jobs", "[global_event_rank]") {
    // Two jobs that each processed events 0 and 1, merged with hadd.
    global_event_rank const rank{
        {{.n_written = 2, .n_processed = 2}, {.n_written = 2, .n_processed = 2}}};
    CHECK(rank.n_events() == 4);
    std::vector<std::uint64_t> const event_numbers{0, 1, 0, 1};
    std::set<std::uint64_t> ranks;
    for (std::uint64_t entry = 0; entry < event_numbers.size(); ++entry) {
        ranks.insert(rank(entry, event_numbers.at(entry)));
    }
    CHECK(ranks == std::set<std::uint64_t>{0, 1, 2, 3});
}

TEST_CASE("global_event_rank keeps the gaps of filtered jobs", "[global_event_rank]") {
    // Job 0 processed 10 events and kept 2; job 1 processed 5 and kept 3.
    global_event_rank const rank{
        {{.n_written = 2, .n_processed = 10}, {.n_written = 3, .n_processed = 5}}};
    CHECK(rank.n_entries() == 5);
    CHECK(rank.n_events() == 15);
    CHECK(rank(1, 9) == 9);
    CHECK(rank(2, 0) == 10);
    CHECK(rank(4, 4) == 14);
}

TEST_CASE("global_event_rank skips jobs that wrote nothing", "[global_event_rank]") {
    global_event_rank const rank{{{.n_written = 1, .n_processed = 4},
                                  {.n_written = 0, .n_processed = 3},
                                  {.n_written = 1, .n_processed = 2}}};
    CHECK(rank(0, 3) == 3);
    CHECK(rank(1, 1) == 8);
}

TEST_CASE("global_event_rank rejects inconsistent input", "[global_event_rank]") {
    CHECK_THROWS_AS(global_event_rank{{}}, std::invalid_argument);
    CHECK_THROWS_AS((global_event_rank{{{.n_written = 3, .n_processed = 2}}}),
                    std::invalid_argument);

    global_event_rank const rank{
        {{.n_written = 2, .n_processed = 2}, {.n_written = 2, .n_processed = 3}}};
    CHECK_THROWS_AS(rank(4, 0), std::out_of_range);  // beyond the last entry
    CHECK_THROWS_AS(rank(1, 2), std::out_of_range);  // job 0 processed only 2
    CHECK_NOTHROW(rank(3, 2));
}
