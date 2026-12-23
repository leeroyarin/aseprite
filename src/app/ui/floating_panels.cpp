// Aseprite 2.0
// Copyright (C) 2026 Aseprite 2.0 contributors
//
// This program is distributed under the terms of
// the End-User License Agreement for Aseprite.

#ifdef HAVE_CONFIG_H
  #include "config.h"
#endif

#include "app/ui/floating_panels.h"

#include "app/app.h"
#include "app/i18n/strings.h"
#include "app/ini_file.h"
#include "app/pref/preferences.h"
#include "app/ui/dock.h"
#include "app/ui/dockable.h"
#include "app/ui/main_window.h"
#include "app/ui/skin/skin_theme.h"
#include "app/ui/status_bar.h"
#include "os/surface.h"
#include "os/system.h"
#include "os/window.h"
#include "ui/close_event.h"
#include "ui/display.h"
#include "ui/layer.h"
#include "ui/manager.h"
#include "ui/scale.h"
#include "ui/system.h"
#include "ui/widget.h"
#include "ui/window.h"

#if LAF_WINDOWS
  #ifndef NOMINMAX
    #define NOMINMAX
  #endif
  #include <windows.h>

  #include <commctrl.h>
#endif

#include <algorithm>
#include <cstring>

namespace app {

using namespace ui;

namespace {

constexpr const char* kPanelIds[] = { "colorbar", "timeline", "toolbar", "contextbar" };

// The panel's own visibility (Widget::isVisible() is false for every
// widget of a closed window).
bool shown(const Widget* panel)
{
  return !panel->hasFlags(HIDDEN);
}

std::string config_section(const std::string& id)
{
  return "FloatingPanel:" + id;
}

std::string panel_title(const std::string& id)
{
  if (id == "colorbar")
    return Strings::floating_panels_colorbar();
  if (id == "timeline")
    return Strings::floating_panels_timeline();
  if (id == "toolbar")
    return Strings::floating_panels_toolbar();
  if (id == "contextbar")
    return Strings::floating_panels_contextbar();
  return id;
}

// Keeps the place of a floating panel in the dock. It's invisible, so
// the dock gives its space to the other widgets.
class PanelSlot : public Widget,
                  public Dockable {
public:
  explicit PanelSlot(Widget* panel)
  {
    setId(panel->id().c_str());
    setExpansive(true);
    setVisible(false);
    if (auto* dockable = dynamic_cast<Dockable*>(panel)) {
      m_dockableAt = dockable->dockableAt();
      m_handleSide = dockable->dockHandleSide();
    }
  }

  int dockableAt() const override { return m_dockableAt; }
  int dockHandleSide() const override { return m_handleSide; }

private:
  int m_dockableAt = ui::LEFT | ui::TOP | ui::RIGHT | ui::BOTTOM | ui::EXPANSIVE;
  int m_handleSide = ui::TOP;
};

} // namespace

// The OS window of a floating panel. Closing it (close button, Alt+F4)
// puts the panel back in the main window.
class PanelWindow : public ui::Window {
public:
  PanelWindow(FloatingPanels* owner, Widget* panel, const std::string& title)
    : Window(WithTitleBar, title)
    , m_owner(owner)
    , m_panel(panel)
  {
    setAutoRemap(false);
    setWantFocus(false);
    setSizeable(true);
    initTheme();
  }

  bool programmaticClose = false;

protected:
  void onClose(CloseEvent& ev) override
  {
    Window::onClose(ev);
    if (programmaticClose)
      return;
    // After the close finishes (we are inside Manager::_closeWindow).
    Widget* panel = m_panel;
    FloatingPanels* owner = m_owner;
    execute_from_ui_thread([owner, panel] {
      if (auto* mainWindow = App::instance()->mainWindow();
          mainWindow && mainWindow->floatingPanels() == owner) {
        owner->dockBack(panel);
      }
    });
  }

private:
  FloatingPanels* m_owner;
  Widget* m_panel;
};

struct FloatingPanels::Entry {
  std::string id;
  Widget* panel = nullptr;
  std::unique_ptr<PanelSlot> slot;
  std::unique_ptr<PanelWindow> window;
  bool floating = false;
  gfx::Rect frame; // Last known screen frame of the window

