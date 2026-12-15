"""Real touch/pen input for UI tests (Windows 10 1809+ synthetic pointer injection).

Unlike UiTest.click()/drag(), which queue events inside the app, this goes through the
OS: WM_POINTER* messages reach the window procedure, laf's gesture engine and the app,
exactly like a touch screen or a pen would.

It injects at SCREEN coordinates, so every gesture first checks that the target window
is the one under each point and refuses otherwise (never touches other apps)."""
import ctypes
import time
from ctypes import wintypes as W

PT_TOUCH, PT_PEN = 2, 3
POINTER_FEEDBACK_NONE = 3

F_NEW, F_INRANGE, F_INCONTACT, F_FIRSTBUTTON = 0x1, 0x2, 0x4, 0x10
F_PRIMARY, F_CONFIDENCE = 0x2000, 0x4000
F_DOWN, F_UPDATE, F_UP = 0x10000, 0x20000, 0x40000
TOUCH_MASK_CONTACTAREA, TOUCH_MASK_PRESSURE = 0x1, 0x4
PEN_MASK_PRESSURE = 0x1

user32 = ctypes.WinDLL("user32", use_last_error=True)
try:  # Physical pixels for coordinates on scaled displays
    user32.SetProcessDpiAwarenessContext(ctypes.c_void_p(-4))
except (AttributeError, OSError):
    pass


class POINTER_INFO(ctypes.Structure):
    _fields_ = [("pointerType", ctypes.c_int), ("pointerId", ctypes.c_uint32),
                ("frameId", ctypes.c_uint32), ("pointerFlags", ctypes.c_uint32),
                ("sourceDevice", W.HANDLE), ("hwndTarget", W.HWND),
                ("ptPixelLocation", W.POINT), ("ptHimetricLocation", W.POINT),
                ("ptPixelLocationRaw", W.POINT), ("ptHimetricLocationRaw", W.POINT),
                ("dwTime", W.DWORD), ("historyCount", ctypes.c_uint32),
                ("InputData", ctypes.c_int32), ("dwKeyStates", W.DWORD),
                ("PerformanceCount", ctypes.c_uint64), ("ButtonChangeType", ctypes.c_int)]


class POINTER_TOUCH_INFO(ctypes.Structure):
    _fields_ = [("pointerInfo", POINTER_INFO), ("touchFlags", ctypes.c_uint32),
                ("touchMask", ctypes.c_uint32), ("rcContact", W.RECT),
                ("rcContactRaw", W.RECT), ("orientation", ctypes.c_uint32),
                ("pressure", ctypes.c_uint32)]


class POINTER_PEN_INFO(ctypes.Structure):
    _fields_ = [("pointerInfo", POINTER_INFO), ("penFlags", ctypes.c_uint32),
                ("penMask", ctypes.c_uint32), ("pressure", ctypes.c_uint32),
                ("rotation", ctypes.c_uint32), ("tiltX", ctypes.c_int32),
                ("tiltY", ctypes.c_int32)]


class _U(ctypes.Union):
    _fields_ = [("touchInfo", POINTER_TOUCH_INFO), ("penInfo", POINTER_PEN_INFO)]


class POINTER_TYPE_INFO(ctypes.Structure):
    _anonymous_ = ("u",)
    _fields_ = [("type", ctypes.c_int), ("u", _U)]


user32.CreateSyntheticPointerDevice.restype = W.HANDLE
user32.CreateSyntheticPointerDevice.argtypes = [ctypes.c_int, ctypes.c_ulong, ctypes.c_int]
user32.InjectSyntheticPointerInput.restype = W.BOOL
user32.InjectSyntheticPointerInput.argtypes = [W.HANDLE, ctypes.POINTER(POINTER_TYPE_INFO),
                                               ctypes.c_uint32]
