// SPDX-FileCopyrightText: 2026 CERN for the benefit of the SHiP Collaboration
//
// SPDX-License-Identifier: LGPL-3.0-or-later

// spill.hpp — the spill, and the time range in which its hits are expected

#pragma once

#include <cmath>
#include <stdexcept>

namespace SHiP::shannon {

inline constexpr double spill_time_ns = 1.2e9;  // Total length of a spill in ns

// The time range [0, spill_time_ns], widened by a tolerance on both sides. The
// tolerance leaves room for the flight from the target to the detector.
class SpillWindow {
   public:
    explicit SpillWindow(double tolerance_ns) : tolerance_ns_{tolerance_ns} {
        if (!std::isfinite(tolerance_ns) || tolerance_ns < 0.0) {
            throw std::invalid_argument("the spill tolerance must be finite and not negative");
        }
    }

    [[nodiscard]] bool contains(double time_ns) const {
        return time_ns >= -tolerance_ns_ && time_ns <= spill_time_ns + tolerance_ns_;
    }

   private:
    double tolerance_ns_;
};

}  // namespace SHiP::shannon
