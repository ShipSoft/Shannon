// SPDX-FileCopyrightText: 2026 CERN for the benefit of the SHiP Collaboration
//
// SPDX-License-Identifier: LGPL-3.0-or-later

// read_sim_file.cpp — Phlex source plugin
//
// Provides simulated particles and hits read from an RNTuple file.

#include "phlex/configuration.hpp"
#include "phlex/core/product_selector.hpp"
#include "phlex/model/data_cell_index.hpp"
#include "phlex/module.hpp"
#include "phlex/source.hpp"
#include "utilities/approx_sorted_random.hpp"
#include "utilities/global_event_rank.hpp"
#include "utilities/sorted_random.hpp"

#include <ROOT/RNTupleReader.hxx>
#include <ROOT/RNTupleView.hxx>
#include <TFile.h>

#include <SHiP/SimHit.hpp>
#include <SHiP/SimParticle.hpp>
#include <SHiP/io/Provenance.hpp>
#include <SHiP/random/philox_rng.hpp>
#include <SHiP/shannon/streams.hpp>
#include <cmath>
#include <concepts>
#include <cstdint>
#include <format>
#include <limits>
#include <memory>
#include <optional>
#include <random>
#include <spdlog/spdlog.h>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

using namespace phlex;
using namespace phlex::experimental::literals;

namespace {
template <typename T>
concept TimeGenerator = requires(T& g, std::uint64_t n) {
    { g.next(n) } -> std::convertible_to<double>;
};

template <TimeGenerator TimeGen>
void register_time_provider(auto& m, std::shared_ptr<TimeGen> gen,
                            std::shared_ptr<ROOT::RNTupleReader> reader,
                            std::shared_ptr<ROOT::RNTupleView<std::uint64_t>> view,
                            std::shared_ptr<global_event_rank const> rank,
                            phlex::experimental::identifier const& layer) {
    // Provide a random time, ordered by the event's rank in the whole file.
    m.provide(
         "provide_time",
         [gen = std::move(gen), reader = std::move(reader), view = std::move(view),
          rank = std::move(rank)](data_cell_index const& id) -> double {
             auto const entry_index = static_cast<ROOT::NTupleSize_t>(id.number());
             return gen->next((*rank)(entry_index, (*view)(entry_index)));
         },
         concurrency::serial)
        .output_product("rntuple_source", "time", layer);
}

// The event counts of each job in the file's provenance, in file order: one
// record per job, so a file merged with hadd has several. Empty for files
// written before aegir recorded provenance.
std::vector<job_counts> read_job_counts(std::string const& filename) {
    auto const provenance = SHiP::io::read_provenance(filename);
    std::vector<job_counts> jobs;
    jobs.reserve(provenance.jobs.size());
    for (auto const& job : provenance.jobs) {
        jobs.push_back({.n_written = job.n_events_written, .n_processed = job.n_events_processed});
    }
    return jobs;
}

// Reproducibility is opt-in, as in aegir: without a configured time_seed, draw
// one so independent jobs get independent times, and log it so any run can
// still be reproduced.
std::uint32_t resolve_time_seed(phlex::configuration const& config) {
    auto const configured = config.get_if_present<std::int64_t>("time_seed");
    if (configured && (*configured < 0 ||
                       std::cmp_greater(*configured, std::numeric_limits<std::uint32_t>::max()))) {
        throw std::invalid_argument("read_sim_file: time_seed " + std::to_string(*configured) +
                                    " is outside the valid range [0, 4294967295]");
    }
    if (configured) {
        return static_cast<std::uint32_t>(*configured);
    }
    auto const seed = static_cast<std::uint32_t>(std::random_device{}());
    spdlog::info(
        "read_sim_file: no time_seed configured; drew {}. Set 'time_seed: {}' to reproduce this "
        "run",
        seed, seed);
    return seed;
}

}  // namespace

