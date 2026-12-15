// Aseprite 2.0
// Copyright (C) 2026 Aseprite 2.0 contributors
//
// This program is distributed under the terms of
// the End-User License Agreement for Aseprite.

#ifdef HAVE_CONFIG_H
  #include "config.h"
#endif

#include "app/ui/touch_input.h"

#include "app/app.h"
#include "app/commands/command.h"
#include "app/commands/commands.h"
#include "app/commands/params.h"
#include "app/context.h"
#include "app/i18n/strings.h"
#include "app/pref/preferences.h"
#include "app/ui/editor/editor.h"
#include "app/ui/status_bar.h"
#include "base/time.h"
#include "obs/connection.h"
#include "os/window.h"
#include "ui/display.h"
#include "ui/manager.h"
#include "ui/message.h"
#include "ui/system.h"
#include "ui/touch_tap_detector.h"
#include "ui/widget.h"
#include "ui/window.h"

#if LAF_WINDOWS
  #include <windows.h>

  #include <commctrl.h>
#endif

#include <vector>

namespace app {

using namespace ui;

namespace {

TouchInput::Impl* g_impl = nullptr;

// Right/left clicks that the OS gesture engine makes from the same
// fingers as a tap gesture are dropped for this long.
constexpr base::tick_t kSwallowTouchClicksMsecs = 400;

bool is_pen(PointerType type)
{
  return (type == PointerType::Pen || type == PointerType::Eraser);
}

} // namespace

// The Impl is a hidden widget so it can be a ui::Manager message
// filter: it sees mouse messages before their recipients.
class TouchInput::Impl : public Widget {
public:
  explicit Impl(Manager* manager) : m_manager(manager)
  {
    for (MessageType type : { kMouseDownMessage, kMouseUpMessage, kDoubleClickMessage })
      m_manager->addMessageFilter(type, this);

    // Until a pen is seen, watch mouse moves too: Wintab tablets don't
    // send pointer messages, but their events say they are a pen.
    if (!Preferences::instance().touch.penDetected()) {
      m_manager->addMessageFilter(kMouseMoveMessage, this);
      m_watchingMoves = true;
    }

    // Options dialog, Lua/MCP (app.preferences.touch.*), etc.
    auto& pref = Preferences::instance();
    m_touchConn = pref.touch.AfterChange.connect([] { TouchInput::applyPreferences(); });
    m_oneFingerConn = pref.experimental.oneFingerAsMouseMovement.AfterChange.connect(
      [](bool) { TouchInput::applyPreferences(); });

#if LAF_WINDOWS
    installNative();
#endif
  }

  ~Impl()
  {
#if LAF_WINDOWS
    uninstallNative();
#endif
    m_manager->removeMessageFilterFor(this);
  }

  void simulateTap(int fingers) { onTap(fingers); }

  // A pen was seen (device list, pointer message or Wintab event).
  void penDetected()
  {
    auto& pref = Preferences::instance().touch;
    if (pref.penDetected())
      return;
    // Queue it: this can run inside the native window procedure.
    execute_from_ui_thread([] {
      auto& pref = Preferences::instance().touch;
      if (pref.penDetected())
        return;
      pref.penDetected(true);
      if (g_impl && g_impl->m_watchingMoves) {
        g_impl->m_manager->removeMessageFilter(kMouseMoveMessage, g_impl);
        g_impl->m_watchingMoves = false;
      }
      TouchInput::applyPreferences();
      if (TouchInput::penMode()) {
        if (auto* statusBar = StatusBar::instance())
          statusBar->showTip(4000, Strings::touch_input_pen_detected());
      }
    });
  }

protected:
  bool onProcessMessage(Message* msg) override
  {
    switch (msg->type()) {
      case kMouseMoveMessage:
      case kMouseDownMessage:
      case kMouseUpMessage:
      case kDoubleClickMessage: {
        if (!msg->fromFilter())
          break;
        auto* mouseMsg = static_cast<MouseMessage*>(msg);
        const PointerType type = mouseMsg->pointerType();
        if (is_pen(type)) {
          penDetected();
          break;
        }
        if (type != PointerType::Touch || msg->type() == kMouseMoveMessage)
          break;

        // Clicks the OS made from the fingers of an Undo/Redo tap.
        if (base::current_tick() < m_swallowTouchClicksUntil)
          return true;

        // Fingers don't paint (or pick, select, move...) on the canvas.
        if (TouchInput::penMode() && isCanvas(msg->recipient()))
          return true;
        break;
      }
    }
    return Widget::onProcessMessage(msg);
  }

private:
  static bool isCanvas(Widget* widget)
  {
    for (; widget; widget = widget->parent()) {
      if (dynamic_cast<Editor*>(widget))
        return true;
    }
    return false;
  }

