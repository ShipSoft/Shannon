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
#include <cstdint>
#include <expected>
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

/// Why a simulated hit could not be digitised.
enum class DigitisationError : std::uint8_t {
    unknown_detector,  ///< The hit's detector id has no digitiser.
};

/// Counts of the simulated hits that were not digitised, by reason.
///
/// Returned next to the digitised hits of every event and summed over the job,
/// so that no hit is dropped without being accounted for.
struct DigitisationDiagnostics {
    std::uint64_t unknown_detector{0};  ///< Hits whose detector id has no digitiser.

    bool operator==(DigitisationDiagnostics const&) const = default;

    DigitisationDiagnostics& operator+=(DigitisationDiagnostics const& other) noexcept {
        unknown_detector += other.unknown_detector;
        return *this;
    }

    /// Count one hit that was rejected for the given reason.
    void record(DigitisationError error) noexcept {
        if (error == DigitisationError::unknown_detector) {
            ++unknown_detector;
        }
    }

    /// Number of simulated hits that are missing from the digitised output.
    [[nodiscard]] std::uint64_t rejected() const noexcept { return unknown_detector; }
};

/// The result of digitising one event.
struct DigitisedEvent {
    DigitisedHits hits;
    DigitisationDiagnostics diagnostics;
};

/// Digitise one simulated hit with the model of the detector it belongs to.
///
/// @param event_time_offset  Time added to the hit, in ns.
/// @param rng                Stream the smearing draws from. Nothing is drawn
///                           when the hit is rejected.
[[nodiscard]] std::expected<DigitisedHit, DigitisationError> digitise_hit(
    ::SHiP::SimHit const& hit, double event_time_offset, SHiP::random::PhiloxRng& rng);

/// Digitise the hits of one event in order, drawing from @p rng.
///
/// A hit that cannot be digitised is left out and counted in the diagnostics.
[[nodiscard]] DigitisedEvent digitise_hits(std::span<::SHiP::SimHit const> sim_hits,
                                           double event_time_offset, SHiP::random::PhiloxRng& rng);

/// Digitise one event.
///
/// Shifts the hits by the event's time offset and smears them. The random
/// numbers come from a stream keyed by (seed, event_key), so the result does
/// not depend on which thread runs it or on the order of the events.
///
/// @param event_time_offset  Time of the event on the spill's time axis, in ns.
[[nodiscard]] DigitisedEvent digitise_event(std::span<::SHiP::SimHit const> sim_hits,
                                            double event_time_offset, std::uint32_t seed,
                                            std::uint64_t event_key);

}  // namespace SHiP::shannon
