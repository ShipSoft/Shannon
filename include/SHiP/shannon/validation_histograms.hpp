// SPDX-FileCopyrightText: 2026 CERN for the benefit of the SHiP Collaboration
//
// SPDX-License-Identifier: LGPL-3.0-or-later

// validation_histograms.hpp — validation histograms of a digitisation job
//
// The histograms are a value: fill() adds one event to it and
// write_histograms() stores it in a file. Neither depends on Phlex.

#pragma once

#include <ROOT/RHist.hxx>

#include <SHiP/SimHit.hpp>
#include <SHiP/SimParticle.hpp>
#include <SHiP/detectors/CaloHit.hpp>
#include <SHiP/detectors/SBTHit.hpp>
#include <SHiP/detectors/StrawTubesHit.hpp>
#include <SHiP/detectors/TimeDetHit.hpp>
#include <SHiP/detectors/UBTHit.hpp>
#include <expected>
#include <filesystem>
#include <span>
#include <string>

namespace SHiP::shannon {

/// The validation histograms of a digitisation job.
///
/// Movable but not copyable, like the histograms it holds. Filling is not
/// thread-safe: fill one object from one thread at a time.
class ValidationHistograms {
   public:
    using Hist = ROOT::Experimental::RHist<double>;

    ValidationHistograms();

    // Hits per event, one histogram per collection.
    Hist ubt_multiplicity;
    Hist sbt_multiplicity;
    Hist straw_tubes_multiplicity;
    Hist calorimeter_multiplicity;
    Hist timing_detector_multiplicity;
    Hist sim_hit_multiplicity;
    Hist sim_particle_multiplicity;

    // Position of every digitised hit, all detectors together, in mm.
    Hist hit_x;
    Hist hit_y;
    Hist hit_z;

    // Position of every simulated hit, in mm.
    Hist sim_hit_x;
    Hist sim_hit_y;
    Hist sim_hit_z;

    // Production vertex of every simulated particle, in mm.
    Hist sim_particle_vtx_x;
    Hist sim_particle_vtx_y;
    Hist sim_particle_vtx_z;
};

/// Add one event to the histograms.
void fill(ValidationHistograms& histograms, std::span<::SHiP::UBTHit const> ubt_hits,
          std::span<::SHiP::SBTHit const> sbt_hits,
          std::span<::SHiP::StrawTubesHit const> straw_tubes_hits,
          std::span<::SHiP::CaloHit const> calorimeter_hits,
          std::span<::SHiP::TimeDetHit const> timing_detector_hits,
          std::span<::SHiP::SimHit const> sim_hits,
          std::span<::SHiP::SimParticle const> sim_particles);

/// Write the histograms to a new ROOT file, replacing any file at @p path.
///
/// @return The reason, if the file could not be written.
[[nodiscard]] std::expected<void, std::string> write_histograms(
    ValidationHistograms const& histograms, std::filesystem::path const& path);

}  // namespace SHiP::shannon