  // A completed quick tap with `fingers` fingers (from the native
  // window procedure).
  void onTap(int fingers)
  {
    if (!TouchInput::penMode())
      return;
    auto& pref = Preferences::instance().touch;
    if ((fingers == 2 && !pref.twoFingerTapUndo()) ||
        (fingers == 3 && !pref.threeFingerTapRedo()) || (fingers != 2 && fingers != 3))
      return;

    m_swallowTouchClicksUntil = base::current_tick() + kSwallowTouchClicksMsecs;
    execute_from_ui_thread([fingers] { runTapCommand(fingers); });
  }

  static void runTapCommand(int fingers)
  {
    Manager* manager = Manager::getDefault();
    if (!manager)
      return;
    // Not in the middle of a stroke/drag, nor over a modal dialog.
    if (manager->getCapture())
      return;
    if (Window* fg = manager->getForegroundWindow(); fg && !fg->isDesktop())
      return;

    const bool undo = (fingers == 2);
    Command* cmd = Commands::instance()->byId(undo ? CommandId::Undo() : CommandId::Redo());
    Context* ctx = App::instance() ? App::instance()->context() : nullptr;
    if (!cmd || !ctx)
      return;

    Params params;
    params.set("gesture", undo ? "two_finger_tap" : "three_finger_tap");
    ctx->executeCommand(cmd, params);
  }

#if LAF_WINDOWS
  using GetPointerType_Func = BOOL(WINAPI*)(UINT32, POINTER_INPUT_TYPE*);
  using GetPointerInfo_Func = BOOL(WINAPI*)(UINT32, POINTER_INFO*);
  using GetPointerDevices_Func = BOOL(WINAPI*)(UINT32*, POINTER_DEVICE_INFO*);
  using RegisterPointerDeviceNotifications_Func = BOOL(WINAPI*)(HWND, BOOL);
  using GetDpiForWindow_Func = UINT(WINAPI*)(HWND);

  static constexpr UINT_PTR kSubclassId = 0xA5E2;

  void installNative()
  {
    os::Window* window = (m_manager->display() ? m_manager->display()->nativeWindow() : nullptr);
    m_hwnd = (window ? (HWND)window->nativeHandle() : nullptr);
    HMODULE user32 = GetModuleHandleW(L"user32.dll");
    if (!m_hwnd || !user32)
      return;

    m_getPointerType = (GetPointerType_Func)GetProcAddress(user32, "GetPointerType");
    m_getPointerInfo = (GetPointerInfo_Func)GetProcAddress(user32, "GetPointerInfo");
    m_getPointerDevices = (GetPointerDevices_Func)GetProcAddress(user32, "GetPointerDevices");
    auto registerNotifications = (RegisterPointerDeviceNotifications_Func)
      GetProcAddress(user32, "RegisterPointerDeviceNotifications");
    if (!m_getPointerType || !m_getPointerInfo) // Before Windows 8
      return;

    // A finger may drift ~12 DIPs and still be a tap.
    UINT dpi = 96;
    if (auto getDpi = (GetDpiForWindow_Func)GetProcAddress(user32, "GetDpiForWindow"))
      dpi = getDpi(m_hwnd);
    if (dpi > 0)
      m_detector.setMaxMove(12.0 * dpi / 96.0);

    if (SetWindowSubclass(m_hwnd, &Impl::subclassProc, kSubclassId, (DWORD_PTR)this))
      m_subclassed = true;
    if (registerNotifications)
      registerNotifications(m_hwnd, FALSE);

    // Identify a pen up front, before it touches the screen.
    detectPenDevices();
  }

  void uninstallNative()
  {
    if (m_subclassed && m_hwnd)
      RemoveWindowSubclass(m_hwnd, &Impl::subclassProc, kSubclassId);
    m_subclassed = false;
  }

