// SPDX-FileCopyrightText: 2026 CERN for the benefit of the SHiP Collaboration
//
// SPDX-License-Identifier: LGPL-3.0-or-later

#include <tuple>

#include <SHiP/SimHit.hpp>
#include <SHiP/detectors/detector_id.hpp>
#include <SHiP/shannon/digitise.hpp>
#include <SHiP/shannon/spill.hpp>
#include <catch2/catch_test_macros.hpp>
#include <cstdint>
#include <vector>

namespace {

constexpr std::uint32_t seed = 42;
constexpr std::uint64_t event_key = 3;
constexpr double time_offset = 68.75;  // ns

SHiP::SimHit make_hit(SHiP::detector_id detector, std::int32_t track) {
    return {.detector_id = static_cast<std::int32_t>(detector),
            .geometry_node_id = 7,
            .track_id = track,
            .pdg_code = 13,
            .position = {10.0 * track, -20.0, 3000.0},
            .momentum = {0.1, -0.2, 30.0},
            .energy_deposit = 0.05,
            .time = 12.5,
            .path_length = 4.0};
}

// Two tracks through every detector, the detectors interleaved.
std::vector<SHiP::SimHit> make_event() {
    std::vector<SHiP::SimHit> hits;
    for (std::int32_t track = 0; track < 2; ++track) {
        for (auto const detector :
             {SHiP::detector_id::UpstreamTagger, SHiP::detector_id::SurroundTagger,
              SHiP::detector_id::StrawTubes, SHiP::detector_id::Calorimeter,
              SHiP::detector_id::TimingDetector}) {
            hits.push_back(make_hit(detector, track));
        }
    }
    return hits;
}

template <typename Collection>
bool same_hits(Collection const& a, Collection const& b) {
    if (a.size() != b.size()) {
        return false;
    }
    for (std::size_t i = 0; i < a.size(); ++i) {
        if (!(a[i].rec_hit == b[i].rec_hit)) {
            return false;
        }
    }
    return true;
}

bool same_event(SHiP::shannon::DigitisedEvent const& lhs,
                SHiP::shannon::DigitisedEvent const& rhs) {
    auto const& a = lhs.hits;
    auto const& b = rhs.hits;
    if (lhs.diagnostics != rhs.diagnostics) {
        return false;
    }
    return same_hits(std::get<0>(a), std::get<0>(b)) && same_hits(std::get<1>(a), std::get<1>(b)) &&
           same_hits(std::get<2>(a), std::get<2>(b)) && same_hits(std::get<3>(a), std::get<3>(b)) &&
           same_hits(std::get<4>(a), std::get<4>(b));
}

}  // namespace

TEST_CASE("every hit lands in the collection of its detector", "[digitise]") {
    auto const sim_hits = make_event();
    auto const [ubt, sbt, straws, calo, timing] =
        SHiP::shannon::digitise_event(sim_hits, time_offset, seed, event_key).hits;

    auto const check = [](auto const& collection, SHiP::detector_id detector) {
        REQUIRE(collection.size() == 2);
        for (std::int32_t track = 0; track < 2; ++track) {
            CHECK(collection[track].rec_hit.detector_id == static_cast<std::int32_t>(detector));
            // Hits keep the order they had in the input.
            CHECK(collection[track].rec_hit.track_id == track);
        }
    };
    check(ubt, SHiP::detector_id::UpstreamTagger);
    check(sbt, SHiP::detector_id::SurroundTagger);
    check(straws, SHiP::detector_id::StrawTubes);
    check(calo, SHiP::detector_id::Calorimeter);
    check(timing, SHiP::detector_id::TimingDetector);
}

TEST_CASE("an event is shifted by its time offset and smeared in x and y", "[digitise]") {
    auto const sim_hits = make_event();
    auto const straws =
        std::get<2>(SHiP::shannon::digitise_event(sim_hits, time_offset, seed, event_key).hits);

    REQUIRE(straws.size() == 2);
    auto const& sim = sim_hits[2];  // track 0, straw tubes
    auto const& rec = straws[0].rec_hit;
    CHECK(rec.time == sim.time + time_offset);
    CHECK(rec.position[0] != sim.position[0]);
    CHECK(rec.position[1] != sim.position[1]);
    CHECK(rec.position[2] == sim.position[2]);
    CHECK(rec.momentum == sim.momentum);
    CHECK(rec.energy_deposit == sim.energy_deposit);
    CHECK(rec.path_length == sim.path_length);
    CHECK(rec.pdg_code == sim.pdg_code);
}

