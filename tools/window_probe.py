# Miune live-window probe.
#
# Drives the REAL windowed demo (Direct2D + DirectWrite) and asserts on real
# pixels, using only the Win32 API via ctypes (no external packages):
#
#   1. Empty-field height: the demo's NameCard TextField must keep its full
#      line height when empty (regression: it collapsed to a thin strip).
#   2. Caret advance: typing a trailing space must move the caret right
#      (regression: D2D layout metrics excluded trailing whitespace).
#   3. Selection: dragging across the text must paint the selection
#      highlight (regression: selection did not work at all).
#   4. AltGr: inserting ą (U+0105) must not wipe the field.
#   5. Lazy list: items must PAINT (regression: item children were dropped,
#      so the list looked empty while items were still clickable), scroll,
#      clicking an item must show the "Picked item N" flash, and DRAGGING
#      the vertical scrollbar must scroll the list.
#   6. Slider: clicking at 25% of the track must move the value (the
#      primary-colored fill run must shrink from ~50% to ~25%).
#   7. ScrollRow: the horizontal wheel must scroll the swatch strip (the
#      square pattern at a fixed x must change).
#
# Usage:  python tools\window_probe.py
# Exit code 0 = all checks passed; 1 = a check failed.

import ctypes
import ctypes.wintypes as wt
import os
import subprocess
import sys
import time

user32 = ctypes.windll.user32
gdi32 = ctypes.windll.gdi32

try:
    user32.SetProcessDpiAwarenessContext(ctypes.c_void_p(-4))  # PMv2
except Exception:
    user32.SetProcessDPIAware()

SW_RESTORE = 9
GWL_STYLE = -16
WS_MINIMIZE = 0x20000000
SRCCOPY = 0x00CC0020
MOUSEEVENTF_MOVE = 0x0001
MOUSEEVENTF_LEFTDOWN = 0x0002
MOUSEEVENTF_LEFTUP = 0x0004
MOUSEEVENTF_ABSOLUTE = 0x8000
KEYEVENTF_UNICODE = 0x0004
KEYEVENTF_KEYUP = 0x0002
VK_MENU = 0x12


# ---------------------------------------------------------------------------
# Window handling
# ---------------------------------------------------------------------------
def window_pid(hwnd):
    pid = wt.DWORD()
    user32.GetWindowThreadProcessId(hwnd, ctypes.byref(pid))
    return pid.value


def find_window_by_title_fragment(fragment, want_pid=None):
    result = []

    @ctypes.WINFUNCTYPE(wt.BOOL, wt.HWND, wt.LPARAM)
    def cb(hwnd, _):
        if not user32.IsWindowVisible(hwnd):
            return True
        if want_pid is not None and window_pid(hwnd) != want_pid:
            return True
        length = user32.GetWindowTextLengthW(hwnd) + 1
        buf = ctypes.create_unicode_buffer(length)
        user32.GetWindowTextW(hwnd, buf, length)
        if fragment.lower() in buf.value.lower():
            result.append(hwnd)
        return True

    user32.EnumWindows(cb, 0)
    return result[0] if result else None


def bring_to_front(hwnd):
    style = user32.GetWindowLongW(hwnd, GWL_STYLE)
    if style & WS_MINIMIZE:
        user32.ShowWindow(hwnd, SW_RESTORE)
    # The foreground lock usually blocks SetForegroundWindow from a script;
    # briefly making the window TOPMOST guarantees the next click lands on it,
    # and a click grants foreground (so keyboard input follows).
    SWP_NOMOVE, SWP_NOSIZE, SWP_SHOWWINDOW = 0x0001, 0x0002, 0x0040
    user32.SetWindowPos(hwnd, -1, 0, 0, 0, 0,
                        SWP_NOMOVE | SWP_NOSIZE | SWP_SHOWWINDOW)   # TOPMOST
    time.sleep(0.05)
    user32.SetWindowPos(hwnd, -2, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE)
    target = user32.GetWindowThreadProcessId(hwnd, None)
    ours = ctypes.windll.kernel32.GetCurrentThreadId()
    attached = user32.AttachThreadInput(ours, target, True) != 0
    user32.SetForegroundWindow(hwnd)
    if attached:
        user32.AttachThreadInput(ours, target, False)
    time.sleep(0.2)


