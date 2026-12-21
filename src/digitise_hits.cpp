// SPDX-FileCopyrightText: 2026 CERN for the benefit of the SHiP Collaboration
//
// SPDX-License-Identifier: LGPL-3.0-or-later

// digitise_hits.cpp — Phlex module plugin
//
// Digitises simulated hits into per-detector reconstructed hit collections.
// A fresh counter-based RNG is seeded per event from (seed, event number),
// so results are reproducible under full concurrency.
//
// With skip_out_of_spill, hits outside the spill are dropped: radioactive
// decays can leave hits minutes to hours after the event that made the nuclei.

#include "ShannonConfig.h"
#include "phlex/core/product_selector.hpp"
#include "phlex/model/data_cell_index.hpp"
#include "phlex/module.hpp"

#include <tuple>
#include <type_traits>

#include <SHiP/SimHit.hpp>
#include <SHiP/detectors/CaloHit.hpp>
#include <SHiP/detectors/SBTHit.hpp>
#include <SHiP/detectors/StrawTubesHit.hpp>
#include <SHiP/detectors/TimeDetHit.hpp>
#include <SHiP/detectors/UBTHit.hpp>
#include <SHiP/detectors/detector_id.hpp>
#include <SHiP/random/philox_rng.hpp>
#include <atomic>
#include <cstdint>
#include <detectors/calorimeter.hpp>
#include <detectors/straw_tubes.hpp>
#include <detectors/surround_tagger.hpp>
#include <detectors/timing_detector.hpp>
#include <detectors/upstream_tagger.hpp>
#include <memory>
#include <optional>
#include <spdlog/spdlog.h>
#include <stdexcept>
#include <string>
#include <utilities/spill.hpp>
#include <utility>
#include <variant>
#include <vector>

using namespace phlex;

namespace {

// Stream selectors separating different draws on the same seed (cf.
// PhiloxRng's key_hi parameter) so they're uncorrelated.
constexpr std::uint32_t digitise_stream = 0xD161715E;

using DigitisedHit = std::variant<::SHiP::UBTHit, ::SHiP::SBTHit, ::SHiP::StrawTubesHit,
                                  ::SHiP::CaloHit, ::SHiP::TimeDetHit>;

using DigitisedHits = std::tuple<std::vector<::SHiP::UBTHit>, std::vector<::SHiP::SBTHit>,
                                 std::vector<::SHiP::StrawTubesHit>, std::vector<::SHiP::CaloHit>,
                                 std::vector<::SHiP::TimeDetHit>>;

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

class Digitiser {
   public:
    // Without a window, hits at any time are digitised.
    explicit Digitiser(std::optional<SHiP::shannon::SpillWindow> window) : window_{window} {
        if (window_) {
            skipped_hits_ = std::make_shared<SkippedHits>();
        }
    }

    [[nodiscard]]
    DigitisedHits operator()(std::vector<::SHiP::SimHit> const& sim_hits, double event_time_offset,
                             SHiP::random::PhiloxRng& rng) const {
        DigitisedHits result;
        std::uint64_t skipped = 0;
        for (auto const& sim_hit : sim_hits) {
            // Digitise first, so that skipping a hit doesn't change the random
            // numbers the ones after it get.
            auto digitised = digitise(sim_hit, event_time_offset, rng);
            if (window_ && !window_->contains(sim_hit.time + event_time_offset)) {
                ++skipped;
                continue;
            }
            std::visit(
                [&result](auto&& concrete_hit) {
                    using Hit = std::remove_cvref_t<decltype(concrete_hit)>;
                    std::get<std::vector<Hit>>(result).push_back(
                        std::forward<decltype(concrete_hit)>(concrete_hit));
                },
                std::move(digitised));
        }
        if (skipped_hits_) {
            skipped_hits_->add(skipped, sim_hits.size());
        }
        return result;
    }

    [[nodiscard]]
    DigitisedHit digitise(::SHiP::SimHit const& hit, double event_time_offset,
                          SHiP::random::PhiloxRng& rng) const {
        switch (static_cast<SHiP::detector_id>(hit.detector_id)) {
            case SHiP::detector_id::UpstreamTagger:
                return upstream_tagger_.digitise(hit, event_time_offset, rng);
            case SHiP::detector_id::SurroundTagger:
                return surround_tagger_.digitise(hit, event_time_offset, rng);
            case SHiP::detector_id::StrawTubes:
                return straw_tubes_.digitise(hit, event_time_offset, rng);
            case SHiP::detector_id::Calorimeter:
                return calorimeter_.digitise(hit, event_time_offset, rng);
            case SHiP::detector_id::TimingDetector:
                return timing_detector_.digitise(hit, event_time_offset, rng);
        }
        throw std::runtime_error{"No digitiser registered for detector ID " +
                                 std::to_string(hit.detector_id)};
    }

   private:
    std::optional<SHiP::shannon::SpillWindow> window_;
    std::shared_ptr<SkippedHits> skipped_hits_;
    SHiP::shannon::UpstreamTagger upstream_tagger_;
    SHiP::shannon::SurroundTagger surround_tagger_;
    SHiP::shannon::StrawTubes straw_tubes_;
    SHiP::shannon::Calorimeter calorimeter_;
    SHiP::shannon::TimingDetector timing_detector_;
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

    m.transform(
         "digitise_hits",
         [seed, digitiser = Digitiser{window}](data_cell_index const& id,
                                               std::vector<::SHiP::SimHit> const& sim_hits,
                                               double const event_time_offset) {
             SHiP::random::PhiloxRng rng{seed, digitise_stream, id.number()};
             return digitiser(sim_hits, event_time_offset, rng);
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
