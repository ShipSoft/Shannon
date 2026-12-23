// SPDX-FileCopyrightText: 2026 CERN for the benefit of the SHiP Collaboration
//
// SPDX-License-Identifier: LGPL-3.0-or-later

// make_test_input.cpp — deterministic simulation-like input for smoke tests
//
// Writes an RNTuple in the layout produced by the simulation chain
// (sim_particles + sim_hits per event), with hits covering all detector
// IDs, so the digitisation workflow can run without Geant4 or aegir.

#include <ROOT/RNTupleModel.hxx>
#include <ROOT/RNTupleWriter.hxx>

#include <SHiP/EventHeader.hpp>
#include <SHiP/SimHit.hpp>
#include <SHiP/SimParticle.hpp>
#include <SHiP/detectors/detector_id.hpp>
#include <SHiP/io/Provenance.hpp>
#include <SHiP/random/philox_rng.hpp>
#include <charconv>
#include <cstdint>
#include <cstdio>
#include <limits>
#include <print>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

namespace {
// Not a value of SHiP::detector_id.
constexpr std::int32_t unknown_detector_id = 99;

// Unlike std::stoul, from_chars doesn't wrap a negative number around.
bool parse_count(std::string_view const arg, std::uint64_t& count) {
    auto const [end, error] = std::from_chars(arg.data(), arg.data() + arg.size(), count);
    return error == std::errc{} && end == arg.data() + arg.size();
}
}  // namespace

int main(int argc, char* argv[]) {
    std::string const filename = argc > 1 ? argv[1] : "smoke_input.root";
    std::uint64_t n_events = 10;
    if (argc > 2 && (!parse_count(argv[2], n_events) || n_events == 0)) {
        std::println(stderr, "n_events must be a positive integer, not '{}'", argv[2]);
        return 1;
    }
    // Hits with a detector id that no digitiser knows, appended to the first
    // event. Used to test how the workflow reports hits it cannot digitise.
    std::uint64_t n_unknown_hits = 0;
    if (argc > 3 && !parse_count(argv[3], n_unknown_hits)) {
        std::println(stderr, "n_unknown_hits must be a non-negative integer, not '{}'", argv[3]);
        return 1;
    }
    auto model = ROOT::RNTupleModel::Create();
    auto const particles = model->MakeField<std::vector<SHiP::SimParticle>>("sim_particles");
    auto const hits = model->MakeField<std::vector<SHiP::SimHit>>("sim_hits");
    auto const header = model->MakeField<SHiP::EventHeader>("event_header");
    auto const evt_number = model->MakeField<std::uint64_t>("event_number");
    auto writer = ROOT::RNTupleWriter::Recreate(std::move(model), "events", filename);

    constexpr SHiP::detector_id detectors[] = {
        SHiP::detector_id::UpstreamTagger, SHiP::detector_id::SurroundTagger,
        SHiP::detector_id::StrawTubes, SHiP::detector_id::Calorimeter,
        SHiP::detector_id::TimingDetector};

    for (std::uint64_t event = 0; event < n_events; ++event) {
        SHiP::random::PhiloxRng rng{0, 0x7E57DA7A, event};

        particles->clear();
        hits->clear();
        *header = SHiP::EventHeader{};
        *evt_number = event;

        auto const n_tracks = 1 + static_cast<int>(rng.uniform(0.0, 3.0));
        for (int track = 0; track < n_tracks; ++track) {
            SHiP::SimParticle particle;
            particle.track_id = track;
            particle.parent_id = -1;
            particle.pdg_code = 13;
            particle.momentum = {rng.uniform(-0.5, 0.5), rng.uniform(-0.5, 0.5),
                                 rng.uniform(10.0, 100.0)};
            particle.energy = particle.momentum[2];
            particles->push_back(particle);

            for (auto const detector : detectors) {
                SHiP::SimHit hit;
                hit.detector_id = static_cast<std::int32_t>(detector);
                hit.track_id = track;
                hit.pdg_code = particle.pdg_code;
                hit.position = {rng.uniform(-500.0, 500.0), rng.uniform(-500.0, 500.0),
                                rng.uniform(0.0, 10000.0)};
                hit.momentum = particle.momentum;
                hit.energy_deposit = rng.uniform(0.0, 0.1);
                hit.time = rng.uniform(0.0, 100.0);
                hit.path_length = rng.uniform(0.0, 10.0);
                hits->push_back(hit);
            }
        }
        if (event == 0) {
            for (std::uint64_t i = 0; i < n_unknown_hits; ++i) {
                SHiP::SimHit hit;
                hit.detector_id = unknown_detector_id;
                hits->push_back(hit);
            }
        }
        writer->Fill();
    }
    writer.reset();  // commits "events"; provenance is appended afterwards

    // A stand-in for the record aegir writes, so the smoke test can check that
    // digitisation copies its input's provenance. One event per PoT.
    auto job = SHiP::io::make_job_provenance("make_test_input");
    job.n_events_processed = n_events;
    job.n_events_written = n_events;
    job.n_events_requested = n_events;
    job.pot = static_cast<double>(n_events);
    job.sum_weights = static_cast<double>(n_events);
    job.sum_weights2 = static_cast<double>(n_events);
    SHiP::io::write_provenance(filename, job, {});

    std::println("Wrote {} events to {}", n_events, filename);
    return 0;
}