  // Dragging the window over the main window (Windows).
  int dropSide = 0;
  UILayerRef highlight;
#if LAF_WINDOWS
  HWND hwnd = nullptr;
#endif

  bool isOpen() const { return window && window->parent() != nullptr; }
};

FloatingPanels::FloatingPanels(MainWindow* mainWindow) : m_mainWindow(mainWindow)
{
  for (const char* id : kPanelIds) {
    auto e = std::make_unique<Entry>();
    e->id = id;
    m_entries.push_back(std::move(e));
  }
}

FloatingPanels::~FloatingPanels()
{
  shutdown();
}

// static
bool FloatingPanels::CanFloat(const Widget* widget)
{
  if (!widget || dynamic_cast<const PanelSlot*>(widget))
    return false;
  const std::string& id = widget->id();
  return std::any_of(std::begin(kPanelIds), std::end(kPanelIds), [&id](const char* panelId) {
    return id == panelId;
  });
}

Widget* FloatingPanels::panel(const std::string& id) const
{
  if (id == "colorbar")
    return (Widget*)m_mainWindow->colorBar();
  if (id == "timeline")
    return (Widget*)m_mainWindow->getTimeline();
  if (id == "toolbar")
    return (Widget*)m_mainWindow->toolBar();
  if (id == "contextbar")
    return (Widget*)m_mainWindow->getContextBar();
  return nullptr;
}

FloatingPanels::Entry* FloatingPanels::findById(const std::string& id) const
{
  for (const auto& e : m_entries) {
    if (e->id == id) {
      if (!e->panel)
        e->panel = panel(id);
      return e.get();
    }
  }
  return nullptr;
}

FloatingPanels::Entry* FloatingPanels::find(const Widget* panel) const
{
  if (!panel)
    return nullptr;
  Entry* e = findById(panel->id());
  return (e && e->panel == panel ? e : nullptr);
}

bool FloatingPanels::isFloating(const Widget* panel) const
{
  const Entry* e = find(panel);
  return (e && e->floating);
}

Widget* FloatingPanels::slot(const std::string& id) const
{
  const Entry* e = findById(id);
  return (e && e->floating ? e->slot.get() : nullptr);
}

ui::Window* FloatingPanels::window(const Widget* panel) const
{
  const Entry* e = find(panel);
  return (e && e->floating ? e->window.get() : nullptr);
}

gfx::Rect FloatingPanels::nativeFrame(const Widget* panel) const
{
  const Entry* e = find(panel);
  if (!e)
    return gfx::Rect();
  if (e->isOpen() && e->window->ownDisplay())
    return e->window->display()->nativeWindow()->frame();
  return e->frame;
}

// static
void FloatingPanels::EnsureMultipleWindows()
{
  if (ui::get_multiple_displays())
    return;
  Preferences::instance().experimental.multipleWindows(true);
  ui::set_multiple_displays(true);
  if (auto* statusBar = StatusBar::instance())
    statusBar->showTip(4000, Strings::floating_panels_multiple_windows_on());
}

bool FloatingPanels::floatPanel(Widget* panel, const gfx::Point& screenPos)
{
  Entry* e = find(panel);
  if (!e || e->floating || m_shutdown)
    return false;

  os::Window* mainNative = m_mainWindow->display()->nativeWindow();
  const int scale = mainNative->scale();

  // The window gets the size the panel has in the dock.
  gfx::Size size = panel->bounds().size();
  if (size.w <= 0 || size.h <= 0) {
    // Hidden now (e.g. the Timeline): a usable size for later.
    const gfx::Size mainSize = m_mainWindow->bounds().size();
    size = panel->sizeHint();
    if (e->id == "timeline")
      size = gfx::Size(std::max(size.w, mainSize.w / 2), std::max(size.h, mainSize.h / 4));
    size.w = std::max(size.w, 32 * ui::guiscale());
    size.h = std::max(size.h, 32 * ui::guiscale());
  }
  if (!e->window)
    e->window = std::make_unique<PanelWindow>(this, panel, panel_title(e->id));
  const gfx::Border border = e->window->border();
  size.w += border.width();
  size.h += border.height();

  return floatEntry(e, gfx::Rect(screenPos, size * scale));
}

bool FloatingPanels::floatPanel(Widget* panel)
{
  Entry* e = find(panel);
  if (!e || e->floating || m_shutdown)
    return false;

  gfx::Rect frame = get_config_rect(config_section(e->id).c_str(), "WindowFrame", gfx::Rect());
  if (frame.isEmpty()) {
    // Over the place where it's docked now.
    os::Window* mainNative = m_mainWindow->display()->nativeWindow();
    const gfx::Point origin = mainNative->pointToScreen(panel->bounds().origin());
    return floatPanel(panel, origin);
  }
  if (!e->window)
    e->window = std::make_unique<PanelWindow>(this, panel, panel_title(e->id));
  return floatEntry(e, frame);
}

bool FloatingPanels::floatEntry(Entry* e, const gfx::Rect& frame)
{
  Widget* panel = e->panel;
  if (!dynamic_cast<Dock*>(panel->parent()))
    return false;

  EnsureMultipleWindows();

  if (!e->slot)
    e->slot = std::make_unique<PanelSlot>(panel);
  if (!Dock::Replace(panel, e->slot.get()))
    return false;

  e->window->addChild(panel);
  e->floating = true;
  e->frame = frame;
  e->window->loadNativeFrame(frame);

  if (shown(panel))
    openEntry(e);

  saveEntry(e);
  afterChange();
  return true;
}

void FloatingPanels::openEntry(Entry* e)
{
  if (e->isOpen() || !ui::get_multiple_displays())
    return;

  PanelWindow* window = e->window.get();
  if (!e->frame.isEmpty())
    window->loadNativeFrame(e->frame);

  // Logical bounds for the first layout (the native frame wins).
  const int scale = m_mainWindow->display()->scale();
  window->setBounds(gfx::Rect(gfx::Point(0, 0), e->frame.size() / std::max(1, scale)));

  window->programmaticClose = false;
  window->openWindow();
  window->layout();
  window->invalidate();

#if LAF_WINDOWS
  hookNativeWindow(e);
#endif
}

void FloatingPanels::closeEntryQuietly(Entry* e)
{
  if (!e->window)
    return;
  if (e->isOpen()) {
    if (e->window->ownDisplay())
      e->frame = e->window->display()->nativeWindow()->frame();
    e->window->programmaticClose = true;
    e->window->closeWindow(nullptr);
    e->window->programmaticClose = false;
  }
  else if (!e->window->lastNativeFrame().isEmpty()) {
    // Closed by the user (close button, Alt+F4).
    e->frame = e->window->lastNativeFrame();
  }
#if LAF_WINDOWS
  showDropHighlight(e, 0);
  e->hwnd = nullptr;
#endif
}

bool FloatingPanels::dockBack(Widget* panel, int side)
{
  Entry* e = find(panel);
  if (!e || !e->floating)
    return false;

  closeEntryQuietly(e);
  if (panel->parent() == e->window.get())
    e->window->removeChild(panel);
  e->floating = false;

  bool docked = false;
  if (e->slot && e->slot->parent())
    docked = Dock::Replace(e->slot.get(), panel);
  if (!docked) {
    // The placeholder was lost (e.g. a layout without this panel).
    if (e->slot && e->slot->parent())
      e->slot->parent()->removeChild(e->slot.get());
    Dock* dock = m_mainWindow->customizableDock();
    const int at = (dynamic_cast<Dockable*>(panel) ? dynamic_cast<Dockable*>(panel)->dockableAt() :
                                                     ui::LEFT);
    const int defaultSide = (at & ui::LEFT  ? ui::LEFT :
                             at & ui::RIGHT ? ui::RIGHT :
                             at & ui::TOP   ? ui::TOP :
                                              ui::BOTTOM);
    dock->center()->dock(defaultSide, panel);
  }

  saveEntry(e);

  if (side && (side & (ui::LEFT | ui::TOP | ui::RIGHT | ui::BOTTOM)))
    Dock::SetSide(panel, side);

  afterChange();
  return true;
}

void FloatingPanels::dockAll()
{
  for (const auto& e : m_entries) {
    if (e->floating)
      dockBack(e->panel);
  }
}

void FloatingPanels::releaseAll()
{
  for (const auto& e : m_entries) {
    if (!e->floating)
      continue;
    closeEntryQuietly(e.get());
    if (e->panel->parent() == e->window.get())
      e->window->removeChild(e->panel);
    e->floating = false;
    saveEntry(e.get());
    // The slot is removed from its dock by Dock::resetDocks().
  }
}

void FloatingPanels::syncVisibility()
{
  if (m_shutdown)
    return;
  for (const auto& e : m_entries) {
    if (!e->floating)
      continue;
    const bool show = (shown(e->panel) && ui::get_multiple_displays());
    if (show && !e->isOpen())
      openEntry(e.get());
    else if (!show && e->isOpen())
      closeEntryQuietly(e.get());
  }
}

void FloatingPanels::restore()
{
  if (!ui::get_multiple_displays())
    return;
  for (const auto& e : m_entries) {
    const std::string section = config_section(e->id);
    if (!get_config_bool(section.c_str(), "Floating", false))
      continue;
    Entry* entry = findById(e->id);
    if (entry && entry->panel && !entry->floating)
      floatPanel(entry->panel);
  }
}

void FloatingPanels::shutdown()
{
  if (m_shutdown)
    return;
  for (const auto& e : m_entries) {
    if (!e->floating)
      continue;
    closeEntryQuietly(e.get());
    saveEntry(e.get());
    // Don't let the window delete the panel (MainWindow owns it).
    if (e->panel && e->window && e->panel->parent() == e->window.get())
      e->window->removeChild(e->panel);
  }
  m_shutdown = true;
}

void FloatingPanels::saveEntry(Entry* e)
{
  const std::string section = config_section(e->id);
  set_config_bool(section.c_str(), "Floating", e->floating);
  if (e->isOpen() && e->window->ownDisplay())
    e->frame = e->window->display()->nativeWindow()->frame();
  if (!e->frame.isEmpty())
    set_config_rect(section.c_str(), "WindowFrame", e->frame);
}

void FloatingPanels::afterChange()
{
  m_mainWindow->onFloatingPanelsChanged();
}

#if LAF_WINDOWS

namespace {

constexpr UINT_PTR kMoveSubclassId = 0xA5E3;

LRESULT CALLBACK panel_window_subclass_proc(HWND hwnd,
                                            UINT msg,
                                            WPARAM wparam,
                                            LPARAM lparam,
                                            UINT_PTR id,
                                            DWORD_PTR refData);

struct HookData {
  FloatingPanels* owner;
  FloatingPanels::Entry* entry;
};

} // namespace

// Static trampolines (Entry/owner members are private to the class).
class FloatingPanelsNative {
public:
  static void moving(FloatingPanels* owner, FloatingPanels::Entry* e) { owner->onNativeMoving(e); }
  static void moveEnd(FloatingPanels* owner, FloatingPanels::Entry* e)
  {
    owner->onNativeMoveEnd(e);
  }
};

namespace {

LRESULT CALLBACK panel_window_subclass_proc(HWND hwnd,
                                            UINT msg,
                                            WPARAM wparam,
                                            LPARAM lparam,
                                            UINT_PTR id,
                                            DWORD_PTR refData)
{
  auto* data = reinterpret_cast<HookData*>(refData);
  switch (msg) {
    case WM_MOVING:      FloatingPanelsNative::moving(data->owner, data->entry); break;
    case WM_EXITSIZEMOVE: FloatingPanelsNative::moveEnd(data->owner, data->entry); break;
    case WM_NCDESTROY:
      RemoveWindowSubclass(hwnd, &panel_window_subclass_proc, id);
      delete data;
      break;
  }
  return DefSubclassProc(hwnd, msg, wparam, lparam);
}

} // namespace

void FloatingPanels::hookNativeWindow(Entry* e)
{
  e->hwnd = nullptr;
  if (!e->window->ownDisplay())
    return;
  HWND hwnd = (HWND)e->window->display()->nativeWindow()->nativeHandle();
  if (!hwnd)
    return;
  auto* data = new HookData{ this, e };
  if (SetWindowSubclass(hwnd, &panel_window_subclass_proc, kMoveSubclassId, (DWORD_PTR)data))
    e->hwnd = hwnd;
  else
    delete data;
}

int FloatingPanels::dropSideAt(Entry* e, const gfx::Point& screenPos) const
{
  Dock* dock = m_mainWindow->customizableDock();
  if (!dock || !m_mainWindow->display())
    return 0;
  os::Window* mainNative = m_mainWindow->display()->nativeWindow();
  const gfx::Point pos = mainNative->pointFromScreen(screenPos);
  const gfx::Rect rc = dock->bounds();
  if (!rc.contains(pos))
    return 0;

  // Only near an edge: a window parked over the canvas stays floating.
  const int zone = 32 * ui::guiscale();
  const int at = (e->slot ? e->slot->dockableAt() : 0);
  if ((at & ui::LEFT) && pos.x < rc.x + zone)
    return ui::LEFT;
  if ((at & ui::RIGHT) && pos.x >= rc.x2() - zone)
    return ui::RIGHT;
  if ((at & ui::TOP) && pos.y < rc.y + zone)
    return ui::TOP;
  if ((at & ui::BOTTOM) && pos.y >= rc.y2() - zone)
    return ui::BOTTOM;
  return 0;
}

void FloatingPanels::showDropHighlight(Entry* e, int side)
{
  Display* display = m_mainWindow->display();
  if (!display)
    return;

  if (e->highlight) {
    display->dirtyRect(e->highlight->bounds());
    display->removeLayer(e->highlight);
    e->highlight.reset();
  }

  Dock* dock = m_mainWindow->customizableDock();
  if (side && dock) {
    const gfx::Rect rc = dock->bounds();
    const int thick = std::max(48 * ui::guiscale(),
                               (side & (ui::LEFT | ui::RIGHT) ? e->panel->sizeHint().w :
                                                               e->panel->sizeHint().h));
    gfx::Rect zone = rc;
    switch (side) {
      case ui::LEFT:   zone.w = std::min(thick, rc.w); break;
      case ui::RIGHT:  zone.x = rc.x2() - std::min(thick, rc.w); zone.w = std::min(thick, rc.w); break;
      case ui::TOP:    zone.h = std::min(thick, rc.h); break;
      case ui::BOTTOM: zone.y = rc.y2() - std::min(thick, rc.h); zone.h = std::min(thick, rc.h); break;
    }

    os::SurfaceRef surface = os::System::instance()->makeRgbaSurface(zone.w, zone.h);
    {
      const os::SurfaceLock lock(surface.get());
      const auto* theme = skin::SkinTheme::get(m_mainWindow);
      const gfx::Color c = theme->colors.selected();
      os::Paint paint;
      paint.style(os::Paint::Fill);
      paint.color(gfx::rgba(gfx::getr(c), gfx::getg(c), gfx::getb(c), 96));
      surface->drawRect(gfx::Rect(0, 0, zone.w, zone.h), paint);
      paint.style(os::Paint::Stroke);
      paint.color(gfx::rgba(gfx::getr(c), gfx::getg(c), gfx::getb(c), 255));
      surface->drawRect(gfx::Rect(0, 0, zone.w, zone.h), paint);
    }
    e->highlight = UILayer::Make();
    e->highlight->setSurface(surface);
    e->highlight->setPosition(zone.origin());
    display->addLayer(e->highlight);
    display->dirtyRect(zone);
  }

  // We can be inside the modal move loop of Windows: refresh now.
  display->flipDisplay();
}

void FloatingPanels::onNativeMoving(Entry* e)
{
  POINT pt;
  if (!GetCursorPos(&pt))
    return;
  const int side = dropSideAt(e, gfx::Point(pt.x, pt.y));
  if (side != e->dropSide) {
    e->dropSide = side;
    showDropHighlight(e, side);
  }
}

void FloatingPanels::onNativeMoveEnd(Entry* e)
{
  const int side = e->dropSide;
  e->dropSide = 0;
  if (e->highlight)
    showDropHighlight(e, 0);
  if (e->isOpen() && e->window->ownDisplay())
    e->frame = e->window->display()->nativeWindow()->frame();

  if (side) {
    Widget* panel = e->panel;
    execute_from_ui_thread([this, panel, side] { dockBack(panel, side); });
  }
  else {
    saveEntry(e);
  }
}

#endif // LAF_WINDOWS

} // namespace app