  void detectPenDevices()
  {
    if (!m_getPointerDevices)
      return;
    UINT32 count = 0;
    if (!m_getPointerDevices(&count, nullptr) || count == 0)
      return;
    std::vector<POINTER_DEVICE_INFO> devices(count);
    if (!m_getPointerDevices(&count, devices.data()))
      return;
    for (UINT32 i = 0; i < count && i < devices.size(); ++i) {
      if (devices[i].pointerDeviceType == POINTER_DEVICE_TYPE_INTEGRATED_PEN ||
          devices[i].pointerDeviceType == POINTER_DEVICE_TYPE_EXTERNAL_PEN) {
        penDetected();
        return;
      }
    }
  }

  // Only observes pointer messages: laf still gets all of them.
  void onPointerMessage(UINT msg, WPARAM wparam)
  {
    const UINT32 id = GET_POINTERID_WPARAM(wparam);
    POINTER_INPUT_TYPE type = PT_POINTER;
    if (!m_getPointerType(id, &type))
      return;
    const base::tick_t now = base::current_tick();

    if (type == PT_PEN) {
      penDetected();
      if (msg == WM_POINTERDOWN)
        m_detector.penDown(now);
      else if (msg == WM_POINTERUP)
        m_detector.penUp(now);
      return;
    }
    if (type != PT_TOUCH)
      return;

    if (msg == WM_POINTERCAPTURECHANGED) {
      m_detector.contactCancel(id);
      return;
    }
    POINTER_INFO pi;
    if (!m_getPointerInfo(id, &pi))
      return;
    if (pi.pointerFlags & POINTER_FLAG_CANCELED) {
      m_detector.contactCancel(id);
      return;
    }
    const double x = pi.ptPixelLocation.x;
    const double y = pi.ptPixelLocation.y;
    switch (msg) {
      case WM_POINTERDOWN:   m_detector.contactDown(id, x, y, now); break;
      case WM_POINTERUPDATE: m_detector.contactMove(id, x, y, now); break;
      case WM_POINTERUP:     {
        const int fingers = m_detector.contactUp(id, x, y, now);
        if (fingers > 0)
          onTap(fingers);
        break;
      }
    }
  }

  static LRESULT CALLBACK subclassProc(HWND hwnd,
                                       UINT msg,
                                       WPARAM wparam,
                                       LPARAM lparam,
                                       UINT_PTR id,
                                       DWORD_PTR refData)
  {
    auto* self = reinterpret_cast<Impl*>(refData);
    switch (msg) {
      case WM_POINTERDOWN:
      case WM_POINTERUPDATE:
      case WM_POINTERUP:
      case WM_POINTERCAPTURECHANGED: self->onPointerMessage(msg, wparam); break;
      case WM_POINTERDEVICECHANGE:   self->detectPenDevices(); break;
      case WM_NCDESTROY:
        RemoveWindowSubclass(hwnd, &Impl::subclassProc, id);
        self->m_subclassed = false;
        break;
    }
    return DefSubclassProc(hwnd, msg, wparam, lparam);
  }

  HWND m_hwnd = nullptr;
  bool m_subclassed = false;
  GetPointerType_Func m_getPointerType = nullptr;
  GetPointerInfo_Func m_getPointerInfo = nullptr;
  GetPointerDevices_Func m_getPointerDevices = nullptr;
#endif // LAF_WINDOWS

  Manager* m_manager;
  obs::scoped_connection m_touchConn;
  obs::scoped_connection m_oneFingerConn;
  TouchTapDetector m_detector;
  base::tick_t m_swallowTouchClicksUntil = 0;
  bool m_watchingMoves = false;
};

TouchInput::TouchInput(Manager* manager)
{
  if (!manager)
    return;
  m_impl = std::make_unique<Impl>(manager);
  g_impl = m_impl.get();
  applyPreferences();
}

TouchInput::~TouchInput()
{
  g_impl = nullptr;
}

// static
bool TouchInput::penMode()
{
  auto& pref = Preferences::instance().touch;
  return pref.penModeAlways() || (pref.penModeWhenDetected() && pref.penDetected());
}

// static
void TouchInput::simulateTap(int fingers)
{
  if (g_impl)
    g_impl->simulateTap(fingers);
}

// static
void TouchInput::applyPreferences()
{
  Manager* manager = Manager::getDefault();
  if (!manager || !manager->display())
    return;
  if (os::Window* window = manager->display()->nativeWindow()) {
    const bool oneFinger = (Preferences::instance().experimental.oneFingerAsMouseMovement() &&
                            !penMode());
    window->setInterpretOneFingerGestureAsMouseMovement(oneFinger);
  }
}

} // namespace app
