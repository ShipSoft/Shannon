// SPDX-FileCopyrightText: 2026 CERN for the benefit of the SHiP Collaboration
//
// SPDX-License-Identifier: LGPL-3.0-or-later

// digitised_output_module.cpp — Phlex module plugin
//
// Output of the digitised hits:
//   - RNTuple parallel writer that stores each detector's hit collection in
//     its own RNTuple within a single ROOT output file, followed by the job's
//     provenance record
//   - Validation histograms, filled by a fold over the events
// Both files are finished by one node at the end of the job.

#include "TFile.h"
#include "TString.h"
#include "TSystem.h"
#include "phlex/core/product_selector.hpp"
#include "phlex/module.hpp"

#include <ROOT/RNTupleFillContext.hxx>
#include <ROOT/RNTupleFillStatus.hxx>
#include <ROOT/RNTupleModel.hxx>
#include <ROOT/RNTupleParallelWriter.hxx>

#include <SHiP/SimHit.hpp>
#include <SHiP/SimParticle.hpp>
#include <SHiP/detectors/CaloHit.hpp>
#include <SHiP/detectors/SBTHit.hpp>
#include <SHiP/detectors/StrawTubesHit.hpp>
#include <SHiP/detectors/TimeDetHit.hpp>
#include <SHiP/detectors/UBTHit.hpp>
#include <SHiP/io/Provenance.hpp>
#include <SHiP/shannon/validation_histograms.hpp>
#include <atomic>
#include <boost/json.hpp>
#include <cstdint>
#include <filesystem>
#include <map>
#include <memory>
#include <mutex>
#include <oneapi/tbb/enumerable_thread_specific.h>
#include <optional>
#include <spdlog/spdlog.h>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

namespace {

using ROOT::REntry;
using ROOT::RNTupleModel;
using ROOT::RNTupleParallelWriter;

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
        : filename_{filename}, file_{TFile::Open(filename.c_str(), "RECREATE")} {
        if (!file_ || file_->IsZombie()) {
            throw std::runtime_error{"Could not create ROOT output file: " + filename};
        }
    }

    TFile& file() { return *file_; }
    std::mutex& mutex() { return mutex_; }
    [[nodiscard]] std::string const& filename() const { return filename_; }

    // Write the file's directory and close it. Call once every RNTuple writer
    // of the file has been closed. Throws if ROOT recorded a write error, which
    // Close() can still do.
    void close() {
        file_->Write();
        file_->Close();
        if (file_->TestBit(TFile::kWriteError)) {
            throw std::runtime_error{"Could not write ROOT output file: " + filename_};
        }
    }

   private:
    std::string filename_;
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

    void write(std::vector<Hit> const& hits) {
        if (hits.empty()) {
            return;
        }
        auto& state = states_.local();

        if (!state.context) {
            state.context = writer_->CreateFillContext();
            state.entry = state.context->CreateEntry();
        }

        for (auto const& hit : hits) {
            *state.entry->template GetPtr<Hit>("hit") = hit;

            ROOT::RNTupleFillStatus status;
            state.context->FillNoFlush(*state.entry, status);

            if (status.ShouldFlushCluster()) {
                state.context->FlushColumns();

                std::scoped_lock const lock{file_service_.mutex()};
                state.context->FlushCluster();
            }
        }
    }

    // Flush what the fill contexts still hold and commit the RNTuple. Throws if
    // either fails; the destructors would do the same work but only log the
    // failure. Not thread-safe: call when no thread is writing any more.
    void close() {
        for (auto const& state : states_) {
            if (state.context) {
                state.context->FlushCluster();
            }
        }
        // CommitDataset() needs every fill context to be gone.
        states_.clear();
        writer_->CommitDataset();
        writer_.reset();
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
                // The record holds unsigned seeds; leave a negative one out
                // rather than fail the job over it.
                if (member.value().is_int64() && member.value().get_int64() < 0) {
                    spdlog::warn("digitised_output_module: seed {} = {} is negative, not recorded",
                                 name, member.value().get_int64());
                    continue;
                }
                seeds.emplace(std::move(name), member.value().to_number<std::uint64_t>());
            }
        }
    }
    return seeds;
}

