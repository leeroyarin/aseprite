// Aseprite 2.0
// Copyright (C) 2026 Aseprite 2.0 contributors
//
// This program is distributed under the terms of
// the End-User License Agreement for Aseprite.

#ifndef APP_UI_FLOATING_PANELS_H_INCLUDED
#define APP_UI_FLOATING_PANELS_H_INCLUDED
#pragma once

#include "gfx/point.h"
#include "gfx/rect.h"

#include <memory>
#include <string>
#include <vector>

namespace ui {
class Widget;
class Window;
} // namespace ui

namespace app {

class MainWindow;

// Panels of the main window (Color bar, Timeline, Tool bar and Context
// bar) that can live in their own OS window, e.g. on another monitor.
//
// While a panel floats, an invisible placeholder with the same id keeps
// its place in the dock: saved layouts stay complete and the panel
// knows where to go back. Floating needs the "multiple windows" UI
// mode (ui::get_multiple_displays()); it is turned on when needed.
class FloatingPanels {
public:
  explicit FloatingPanels(MainWindow* mainWindow);
  ~FloatingPanels();

  // True for the main window panels that can get their own window.
  static bool CanFloat(const ui::Widget* widget);

  // "colorbar", "timeline", "toolbar" or "contextbar".
  ui::Widget* panel(const std::string& id) const;
  bool isFloating(const ui::Widget* panel) const;

  // The dock placeholder of a floating panel (nullptr if it's docked).
  ui::Widget* slot(const std::string& id) const;

  // The window of a floating panel (nullptr if it's docked).
  ui::Window* window(const ui::Widget* panel) const;

  // Current (or last known) screen frame of the panel window.
  gfx::Rect nativeFrame(const ui::Widget* panel) const;

  // Puts the panel in its own window with the top-left corner at the
  // given screen position (native pixels).
  bool floatPanel(ui::Widget* panel, const gfx::Point& screenPos);

  // Same, at the remembered position (or next to where it is docked).
  bool floatPanel(ui::Widget* panel);

  // Back to the main window, where its placeholder is. A side
  // (ui::LEFT, ui::TOP, etc.) moves it to that side after that.
  bool dockBack(ui::Widget* panel, int side = 0);
  void dockAll();

  // Before the dock is rebuilt from scratch (default layouts): the
  // panels leave their windows and forget their placeholders, the
  // caller docks them again.
  void releaseAll();

  // Opens/closes the panel windows following the visibility of their
  // panels (no document open, Tab "editor only" mode, etc.).
  void syncVisibility();

  // Floats the panels that were floating in the last session.
  void restore();

  // Saves the state and takes the panels out of their windows.
  void shutdown();

  // Panels that were floating when the multiple windows mode was
  // turned off are docked by the caller (Options dialog).
  static void EnsureMultipleWindows();

  struct Entry;

private:
  friend class FloatingPanelsNative;

  Entry* find(const ui::Widget* panel) const;
  Entry* findById(const std::string& id) const;
  bool floatEntry(Entry* e, const gfx::Rect& frame);
  void openEntry(Entry* e);
  void closeEntryQuietly(Entry* e);
  void saveEntry(Entry* e);
  void afterChange();

#if LAF_WINDOWS
  void hookNativeWindow(Entry* e);
  void onNativeMoving(Entry* e);
  void onNativeMoveEnd(Entry* e);
  int dropSideAt(Entry* e, const gfx::Point& screenPos) const;
  void showDropHighlight(Entry* e, int side);
#endif

  MainWindow* m_mainWindow;
  std::vector<std::unique_ptr<Entry>> m_entries;
  bool m_shutdown = false;
};

} // namespace app

#endif
