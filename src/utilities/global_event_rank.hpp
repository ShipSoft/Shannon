#pragma once

// SPDX-FileCopyrightText: 2026 CERN for the benefit of the SHiP Collaboration
//
// SPDX-License-Identifier: LGPL-3.0-or-later

// global_event_rank.hpp
//
// Maps an entry of a (possibly hadd-merged) input file and its job-local event
// number to a rank that is unique across the whole file. aegir restarts the
// event number in every job, so a file merged from several jobs repeats them.
//
// hadd concatenates the events and the provenance records in the same input
// order, so job k owns the entries [sum of n_written before k, + n_written of
// k). The rank of an entry is the number of events processed by the jobs
// before its own plus its event number. Events a job processed but filtered
// out keep their place, so the gaps between event numbers survive.

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <stdexcept>
#include <string>
#include <vector>

struct job_counts {
    std::uint64_t n_written = 0;    // entries the job wrote to the file
    std::uint64_t n_processed = 0;  // events the job processed (its event numbers)
};

class global_event_rank {
   public:
    explicit global_event_rank(std::vector<job_counts> const& jobs) {
        if (jobs.empty()) {
            throw std::invalid_argument("global_event_rank: no jobs given");
        }
        m_entry_end.reserve(jobs.size());
        m_rank_begin.reserve(jobs.size());
        m_processed.reserve(jobs.size());
        std::uint64_t entries = 0;
        std::uint64_t events = 0;
        for (auto const& job : jobs) {
            if (job.n_written > job.n_processed) {
                throw std::invalid_argument(
                    "global_event_rank: a job wrote more events (" + std::to_string(job.n_written) +
                    ") than it processed (" + std::to_string(job.n_processed) + ")");
            }
            m_rank_begin.push_back(events);
            m_processed.push_back(job.n_processed);
            entries += job.n_written;
            events += job.n_processed;
            m_entry_end.push_back(entries);
        }
        m_n_entries = entries;
        m_n_events = events;
    }

    // Total entries the jobs wrote, which the file must hold.
    [[nodiscard]] std::uint64_t n_entries() const { return m_n_entries; }
    // Total events the jobs processed: the number of ranks.
    [[nodiscard]] std::uint64_t n_events() const { return m_n_events; }

    // The rank of entry `entry`, whose job-local event number is `event_number`.
    [[nodiscard]] std::uint64_t operator()(std::uint64_t entry, std::uint64_t event_number) const {
        if (entry >= m_n_entries) {
            throw std::out_of_range("global_event_rank: entry " + std::to_string(entry) +
                                    " is beyond the " + std::to_string(m_n_entries) +
                                    " entries the provenance accounts for");
        }
        // The first job whose entries end after `entry`. Jobs that wrote
        // nothing end where the previous one did, so they are skipped.
        auto const job = static_cast<std::size_t>(
            std::distance(m_entry_end.begin(), std::ranges::upper_bound(m_entry_end, entry)));
        if (event_number >= m_processed.at(job)) {
            throw std::out_of_range("global_event_rank: entry " + std::to_string(entry) +
                                    " has event number " + std::to_string(event_number) +
                                    ", but its job processed only " +
                                    std::to_string(m_processed.at(job)) + " events");
        }
        return m_rank_begin.at(job) + event_number;
    }

   private:
    std::vector<std::uint64_t> m_entry_end;   // one past each job's last entry
    std::vector<std::uint64_t> m_rank_begin;  // events processed by the jobs before
    std::vector<std::uint64_t> m_processed;   // events processed by each job
    std::uint64_t m_n_entries = 0;
    std::uint64_t m_n_events = 0;
};
