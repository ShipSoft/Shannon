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
#include <expected>
#include <optional>
#include <variant>

namespace SHiP::shannon {

std::expected<DigitisedHit, DigitisationError> digitise_hit(::SHiP::SimHit const& hit,
                                                            double event_time_offset,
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
    return std::unexpected{DigitisationError::unknown_detector};
}

DigitisedEvent digitise_hits(std::span<::SHiP::SimHit const> sim_hits, double event_time_offset,
                             std::optional<SpillWindow> const& window,
                             SHiP::random::PhiloxRng& rng) {
    DigitisedEvent event;
    event.diagnostics.simulated_hits = sim_hits.size();
    for (auto const& sim_hit : sim_hits) {
        // Digitise first, so that skipping a hit doesn't change the random
        // numbers the ones after it get.
        auto const digitised = digitise_hit(sim_hit, event_time_offset, rng);
        if (!digitised) {
            event.diagnostics.record(digitised.error());
            continue;
        }
        if (window && !window->contains(sim_hit.time + event_time_offset)) {
            ++event.diagnostics.outside_spill;
            continue;
        }
        std::visit(
            [&event](auto const& concrete_hit) {
                using Hit = std::remove_cvref_t<decltype(concrete_hit)>;
                std::get<std::vector<Hit>>(event.hits).push_back(concrete_hit);
            },
            *digitised);
    }
    return event;
}

DigitisedEvent digitise_event(std::span<::SHiP::SimHit const> sim_hits, double event_time_offset,
                              std::uint32_t seed, std::uint64_t event_key,
                              std::optional<SpillWindow> const& window) {
    SHiP::random::PhiloxRng rng{seed, streams::digitise, event_key};
    return digitise_hits(sim_hits, event_time_offset, window, rng);
}

}  // namespace SHiP::shannon