def window_origin(hwnd):
    rect = wt.RECT()
    user32.GetWindowRect(hwnd, ctypes.byref(rect))
    return rect.left, rect.top


class BITMAPINFOHEADER(ctypes.Structure):
    _fields_ = [("biSize", wt.DWORD), ("biWidth", wt.LONG),
                ("biHeight", wt.LONG), ("biPlanes", wt.WORD),
                ("biBitCount", wt.WORD), ("biCompression", wt.DWORD),
                ("biSizeImage", wt.DWORD), ("biXPelsPerMeter", wt.LONG),
                ("biYPelsPerMeter", wt.LONG), ("biClrUsed", wt.DWORD),
                ("biClrImportant", wt.DWORD)]


class BITMAPINFO(ctypes.Structure):
    _fields_ = [("bmiHeader", BITMAPINFOHEADER)]


class Capture:
    """BitBlt the window's on-screen pixels (topmost, so not occluded)."""

    def __init__(self, hwnd):
        rect = wt.RECT()
        user32.GetWindowRect(hwnd, ctypes.byref(rect))
        self.w = rect.right - rect.left
        self.h = rect.bottom - rect.top
        self.dpi = user32.GetDpiForWindow(hwnd)
        self.scale = self.dpi / 96.0
        hdc_win = user32.GetWindowDC(hwnd)
        hdc = gdi32.CreateCompatibleDC(hdc_win)
        bmp = gdi32.CreateCompatibleBitmap(hdc_win, self.w, self.h)
        old = gdi32.SelectObject(hdc, bmp)
        try:
            gdi32.BitBlt(hdc, 0, 0, self.w, self.h, hdc_win, 0, 0, SRCCOPY)
            info = BITMAPINFO()
            info.bmiHeader.biSize = ctypes.sizeof(BITMAPINFOHEADER)
            info.bmiHeader.biWidth = self.w
            info.bmiHeader.biHeight = -self.h
            info.bmiHeader.biPlanes = 1
            info.bmiHeader.biBitCount = 32
            info.bmiHeader.biCompression = 0
            buf = ctypes.create_string_buffer(self.w * self.h * 4)
            if gdi32.GetDIBits(hdc, bmp, 0, self.h, buf, ctypes.byref(info), 0) \
                    != self.h:
                raise RuntimeError("GetDIBits failed")
            raw = buf.raw
            self.pixels = [(raw[i + 2], raw[i + 1], raw[i])
                           for i in range(0, len(raw), 4)]
        finally:
            gdi32.SelectObject(hdc, old)
            gdi32.DeleteObject(bmp)
            gdi32.DeleteDC(hdc)
            user32.ReleaseDC(hwnd, hdc_win)

    def pixel(self, x, y):
        if 0 <= x < self.w and 0 <= y < self.h:
            return self.pixels[y * self.w + x]
        return None


# Light-theme colors (color.hpp / theme.hpp).
BORDER = (0xD9, 0xD9, 0xDE)
PRIMARY = (0x00, 0x67, 0xC0)
# Selection highlight = PRIMARY alpha 70 over white.
SEL = (int(255 * (1 - 70 / 255)), int(255 * (1 - 70 / 255) + 103 * 70 / 255),
       int(255 * (1 - 70 / 255) + 192 * 70 / 255))


def near(p, c, tol=10):
    return p is not None and all(abs(p[i] - c[i]) <= tol for i in range(3))


# ---------------------------------------------------------------------------
# Input — delivered through the app's REAL message queue (PostMessage), the
# exact same wndProc path real input takes (WM_LBUTTONDOWN/WM_MOUSEMOVE/
# WM_LBUTTONUP/WM_CHAR). This works regardless of foreground/focus and of the
# sandbox blocking injected input (SendInput). Coordinates are client px.
# ---------------------------------------------------------------------------
WM_MOUSEMOVE = 0x0200
WM_LBUTTONDOWN = 0x0201
WM_LBUTTONUP = 0x0202
WM_CHAR = 0x0102
MK_LBUTTON = 0x0001


