// SPDX-FileCopyrightText: 2026 CERN for the benefit of the SHiP Collaboration
//
// SPDX-License-Identifier: LGPL-3.0-or-later

// digitised_output_module.cpp — Phlex module plugin
//
// Observers for digitised output:
//   - RNTuple parallel writer that stores each detector's hit collection in
//     its own RNTuple within a single ROOT output file
//   - Validation histograms

#include "TFile.h"
#include "TH1D.h"
#include "phlex/core/product_selector.hpp"
#include "phlex/module.hpp"

#include <ROOT/Hist/ConvertToTH1.hxx>
#include <ROOT/RFile.hxx>
#include <ROOT/RHist.hxx>
#include <ROOT/RHistConcurrentFiller.hxx>
#include <ROOT/RHistFillContext.hxx>
#include <ROOT/RNTupleFillContext.hxx>
#include <ROOT/RNTupleFillStatus.hxx>
#include <ROOT/RNTupleModel.hxx>
#include <ROOT/RNTupleParallelWriter.hxx>
#include <ROOT/RVersion.hxx>
#include <type_traits>

#include <SHiP/SimHit.hpp>
#include <SHiP/SimParticle.hpp>
#include <SHiP/detectors/CaloHit.hpp>
#include <SHiP/detectors/SBTHit.hpp>
#include <SHiP/detectors/StrawTubesHit.hpp>
#include <SHiP/detectors/TimeDetHit.hpp>
#include <SHiP/detectors/UBTHit.hpp>
#include <SHiP/io/Provenance.hpp>
#include <atomic>
#include <boost/json.hpp>
#include <cstdint>
#include <cstdio>
#include <exception>
#include <filesystem>
#include <iterator>
#include <map>
#include <memory>
#include <mutex>
#include <oneapi/tbb/enumerable_thread_specific.h>
#include <optional>
#include <spdlog/spdlog.h>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

using ROOT::REntry;
using ROOT::RNTupleModel;
using ROOT::RNTupleParallelWriter;
#if ROOT_VERSION_CODE >= ROOT_VERSION(6, 42, 0)
using ROOT::RFile;
#else
using ROOT::Experimental::RFile;
#endif
using ROOT::Experimental::RHist;
using ROOT::Experimental::RHistConcurrentFiller;
using ROOT::Experimental::RHistFillContext;

using UBTHits = std::vector<SHiP::UBTHit>;
using SBTHits = std::vector<SHiP::SBTHit>;
using StrawTubesHits = std::vector<SHiP::StrawTubesHit>;
using CaloHits = std::vector<SHiP::CaloHit>;
using TimeDetHits = std::vector<SHiP::TimeDetHit>;
using SimHits = std::vector<SHiP::SimHit>;
using SimParticles = std::vector<SHiP::SimParticle>;

class RNTupleFileService {
   public:
    explicit RNTupleFileService(std::string const& filename)
        : file_{TFile::Open(filename.c_str(), "RECREATE")} {
        if (!file_ || file_->IsZombie()) {
            throw std::runtime_error{"Could not create ROOT output file: " + filename};
        }
    }

    TFile& file() { return *file_; }
    std::mutex& mutex() { return mutex_; }

   private:
    // Keep this before file_, or explicitly destroy the writers before this
    // service is destroyed.
    std::unique_ptr<TFile> file_;
    std::mutex mutex_;
};

template <typename Hit>
class TypedHitWriter {
   public:
    TypedHitWriter(RNTupleFileService& file_service, std::string_view ntuple_name)
        : file_service_{file_service} {
        auto model = ROOT::RNTupleModel::CreateBare();
        model->MakeField<Hit>("hit");

        std::scoped_lock const lock{file_service_.mutex()};

        writer_ = ROOT::RNTupleParallelWriter::Append(std::move(model), ntuple_name,
                                                      file_service_.file());
    }

