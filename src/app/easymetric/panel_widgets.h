// Aseprite 2.0
// Copyright (C) 2026 Aseprite 2.0 contributors
//
// This program is distributed under the terms of
// the End-User License Agreement for Aseprite.

#ifndef APP_EASYMETRIC_PANEL_WIDGETS_H_INCLUDED
#define APP_EASYMETRIC_PANEL_WIDGETS_H_INCLUDED
#pragma once

// Shared side-panel widgets for the Easymetric studios (Six Surface Fields
// and the Model Studio sidebar), added 2026-12-05 after Arin's UI report:
// the panels could not be scrolled with the wheel (sliders ate it and
// changed values instead), sliders stretched across whole rows with no way
// to type a value, and every option sat in one long flat list.
//
// Wheel policy for every control here: a plain wheel scrolls the panel;
// Ctrl+wheel (Cmd+wheel on macOS) adjusts the control under the mouse.

#include "gfx/point.h"
#include "obs/signal.h"
#include "ui/box.h"
#include "ui/int_entry.h"
#include "ui/slider.h"
#include "ui/view.h"
#include "ui/widget.h"

#include <string>

namespace ui {
class Label;
class Message;
} // namespace ui

namespace app::easymetric {

// True when a wheel message should change the value of the control under
// the mouse instead of scrolling the panel that contains it.
bool wheelAdjustsValue(const ui::Message* msg);

// A vertically scrolling panel. The wheel scrolls it anywhere over its
// content (the message bubbles up from whatever child is under the mouse),
// and followFocus() keeps the keyboard-focused field in view when Tab moves
// focus to a field outside the visible area. The content always takes the
// panel's width: rows shrink their expansive children (sliders, combos,
// entries) instead of running past the right edge under a horizontal
// scrollbar.
class ScrollPanel : public ui::View {
public:
  explicit ScrollPanel(ui::Widget* content);

  ui::Widget* content() const { return m_content; }

  // Scrolls the minimum amount so `widget` (a descendant of content()) is
  // fully visible.
  void reveal(ui::Widget* widget);

  // Call from a timer: when keyboard focus has just moved to a widget inside
  // this panel and that widget is out of view, scroll it into view. It only
  // acts on focus changes, so it never fights the user's own scrolling.
  void followFocus();

  // Re-measures the content after rows were shown or hidden.
  void relayout();

  // Scrolls the panel by a wheel message (used by owners that catch a wheel
  // outside the panel's own widgets).
  void scrollBy(ui::Message* wheelMsg);

protected:
  bool onProcessMessage(ui::Message* msg) override;

private:
  class FitWidth;
  FitWidth* m_fit;
  ui::Widget* m_content;
  const ui::Widget* m_lastFocus = nullptr; // Compared only, never dereferenced.
};

// A collapsible group: a clickable header bar and a body. The collapsed
// state is remembered per `key` in the easymetric preferences, so a section
// stays closed across studio sessions. Enter / Space on the focused header
// toggles it as well.
class Section : public ui::VBox {
public:
  Section(const std::string& title, const std::string& key);

  ui::VBox* body() const { return m_body; }
  bool isExpanded() const { return m_expanded; }
  void setExpanded(bool expanded);

private:
  class Header;
  Header* m_header;
  ui::VBox* m_body;
  std::string m_key;
  bool m_expanded = true;
};

// A slider that ignores the plain wheel (so the panel scrolls), changes by
// one step with Ctrl+wheel, and resets to its default on double-click.
class PanelSlider : public ui::Slider {
public:
  PanelSlider(int min, int max, int value, int defaultValue);
  void setDefaultValue(int value) { m_default = value; }
  int defaultValue() const { return m_default; }

protected:
  bool onProcessMessage(ui::Message* msg) override;

private:
  void resetToDefault();

  int m_default;
  // A second press soon after the first, at the same place, is a
  // double-click even when the platform sends two plain presses.
  double m_lastPressTick = -1e9;
  gfx::Point m_lastPressPos;
};

// A typed whole number. Applies on Enter, Up / Down (Shift: x10) and focus
// loss; Esc restores the last applied value. Accepts a minus sign when the
// range allows negatives. A click selects the whole value so typing
// replaces it.
class ValueEntry : public ui::IntEntry {
public:
  ValueEntry(int min, int max, int value);

  // The value was applied (Enter, arrows, focus loss).
  obs::signal<void()> Committed;

  // Sets the value without emitting Committed.
  void setValueQuietly(int value);
  void setRange(int min, int max);

protected:
  bool onProcessMessage(ui::Message* msg) override;
  bool onAcceptUnicodeChar(int unicodeChar) override;

private:
  void commit();

  int m_committed;
  bool m_selectOnRelease = false;
  gfx::Point m_downPos;
};

// One labelled row: [label][slider][typed value]. The label column has a
// fixed width so the sliders in a section line up, and the typed value
// lets the exact number be entered instead of hunting for it on the slider.
class ValueSlider : public ui::HBox {
public:
  ValueSlider(const std::string& label, int min, int max, int value, int defaultValue);

  int getValue() const;
  // Sets slider and entry without emitting any signal.
  void setValue(int value);
  void setRange(int min, int max);

  PanelSlider* slider() const { return m_slider; }
  ValueEntry* entry() const { return m_entry; }
  ui::Label* label() const { return m_label; }
  bool isDragging() const;

  // Any user change (dragging, Ctrl+wheel, keys, a typed value).
  obs::signal<void()> Change;
  // The change is final: drag released, double-click reset, typed value
  // applied, or a keyboard step on the slider.
  obs::signal<void()> Commit;

  static int labelWidth();

private:
  ui::Label* m_label;
  PanelSlider* m_slider;
  ValueEntry* m_entry;
};

} // namespace app::easymetric

#endif