def client_offset(hwnd):
    """(dx, dy): the client-area origin in window-relative px."""
    pt = wt.POINT(0, 0)
    user32.ClientToScreen(hwnd, ctypes.byref(pt))
    ox, oy = window_origin(hwnd)
    return pt.x - ox, pt.y - oy


def _lparam(x, y):
    return (y << 16) | (x & 0xFFFF)


def post_click(hwnd, x, y):
    lp = _lparam(x, y)
    user32.PostMessageW(hwnd, WM_LBUTTONDOWN, MK_LBUTTON, lp)
    time.sleep(0.03)
    user32.PostMessageW(hwnd, WM_LBUTTONUP, 0, lp)
    time.sleep(0.05)


def post_type(hwnd, text):
    for ch in text:
        user32.PostMessageW(hwnd, WM_CHAR, ord(ch), 1)
        time.sleep(0.02)


def post_drag(hwnd, x0, y0, x1, y1):
    user32.PostMessageW(hwnd, WM_LBUTTONDOWN, MK_LBUTTON, _lparam(x0, y0))
    time.sleep(0.03)
    for i in range(1, 13):
        x = x0 + (x1 - x0) * i // 12
        y = y0 + (y1 - y0) * i // 12
        user32.PostMessageW(hwnd, WM_MOUSEMOVE, MK_LBUTTON, _lparam(x, y))
        time.sleep(0.01)
    user32.PostMessageW(hwnd, WM_LBUTTONUP, 0, _lparam(x1, y1))
    time.sleep(0.05)


# Wheel messages take lParam in SCREEN coordinates (client coords are
# converted here); wParam carries the delta in the high word.
WM_MOUSEWHEEL = 0x020A
WM_MOUSEHWHEEL = 0x020E
MK_SHIFT = 0x0004


def _post_wheel(hwnd, cx, cy, notches, msg, shift):
    pt = wt.POINT(cx, cy)
    user32.ClientToScreen(hwnd, ctypes.byref(pt))
    wparam = ((notches * 120) & 0xFFFF) << 16
    if shift:
        wparam |= MK_SHIFT
    lparam = ((pt.y & 0xFFFF) << 16) | (pt.x & 0xFFFF)
    user32.PostMessageW(hwnd, msg, wparam, lparam)
    time.sleep(0.06)


def post_wheel(hwnd, cx, cy, notches, shift=False):
    _post_wheel(hwnd, cx, cy, notches, WM_MOUSEWHEEL, shift)


def post_hwheel(hwnd, cx, cy, notches):
    _post_wheel(hwnd, cx, cy, notches, WM_MOUSEHWHEEL, False)


# ---------------------------------------------------------------------------
# Field location: the NameCard TextField is fillMaxWidth, so its borders are
# full-width like the cards'. It is uniquely identified by its HEIGHT (~27
# DIPs) AND by its interior: an empty field is blank white, while a
# card-top -> field-top span contains the card's label text.
# ---------------------------------------------------------------------------
def locate_field(cap):
    scale = cap.scale
    borders = []   # (row, run_x0, run_len) of full-width border rows
    for y in range(int(20 * scale), cap.h - int(20 * scale)):
        run, x0, best_len, best_x0 = 0, 0, 0, 0
        for x in range(int(40 * scale), cap.w - int(40 * scale)):
            # tol 14: the 1-DIP stroke is antialiased over white at high DPI
            # and lands ~(227,227,230) instead of the pure (217,217,222).
            if near(cap.pixel(x, y), BORDER, 14):
                if run == 0:
                    x0 = x
                run += 1
                if run > best_len:
                    best_len, best_x0 = run, x0
            else:
                run = 0
        if best_len >= 300 * scale:
            borders.append((y, best_x0, best_len))
    target = 27 * scale
    candidates = []
    for i in range(len(borders) - 1):
        y0, x0, r0 = borders[i]
        y1, _, _ = borders[i + 1]
        d = y1 - y0
        if 24 * scale <= d <= 55 * scale:
            candidates.append((abs(d - target), x0, y0, r0, d))
    for _, x0, y0, r0, d in sorted(candidates):
        # The field's interior (left portion) must be blank white. The
        # card-top->field-top span contains the label text there.
        white = total = 0
        for yy in range(y0 + 2, y0 + d - 2, 2):
            for xx in range(x0 + 30, x0 + 260, 3):
                p = cap.pixel(xx, yy)
                if p is None:
                    continue
                total += 1
                if near(p, (255, 255, 255), 5):
                    white += 1
        if total and white / total > 0.98:
            return (x0, y0, r0, d)
    return None