    void write(Hit const& hit) {
        auto& state = states_.local();

        if (!state.context) {
            state.context = writer_->CreateFillContext();
            state.entry = state.context->CreateEntry();
        }

        *state.entry->template GetPtr<Hit>("hit") = hit;

        ROOT::RNTupleFillStatus status;
        state.context->FillNoFlush(*state.entry, status);

        if (status.ShouldFlushCluster()) {
            state.context->FlushColumns();

            std::scoped_lock const lock{file_service_.mutex()};
            state.context->FlushCluster();
        }
    }

   private:
    struct FillState {
        std::shared_ptr<ROOT::RNTupleFillContext> context;
        std::unique_ptr<ROOT::REntry> entry;
    };

    RNTupleFileService& file_service_;
    std::unique_ptr<ROOT::RNTupleParallelWriter> writer_;
    tbb::enumerable_thread_specific<FillState> states_;
};

// What the workflow tells the output module about the job, for its provenance
// record. phlex gives a module only its own configuration block, so anything
// from the rest of the job reaches it through here.
struct ProvenanceConfig {
    // The whole job configuration as JSON.
    std::string run_info;
    // The simulation files the job digitised; their provenance is copied into
    // this file's ancestors.
    std::vector<std::string> input_files;
    // Protons on target, if the inputs do not all say.
    std::optional<double> pot;
    // Files the job depends on, by role; hashed when the record is written.
    std::map<std::string, std::string> external_files;
};

// Seeds the configuration sets: every `seed` or `*_seed` integer of a source
// or module block, keyed by block name, or by "<block>.<key>" for a `*_seed`.
std::map<std::string, std::uint64_t> configured_seeds(std::string const& run_info) {
    std::map<std::string, std::uint64_t> seeds;
    if (run_info.empty()) {
        return seeds;
    }
    auto const job = boost::json::parse(run_info);
    if (!job.is_object()) {
        return seeds;
    }
    for (auto const& group : job.as_object()) {
        if (!group.value().is_object()) {
            continue;
        }
        for (auto const& block : group.value().as_object()) {
            if (!block.value().is_object()) {
                continue;
            }
            for (auto const& member : block.value().as_object()) {
                std::string_view const key = member.key();
                bool const is_seed = key == "seed" || key.ends_with("_seed");
                if (!is_seed || !(member.value().is_int64() || member.value().is_uint64())) {
                    continue;
                }
                std::string name{block.key()};
                if (key != "seed") {
                    name += '.';
                    name += key;
                }
                seeds.emplace(std::move(name), member.value().to_number<std::uint64_t>());
            }
        }
    }
    return seeds;
}

// Writes the provenance record (SHiP::JobProvenance) when destroyed. A
// HitRNTupleWriter declares it first, so it outlives the RNTuple writers and
// the file, and the record is appended once the hits are committed. The
// counts are data cells of the configured layer (spills, by default).
class ProvenanceOnClose {
   public:
    ProvenanceOnClose(std::string filename, ProvenanceConfig config)
        : filename_{std::move(filename)}, config_{std::move(config)} {}

    ProvenanceOnClose(ProvenanceOnClose const&) = delete;
    ProvenanceOnClose& operator=(ProvenanceOnClose const&) = delete;
    ProvenanceOnClose(ProvenanceOnClose&&) = delete;
    ProvenanceOnClose& operator=(ProvenanceOnClose&&) = delete;

    void count_cell() { cells_.fetch_add(1, std::memory_order_relaxed); }

    ~ProvenanceOnClose() noexcept {
        try {
            write();
        } catch (std::exception const& e) {
            try {
                spdlog::error("digitised_output_module: failed to write provenance to '{}': {}",
                              filename_, e.what());
            } catch (...) {
                (void)std::fputs("digitised_output_module: logging an error failed\n", stderr);
            }
        }
    }

