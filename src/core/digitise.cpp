// SPDX-FileCopyrightText: 2026 CERN for the benefit of the SHiP Collaboration
//
// SPDX-License-Identifier: LGPL-3.0-or-later

#include <type_traits>

#include <SHiP/detectors/detector_id.hpp>
#include <SHiP/shannon/detectors/calorimeter.hpp>
#include <SHiP/shannon/detectors/straw_tubes.hpp>
#include <SHiP/shannon/detectors/surround_tagger.hpp>
#include <SHiP/shannon/detectors/timing_detector.hpp>
#include <SHiP/shannon/detectors/upstream_tagger.hpp>
#include <SHiP/shannon/digitise.hpp>
#include <SHiP/shannon/streams.hpp>
#include <stdexcept>
#include <string>
#include <utility>

namespace SHiP::shannon {

DigitisedHit digitise_hit(::SHiP::SimHit const& hit, double event_time_offset,
                          SHiP::random::PhiloxRng& rng) {
    switch (static_cast<SHiP::detector_id>(hit.detector_id)) {
        case SHiP::detector_id::UpstreamTagger:
            return UpstreamTagger{}.digitise(hit, event_time_offset, rng);
        case SHiP::detector_id::SurroundTagger:
            return SurroundTagger{}.digitise(hit, event_time_offset, rng);
        case SHiP::detector_id::StrawTubes:
            return StrawTubes{}.digitise(hit, event_time_offset, rng);
        case SHiP::detector_id::Calorimeter:
            return Calorimeter{}.digitise(hit, event_time_offset, rng);
        case SHiP::detector_id::TimingDetector:
            return TimingDetector{}.digitise(hit, event_time_offset, rng);
    }
    throw std::runtime_error{"No digitiser registered for detector ID " +
                             std::to_string(hit.detector_id)};
}

DigitisedHits digitise_hits(std::span<::SHiP::SimHit const> sim_hits, double event_time_offset,
                            SHiP::random::PhiloxRng& rng) {
    DigitisedHits result;
    for (auto const& sim_hit : sim_hits) {
        std::visit(
            [&result](auto&& concrete_hit) {
                using Hit = std::remove_cvref_t<decltype(concrete_hit)>;
                std::get<std::vector<Hit>>(result).push_back(
                    std::forward<decltype(concrete_hit)>(concrete_hit));
            },
            digitise_hit(sim_hit, event_time_offset, rng));
    }
    return result;
}

DigitisedHits digitise_event(std::span<::SHiP::SimHit const> sim_hits, double event_time_offset,
                             std::uint32_t seed, std::uint64_t event_key) {
    SHiP::random::PhiloxRng rng{seed, streams::digitise, event_key};
    return digitise_hits(sim_hits, event_time_offset, rng);
}

}  // namespace SHiP::shannon
