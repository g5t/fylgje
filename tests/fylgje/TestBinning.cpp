// Copyright (C) 2026 European Spallation Source, ERIC. See LICENSE file
//===----------------------------------------------------------------------===//
///
/// \file
///
/// \brief Tests for event timing and histogram binning helpers
//===----------------------------------------------------------------------===//
#include <gtest/gtest.h>
#include "ESSConsumer.h"
#include "HistogramManager.h"

namespace {

using bifrost::data::hist_t;
using bifrost::data::hist_x;

TEST(HistX, InvalidIsMinusOneNotBinZero) {
  EXPECT_EQ(hist_x(0, 0, 1024), -1);     // a + b == 0
  EXPECT_EQ(hist_x(-1, 3, 1024), -1);    // ratio -2
  EXPECT_EQ(hist_x(0, 10, 1024), 0);     // ratio -1 is the genuine bin 0
  EXPECT_EQ(hist_x(10, 0, 1024), 1023);  // ratio 1
}

TEST(HistT, NegativeTimeIsInvalid) {
  EXPECT_EQ(hist_t(-1.0, 1024), -1);
  EXPECT_EQ(hist_t(-0.001, 1024), -1);
  EXPECT_EQ(hist_t(0.0, 1024), 0);
}

const ess::network::PulseTimes pulses{100, 5'000, 99, 5'000};

TEST(FrameTime, EventAtPulseBelongsToIt) {
  const auto ft = frame_time(&pulses, 100, 5'000);
  EXPECT_DOUBLE_EQ(ft.time, 0.0);
  EXPECT_EQ(ft.pulse_high, 100u);
  EXPECT_EQ(ft.pulse_low, 5'000u);
}

TEST(FrameTime, EventBetweenPulsesUsesPrevious) {
  const auto ft = frame_time(&pulses, 99, 5'000 + 88'052'500 / 2);
  EXPECT_NEAR(ft.time, 0.5, 1e-9);
  EXPECT_EQ(ft.pulse_high, 99u);
}

TEST(FrameTime, EventBeforeBothPulsesIsInvalid) {
  const auto ft = frame_time(&pulses, 98, 0);
  EXPECT_LT(ft.time, 0.0);
  EXPECT_EQ(ft.pulse_high, 0u);
  EXPECT_EQ(ft.pulse_low, 0u);
  EXPECT_EQ(hist_t(ft.time, 1024), -1);
}

}