   private:
    void write() const {
        auto job = SHiP::io::make_job_provenance("Shannon");
        job.versions.emplace("shannon", SHANNON_VERSION);
        job.config = config_.run_info;
        job.seeds = configured_seeds(config_.run_info);
        job.external_files = config_.external_files;
        for (auto const& [role, path] : config_.external_files) {
            job.external_md5.emplace(role, SHiP::io::file_md5(path));
        }

        std::vector<SHiP::JobProvenance> ancestors;
        std::vector<SHiP::JobProvenance> parents;
        for (auto const& input : config_.input_files) {
            auto const provenance = SHiP::io::read_provenance(input);
            if (provenance.jobs.empty()) {
                spdlog::warn("digitised_output_module: input '{}' has no provenance", input);
            }
            parents.insert(parents.end(), provenance.jobs.begin(), provenance.jobs.end());
            SHiP::io::add_input(job, ancestors, input, provenance);
        }
        // The PoT the digitised sample corresponds to is that of its inputs;
        // the configuration can supply it for inputs that do not record it.
        job.pot = config_.pot;
        if (!job.pot) {
            job.pot = SHiP::io::sum_counts(parents).pot;
        }

        auto const cells = cells_.load();
        job.n_events_processed = cells;
        job.n_events_written = cells;

        SHiP::io::write_provenance(filename_, job, ancestors);
        spdlog::info("digitised_output_module: wrote provenance to '{}'", filename_);
    }

    std::string filename_;
    ProvenanceConfig config_;
    std::atomic<std::uint64_t> cells_{0};
};

class HitRNTupleWriter {
   public:
    HitRNTupleWriter(std::string const& filename, ProvenanceConfig provenance)
        : provenance_{filename, std::move(provenance)},
          file_service_{filename},
          calo_{file_service_, "calorimeter_hits"},
          sbt_{file_service_, "sbt_hits"},
          straw_{file_service_, "straw_tubes_hits"},
          timedet_{file_service_, "timing_detector_hits"},
          ubt_{file_service_, "ubt_hits"},
          simhits_{file_service_, "sim_hits"},
          simparticles_{file_service_, "sim_particles"} {}

    // Every data cell carries each collection once; the calorimeter's is
    // the one counted.
    void write_calo(std::vector<SHiP::CaloHit> const& hits) {
        provenance_.count_cell();
        for (auto const& hit : hits) {
            calo_.write(hit);
        }
    }

    void write_sbt(std::vector<SHiP::SBTHit> const& hits) {
        for (auto const& hit : hits) {
            sbt_.write(hit);
        }
    }

    void write_straw(std::vector<SHiP::StrawTubesHit> const& hits) {
        for (auto const& hit : hits) {
            straw_.write(hit);
        }
    }

    void write_timedet(std::vector<SHiP::TimeDetHit> const& hits) {
        for (auto const& hit : hits) {
            timedet_.write(hit);
        }
    }

    void write_ubt(std::vector<SHiP::UBTHit> const& hits) {
        for (auto const& hit : hits) {
            ubt_.write(hit);
        }
    }

    void write_sim_hits(std::vector<SHiP::SimHit> const& hits) {
        for (auto const& hit : hits) {
            simhits_.write(hit);
        }
    }

    void write_sim_particles(std::vector<SHiP::SimParticle> const& particles) {
        for (auto const& ptcl : particles) {
            simparticles_.write(ptcl);
        }
    }

   private:
    // Declared first so it is destroyed last: it appends the provenance once
    // the RNTuple writers have committed and the file is closed.
    ProvenanceOnClose provenance_;
    // Destroyed after the writers, which commit into it.
    RNTupleFileService file_service_;

    TypedHitWriter<SHiP::CaloHit> calo_;
    TypedHitWriter<SHiP::SBTHit> sbt_;
    TypedHitWriter<SHiP::StrawTubesHit> straw_;
    TypedHitWriter<SHiP::TimeDetHit> timedet_;
    TypedHitWriter<SHiP::UBTHit> ubt_;
    TypedHitWriter<SHiP::SimHit> simhits_;
    TypedHitWriter<SHiP::SimParticle> simparticles_;
};

using HistD = RHist<double>;
using FillerD = RHistConcurrentFiller<double>;
using ContextD = RHistFillContext<double>;

std::shared_ptr<HistD> make_hist(int nbins, double low, double high) {
    return std::make_shared<HistD>(static_cast<std::uint64_t>(nbins), std::make_pair(low, high));
}