// Append the provenance record (SHiP::JobProvenance) to the closed output
// file `filename`. `cells` is the number of data cells of the configured layer
// (spills, by default) that were written. Throws if the record cannot be
// written.
void write_provenance_record(std::string const& filename, ProvenanceConfig const& config,
                             std::uint64_t cells) {
    auto job = SHiP::io::make_job_provenance("Shannon");
    job.versions.emplace("shannon", SHANNON_VERSION);
    job.config = config.run_info;
    job.seeds = configured_seeds(config.run_info);
    job.external_files = config.external_files;
    for (auto const& [role, path] : config.external_files) {
        job.external_md5.emplace(role, SHiP::io::file_md5(path));
    }

    std::vector<SHiP::JobProvenance> ancestors;
    std::vector<SHiP::JobProvenance> parents;
    for (auto const& input : config.input_files) {
        auto const provenance = SHiP::io::read_provenance(input);
        if (provenance.jobs.empty()) {
            spdlog::warn("digitised_output_module: input '{}' has no provenance", input);
        }
        parents.insert(parents.end(), provenance.jobs.begin(), provenance.jobs.end());
        SHiP::io::add_input(job, ancestors, input, provenance);
    }
    // The PoT the digitised sample corresponds to is that of its inputs;
    // the configuration can supply it for inputs that do not record it.
    job.pot = config.pot;
    if (!job.pot) {
        job.pot = SHiP::io::sum_counts(parents).pot;
    }

    job.n_events_processed = cells;
    job.n_events_written = cells;

    SHiP::io::write_provenance(filename, job, ancestors);
    spdlog::info("digitised_output_module: wrote provenance to '{}'", filename);
}

// The path TFile::Open would open: ROOT expands ~ and $VAR in file names, and
// std::filesystem does not. Symbolic links are resolved as well.
std::filesystem::path resolve_root_path(std::string const& filename) {
    TString expanded{filename};
    if (gSystem->ExpandPathName(expanded)) {
        throw std::runtime_error("digitised_output_module: could not expand the file name '" +
                                 filename + "'");
    }
    return std::filesystem::weakly_canonical(expanded.Data());
}

// Remove the histogram file of an earlier job, so that a job that stops early
// does not leave it next to its own hits. Resolves symbolic links, so that a
// link to the file stays. Throws if the file cannot be removed.
void remove_previous_histograms(std::string const& filename) {
    auto const path = resolve_root_path(filename);
    if (!std::filesystem::is_regular_file(path)) {
        return;
    }
    std::error_code error;
    std::filesystem::remove(path, error);
    if (error) {
        throw std::runtime_error(
            "digitised_output_module: could not remove the previous histogram file '" + filename +
            "': " + error.message());
    }
}

// Writes every hit collection of a data cell to its own RNTuple of one file.
//
// write() is registered as a fold over the data cells and finish() as an
// observer of the fold's job-level result, so finish() runs once, after the
// last write(), and can fail the job. The destructor writes nothing itself.
class HitRNTupleWriter {
   public:
    HitRNTupleWriter(std::string const& filename, ProvenanceConfig provenance,
                     std::string histogram_filename)
        : file_service_{filename},
          calo_{file_service_, "calorimeter_hits"},
          sbt_{file_service_, "sbt_hits"},
          straw_{file_service_, "straw_tubes_hits"},
          timedet_{file_service_, "timing_detector_hits"},
          ubt_{file_service_, "ubt_hits"},
          simhits_{file_service_, "sim_hits"},
          simparticles_{file_service_, "sim_particles"},
          provenance_{std::move(provenance)},
          histogram_filename_{std::move(histogram_filename)} {}

    HitRNTupleWriter(HitRNTupleWriter const&) = delete;
    HitRNTupleWriter& operator=(HitRNTupleWriter const&) = delete;
    HitRNTupleWriter(HitRNTupleWriter&&) = delete;
    HitRNTupleWriter& operator=(HitRNTupleWriter&&) = delete;

    // Thread-safe. Counts the data cell in cells_written.
    void write(std::atomic<std::uint64_t>& cells_written, UBTHits const& ubt_hits,
               SBTHits const& sbt_hits, StrawTubesHits const& straw_tubes_hits,
               CaloHits const& calorimeter_hits, TimeDetHits const& timing_detector_hits,
               SimHits const& sim_hits, SimParticles const& sim_particles) {
        ubt_.write(ubt_hits);
        sbt_.write(sbt_hits);
        straw_.write(straw_tubes_hits);
        calo_.write(calorimeter_hits);
        timedet_.write(timing_detector_hits);
        simhits_.write(sim_hits);
        simparticles_.write(sim_particles);
        cells_written.fetch_add(1, std::memory_order_relaxed);
    }

    // Commit the RNTuples, close their file, append the provenance record to
    // it and write the histogram file. Throws if any of that fails.
    //
    // All of it happens here, one step after the other, because ROOT's file
    // and class bookkeeping is not thread-safe: as separate job-level nodes
    // the steps would run at the same time.
    void finish(std::uint64_t cells_written,
                SHiP::shannon::ValidationHistograms const& histograms) {
        calo_.close();
        sbt_.close();
        straw_.close();
        timedet_.close();
        ubt_.close();
        simhits_.close();
        simparticles_.close();
        file_service_.close();
        closed_ = true;

        // Write the histograms even if the provenance record fails: they are
        // the diagnostics of the run that failed. The job fails either way.
        std::string provenance_error;
        try {
            write_provenance_record(file_service_.filename(), provenance_, cells_written);
        } catch (std::exception const& e) {
            provenance_error = e.what();
        }

        auto const written = SHiP::shannon::write_histograms(histograms, histogram_filename_);
        if (!provenance_error.empty()) {
            throw std::runtime_error(
                "digitised_output_module: could not write the provenance record to '" +
                file_service_.filename() + "': " + provenance_error +
                (written ? "" : "; " + written.error()));
        }
        if (!written) {
            throw std::runtime_error("digitised_output_module: " + written.error());
        }
    }