TEST_CASE("the smearing is a function of the seed and the event key", "[digitise]") {
    auto const sim_hits = make_event();
    auto const reference = SHiP::shannon::digitise_event(sim_hits, time_offset, seed, event_key);

    CHECK(same_event(reference,
                     SHiP::shannon::digitise_event(sim_hits, time_offset, seed, event_key)));
    CHECK_FALSE(same_event(
        reference, SHiP::shannon::digitise_event(sim_hits, time_offset, seed, event_key + 1)));
    CHECK_FALSE(same_event(
        reference, SHiP::shannon::digitise_event(sim_hits, time_offset, seed + 1, event_key)));
}

TEST_CASE("the diagnostics count the simulated hits", "[digitise]") {
    auto const sim_hits = make_event();
    auto const event = SHiP::shannon::digitise_event(sim_hits, time_offset, seed, event_key);
    CHECK(event.diagnostics == SHiP::shannon::DigitisationDiagnostics{.simulated_hits = 10});
    CHECK(event.diagnostics.rejected() == 0);
}

TEST_CASE("a hit with an unknown detector id is counted and left out", "[digitise]") {
    auto sim_hits = make_event();
    auto const reference = SHiP::shannon::digitise_event(sim_hits, time_offset, seed, event_key);

    // Appended after the valid hits, so the valid hits see the same draws.
    sim_hits.push_back(make_hit(SHiP::detector_id::StrawTubes, 0));
    sim_hits.back().detector_id = 99;
    sim_hits.push_back(sim_hits.back());

    auto const event = SHiP::shannon::digitise_event(sim_hits, time_offset, seed, event_key);
    CHECK(event.diagnostics.simulated_hits == 12);
    CHECK(event.diagnostics.unknown_detector == 2);
    CHECK(event.diagnostics.rejected() == 2);
    CHECK(std::get<2>(event.hits).size() == 2);
    auto valid_only = event;
    valid_only.diagnostics = reference.diagnostics;
    CHECK(same_event(reference, valid_only));
}

TEST_CASE("a rejected hit draws no random numbers", "[digitise]") {
    auto sim_hits = make_event();
    auto const reference = SHiP::shannon::digitise_event(sim_hits, time_offset, seed, event_key);

    auto unknown = make_hit(SHiP::detector_id::StrawTubes, 0);
    unknown.detector_id = 99;
    sim_hits.insert(sim_hits.begin(), unknown);

    auto event = SHiP::shannon::digitise_event(sim_hits, time_offset, seed, event_key);
    CHECK(event.diagnostics.unknown_detector == 1);
    event.diagnostics = reference.diagnostics;
    CHECK(same_event(reference, event));
}

TEST_CASE("a hit with an unknown detector id is not also counted as outside the spill",
          "[digitise][spill]") {
    std::vector<SHiP::SimHit> sim_hits{make_hit(SHiP::detector_id::StrawTubes, 0)};
    sim_hits[0].detector_id = 99;
    sim_hits[0].time = 1e13;

    auto const event = SHiP::shannon::digitise_event(sim_hits, time_offset, seed, event_key,
                                                     SHiP::shannon::SpillWindow{1000.0});
    CHECK(event.diagnostics.unknown_detector == 1);
    CHECK(event.diagnostics.outside_spill == 0);
}

TEST_CASE("diagnostics add up", "[digitise]") {
    SHiP::shannon::DigitisationDiagnostics total;
    total += {.simulated_hits = 10, .unknown_detector = 2, .outside_spill = 1};
    total += {.simulated_hits = 5, .unknown_detector = 3, .outside_spill = 4};
    CHECK(total == SHiP::shannon::DigitisationDiagnostics{
                       .simulated_hits = 15, .unknown_detector = 5, .outside_spill = 5});
    CHECK(total.rejected() == 5);
}