// Validation histograms for digitised hits (thread-safe via per-thread
// RHistFillContext atomic fillers)
class DigiHistogrammer {
   public:
    explicit DigiHistogrammer(std::string filename)
        : filename_{std::move(filename)},
          h_ubt_multiplicity_{make_hist(1000, -0.5, 999.5)},
          h_sbt_multiplicity_{make_hist(1000, -0.5, 999.5)},
          h_straw_tubes_multiplicity_{make_hist(1000, -0.5, 999.5)},
          h_calorimeter_multiplicity_{make_hist(1000, -0.5, 999.5)},
          h_timing_detector_multiplicity_{make_hist(1000, -0.5, 999.5)},
          h_sim_hit_multiplicity_{make_hist(1000, -0.5, 999.5)},
          h_sim_particle_multiplicity_{make_hist(1000, -0.5, 999.5)},
          h_hit_x_{make_hist(200, -3000., 3000.)},
          h_hit_y_{make_hist(200, -6000., 6000.)},
          h_hit_z_{make_hist(200, -1000., 120000.)},
          h_sim_hit_x_{make_hist(200, -3000., 3000.)},
          h_sim_hit_y_{make_hist(200, -6000., 6000.)},
          h_sim_hit_z_{make_hist(200, -1000., 120000.)},
          h_sim_particle_vtx_x_{make_hist(200, -100., 100.)},
          h_sim_particle_vtx_y_{make_hist(200, -100., 100.)},
          h_sim_particle_vtx_z_{make_hist(200, -100., 1000.)},
          f_ubt_multiplicity_{h_ubt_multiplicity_},
          f_sbt_multiplicity_{h_sbt_multiplicity_},
          f_straw_tubes_multiplicity_{h_straw_tubes_multiplicity_},
          f_calorimeter_multiplicity_{h_calorimeter_multiplicity_},
          f_timing_detector_multiplicity_{h_timing_detector_multiplicity_},
          f_sim_hit_multiplicity_{h_sim_hit_multiplicity_},
          f_sim_particle_multiplicity_{h_sim_particle_multiplicity_},
          f_hit_x_{h_hit_x_},
          f_hit_y_{h_hit_y_},
          f_hit_z_{h_hit_z_},
          f_sim_hit_x_{h_sim_hit_x_},
          f_sim_hit_y_{h_sim_hit_y_},
          f_sim_hit_z_{h_sim_hit_z_},
          f_sim_particle_vtx_x_{h_sim_particle_vtx_x_},
          f_sim_particle_vtx_y_{h_sim_particle_vtx_y_},
          f_sim_particle_vtx_z_{h_sim_particle_vtx_z_} {}

