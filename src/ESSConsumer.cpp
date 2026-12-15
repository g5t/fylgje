// Copyright (C) 2023 European Spallation Source, ERIC. See LICENSE file
//===----------------------------------------------------------------------===//
///
/// \file ESSConsumer.cpp
///
//===----------------------------------------------------------------------===//

#include "ESSConsumer.h"
#include <fmt/format.h>


/**
 * @brief Convert packet header and data times to seconds since reference time
 * @param header Header reference times for this and the previous ticks
 * @param high Event reference time integer seconds since epoch
 * @param low Event reference time 88.053 MHz ticks since high
 * @return The time in seconds since the latest pulse at or before the event, with that pulse;
 *         an event before both pulses keeps FrameTime's defaults, time -1 and pulse (0, 0),
 *         which the histograms reject and the stored events keep as a marker
 */
FrameTime frame_time(const ess::network::PulseTimes * header, uint32_t high, uint32_t low){
  auto converter = [high,low](const uint32_t h, const uint32_t l) {
    // low is allowed to be less than l, in which case direct subtraction would yield a large positive integer
    // if the cast to int is not done before subtraction.
    constexpr int ticks = 88'052'500;
    const auto diff = static_cast<int>(low)-static_cast<int>(l);
    return static_cast<double>(high-h) + static_cast<double>(diff) / ticks;
  };
  FrameTime ft;
  // an event exactly at a pulse time belongs to that pulse, at time 0
  if (high > header->PulseHigh || (high == header->PulseHigh && low >= header->PulseLow)){
    ft.time = converter(header->PulseHigh, header->PulseLow);
    ft.pulse_high = header->PulseHigh;
    ft.pulse_low = header->PulseLow;
  } else if (high > header->PrevPulseHigh || (high == header->PrevPulseHigh && low >= header->PrevPulseLow)){
    ft.time = converter(header->PrevPulseHigh, header->PrevPulseLow);
    ft.pulse_high = header->PrevPulseHigh;
    ft.pulse_low = header->PrevPulseLow;
  }
  return ft;
}
