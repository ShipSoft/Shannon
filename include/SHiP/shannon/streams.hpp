// SPDX-FileCopyrightText: 2026 CERN for the benefit of the SHiP Collaboration
//
// SPDX-License-Identifier: LGPL-3.0-or-later

// streams.hpp — random-number stream constants used by Shannon
//
// Each independent purpose draws from its own stream (PhiloxRng's key_hi
// parameter), so that draws on the same seed and event are uncorrelated.
// Every stream Shannon uses is listed here so that two purposes cannot pick
// the same constant.

#pragma once

#include <cstdint>

namespace SHiP::shannon::streams {

/// Smearing of the individual hits of an event.
inline constexpr std::uint32_t digitise = 0xD161715E;
/// Time of an event on the spill's time axis.
inline constexpr std::uint32_t time_offset = 0x71BD91A0;

}  // namespace SHiP::shannon::streams