    void observe(UBTHits const& ubt_hits, SBTHits const& sbt_hits,
                 StrawTubesHits const& straw_tubes_hits, CaloHits const& calorimeter_hits,
                 TimeDetHits const& timing_detector_hits, SimHits const& sim_hits,
                 SimParticles const& sim_particles) {
        auto& ctxs = fill_contexts_.local();
        if (!ctxs.ubt_multiplicity) {
            ctxs.ubt_multiplicity = f_ubt_multiplicity_.CreateFillContext();
            ctxs.sbt_multiplicity = f_sbt_multiplicity_.CreateFillContext();
            ctxs.straw_tubes_multiplicity = f_straw_tubes_multiplicity_.CreateFillContext();
            ctxs.calorimeter_multiplicity = f_calorimeter_multiplicity_.CreateFillContext();
            ctxs.timing_detector_multiplicity = f_timing_detector_multiplicity_.CreateFillContext();
            ctxs.sim_hit_multiplicity = f_sim_hit_multiplicity_.CreateFillContext();
            ctxs.sim_particle_multiplicity = f_sim_particle_multiplicity_.CreateFillContext();
            ctxs.hit_x = f_hit_x_.CreateFillContext();
            ctxs.hit_y = f_hit_y_.CreateFillContext();
            ctxs.hit_z = f_hit_z_.CreateFillContext();
            ctxs.sim_hit_x = f_sim_hit_x_.CreateFillContext();
            ctxs.sim_hit_y = f_sim_hit_y_.CreateFillContext();
            ctxs.sim_hit_z = f_sim_hit_z_.CreateFillContext();
            ctxs.sim_particle_vtx_x = f_sim_particle_vtx_x_.CreateFillContext();
            ctxs.sim_particle_vtx_y = f_sim_particle_vtx_y_.CreateFillContext();
            ctxs.sim_particle_vtx_z = f_sim_particle_vtx_z_.CreateFillContext();
        }

        auto const observe_hits = [&ctxs](auto const& hits, ContextD& multiplicity) {
            multiplicity.Fill(static_cast<double>(hits.size()));
            using HitT = std::remove_cvref_t<decltype(*std::begin(hits))>;
            for (auto const& hit : hits) {
                // FIXME: This is a fudge until the hit classes get sorted
                if constexpr (std::is_same_v<HitT, SHiP::SimHit>) {
                    ctxs.sim_hit_x->Fill(hit.position[0]);
                    ctxs.sim_hit_y->Fill(hit.position[1]);
                    ctxs.sim_hit_z->Fill(hit.position[2]);
                } else if constexpr (std::is_same_v<HitT, SHiP::SimParticle>) {
                    ctxs.sim_particle_vtx_x->Fill(hit.vertex[0]);
                    ctxs.sim_particle_vtx_y->Fill(hit.vertex[1]);
                    ctxs.sim_particle_vtx_z->Fill(hit.vertex[2]);
                } else {
                    ctxs.hit_x->Fill(hit.rec_hit.position[0]);
                    ctxs.hit_y->Fill(hit.rec_hit.position[1]);
                    ctxs.hit_z->Fill(hit.rec_hit.position[2]);
                }
            }
        };

        observe_hits(ubt_hits, *ctxs.ubt_multiplicity);
        observe_hits(sbt_hits, *ctxs.sbt_multiplicity);
        observe_hits(straw_tubes_hits, *ctxs.straw_tubes_multiplicity);
        observe_hits(calorimeter_hits, *ctxs.calorimeter_multiplicity);
        observe_hits(timing_detector_hits, *ctxs.timing_detector_multiplicity);
        observe_hits(sim_hits, *ctxs.sim_hit_multiplicity);
        observe_hits(sim_particles, *ctxs.sim_particle_multiplicity);
    }

    ~DigiHistogrammer() {
        // Destroy per-thread fill contexts so their stats flush back into the
        // histograms before we read them, and so the concurrent fillers see no
        // live contexts at their own destruction (which would std::terminate).
        fill_contexts_.clear();
        try {
            auto file = RFile::Recreate(filename_);
            auto const put = [&](char const* name, char const* title, HistD const& h) {
                auto th1 = ROOT::Experimental::Hist::ConvertToTH1D(h);
                th1->SetNameTitle(name, title);
                file->Put(name, *th1);
            };
            put("h_ubt_multiplicity", "UBT hits per event;N;Events", *h_ubt_multiplicity_);
            put("h_sbt_multiplicity", "SBT hits per event;N;Events", *h_sbt_multiplicity_);
            put("h_straw_tubes_multiplicity", "Straw-tube hits per event;N;Events",
                *h_straw_tubes_multiplicity_);
            put("h_calorimeter_multiplicity", "Calorimeter hits per event;N;Events",
                *h_calorimeter_multiplicity_);
            put("h_timing_detector_multiplicity", "Timing-detector hits per event;N;Events",
                *h_timing_detector_multiplicity_);
            put("h_sim_hit_multiplicity", "Simulated hits per event;N;Events",
                *h_sim_hit_multiplicity_);
            put("h_sim_particle_multiplicity", "Simulated particles per event;N;Events",
                *h_sim_particle_multiplicity_);
            put("h_hit_x", "Digitised hit x position;x [mm];Entries", *h_hit_x_);
            put("h_hit_y", "Digitised hit y position;y [mm];Entries", *h_hit_y_);
            put("h_hit_z", "Digitised hit z position;z [mm];Entries", *h_hit_z_);
            put("h_sim_hit_x", "Simulated hit x position;x [mm];Entries", *h_sim_hit_x_);
            put("h_sim_hit_y", "Simulated hit y position;y [mm];Entries", *h_sim_hit_y_);
            put("h_sim_hit_z", "Simulated hit z position;z [mm];Entries", *h_sim_hit_z_);
            put("h_sim_particle_vtx_x", "Simulated particle vtx x position;x [mm];Entries",
                *h_sim_particle_vtx_x_);
            put("h_sim_particle_vtx_y", "Simulated particle vtx y position;y [mm];Entries",
                *h_sim_particle_vtx_y_);
            put("h_sim_particle_vtx_z", "Simulated particle vtx z position;z [mm];Entries",
                *h_sim_particle_vtx_z_);
        } catch (std::exception const& e) {
            // RException, filesystem errors etc. — must not escape the destructor.
            try {
                spdlog::error(
                    "digitised_output_module: failed to write validation histograms to '{}': {}",
                    filename_, e.what());
            } catch (...) {
            }
        }
    }

