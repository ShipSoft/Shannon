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
#include "phlex/model/handle.hpp"
#include "phlex/module.hpp"

#include <tuple>

#include <SHiP/SimHit.hpp>
#include <SHiP/shannon/digitise.hpp>
#include <SHiP/shannon/spill.hpp>
#include <cstdint>
#include <optional>
#include <spdlog/spdlog.h>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

using namespace phlex;

PHLEX_REGISTER_ALGORITHMS(m, config) {
    printVersion();
    auto const layer = phlex::identifier{config.get<std::string>("layer")};
    // Products of this plugin's own algorithms are created by
    // "<plugin label>:<algorithm>"; phlex passes the label as module_label.
    auto const label = config.get<std::string>("module_label");
    auto const own = [&label](std::string const& algorithm) {
        return phlex::node_name{label + ":" + algorithm};
    };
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

    // What to do at the end of the job when simulated hits could not be
    // digitised: fail the job, or only warn.
    auto const on_error = config.get<std::string>("on_error", "fail");
    if (on_error != "fail" && on_error != "warn") {
        throw std::invalid_argument("digitise_hits: on_error must be 'fail' or 'warn', got '" +
                                    on_error + "'");
    }
    bool const fail_on_error = on_error == "fail";

    m.transform(
         "digitise_hits",
         [seed, window](phlex::handle<std::vector<::SHiP::SimHit>> sim_hits,
                        double const event_time_offset) {
             auto event = SHiP::shannon::digitise_event(
                 *sim_hits, event_time_offset, seed, sim_hits.data_cell_index().number(), window);
             return std::tuple_cat(std::move(event.hits), std::tuple{event.diagnostics});
         },
         concurrency::unlimited)
        .input_family(
            product_selector{.creator = "rntuple_source", .layer = layer, .suffix = "sim_hits"},
            product_selector{.creator = "rntuple_source", .layer = layer, .suffix = "time"})
        // Positional: the element order of the DigitisedHits tuple, then the
        // diagnostics.
        .output_product_suffixes("ubt_hits", "sbt_hits", "straw_tubes_hits", "calorimeter_hits",
                                 "timing_detector_hits", "diagnostics");

    // Sum the per-event diagnostics over the job. The fold runs serially, so
    // the accumulator needs no synchronisation.
    m.fold(
         "digitisation_summary",
         [](SHiP::shannon::DigitisationDiagnostics& total,
            SHiP::shannon::DigitisationDiagnostics const& event) { total += event; },
         concurrency::serial, "job")
        .input_family(product_selector{
            .creator = own("digitise_hits"), .layer = layer, .suffix = "diagnostics"})
        .output_product_suffixes("summary");

    // Runs once, after the last event.
    m.observe(
         "check_digitisation",
         [fail_on_error, skip_out_of_spill](SHiP::shannon::DigitisationDiagnostics const& total) {
             if (skip_out_of_spill) {
                 spdlog::info("digitise_hits: skipped {} of {} hits outside the spill",
                              total.outside_spill, total.simulated_hits);
             }
             if (total.rejected() == 0) {
                 return;
             }
             auto const message =
                 "digitise_hits: " + std::to_string(total.unknown_detector) +
                 " simulated hits have a detector id without a digitiser and are missing from "
                 "the output";
             if (fail_on_error) {
                 throw std::runtime_error(message);
             }
             spdlog::warn("{}", message);
         },
         concurrency::serial)
        .input_family(product_selector{
            .creator = own("digitisation_summary"), .layer = "job", .suffix = "summary"});
};
