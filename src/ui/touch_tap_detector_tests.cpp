// Aseprite 2.0
// Copyright (C) 2026 Aseprite 2.0 contributors
//
// This file is released under the terms of the MIT license.
// Read LICENSE.txt for more information.

#include <gtest/gtest.h>

#include "ui/touch_tap_detector.h"

using namespace ui;

namespace {

// Taps `fingers` fingers down at t0 (staggered 15 ms) and lifts them
// all `holdMs` later.
int tap(TouchTapDetector& d, int fingers, TouchTapDetector::Tick t0, int holdMs = 120)
{
  for (int i = 0; i < fingers; ++i)
    d.contactDown(i + 1, 100.0 + 40 * i, 200.0, t0 + 15 * i);
  int result = 0;
  for (int i = 0; i < fingers; ++i)
    result = d.contactUp(i + 1, 100.0 + 40 * i, 200.0, t0 + holdMs + 10 * i);
  return result;
}

} // namespace

TEST(TouchTapDetector, TwoAndThreeFingerTaps)
{
  TouchTapDetector d;
  EXPECT_EQ(2, tap(d, 2, 1000));
  EXPECT_EQ(3, tap(d, 3, 2000));
  EXPECT_FALSE(d.gestureInProgress());
}

TEST(TouchTapDetector, OneAndFourFingersReportTheirCount)
{
  // The caller only acts on 2 and 3.
  TouchTapDetector d;
  EXPECT_EQ(1, tap(d, 1, 1000));
  EXPECT_EQ(4, tap(d, 4, 2000));
}

TEST(TouchTapDetector, SlowPressIsNotATap)
{
  TouchTapDetector d;
  EXPECT_EQ(0, tap(d, 2, 1000, 600));
  // The next quick tap works again.
  EXPECT_EQ(2, tap(d, 2, 3000));
}

TEST(TouchTapDetector, PanAndPinchAreNotTaps)
{
  TouchTapDetector d;
  // Two-finger pan
  d.contactDown(1, 100, 100, 0);
  d.contactDown(2, 150, 100, 10);
  d.contactMove(1, 100, 140, 60);
  d.contactMove(2, 150, 140, 60);
  d.contactUp(1, 100, 140, 120);
  EXPECT_EQ(0, d.contactUp(2, 150, 140, 125));

  // Pinch: fingers move apart, lifting where they ended
  d.contactDown(1, 100, 100, 1000);
  d.contactDown(2, 150, 100, 1005);
  d.contactUp(1, 60, 100, 1100);
  EXPECT_EQ(0, d.contactUp(2, 190, 100, 1110));

  // Small jitter is still a tap
  d.contactDown(1, 100, 100, 2000);
  d.contactDown(2, 150, 100, 2005);
  d.contactMove(1, 104, 103, 2050);
  d.contactUp(1, 105, 103, 2100);
  EXPECT_EQ(2, d.contactUp(2, 151, 99, 2110));
}

TEST(TouchTapDetector, PenBlocksTaps)
{
  TouchTapDetector d;
  // Palm while the pen is down
  d.penDown(1000);
  EXPECT_EQ(0, tap(d, 2, 1010));
  d.penUp(1200);
  // Too soon after the pen lifted
  EXPECT_EQ(0, tap(d, 2, 1300));
  // Later it works
  EXPECT_EQ(2, tap(d, 2, 1700));
  // Pen touching during a gesture spoils it
  d.contactDown(1, 0, 0, 3000);
  d.penDown(3010);
  d.contactDown(2, 40, 0, 3020);
  d.contactUp(1, 0, 0, 3100);
  EXPECT_EQ(0, d.contactUp(2, 40, 0, 3110));
}

TEST(TouchTapDetector, CanceledContactSpoilsTheGesture)
{
  TouchTapDetector d;
  d.contactDown(1, 0, 0, 0);
  d.contactDown(2, 40, 0, 5);
  d.contactCancel(1);
  EXPECT_EQ(0, d.contactUp(2, 40, 0, 100));
  EXPECT_EQ(3, tap(d, 3, 1000));
}

TEST(TouchTapDetector, LateExtraFingerSpoilsTheGesture)
{
  TouchTapDetector d;
  d.contactDown(1, 0, 0, 0);
  d.contactDown(2, 40, 0, 400); // Way past maxDuration
  d.contactUp(1, 0, 0, 420);
  EXPECT_EQ(0, d.contactUp(2, 40, 0, 430));
}

TEST(TouchTapDetector, UnknownContactUpIsIgnored)
{
  TouchTapDetector d;
  EXPECT_EQ(0, d.contactUp(77, 0, 0, 0));
  EXPECT_EQ(2, tap(d, 2, 100));
}

int main(int argc, char** argv)
{
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