   private:
    struct FillContexts {
        std::shared_ptr<ContextD> ubt_multiplicity;
        std::shared_ptr<ContextD> sbt_multiplicity;
        std::shared_ptr<ContextD> straw_tubes_multiplicity;
        std::shared_ptr<ContextD> calorimeter_multiplicity;
        std::shared_ptr<ContextD> timing_detector_multiplicity;
        std::shared_ptr<ContextD> sim_hit_multiplicity;
        std::shared_ptr<ContextD> sim_particle_multiplicity;
        std::shared_ptr<ContextD> hit_x;
        std::shared_ptr<ContextD> hit_y;
        std::shared_ptr<ContextD> hit_z;
        std::shared_ptr<ContextD> sim_hit_x;
        std::shared_ptr<ContextD> sim_hit_y;
        std::shared_ptr<ContextD> sim_hit_z;
        std::shared_ptr<ContextD> sim_particle_vtx_x;
        std::shared_ptr<ContextD> sim_particle_vtx_y;
        std::shared_ptr<ContextD> sim_particle_vtx_z;
    };

    std::string filename_;
    std::shared_ptr<HistD> h_ubt_multiplicity_, h_sbt_multiplicity_, h_straw_tubes_multiplicity_,
        h_calorimeter_multiplicity_, h_timing_detector_multiplicity_, h_sim_hit_multiplicity_,
        h_sim_particle_multiplicity_;
    std::shared_ptr<HistD> h_hit_x_, h_hit_y_, h_hit_z_, h_sim_hit_x_, h_sim_hit_y_, h_sim_hit_z_,
        h_sim_particle_vtx_x_, h_sim_particle_vtx_y_, h_sim_particle_vtx_z_;
    FillerD f_ubt_multiplicity_, f_sbt_multiplicity_, f_straw_tubes_multiplicity_,
        f_calorimeter_multiplicity_, f_timing_detector_multiplicity_, f_sim_hit_multiplicity_,
        f_sim_particle_multiplicity_;
    FillerD f_hit_x_, f_hit_y_, f_hit_z_, f_sim_hit_x_, f_sim_hit_y_, f_sim_hit_z_,
        f_sim_particle_vtx_x_, f_sim_particle_vtx_y_, f_sim_particle_vtx_z_;
    tbb::enumerable_thread_specific<FillContexts> fill_contexts_;
};

// No-op observer for benchmarking pure framework overhead.
class DigiNoop {
   public:
    void observe(UBTHits const&, SBTHits const&, StrawTubesHits const&, CaloHits const&,
                 TimeDetHits const&, SimHits const&, SimParticles const&) {}
};

}  // namespace

