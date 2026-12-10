// SPDX-FileCopyrightText: 2026 CERN for the benefit of the SHiP Collaboration
//
// SPDX-License-Identifier: LGPL-3.0-or-later

// digitise_hits.cpp — Phlex module plugin
//
// Digitises simulated hits into per-detector reconstructed hit collections.
// The digitisation itself is SHiP::shannon::digitise_event; this file reads
// the configuration and registers it. The random numbers are keyed by
// (seed, event number), so results are reproducible under full concurrency.
//
// With skip_out_of_spill, hits outside the spill are dropped: radioactive
// decays can leave hits minutes to hours after the event that made the nuclei.

#include "ShannonConfig.h"
#include "phlex/core/product_selector.hpp"
#include "phlex/model/data_cell_index.hpp"
#include "phlex/module.hpp"

#include <SHiP/SimHit.hpp>
#include <SHiP/shannon/digitise.hpp>
#include <SHiP/shannon/spill.hpp>
#include <atomic>
#include <cstdint>
#include <memory>
#include <optional>
#include <spdlog/spdlog.h>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

using namespace phlex;

namespace {

// Counts the hits left out because they are outside the spill, over all events,
// and reports them when the job ends.
class SkippedHits {
   public:
    SkippedHits() = default;
    SkippedHits(SkippedHits const&) = delete;
    SkippedHits& operator=(SkippedHits const&) = delete;
    SkippedHits(SkippedHits&&) = delete;
    SkippedHits& operator=(SkippedHits&&) = delete;
    ~SkippedHits() {
        spdlog::info("digitise_hits: skipped {} of {} hits outside the spill", skipped_.load(),
                     total_.load());
    }

    void add(std::uint64_t skipped, std::uint64_t total) {
        skipped_ += skipped;
        total_ += total;
    }

   private:
    std::atomic<std::uint64_t> skipped_{0};
    std::atomic<std::uint64_t> total_{0};
};

}  // namespace

PHLEX_REGISTER_ALGORITHMS(m, config) {
    printVersion();
    auto const layer = phlex::experimental::identifier{config.get<std::string>("layer")};
    auto const seed = static_cast<std::uint32_t>(config.get<int>("seed", 0));

    // pot moved to the read_sim_file source. phlex ignores unknown keys, so
    // without this check an old setting would silently change the time window.
    if (config.get_if_present<double>("pot")) {
        throw std::invalid_argument(
            "digitise_hits: 'pot' is no longer read here; set it on the read_sim_file source");
    }

    // The whole spill, not just the part of it that the simulated pot fills:
    // activity later in the same spill is real, e.g. from slow neutrons.
    auto const skip_out_of_spill = config.get<bool>("skip_out_of_spill", false);
    auto const tolerance_ns = config.get_if_present<double>("spill_tolerance_ns");
    if (tolerance_ns && !skip_out_of_spill) {
        throw std::invalid_argument(
            "digitise_hits: spill_tolerance_ns has no effect without skip_out_of_spill: true");
    }
    // 1 us is about three times the flight time of light through the experiment.
    auto const window =
        skip_out_of_spill ? std::optional{SHiP::shannon::SpillWindow{tolerance_ns.value_or(1000.0)}}
                          : std::nullopt;

    // Only counted, and reported, when hits can be skipped.
    auto const skipped_hits = window ? std::make_shared<SkippedHits>() : nullptr;

    m.transform(
         "digitise_hits",
         [seed, window, skipped_hits](data_cell_index const& id,
                                      std::vector<::SHiP::SimHit> const& sim_hits,
                                      double const event_time_offset) {
             auto event = SHiP::shannon::digitise_event(sim_hits, event_time_offset, seed,
                                                        id.number(), window);
             if (skipped_hits) {
                 skipped_hits->add(event.outside_spill, sim_hits.size());
             }
             return std::move(event.hits);
         },
         concurrency::unlimited)
        .input_family(
            product_selector{.creator = "rntuple_source", .layer = layer, .suffix = "id"},
            product_selector{.creator = "rntuple_source", .layer = layer, .suffix = "sim_hits"},
            product_selector{.creator = "rntuple_source", .layer = layer, .suffix = "time"})
        // Positional: must match the element order of the DigitisedHits tuple.
        .output_product_suffixes("ubt_hits", "sbt_hits", "straw_tubes_hits", "calorimeter_hits",
                                 "timing_detector_hits");
};