def locate_field_stable(hwnd, attempts=4):
    """Locate the field, retrying fresh captures: the window can be caught
    mid-paint on the first frame, leaving the field's borders undrawn."""
    for i in range(attempts):
        f = locate_field(Capture(hwnd))
        if f:
            return f
        print("  [probe] locate attempt %d failed" % (i + 1))
        time.sleep(0.3)
    return None


# ---------------------------------------------------------------------------
def main():
    exe = os.path.join(os.path.dirname(os.path.dirname(
        os.path.abspath(__file__))), "build", "examples", "Release", "miune_demo.exe")
    if not os.path.exists(exe):
        print("FAIL: %s not found — build first: cmake --preset default && cmake --build --preset default" % exe)
        return 1
    # Never pick up a stale demo window from an earlier run.
    os.system("taskkill /F /IM miune_demo.exe >nul 2>&1")
    time.sleep(0.5)
    proc = subprocess.Popen([exe, "--direct2d"])
    fails = 0

    def check(cond, msg):
        nonlocal fails
        print(("  ok   " if cond else "  FAIL ") + msg)
        if not cond:
            fails += 1

    try:
        hwnd = None
        t0 = time.time()
        while time.time() - t0 < 20:
            # Only accept the window of the process we just launched.
            hwnd = find_window_by_title_fragment("Declarative UI", proc.pid)
            if hwnd:
                break
            time.sleep(0.2)
        if not hwnd:
            print("FAIL: demo window not found within 20s")
            return 1
        time.sleep(2.0)   # let the first frames paint (D2D init, fonts)

        # The demo window is 1710px tall; on a 1440px screen the default
        # position can leave the bottom (the lazy list) off-screen or hidden,
        # which looks like missing content. Pin it so the whole window is
        # visible: top at -280 px.
        rect = wt.RECT()
        user32.GetWindowRect(hwnd, ctypes.byref(rect))
        if rect.bottom - rect.top > user32.GetSystemMetrics(1):
            user32.SetWindowPos(hwnd, -1, 0, -280, 0, 0,
                                0x0004 | 0x0008 | 0x0010)   # NOSIZE|NOZORDER|SHOWWINDOW
            time.sleep(0.3)
            bring_to_front(hwnd)

        # ---- 1. empty-field height ----
        bring_to_front(hwnd)
        f = locate_field_stable(hwnd)
        check(f is not None, "located the NameCard text field")
        if f:
            cap = Capture(hwnd)
            cox, coy = client_offset(hwnd)   # window-relative -> client px
            _, _, _, fh = f
            min_h = int(16 * cap.scale)
            check(fh >= min_h, "empty field height %d px >= %d px (not "
                  "collapsed to a thin strip)" % (fh, min_h))

            def client(f):
                return (f[0] - cox, f[1] - coy, f[2], f[3])

            cf = client(f)
            fx, fy, fw, fh2 = cf

            # ---- 2. caret advances past a trailing space ----
            # Retry the click+type a few times: occasionally the first input
            # lands while the app is mid-initialization and the field never
            # gains focus (the caret then never appears).
            def caret_x(cap, f):
                row = f[1] + int(f[3] * 0.45)
                for x in range(f[0], f[0] + f[2]):
                    if near(cap.pixel(x, row), PRIMARY, 12):
                        return x
                return None

            def capture_until_caret(f):
                # The app repaints on its timer; a capture right after input
                # can be stale, so retry until the caret actually renders.
                for _ in range(5):
                    cap = Capture(hwnd)
                    x = caret_x(cap, f)
                    if x is not None:
                        return cap, x
                    time.sleep(0.25)
                return cap, None

            for _ in range(3):
                post_click(hwnd, fx + fw // 2, fy + fh2 // 2)   # focus the field
                time.sleep(0.15)
                post_type(hwnd, "Hi")
                time.sleep(0.3)
                bring_to_front(hwnd)
                cap1, x1 = capture_until_caret(f)
                if x1 is not None:
                    break
            post_type(hwnd, " ")
            time.sleep(0.3)
            bring_to_front(hwnd)
            cap2, x2 = capture_until_caret(f)
            check(x1 is not None and x2 is not None and x2 > x1,
                  "caret advanced past a trailing space "
                  "(%s -> %s px)" % (x1, x2))

            # ---- 3. selection highlight after a drag ----
            # Drag INSIDE the text: the typed text is ~110 px wide starting a
            # few px in, so drag from 20 to 90 px into the field.
            post_type(hwnd, "Hello World")
            time.sleep(0.3)
            bring_to_front(hwnd)
            y = fy + int(fh2 * 0.45)
            post_drag(hwnd, fx + 20, y, fx + 90, y)
            time.sleep(0.3)
            bring_to_front(hwnd)
            cap3 = Capture(hwnd)
            row = f[1] + int(f[3] * 0.45)
            sel_count = sum(
                1 for x in range(f[0], f[0] + f[2])
                if near(cap3.pixel(x, row), SEL, 14))
            check(sel_count > int(4 * cap.scale),
                  "selection highlight visible after drag "
                  "(%d highlight px)" % sel_count)

            # ---- 4. AltGr character ą (U+0105) must insert, not wipe ----
            post_click(hwnd, fx + 15, y)              # collapse the selection
            time.sleep(0.2)
            bring_to_front(hwnd)

            def dark_count(cap, f):
                r = f[1] + int(f[3] * 0.45)
                return sum(
                    1 for x in range(f[0] + 5, f[0] + f[2])
                    if cap.pixel(x, r) and cap.pixel(x, r)[0] < 140)

            cap4 = Capture(hwnd)
            dark_before = dark_count(cap4, f)
            user32.PostMessageW(hwnd, WM_CHAR, 0x0105, 1)   # ą
            time.sleep(0.3)
            bring_to_front(hwnd)
            cap5 = Capture(hwnd)
            dark_after = dark_count(cap5, f)
            check(dark_after > dark_before and dark_after > 0,
                  "AltGr char ą inserted without wiping the field "
                  "(text px %d -> %d)" % (dark_before, dark_after))

        # ---- 5. lazy list: items paint, scroll, and are clickable ----
        # Geometry (client DIPs, pinned to the demo layout): the lazy viewport
        # is the bordered ~190-DIP box whose top border sits ~21 DIP below the
        # ItemList card's top border. Locate the border pair dynamically.
        cap = Capture(hwnd)
        cox, coy = client_offset(hwnd)   # window-relative -> client px
        scale = cap.scale

        def win_x(dip):
            return int(dip * scale) + cox

        def win_y(dip):
            return int(dip * scale) + coy

        def border_rows(y_lo_d, y_hi_d):
            rows = []
            for dy in range(y_lo_d, y_hi_d):
                yy = win_y(dy)
                run, x0, best_len, best_x0 = 0, 0, 0, 0
                for xx in range(int(40 * scale), cap.w - int(40 * scale)):
                    if near(cap.pixel(xx, yy), BORDER, 14):
                        if run == 0:
                            x0 = xx
                        run += 1
                        if run > best_len:
                            best_len, best_x0 = run, x0
                    else:
                        run = 0
                if best_len >= 300 * scale:
                    rows.append((dy, best_x0, best_len))
            return rows

        vp_top = vp_bot = vp_right = None
        rows = border_rows(790, 1110)
        for i in range(len(rows) - 1):
            d = rows[i + 1][0] - rows[i][0]
            if 175 <= d <= 205:
                vp_top, vp_bot = rows[i][0], rows[i + 1][0]
                vp_right = rows[i][1] + rows[i][2]   # window px
                break
        check(vp_top is not None,
              "lazy viewport located (border pair %s)" % (rows[:4],))

        def dark_in(x0_d, x1_d, y0_d, y1_d):
            c = 0
            for xx in range(win_x(x0_d), win_x(x1_d), 2):
                for yy in range(win_y(y0_d), win_y(y1_d), 2):
                    p = cap.pixel(xx, yy)
                    if p and p[0] < 140:
                        c += 1
            return c

        def row_sig(x0_d, x1_d, y_d):
            first = last = None
            count = 0
            for xx in range(win_x(x0_d), win_x(x1_d)):
                p = cap.pixel(xx, win_y(y_d))
                if p and p[0] < 140:
                    count += 1
                    if first is None:
                        first = xx
                    last = xx
            return (first, last, count)

        if vp_top is not None and vp_bot is not None:
            cap = Capture(hwnd)
            n0 = dark_in(46, 320, vp_top + 8, vp_top + 18)
            check(n0 > 4,
                  "lazy list paints item text (%d dark px in item 1)" % n0)

            # Scroll down: the top row's text must change ("Item 1" -> "Item N").
            # Retry a few times: a stale/mid-paint capture can make the first
            # attempt look unchanged even though the wheel scrolled.
            sig0 = row_sig(46, 320, vp_top + 14)
            sig1 = sig0
            for _ in range(3):
                post_wheel(hwnd, win_x(400) - cox, win_y(vp_top + 95) - coy, -2)
                time.sleep(0.45)
                bring_to_front(hwnd)
                cap = Capture(hwnd)
                sig1 = row_sig(46, 320, vp_top + 14)
                if sig1 != sig0:
                    break
            check(sig0 != sig1 and sig1[2] > 0,
                  "lazy list scrolls on wheel (row sig %s -> %s)"
                  % (sig0, sig1))

            # Click the top item: the "Picked item N" flash appears below the
            # viewport for ~1.2 s (item interactivity through real clicks).
            post_click(hwnd, win_x(400) - cox, win_y(vp_top + 16) - coy)
            time.sleep(0.5)
            bring_to_front(hwnd)
            cap = Capture(hwnd)
            flash = dark_in(46, 620, vp_bot + 6, vp_bot + 34)
            check(flash > 3,
                  "clicking a lazy item shows the picked flash (%d px)" % flash)

            # Drag the lazy list's scrollbar to the bottom: the top item must
            # change to a high number (scrollbars are draggable, not just
            # decorative, and the drag must not click the item underneath).
            # The bar sits at bounds.right - 6 DIPs; the border run's right
            # edge is ~8 DIPs short of bounds.right (corner radius), so the
            # bar column is ~2 DIPs right of that edge.
            sig_pre = row_sig(46, 380, vp_top + 14)
            bar_x = vp_right - cox + int(2 * scale)   # client px
            sig_post = sig_pre
            for _ in range(3):
                post_drag(hwnd, bar_x, win_y(vp_top + 4) - coy,
                          bar_x, win_y(vp_bot - 4) - coy)
                time.sleep(0.5)
                bring_to_front(hwnd)
                cap = Capture(hwnd)
                sig_post = row_sig(46, 380, vp_top + 14)
                if sig_post != sig_pre:
                    break
            check(sig_pre != sig_post and sig_post[2] > 0,
                  "lazy scrollbar drag scrolls the list (row sig %s -> %s)"
                  % (sig_pre, sig_post))
            # Scroll back to the top for a clean end state (31990 / 48 ≈ 667
            # notches from the very bottom), then verify the item text is
            # STILL PAINTED — a "hole" (empty content group) after the round
            # trip would leave the row blank (regression: reconcile could
            # free a staying item's group).
            for _ in range(700):
                post_wheel(hwnd, win_x(400) - cox, win_y(vp_top + 95) - coy, 1)
            time.sleep(0.4)
            bring_to_front(hwnd)
            cap = Capture(hwnd)
            sig_roundtrip = row_sig(46, 380, vp_top + 14)
            check(sig_roundtrip[2] > 8,
                  "lazy item text painted after scrollbar round trip "
                  "(row sig %s)" % (sig_roundtrip,))

        # ---- 6. slider: clicking at 25% moves the value ----
        def primary_run(y_d):
            xs = [xx for xx in range(win_x(40), win_x(820))
                  if near(cap.pixel(xx, win_y(y_d)), PRIMARY, 40)]
            if not xs:
                return None
            best = cur = (xs[0], xs[0])
            for xx in xs[1:]:
                if xx == cur[1] + 1:
                    cur = (cur[0], xx)
                    if cur[1] - cur[0] > best[1] - best[0]:
                        best = cur
                else:
                    cur = (xx, xx)
            return best

        best_row, best_run = None, (0, 0)
        for dy in range(630, 780, 2):
            r = primary_run(dy)
            if r and (r[1] - r[0]) > (best_run[1] - best_run[0]):
                best_row, best_run = dy, r
        check(best_row is not None,
              "slider track located (primary run %d..%d px at %s DIP)"
              % (best_run[0], best_run[1], best_row))
        if best_row is not None:
            run0 = best_run
            track_lo_d, track_hi_d = 47, 813   # slider bounds + thumb inset
            click_dx = track_lo_d + int(0.25 * (track_hi_d - track_lo_d))
            post_click(hwnd, win_x(click_dx) - cox, win_y(best_row) - coy)
            time.sleep(0.45)
            bring_to_front(hwnd)
            cap = Capture(hwnd)
            run1 = primary_run(best_row)
            len1 = run1[1] - run1[0] if run1 else -1
            check(run1 is not None and len1 < 0.65 * (run0[1] - run0[0]),
                  "slider click moves the value (primary run %dpx -> %dpx)"
                  % (run0[1] - run0[0], len1))

        # ---- 7. ScrollRow: horizontal wheel scrolls the swatch strip ----
        def square_dark(y_d):
            c = 0
            for xx in range(win_x(60), win_x(800), 2):
                p = cap.pixel(xx, win_y(y_d))
                if p and p[0] < 160:
                    c += 1
            return c

        strip_row, best_c = None, 0
        for dy in range(688, 748, 2):
            c = square_dark(dy)
            if c > best_c:
                best_c, strip_row = c, dy
        check(strip_row is not None and best_c > 50,
              "swatch strip located (%d dark px at %s DIP)" % (best_c, strip_row))
        if strip_row is not None:
            def square_colors():
                return [cap.pixel(xx, win_y(strip_row))
                        for xx in range(win_x(120), win_x(780), 4)]

            cap = Capture(hwnd)
            cols0 = square_colors()
            # Positive WM_MOUSEHWHEEL = wheel tilt right: reveals the right
            # side (the strip starts at 0, so tilting left would do nothing).
            post_hwheel(hwnd, win_x(400) - cox, win_y(strip_row) - coy, 1)
            time.sleep(0.45)
            bring_to_front(hwnd)
            cap = Capture(hwnd)
            cols1 = square_colors()
            changed = sum(1 for a, b in zip(cols0, cols1) if a != b)
            check(changed > 8,
                  "ScrollRow scrolls on h-wheel (%d/%d sample colors changed)"
                  % (changed, len(cols0)))
            # A plain vertical wheel over the strip must ALSO scroll it
            # (Compose-style delegation — a regular mouse wheel drives it).
            cols2 = square_colors()
            post_wheel(hwnd, win_x(400) - cox, win_y(strip_row) - coy, -1)
            time.sleep(0.45)
            bring_to_front(hwnd)
            cap = Capture(hwnd)
            cols3 = square_colors()
            changed2 = sum(1 for a, b in zip(cols2, cols3) if a != b)
            check(changed2 > 8,
                  "ScrollRow scrolls on plain wheel (%d/%d sample colors "
                  "changed)" % (changed2, len(cols2)))
    finally:
        try:
            proc.terminate()
        except Exception:
            pass

    print("window probe: %s" % ("PASS" if fails == 0 else "FAIL"))
    return 0 if fails == 0 else 1


if __name__ == "__main__":
    sys.exit(main())