PHLEX_REGISTER_ALGORITHMS(m, config) {
    using namespace phlex;

    auto const mode = config.get<std::string>("mode", std::string{"digi"});
    auto const rntuple_file =
        config.get<std::string>("rntuple_file", std::string{"digitised_hits.root"});
    auto const histo_file =
        config.get<std::string>("histo_file", std::string{"digi_validation.root"});
    auto const creator = phlex::experimental::identifier{
        config.get<std::string>("creator", std::string{"digitise_hits"})};
    auto const layer =
        phlex::experimental::identifier{config.get<std::string>("layer", std::string{"spill"})};

    if (mode != "digi" && mode != "noop") {
        throw std::runtime_error("Unknown digitised_output_module mode: '" + mode +
                                 "' (expected 'digi' or 'noop')");
    }

    // Recreating the histogram file at teardown would truncate the RNTuple
    // output if both are configured to the same path.
    if (std::filesystem::weakly_canonical(rntuple_file) ==
        std::filesystem::weakly_canonical(histo_file)) {
        throw std::runtime_error(
            "digitised_output_module: rntuple_file and histo_file must "
            "differ (both resolve to '" +
            rntuple_file + "')");
    }

    auto selector = [&creator, &layer](char const* suffix) {
        return product_selector{
            .creator = creator, .layer = layer, .suffix = phlex::experimental::identifier{suffix}};
    };

    auto passthrough = [&layer](char const* suffix) {
        return product_selector{.creator = "rntuple_source",
                                .layer = layer,
                                .suffix = phlex::experimental::identifier{suffix}};
    };

    // Positional: must match the parameter order of the observe() overloads.
    auto const hit_selectors = [&selector, &passthrough, &layer](auto& registered) {
        registered.input_family(selector("ubt_hits"), selector("sbt_hits"),
                                selector("straw_tubes_hits"), selector("calorimeter_hits"),
                                selector("timing_detector_hits"), passthrough("sim_hits"),
                                passthrough("sim_particles"));
    };

    if (mode == "noop") {
        auto const noop = m.make<DigiNoop>();
        auto registered = noop.observe("noop", &DigiNoop::observe, concurrency::unlimited);
        hit_selectors(registered);
        return;
    }

    // What goes into the provenance record beyond the counts; phlex gives a
    // module only its own block, so the workflow passes these on.
    ProvenanceConfig provenance{
        .run_info = config.get<std::string>("run_info", std::string{}),
        .input_files = config.get<std::vector<std::string>>("input_files", {}),
        .pot = config.get_if_present<double>("pot"),
        .external_files = config.get<std::map<std::string, std::string>>("external_files", {}),
    };
    if (provenance.pot && !(*provenance.pot > 0.0)) {
        throw std::runtime_error("digitised_output_module: pot must be positive");
    }

    auto const writer = m.make<HitRNTupleWriter>(rntuple_file, std::move(provenance));

    writer.observe("write_calo_hits", &HitRNTupleWriter::write_calo, concurrency::unlimited)
        .input_family(selector("calorimeter_hits"));

    writer.observe("write_sbt_hits", &HitRNTupleWriter::write_sbt, concurrency::unlimited)
        .input_family(selector("sbt_hits"));

    writer.observe("write_straw_hits", &HitRNTupleWriter::write_straw, concurrency::unlimited)
        .input_family(selector("straw_tubes_hits"));

    writer.observe("write_timedet_hits", &HitRNTupleWriter::write_timedet, concurrency::unlimited)
        .input_family(selector("timing_detector_hits"));

    writer.observe("write_ubt_hits", &HitRNTupleWriter::write_ubt, concurrency::unlimited)
        .input_family(selector("ubt_hits"));

    writer.observe("write_sim_hits", &HitRNTupleWriter::write_sim_hits, concurrency::unlimited)
        .input_family(passthrough("sim_hits"));

    writer
        .observe("write_sim_particles", &HitRNTupleWriter::write_sim_particles,
                 concurrency::unlimited)
        .input_family(passthrough("sim_particles"));

    auto const histogrammer = m.make<DigiHistogrammer>(histo_file);
    auto registered_histogrammer =
        histogrammer.observe("validate", &DigiHistogrammer::observe, concurrency::unlimited);
    hit_selectors(registered_histogrammer);
}
