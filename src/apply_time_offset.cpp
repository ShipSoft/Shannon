// SPDX-FileCopyrightText: 2026 CERN for the benefit of the SHiP Collaboration
//
// SPDX-License-Identifier: LGPL-3.0-or-later

// apply_time_offset.cpp — Phlex module plugin
//
// Moves every simulated hit of an event onto the spill's time axis by adding
// the event's time offset, which read_sim_file provides. The detector
// digitisers read the shifted hits, so the offset is applied once, here,
// rather than by each of them.

#include "ShannonConfig.h"
#include "phlex/core/product_selector.hpp"
#include "phlex/module.hpp"

#include <SHiP/SimHit.hpp>
#include <string>
#include <vector>

PHLEX_REGISTER_ALGORITHMS(m, config) {
    printVersion();
    auto const layer = phlex::experimental::identifier{config.get<std::string>("layer")};

    m.transform(
         "apply_time_offset",
         [](std::vector<::SHiP::SimHit> sim_hits, double const event_time_offset) {
             for (auto& hit : sim_hits) {
                 hit.time += event_time_offset;
             }
             return sim_hits;
         },
         phlex::concurrency::unlimited)
        .input_family(
            phlex::product_selector{
                .creator = "rntuple_source", .layer = layer, .suffix = "sim_hits"},
            phlex::product_selector{.creator = "rntuple_source", .layer = layer, .suffix = "time"})
        .output_product_suffixes("sim_hits");
};
