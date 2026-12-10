// SPDX-FileCopyrightText: 2026 CERN for the benefit of the SHiP Collaboration
//
// SPDX-License-Identifier: LGPL-3.0-or-later

// digitise.hpp — digitisation of simulated hits
//
// Free functions that turn the simulated hits of one event into per-detector
// digitised hit collections. They do not depend on Phlex, so they can be
// called from a unit test.

#pragma once

#include <tuple>

#include <SHiP/SimHit.hpp>
#include <SHiP/detectors/CaloHit.hpp>
#include <SHiP/detectors/SBTHit.hpp>
#include <SHiP/detectors/StrawTubesHit.hpp>
#include <SHiP/detectors/TimeDetHit.hpp>
#include <SHiP/detectors/UBTHit.hpp>
#include <SHiP/random/philox_rng.hpp>
#include <SHiP/shannon/spill.hpp>
#include <cstdint>
#include <optional>
#include <span>
#include <variant>
#include <vector>

namespace SHiP::shannon {

/// A digitised hit of any detector.
using DigitisedHit = std::variant<::SHiP::UBTHit, ::SHiP::SBTHit, ::SHiP::StrawTubesHit,
                                  ::SHiP::CaloHit, ::SHiP::TimeDetHit>;

/// The digitised hits of one event, one collection per detector.
using DigitisedHits = std::tuple<std::vector<::SHiP::UBTHit>, std::vector<::SHiP::SBTHit>,
                                 std::vector<::SHiP::StrawTubesHit>, std::vector<::SHiP::CaloHit>,
                                 std::vector<::SHiP::TimeDetHit>>;

/// The result of digitising one event.
struct DigitisedEvent {
    DigitisedHits hits;
    /// Simulated hits left out because they are outside the spill window.
    std::uint64_t outside_spill{0};
};

/// Digitise one simulated hit with the model of the detector it belongs to.
///
/// @param event_time_offset  Time added to the hit, in ns.
/// @param rng                Stream the smearing draws from.
/// @throws std::runtime_error if the hit's detector id has no digitiser.
[[nodiscard]] DigitisedHit digitise_hit(::SHiP::SimHit const& hit, double event_time_offset,
                                        SHiP::random::PhiloxRng& rng);

/// Digitise the hits of one event in order, drawing from @p rng.
///
/// With a @p window, a hit whose time on the spill's time axis is outside it
/// is left out and counted. Such a hit still draws its random numbers, so
/// leaving it out does not change the hits after it.
[[nodiscard]] DigitisedEvent digitise_hits(std::span<::SHiP::SimHit const> sim_hits,
                                           double event_time_offset,
                                           std::optional<SpillWindow> const& window,
                                           SHiP::random::PhiloxRng& rng);

/// Digitise one event.
///
/// Shifts the hits by the event's time offset and smears them. The random
/// numbers come from a stream keyed by (seed, event_key), so the result does
/// not depend on which thread runs it or on the order of the events.
///
/// @param event_time_offset  Time of the event on the spill's time axis, in ns.
/// @param window             If set, hits outside it are left out. Radioactive
///                           decays can leave hits minutes to hours after the
///                           event that made the nuclei.
[[nodiscard]] DigitisedEvent digitise_event(
    std::span<::SHiP::SimHit const> sim_hits, double event_time_offset, std::uint32_t seed,
    std::uint64_t event_key, std::optional<SpillWindow> const& window = std::nullopt);

}  // namespace SHiP::shannon