    ~HitRNTupleWriter() {
        if (closed_) {
            return;
        }
        // The event loop did not complete, or finish() failed.
        // ROOT still commits what was written when the members are destroyed.
        try {
            spdlog::warn(
                "digitised_output_module: the job ended before '{}' was closed; the file is "
                "incomplete and has no provenance record, and the histogram file '{}' was not "
                "written",
                file_service_.filename(), histogram_filename_);
        } catch (...) {  // NOLINT(bugprone-empty-catch): logging must not throw from here
        }
    }

   private:
    // Declared first so it is destroyed last.
    RNTupleFileService file_service_;

    TypedHitWriter<SHiP::CaloHit> calo_;
    TypedHitWriter<SHiP::SBTHit> sbt_;
    TypedHitWriter<SHiP::StrawTubesHit> straw_;
    TypedHitWriter<SHiP::TimeDetHit> timedet_;
    TypedHitWriter<SHiP::UBTHit> ubt_;
    TypedHitWriter<SHiP::SimHit> simhits_;
    TypedHitWriter<SHiP::SimParticle> simparticles_;
    ProvenanceConfig provenance_;
    std::string histogram_filename_;
    bool closed_{false};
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
    // The full name of the node that creates the digitised hits,
    // "<plugin label>:<algorithm>".
    // Products of this plugin's own folds are created by
    // "<plugin label>:<algorithm>"; phlex passes the label as module_label.
    auto const label = config.get<std::string>("module_label");
    auto const own = [&label](std::string const& algorithm) {
        return phlex::node_name{label + ":" + algorithm};
    };
    auto const creator = phlex::node_name{
        config.get<std::string>("creator", std::string{"digitise_hits:digitise_hits"})};
    auto const layer = phlex::identifier{config.get<std::string>("layer", std::string{"spill"})};

    if (mode != "digi" && mode != "noop") {
        throw std::runtime_error("Unknown digitised_output_module mode: '" + mode +
                                 "' (expected 'digi' or 'noop')");
    }

    // Writing the histogram file would truncate the RNTuple
    // output if both are configured to the same path.
    if (resolve_root_path(rntuple_file) == resolve_root_path(histo_file)) {
        throw std::runtime_error(
            "digitised_output_module: rntuple_file and histo_file must "
            "differ (both resolve to '" +
            rntuple_file + "')");
    }

    auto selector = [&creator, &layer](char const* suffix) {
        return product_selector{
            .creator = creator, .layer = layer, .suffix = phlex::identifier{suffix}};
    };

    auto passthrough = [&layer](char const* suffix) {
        return product_selector{
            .creator = "rntuple_source", .layer = layer, .suffix = phlex::identifier{suffix}};
    };

    // Positional: must match the parameter order of the observe() overloads.
    auto const hit_selectors = [&selector, &passthrough, &layer](auto& registered) {
        return registered.input_family(selector("ubt_hits"), selector("sbt_hits"),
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

    // Before the writer replaces the RNTuple file, so that a failure here leaves
    // the earlier job's output as it was.
    remove_previous_histograms(histo_file);

    auto const writer = m.make<HitRNTupleWriter>(rntuple_file, std::move(provenance), histo_file);

    // The fold's accumulator counts the data cells written. Its job-level
    // result is what finish() waits for.
    auto registered_writer =
        writer.fold("write_hits", &HitRNTupleWriter::write, concurrency::unlimited, "job");
    hit_selectors(registered_writer).output_product_suffixes("cells_written");

    // The histograms are a value that a serial fold fills event by event, so
    // filling needs no synchronisation. The result is a product of the job.
    auto registered_histograms = m.fold(
        "fill_validation_histograms",
        [](SHiP::shannon::ValidationHistograms& histograms, UBTHits const& ubt_hits,
           SBTHits const& sbt_hits, StrawTubesHits const& straw_tubes_hits,
           CaloHits const& calorimeter_hits, TimeDetHits const& timing_detector_hits,
           SimHits const& sim_hits, SimParticles const& sim_particles) {
            SHiP::shannon::fill(histograms, ubt_hits, sbt_hits, straw_tubes_hits, calorimeter_hits,
                                timing_detector_hits, sim_hits, sim_particles);
        },
        concurrency::serial, "job");
    hit_selectors(registered_histograms).output_product_suffixes("validation_histograms");

    // Runs once, after the last data cell has been written and histogrammed. A
    // job that stops during the event loop leaves no histogram file.
    writer.observe("finish_output", &HitRNTupleWriter::finish, concurrency::serial)
        .input_family(
            product_selector{
                .creator = own("write_hits"), .layer = "job", .suffix = "cells_written"},
            product_selector{.creator = own("fill_validation_histograms"),
                             .layer = "job",
                             .suffix = "validation_histograms"});
}