TEST_CASE("without a spill window no hit is left out", "[digitise][spill]") {
    auto sim_hits = make_event();
    sim_hits[3].time = 1e13;  // a late radioactive decay

    auto const event = SHiP::shannon::digitise_event(sim_hits, time_offset, seed, event_key);
    CHECK(event.diagnostics.outside_spill == 0);
    CHECK(std::get<3>(event.hits).size() == 2);
}

TEST_CASE("hits outside the spill window are left out and counted", "[digitise][spill]") {
    auto const in_time = make_event();
    auto sim_hits = in_time;
    sim_hits[3].time = 1e13;  // track 0, calorimeter: a late radioactive decay
    sim_hits[5].time = -1e6;  // track 1, upstream tagger: before the spill
    SHiP::shannon::SpillWindow const window{1000.0};

    auto const event =
        SHiP::shannon::digitise_event(sim_hits, time_offset, seed, event_key, window);
    CHECK(event.diagnostics.outside_spill == 2);
    auto const& [ubt, sbt, straws, calo, timing] = event.hits;
    CHECK(ubt.size() == 1);
    CHECK(sbt.size() == 2);
    CHECK(straws.size() == 2);
    CHECK(calo.size() == 1);
    CHECK(timing.size() == 2);
    CHECK(calo[0].rec_hit.track_id == 1);
    CHECK(ubt[0].rec_hit.track_id == 0);

    // A hit that is left out still draws its random numbers, so the hits that
    // stay are the ones the event gets without a window.
    auto const all = SHiP::shannon::digitise_event(in_time, time_offset, seed, event_key).hits;
    CHECK(straws[0].rec_hit == std::get<2>(all)[0].rec_hit);
    CHECK(straws[1].rec_hit == std::get<2>(all)[1].rec_hit);
    CHECK(timing[1].rec_hit == std::get<4>(all)[1].rec_hit);
    CHECK(calo[0].rec_hit == std::get<3>(all)[1].rec_hit);
}

TEST_CASE("the spill window applies to the time on the spill's time axis", "[digitise][spill]") {
    auto const sim_hits = make_event();
    SHiP::shannon::SpillWindow const window{1000.0};

    // The hits are at 12.5 ns: inside the window in an event at the start of
    // the spill, outside it in an event placed after the spill's end.
    auto const early = SHiP::shannon::digitise_event(sim_hits, 0.0, seed, event_key, window);
    CHECK(early.diagnostics.outside_spill == 0);
    auto const late = SHiP::shannon::digitise_event(sim_hits, SHiP::shannon::spill_time_ns + 2000.0,
                                                    seed, event_key, window);
    CHECK(late.diagnostics.outside_spill == sim_hits.size());
    CHECK(std::get<0>(late.hits).empty());
}

TEST_CASE("an empty event gives empty collections", "[digitise]") {
    auto const [ubt, sbt, straws, calo, timing] =
        SHiP::shannon::digitise_event({}, time_offset, seed, event_key).hits;
    CHECK(ubt.empty());
    CHECK(sbt.empty());
    CHECK(straws.empty());
    CHECK(calo.empty());
    CHECK(timing.empty());
}

// Values produced by Shannon 0.5.0 for this input. A change here changes the
// digitised output of every job, so it has to be deliberate.
TEST_CASE("the digitised values are pinned", "[digitise][pinned]") {
    auto const sim_hits = make_event();
    auto const [ubt, sbt, straws, calo, timing] =
        SHiP::shannon::digitise_event(sim_hits, time_offset, seed, event_key).hits;

    REQUIRE(ubt.size() == 2);
    CHECK(ubt[0].rec_hit.position[0] == 0x1.88a4daa87b7edp-7);
    CHECK(ubt[0].rec_hit.position[1] == -0x1.431ed205de6e4p+4);
    REQUIRE(timing.size() == 2);
    CHECK(timing[1].rec_hit.position[0] == 0x1.3b4f218582684p+3);
    CHECK(timing[1].rec_hit.position[1] == -0x1.3fdaffe60570bp+4);
}
