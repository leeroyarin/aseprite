// Aseprite 2.0
// Copyright (C) 2026 Aseprite 2.0 contributors
//
// This program is distributed under the terms of
// the End-User License Agreement for Aseprite.

#ifndef APP_UI_TOUCH_INPUT_H_INCLUDED
#define APP_UI_TOUCH_INPUT_H_INCLUDED
#pragma once

#include <memory>

namespace ui {
class Manager;
}

namespace app {

// Pen-first touch screen input (preferences section "touch"):
//
// - Pen mode turns on when a pen is detected (at startup from the
//   pointer devices, or on the first pen event) or when
//   touch.pen_mode_always is set.
// - In pen mode fingers never paint on the canvas: one finger pans,
//   two fingers pan/zoom, and finger taps still press buttons.
// - In pen mode a quick two-finger tap runs Undo and a three-finger
//   tap runs Redo.
//
// Lives for the whole GUI session (created in App::run()).
class TouchInput {
public:
  explicit TouchInput(ui::Manager* manager);
  ~TouchInput();

  // True when fingers must not draw (and tap gestures are on).
  static bool penMode();

  // Re-applies the touch preferences to the native window (one finger
  // as mouse movement is off in pen mode). Call after changing
  // experimental.one_finger_as_mouse_movement or touch.* options.
  static void applyPreferences();

  // Tests: acts as if the touch screen recognized a quick tap with
  // `fingers` fingers (the UI test server's "touch_tap" op).
  static void simulateTap(int fingers);

  class Impl;

private:
  std::unique_ptr<Impl> m_impl;
};

} // namespace app

#endif
