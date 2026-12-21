// SPDX-FileCopyrightText: 2026 CERN for the benefit of the SHiP Collaboration
//
// SPDX-License-Identifier: LGPL-3.0-or-later

#include "TFile.h"
#include "TH1.h"

#include <SHiP/shannon/validation_histograms.hpp>
#include <catch2/catch_test_macros.hpp>
#include <csignal>
#include <filesystem>
#include <memory>
#include <string>
#include <sys/resource.h>
#include <unistd.h>
#include <vector>

namespace {

SHiP::StrawTubesHit straw_hit(double x, double y, double z) {
    return {.rec_hit = {.position = {x, y, z}}};
}

// A fresh directory that is removed again when the test ends.
class TempDir {
   public:
    TempDir()
        : path_{std::filesystem::temp_directory_path() /
                ("shannon_test_" + std::to_string(::getpid()))} {
        std::filesystem::create_directories(path_);
    }
    TempDir(TempDir const&) = delete;
    TempDir& operator=(TempDir const&) = delete;
    TempDir(TempDir&&) = delete;
    TempDir& operator=(TempDir&&) = delete;
    ~TempDir() {
        std::error_code ignored;
        std::filesystem::remove_all(path_, ignored);
    }

    [[nodiscard]] std::filesystem::path const& path() const { return path_; }

   private:
    std::filesystem::path path_;
};

// Limits the size of the files this process can write, until it is destroyed.
// Writing beyond the limit then fails as it does on a full disk.
class FileSizeLimit {
   public:
    explicit FileSizeLimit(rlim_t bytes) : previous_handler_{std::signal(SIGXFSZ, SIG_IGN)} {
        REQUIRE(::getrlimit(RLIMIT_FSIZE, &previous_) == 0);
        rlimit const limit{.rlim_cur = bytes, .rlim_max = previous_.rlim_max};
        REQUIRE(::setrlimit(RLIMIT_FSIZE, &limit) == 0);
    }
    FileSizeLimit(FileSizeLimit const&) = delete;
    FileSizeLimit& operator=(FileSizeLimit const&) = delete;
    FileSizeLimit(FileSizeLimit&&) = delete;
    FileSizeLimit& operator=(FileSizeLimit&&) = delete;
    ~FileSizeLimit() {
        ::setrlimit(RLIMIT_FSIZE, &previous_);
        static_cast<void>(std::signal(SIGXFSZ, previous_handler_));
    }

   private:
    rlimit previous_{};
    void (*previous_handler_)(int);
};

}  // namespace

TEST_CASE("new histograms are empty", "[validation]") {
    SHiP::shannon::ValidationHistograms const histograms;
    CHECK(histograms.ubt_multiplicity.GetNEntries() == 0);
    CHECK(histograms.hit_x.GetNEntries() == 0);
    CHECK(histograms.sim_particle_vtx_z.GetNEntries() == 0);
}

TEST_CASE("an event adds one multiplicity entry per collection and one entry per hit",
          "[validation]") {
    SHiP::shannon::ValidationHistograms histograms;

    std::vector<SHiP::StrawTubesHit> const straws{straw_hit(1., 2., 3.), straw_hit(4., 5., 6.)};
    std::vector<SHiP::CaloHit> const calo{{.rec_hit = {.position = {7., 8., 9.}}}};
    std::vector<SHiP::SimHit> const sim_hits(5);
    std::vector<SHiP::SimParticle> const sim_particles(4);

    SHiP::shannon::fill(histograms, {}, {}, straws, calo, {}, sim_hits, sim_particles);
    SHiP::shannon::fill(histograms, {}, {}, {}, {}, {}, {}, {});

    // One entry per event, also for a collection that is empty.
    CHECK(histograms.ubt_multiplicity.GetNEntries() == 2);
    CHECK(histograms.straw_tubes_multiplicity.GetNEntries() == 2);
    CHECK(histograms.sim_hit_multiplicity.GetNEntries() == 2);
    // The multiplicity axis has one bin per count, starting at zero.
    CHECK(histograms.straw_tubes_multiplicity.GetBinContent(2) == 1.);
    CHECK(histograms.straw_tubes_multiplicity.GetBinContent(0) == 1.);
    CHECK(histograms.calorimeter_multiplicity.GetBinContent(1) == 1.);
    CHECK(histograms.sim_hit_multiplicity.GetBinContent(5) == 1.);
    CHECK(histograms.sim_particle_multiplicity.GetBinContent(4) == 1.);

    // The digitised hits of all detectors share the position histograms.
    CHECK(histograms.hit_x.GetNEntries() == 3);
    CHECK(histograms.hit_y.GetNEntries() == 3);
    CHECK(histograms.hit_z.GetNEntries() == 3);
    CHECK(histograms.sim_hit_x.GetNEntries() == 5);
    CHECK(histograms.sim_particle_vtx_x.GetNEntries() == 4);
}

TEST_CASE("the histograms are written to a file", "[validation]") {
    SHiP::shannon::ValidationHistograms histograms;
    std::vector<SHiP::StrawTubesHit> const straws{straw_hit(1., 2., 3.), straw_hit(4., 5., 6.)};
    SHiP::shannon::fill(histograms, {}, {}, straws, {}, {}, {}, {});

    TempDir const dir;
    auto const path = dir.path() / "validation.root";
    REQUIRE(SHiP::shannon::write_histograms(histograms, path));

    std::unique_ptr<TFile> const file{TFile::Open(path.c_str())};
    REQUIRE(file);
    CHECK(file->GetListOfKeys()->GetSize() == 16);

    auto const* multiplicity = file->Get<TH1>("h_straw_tubes_multiplicity");
    REQUIRE(multiplicity != nullptr);
    CHECK(multiplicity->GetEntries() == 1);
    CHECK(std::string{multiplicity->GetTitle()} == "Straw-tube hits per event");

    auto const* hit_x = file->Get<TH1>("h_hit_x");
    REQUIRE(hit_x != nullptr);
    CHECK(hit_x->GetEntries() == 2);
    CHECK(std::string{hit_x->GetXaxis()->GetTitle()} == "x [mm]");
}

TEST_CASE("a file that cannot be written is reported", "[validation]") {
    SHiP::shannon::ValidationHistograms const histograms;
    TempDir const dir;
    auto const path = dir.path() / "no_such_directory" / "validation.root";

    auto const written = SHiP::shannon::write_histograms(histograms, path);
    REQUIRE_FALSE(written);
    CHECK(written.error().contains(path.string()));
    CHECK_FALSE(std::filesystem::exists(path));
}

TEST_CASE("running out of space while writing is reported", "[validation]") {
    SHiP::shannon::ValidationHistograms const histograms;
    TempDir const dir;
    auto const path = dir.path() / "validation.root";
    REQUIRE(SHiP::shannon::write_histograms(histograms, path));
    auto const full_size = std::filesystem::file_size(path);

    // One byte short, so that only the end of the file cannot be written.
    FileSizeLimit const limit{full_size - 1};
    CHECK_FALSE(SHiP::shannon::write_histograms(histograms, path));
}