user32.DestroySyntheticPointerDevice.argtypes = [W.HANDLE]
user32.WindowFromPoint.restype = W.HWND
user32.WindowFromPoint.argtypes = [W.POINT]
user32.GetAncestor.restype = W.HWND
user32.GetAncestor.argtypes = [W.HWND, ctypes.c_uint]
user32.ClientToScreen.argtypes = [W.HWND, ctypes.POINTER(W.POINT)]
user32.GetClientRect.argtypes = [W.HWND, ctypes.POINTER(W.RECT)]
_ENUM = ctypes.WINFUNCTYPE(W.BOOL, W.HWND, W.LPARAM)


class InjectError(RuntimeError):
    pass


def main_window_of(pid, timeout=10):
    """Largest visible top-level window of the process."""
    t0 = time.time()
    while time.time() - t0 < timeout:
        found = []

        def cb(hwnd, _):
            p = W.DWORD()
            user32.GetWindowThreadProcessId(hwnd, ctypes.byref(p))
            if p.value == pid and user32.IsWindowVisible(hwnd):
                r = W.RECT()
                user32.GetClientRect(hwnd, ctypes.byref(r))
                found.append(((r.right - r.left) * (r.bottom - r.top), hwnd))
            return True
        user32.EnumWindows(_ENUM(cb), 0)
        if found:
            return max(found)[1]
        time.sleep(0.2)
    raise InjectError("no visible window for pid %d" % pid)


def pen_devices_present():
    """True when Windows lists an integrated or external pen digitizer."""
    class PDI(ctypes.Structure):
        _fields_ = [("displayOrientation", W.DWORD), ("device", W.HANDLE),
                    ("pointerDeviceType", ctypes.c_int), ("monitor", W.HANDLE),
                    ("startingCursorId", ctypes.c_uint32), ("maxActiveContacts", ctypes.c_uint16),
                    ("productString", ctypes.c_wchar * 520)]
    n = ctypes.c_uint32(0)
    if not user32.GetPointerDevices(ctypes.byref(n), None) or not n.value:
        return False
    arr = (PDI * n.value)()
    if not user32.GetPointerDevices(ctypes.byref(n), arr):
        return False
    return any(d.pointerDeviceType in (1, 2) for d in arr[:n.value])


