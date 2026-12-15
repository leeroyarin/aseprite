// Aseprite 2.0
// Copyright (C) 2026 Aseprite 2.0 contributors
//
// This file is released under the terms of the MIT license.
// Read LICENSE.txt for more information.

#ifndef UI_TOUCH_TAP_DETECTOR_H_INCLUDED
#define UI_TOUCH_TAP_DETECTOR_H_INCLUDED
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <map>

namespace ui {

// Recognizes quick multi-finger taps on a touch screen from raw
// contact down/move/up events (platform independent, no UI).
//
// A gesture starts with the first finger down and ends when the last
// finger lifts. It is a tap when it was short, no finger moved much,
// and no pen was in use; the result is the peak number of fingers
// that touched the screen at the same time.
class TouchTapDetector {
public:
  using Tick = int64_t; // Milliseconds
  using ContactId = uint32_t;

  struct Config {
    Tick maxDuration = 350;  // From first finger down to last finger up
    double maxMove = 12.0;   // Pixels any finger may drift
    Tick penQuietTime = 300; // Ignore gestures starting this soon after the pen lifts
  };

  TouchTapDetector() = default;
  explicit TouchTapDetector(const Config& config) : m_config(config) {}

  const Config& config() const { return m_config; }
  void setMaxMove(double pixels) { m_config.maxMove = pixels; }

  bool gestureInProgress() const { return !m_contacts.empty(); }
  int contacts() const { return int(m_contacts.size()); }

  void penDown(Tick)
  {
    m_penDown = true;
    m_invalid = true; // A palm or finger while drawing is not a tap
  }

  void penUp(Tick t)
  {
    m_penDown = false;
    m_penUpTime = t;
    m_hadPen = true;
  }

  void contactDown(ContactId id, double x, double y, Tick t)
  {
    if (m_contacts.empty()) {
      m_start = t;
      m_peak = 0;
      m_invalid = (m_penDown || (m_hadPen && t - m_penUpTime < m_config.penQuietTime));
    }
    else if (t - m_start > m_config.maxDuration) {
      m_invalid = true;
    }
    m_contacts[id] = { x, y };
    m_peak = std::max(m_peak, int(m_contacts.size()));
  }

  void contactMove(ContactId id, double x, double y, Tick t)
  {
    auto it = m_contacts.find(id);
    if (it == m_contacts.end())
      return;
    if (moved(it->second, x, y) || t - m_start > m_config.maxDuration)
      m_invalid = true;
  }

  // Returns the number of fingers of a completed tap (2, 3, ...), or
  // 0 when this was not a tap or the gesture is not over yet.
  int contactUp(ContactId id, double x, double y, Tick t)
  {
    auto it = m_contacts.find(id);
    if (it == m_contacts.end())
      return 0;
    if (moved(it->second, x, y))
      m_invalid = true;
    m_contacts.erase(it);
    if (!m_contacts.empty())
      return 0;

    const bool tap = (!m_invalid && t - m_start <= m_config.maxDuration);
    const int fingers = m_peak;
    m_peak = 0;
    m_invalid = false;
    return (tap ? fingers : 0);
  }

  // The OS canceled the contact (e.g. palm rejection, capture lost).
  void contactCancel(ContactId id)
  {
    if (m_contacts.erase(id) > 0)
      m_invalid = true;
    if (m_contacts.empty()) {
      m_peak = 0;
      m_invalid = false;
    }
  }

  void reset()
  {
    m_contacts.clear();
    m_peak = 0;
    m_invalid = false;
  }

private:
  struct Point {
    double x, y;
  };

  bool moved(const Point& start, double x, double y) const
  {
    return std::hypot(x - start.x, y - start.y) > m_config.maxMove;
  }

  Config m_config;
  std::map<ContactId, Point> m_contacts;
  Tick m_start = 0;
  int m_peak = 0;
  bool m_invalid = false;
  bool m_penDown = false;
  bool m_hadPen = false;
  Tick m_penUpTime = 0;
};

} // namespace ui

#endif