PHLEX_REGISTER_PROVIDERS(m, config) {
    auto const input_file = config.get<std::string>("input_file");
    auto const ntuple_name = config.get<std::string>("ntuple_name");
    auto const particles_field =
        config.get<std::string>("particles_field", std::string{"sim_particles"});
    auto const hits_field = config.get<std::string>("hits_field", std::string{"sim_hits"});
    auto const layer = phlex::experimental::identifier{config.get<std::string>("layer")};
    double const spill_time_ns = 1.2e9;         // Total length of a spill in ns
    double const nominal_pot_per_spill = 4e13;  // PoT per spill

    auto const time_gen_mode =
        config.get<std::string>("time_generator", std::string{"approximate"});

    if (time_gen_mode != "approximate" && time_gen_mode != "exact") {
        throw std::invalid_argument("time_generator must be 'approximate' or 'exact'. You put: " +
                                    time_gen_mode);
    }
    // This is an option for the exact generator to set the cache depth. Only change if you know
    // what you are doing
    auto const time_cache_depth = config.get<int>("time_cache_depth", 10);
    // This is an option for the exact generator to set the max size of the group before switching
    // to uniform sample. Only change if you know what you are doing
    auto const max_group_size = config.get<int>("max_group_size", 1000);

    // Open the file through TFile once so ROOT learns the class layouts stored
    // in it. Without them, ROOT 6.40.04 aborts in RFieldMeta when data-model's
    // I/O rules have to convert an older class version (e.g. aegir 0.4 output,
    // written with data-model 0.5). RNTupleReader::Open by path does not load
    // them. The fix is on ROOT's 6.40 patches branch (root-project/root#23293)
    // but not in a release yet; drop this block once pixi.lock has it.
    // The layouts stay registered after the file is closed, so the readers
    // below keep their own independent file handles.
    {
        std::unique_ptr<TFile> const file{TFile::Open(input_file.c_str())};
        if (!file || file->IsZombie()) {
            throw std::runtime_error("read_sim_file: cannot open '" + input_file + "'");
        }
    }

    // Each provider owns its own reader: providers are separate graph nodes
    // that can run concurrently, and RNTupleReader is not thread-safe.
    std::shared_ptr<ROOT::RNTupleReader> particle_reader =
        ROOT::RNTupleReader::Open(ntuple_name, input_file);
    auto const n_entries = particle_reader->GetNEntries();

    // Check before the pot logic, which would otherwise report n_events_processed = 0
    // as a bad pot value. Providers index entries directly, so an empty ntuple
    // can't be digitised.
    if (n_entries == 0) {
        throw std::runtime_error(
            std::format("read_sim_file: '{}' has no entries in ntuple '{}'; nothing to digitise",
                        input_file, ntuple_name));
    }

    // First try and get some useful numbers out of the input file and the config
    auto const jobs = read_job_counts(input_file);
    // Summed over the jobs; checks each job wrote no more than it processed.
    std::optional<global_event_rank> const file_ranks =
        jobs.empty() ? std::nullopt : std::optional{global_event_rank{jobs}};
    // A provenance that doesn't account for every entry describes another file.
    if (file_ranks && file_ranks->n_entries() != n_entries) {
        throw std::runtime_error(
            std::format("read_sim_file: the provenance of '{}' accounts for {} events written, but "
                        "ntuple '{}' has {} entries",
                        input_file, file_ranks->n_entries(), ntuple_name, n_entries));
    }
    auto const pot_from_file =
        file_ranks ? std::optional{static_cast<double>(file_ranks->n_events())} : std::nullopt;
    auto const pot_from_cfg = config.get_if_present<double>("pot");
    if (!pot_from_file && !pot_from_cfg) {
        throw std::invalid_argument("no provenance in input and no 'pot' in config");
    }

    // Config takes precedence for the simulated time, but a warning just in case
    if (pot_from_file && pot_from_cfg && *pot_from_file != *pot_from_cfg) {
        spdlog::warn(
            "read_sim_file: config pot ({}) disagrees with the provenance of '{}' ({}); "
            "using config for the simulated time, provenance for the number of events",
            *pot_from_cfg, input_file, *pot_from_file);
    }

    // The event count doesn't say what kind of source made the sample, so a
    // particle-gun file without a config pot can't be told apart from a PoT one.
    if (!pot_from_cfg) {
        spdlog::warn(
            "read_sim_file: no 'pot' in config; assuming each of the {} processed events is one "
            "proton on target. Set 'pot' for particle-gun and other non-PoT samples.",
            *pot_from_file);
    }

    double const pot_sim = pot_from_cfg ? *pot_from_cfg : *pot_from_file;
    if (!std::isfinite(pot_sim) || pot_sim < 1.0 || pot_sim > nominal_pot_per_spill) {
        throw std::invalid_argument(std::format(
            "read_sim_file: pot must be a finite value in [1, nominal_pot_per_spill = {:g}]",
            nominal_pot_per_spill));
    }
    double const high_time =
        spill_time_ns * pot_sim / nominal_pot_per_spill;  // Length of time simulated
    auto particle_view = std::make_shared<ROOT::RNTupleView<std::vector<SHiP::SimParticle>>>(
        particle_reader->GetView<std::vector<SHiP::SimParticle>>(particles_field));

    std::shared_ptr<ROOT::RNTupleReader> hit_reader =
        ROOT::RNTupleReader::Open(ntuple_name, input_file);
    auto hit_view = std::make_shared<ROOT::RNTupleView<std::vector<SHiP::SimHit>>>(
        hit_reader->GetView<std::vector<SHiP::SimHit>>(hits_field));

    std::shared_ptr<ROOT::RNTupleReader> evt_number_reader =
        ROOT::RNTupleReader::Open(ntuple_name, input_file);
    bool const has_event_number = evt_number_reader->GetDescriptor().FindFieldId("event_number") !=
                                  ROOT::kInvalidDescriptorId;

    // Note this is a separate seed than the one used for the smearing in the detector digitisations
    auto const time_seed = resolve_time_seed(config);

    m.provide(
         "read_rntuple",
         [reader = std::move(particle_reader), view = std::move(particle_view)](
             data_cell_index const& id) -> std::vector<SHiP::SimParticle> {
             auto const entry_index = static_cast<ROOT::NTupleSize_t>(id.number());
             return (*view)(entry_index);
         },
         concurrency::serial)
        .output_product("rntuple_source", "sim_particles", layer);

    m.provide(
         "read_rntuple_hits",
         [reader = std::move(hit_reader),
          view = std::move(hit_view)](data_cell_index const& id) -> std::vector<SHiP::SimHit> {
             auto const entry_index = static_cast<ROOT::NTupleSize_t>(id.number());
             return (*view)(entry_index);
         },
         concurrency::serial)
        .output_product("rntuple_source", "sim_hits", layer);

    // Expose the cell index itself so downstream algorithms can seed
    // per-event counter-based RNGs from the event number.
    m.provide(
         "provide_id", [](data_cell_index const& id) { return id; }, concurrency::unlimited)
        .output_product("rntuple_source", "id", layer);

    // Without event numbers there is nothing to order the times by, so fall
    // back to uniform times seeded from the entry index.
    if (!has_event_number) {
        spdlog::warn(
            "read_sim_file: no 'event_number' field in '{}'; assigning uniform random times",
            input_file);
        m.provide(
             "provide_time",
             [time_seed, high_time](data_cell_index const& id) -> double {
                 SHiP::random::PhiloxRng rng{time_seed, SHiP::shannon::streams::time_offset,
                                             id.number()};
                 return rng.uniform53(0.0, high_time);
             },
             concurrency::unlimited)
            .output_product("rntuple_source", "time", layer);
        return;
    }

    auto evt_number_view = std::make_shared<ROOT::RNTupleView<std::uint64_t>>(
        evt_number_reader->GetView<std::uint64_t>("event_number"));

    // Times are ordered by each event's rank in the whole file. Ranks run over
    // the events aegir processed; that's only the PoT count for PoT-based
    // samples (for a particle gun the config pot just sets how much spill time
    // the events are spread over). Without provenance, treat the file as one
    // job that processed pot events.
    std::shared_ptr<global_event_rank const> rank;
    if (file_ranks) {
        rank = std::make_shared<global_event_rank const>(*file_ranks);
    } else {
        auto const n_pot = static_cast<std::uint64_t>(std::llround(pot_sim));
        if (n_entries > n_pot) {
            throw std::invalid_argument(
                std::format("read_sim_file: '{}' has {} entries, more than the pot of {}",
                            input_file, n_entries, n_pot));
        }
        rank = std::make_shared<global_event_rank const>(
            std::vector<job_counts>{{.n_written = n_entries, .n_processed = n_pot}});
    }
    auto const n_events = rank->n_events();

    // Check every event number now, so a bad one stops the job before any
    // output is written rather than partway through.
    for (ROOT::NTupleSize_t entry = 0; entry < n_entries; ++entry) {
        try {
            static_cast<void>((*rank)(entry, (*evt_number_view)(entry)));
        } catch (std::out_of_range const& e) {
            throw std::runtime_error(std::format("read_sim_file: '{}': {}", input_file, e.what()));
        }
    }

    if (time_gen_mode == "approximate") {
        register_time_provider(
            m,
            std::make_shared<approx_sorted_random>(time_seed, SHiP::shannon::streams::time_offset,
                                                   high_time, n_events),
            std::move(evt_number_reader), std::move(evt_number_view), rank, layer);
    } else {
        register_time_provider(
            m,
            std::make_shared<sorted_random>(time_seed, SHiP::shannon::streams::time_offset,
                                            high_time, n_events, max_group_size, time_cache_depth),
            std::move(evt_number_reader), std::move(evt_number_view), std::move(rank), layer);
    }
}
