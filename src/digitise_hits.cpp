// SPDX-FileCopyrightText: 2026 CERN for the benefit of the SHiP Collaboration
//
// SPDX-License-Identifier: LGPL-3.0-or-later

// digitise_hits.cpp — Phlex module plugin
//
// Digitises simulated hits into per-detector reconstructed hit collections.
// The digitisation itself is SHiP::shannon::digitise_event; this file reads
// the configuration and registers it. The random numbers are keyed by
// (seed, event number), so results are reproducible under full concurrency.

#include "ShannonConfig.h"
#include "phlex/core/product_selector.hpp"
#include "phlex/model/data_cell_index.hpp"
#include "phlex/module.hpp"

#include <SHiP/SimHit.hpp>
#include <SHiP/shannon/digitise.hpp>
#include <cstdint>
#include <stdexcept>
#include <string>
#include <vector>

using namespace phlex;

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

    m.transform(
         "digitise_hits",
         [seed](data_cell_index const& id, std::vector<::SHiP::SimHit> const& sim_hits,
                double const event_time_offset) {
             return SHiP::shannon::digitise_event(sim_hits, event_time_offset, seed, id.number());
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
