// SPDX-FileCopyrightText: 2026 CERN for the benefit of the SHiP Collaboration
//
// SPDX-License-Identifier: LGPL-3.0-or-later

#include "TFile.h"
#include "TH1D.h"

#include <ROOT/Hist/ConvertToTH1.hxx>
#include <ROOT/RFile.hxx>
#include <ROOT/RVersion.hxx>

#include <SHiP/shannon/validation_histograms.hpp>
#include <array>
#include <cstdint>
#include <exception>
#include <utility>

namespace SHiP::shannon {

namespace {

#if ROOT_VERSION_CODE >= ROOT_VERSION(6, 42, 0)
using ROOT::RFile;
using ROOT::Internal::GetRFileTFile;
#else
using ROOT::Experimental::RFile;
using ROOT::Experimental::Internal::GetRFileTFile;
#endif

using Hist = ValidationHistograms::Hist;

Hist make_hist(std::uint64_t bins, double low, double high) {
    // Parentheses: braces would select the constructor taking a list of axes.
    Hist hist(bins, std::make_pair(low, high));
    return hist;
}

Hist multiplicity_hist() {
    return make_hist(1000, -0.5, 999.5);
}

// Name and title under which a histogram is stored.
struct Stored {
    Hist ValidationHistograms::* histogram;
    char const* name;
    char const* title;
};

constexpr std::array stored_histograms{
    Stored{.histogram = &ValidationHistograms::ubt_multiplicity,
           .name = "h_ubt_multiplicity",
           .title = "UBT hits per event;N;Events"},
    Stored{.histogram = &ValidationHistograms::sbt_multiplicity,
           .name = "h_sbt_multiplicity",
           .title = "SBT hits per event;N;Events"},
    Stored{.histogram = &ValidationHistograms::straw_tubes_multiplicity,
           .name = "h_straw_tubes_multiplicity",
           .title = "Straw-tube hits per event;N;Events"},
    Stored{.histogram = &ValidationHistograms::calorimeter_multiplicity,
           .name = "h_calorimeter_multiplicity",
           .title = "Calorimeter hits per event;N;Events"},
    Stored{.histogram = &ValidationHistograms::timing_detector_multiplicity,
           .name = "h_timing_detector_multiplicity",
           .title = "Timing-detector hits per event;N;Events"},
    Stored{.histogram = &ValidationHistograms::sim_hit_multiplicity,
           .name = "h_sim_hit_multiplicity",
           .title = "Simulated hits per event;N;Events"},
    Stored{.histogram = &ValidationHistograms::sim_particle_multiplicity,
           .name = "h_sim_particle_multiplicity",
           .title = "Simulated particles per event;N;Events"},
    Stored{.histogram = &ValidationHistograms::hit_x,
           .name = "h_hit_x",
           .title = "Digitised hit x position;x [mm];Entries"},
    Stored{.histogram = &ValidationHistograms::hit_y,
           .name = "h_hit_y",
           .title = "Digitised hit y position;y [mm];Entries"},
    Stored{.histogram = &ValidationHistograms::hit_z,
           .name = "h_hit_z",
           .title = "Digitised hit z position;z [mm];Entries"},
    Stored{.histogram = &ValidationHistograms::sim_hit_x,
           .name = "h_sim_hit_x",
           .title = "Simulated hit x position;x [mm];Entries"},
    Stored{.histogram = &ValidationHistograms::sim_hit_y,
           .name = "h_sim_hit_y",
           .title = "Simulated hit y position;y [mm];Entries"},
    Stored{.histogram = &ValidationHistograms::sim_hit_z,
           .name = "h_sim_hit_z",
           .title = "Simulated hit z position;z [mm];Entries"},
    Stored{.histogram = &ValidationHistograms::sim_particle_vtx_x,
           .name = "h_sim_particle_vtx_x",
           .title = "Simulated particle vtx x position;x [mm];Entries"},
    Stored{.histogram = &ValidationHistograms::sim_particle_vtx_y,
           .name = "h_sim_particle_vtx_y",
           .title = "Simulated particle vtx y position;y [mm];Entries"},
    Stored{.histogram = &ValidationHistograms::sim_particle_vtx_z,
           .name = "h_sim_particle_vtx_z",
           .title = "Simulated particle vtx z position;z [mm];Entries"},
};

template <typename Hit>
void fill_digitised(ValidationHistograms& histograms, Hist& multiplicity,
                    std::span<Hit const> hits) {
    multiplicity.Fill(static_cast<double>(hits.size()));
    for (auto const& hit : hits) {
        histograms.hit_x.Fill(hit.rec_hit.position[0]);
        histograms.hit_y.Fill(hit.rec_hit.position[1]);
        histograms.hit_z.Fill(hit.rec_hit.position[2]);
    }
}

}  // namespace

ValidationHistograms::ValidationHistograms()
    : ubt_multiplicity{multiplicity_hist()},
      sbt_multiplicity{multiplicity_hist()},
      straw_tubes_multiplicity{multiplicity_hist()},
      calorimeter_multiplicity{multiplicity_hist()},
      timing_detector_multiplicity{multiplicity_hist()},
      sim_hit_multiplicity{multiplicity_hist()},
      sim_particle_multiplicity{multiplicity_hist()},
      hit_x{make_hist(200, -3000., 3000.)},
      hit_y{make_hist(200, -6000., 6000.)},
      hit_z{make_hist(200, -1000., 120000.)},
      sim_hit_x{make_hist(200, -3000., 3000.)},
      sim_hit_y{make_hist(200, -6000., 6000.)},
      sim_hit_z{make_hist(200, -1000., 120000.)},
      sim_particle_vtx_x{make_hist(200, -100., 100.)},
      sim_particle_vtx_y{make_hist(200, -100., 100.)},
      sim_particle_vtx_z{make_hist(200, -100., 1000.)} {}

void fill(ValidationHistograms& histograms, std::span<::SHiP::UBTHit const> ubt_hits,
          std::span<::SHiP::SBTHit const> sbt_hits,
          std::span<::SHiP::StrawTubesHit const> straw_tubes_hits,
          std::span<::SHiP::CaloHit const> calorimeter_hits,
          std::span<::SHiP::TimeDetHit const> timing_detector_hits,
          std::span<::SHiP::SimHit const> sim_hits,
          std::span<::SHiP::SimParticle const> sim_particles) {
    fill_digitised(histograms, histograms.ubt_multiplicity, ubt_hits);
    fill_digitised(histograms, histograms.sbt_multiplicity, sbt_hits);
    fill_digitised(histograms, histograms.straw_tubes_multiplicity, straw_tubes_hits);
    fill_digitised(histograms, histograms.calorimeter_multiplicity, calorimeter_hits);
    fill_digitised(histograms, histograms.timing_detector_multiplicity, timing_detector_hits);

    histograms.sim_hit_multiplicity.Fill(static_cast<double>(sim_hits.size()));
    for (auto const& hit : sim_hits) {
        histograms.sim_hit_x.Fill(hit.position[0]);
        histograms.sim_hit_y.Fill(hit.position[1]);
        histograms.sim_hit_z.Fill(hit.position[2]);
    }

    histograms.sim_particle_multiplicity.Fill(static_cast<double>(sim_particles.size()));
    for (auto const& particle : sim_particles) {
        histograms.sim_particle_vtx_x.Fill(particle.vertex[0]);
        histograms.sim_particle_vtx_y.Fill(particle.vertex[1]);
        histograms.sim_particle_vtx_z.Fill(particle.vertex[2]);
    }
}

std::expected<void, std::string> write_histograms(ValidationHistograms const& histograms,
                                                  std::filesystem::path const& path) {
    auto const failure = [&path](std::string const& reason) {
        return std::unexpected{"could not write the validation histograms to '" + path.string() +
                               "': " + reason};
    };

    // RFile throws if the file cannot be opened, or an object not be stored.
    try {
        auto const file = RFile::Recreate(path.string());
        for (auto const& stored : stored_histograms) {
            auto th1 = ROOT::Experimental::Hist::ConvertToTH1D(histograms.*stored.histogram);
            th1->SetNameTitle(stored.name, stored.title);
            file->Put(stored.name, *th1);
        }
        // RFile::Close() discards the TFile, and with it the only record of a
        // failure of the last writes, so close the TFile itself.
        auto* const tfile = GetRFileTFile(*file);
        tfile->Close();
        if (tfile->TestBit(TFile::kWriteError)) {
            return failure("write error");
        }
    } catch (std::exception const& e) {
        return failure(e.what());
    }
    return {};
}

}  // namespace SHiP::shannon