class PointerInjector:
    """Injects touch contacts and a pen into one window. ui_scale maps the app's UI
    coordinates (what UiTest.find() returns) to client pixels."""

    def __init__(self, hwnd, ui_scale):
        self.hwnd = hwnd
        self.scale = ui_scale
        self.touch = user32.CreateSyntheticPointerDevice(PT_TOUCH, 10, POINTER_FEEDBACK_NONE)
        self.pen = user32.CreateSyntheticPointerDevice(PT_PEN, 1, POINTER_FEEDBACK_NONE)
        if not self.touch or not self.pen:
            raise InjectError("CreateSyntheticPointerDevice failed (%d)" % ctypes.get_last_error())

    def close(self):
        for d in (self.touch, self.pen):
            if d:
                user32.DestroySyntheticPointerDevice(d)
        self.touch = self.pen = None

    def __enter__(self):
        return self

    def __exit__(self, *a):
        self.close()

    # ---------------------------------------------------------------- coordinates
    def to_screen(self, ui_x, ui_y):
        p = W.POINT(int(round(ui_x * self.scale)), int(round(ui_y * self.scale)))
        user32.ClientToScreen(self.hwnd, ctypes.byref(p))
        return p.x, p.y

    def _guard(self, pts):
        user32.SetForegroundWindow(self.hwnd)
        time.sleep(0.05)
        for x, y in pts:
            under = user32.WindowFromPoint(W.POINT(x, y))
            root = user32.GetAncestor(under, 2) if under else None  # GA_ROOT
            if root != self.hwnd:
                raise InjectError("another window is over (%d,%d); not injecting" % (x, y))

    def _inject(self, device, infos):
        arr = (POINTER_TYPE_INFO * len(infos))(*infos)
        if not user32.InjectSyntheticPointerInput(device, arr, len(infos)):
            raise InjectError("InjectSyntheticPointerInput failed (%d)" % ctypes.get_last_error())

    # ---------------------------------------------------------------- touch
    def _touch_frame(self, contacts):
        infos = []
        for i, (x, y, flags) in enumerate(contacts):
            ti = POINTER_TYPE_INFO()
            ti.type = PT_TOUCH
            t = ti.touchInfo
            t.pointerInfo.pointerType = PT_TOUCH
            t.pointerInfo.pointerId = i
            t.pointerInfo.pointerFlags = flags | (F_PRIMARY if i == 0 else 0)
            t.pointerInfo.ptPixelLocation = W.POINT(x, y)
            t.touchMask = TOUCH_MASK_CONTACTAREA | TOUCH_MASK_PRESSURE
            t.rcContact = W.RECT(x - 2, y - 2, x + 2, y + 2)
            t.pressure = 512
            infos.append(ti)
        self._inject(self.touch, infos)

    def touch_paths(self, paths, duration=0.4, steps=12):
        """Fingers follow UI-coordinate paths [(x0,y0),(x1,y1)] at the same time."""
        starts = [self.to_screen(*p[0]) for p in paths]
        ends = [self.to_screen(*p[-1]) for p in paths]
        self._guard(starts + ends)
        down = F_DOWN | F_INRANGE | F_INCONTACT | F_CONFIDENCE
        move = F_UPDATE | F_INRANGE | F_INCONTACT | F_CONFIDENCE
        self._touch_frame([(x, y, down) for x, y in starts])
        for s in range(1, steps + 1):
            time.sleep(duration / steps)
            f = s / steps
            self._touch_frame([(int(a[0] + (b[0] - a[0]) * f), int(a[1] + (b[1] - a[1]) * f), move)
                               for a, b in zip(starts, ends)])
        time.sleep(0.02)
        self._touch_frame([(x, y, F_UP) for x, y in ends])

    def tap(self, points, hold=0.08):
        """Quick tap with one finger per UI point."""
        pts = [self.to_screen(*p) for p in points]
        self._guard(pts)
        down = F_DOWN | F_INRANGE | F_INCONTACT | F_CONFIDENCE
        move = F_UPDATE | F_INRANGE | F_INCONTACT | F_CONFIDENCE
        self._touch_frame([(x, y, down) for x, y in pts])
        time.sleep(hold / 2)
        self._touch_frame([(x, y, move) for x, y in pts])
        time.sleep(hold / 2)
        self._touch_frame([(x, y, F_UP) for x, y in pts])

    # ---------------------------------------------------------------- pen
    def _pen_frame(self, x, y, flags, pressure=512):
        ti = POINTER_TYPE_INFO()
        ti.type = PT_PEN
        p = ti.penInfo
        p.pointerInfo.pointerType = PT_PEN
        p.pointerInfo.pointerId = 0
        p.pointerInfo.pointerFlags = flags
        p.pointerInfo.ptPixelLocation = W.POINT(x, y)
        p.penMask = PEN_MASK_PRESSURE
        p.pressure = pressure
        self._inject(self.pen, [ti])

    def pen_stroke(self, a, b, duration=0.4, steps=16):
        (x0, y0), (x1, y1) = self.to_screen(*a), self.to_screen(*b)
        self._guard([(x0, y0), (x1, y1)])
        hover = F_UPDATE | F_INRANGE
        self._pen_frame(x0, y0, hover, 0)
        time.sleep(0.05)
        self._pen_frame(x0, y0, F_DOWN | F_INRANGE | F_INCONTACT | F_FIRSTBUTTON)
        for s in range(1, steps + 1):
            time.sleep(duration / steps)
            f = s / steps
            self._pen_frame(int(x0 + (x1 - x0) * f), int(y0 + (y1 - y0) * f),
                            F_UPDATE | F_INRANGE | F_INCONTACT | F_FIRSTBUTTON)
        self._pen_frame(x1, y1, F_UP | F_INRANGE)
        time.sleep(0.05)
        self._pen_frame(x1, y1, F_UPDATE, 0)  # Leaves range
