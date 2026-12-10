# Miune — quick "is the demo visible" check for BOTH backends.
#
# Launches the real windowed demo (D2D default, then --vulkan), waits for the
# window, pins it topmost, captures real pixels via BitBlt and reports how
# much non-background content is visible. No input is sent.
#
# Usage:  python tools\demo_visible_check.py
# Exit code 0 = both backends rendered visible content; 1 = a backend failed.

import ctypes
import ctypes.wintypes as wt
import os
import subprocess
import sys
import time

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
DEMO = os.path.join(ROOT, "build", "examples", "Release", "miune_demo.exe")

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
SWP_NOMOVE, SWP_NOSIZE, SWP_SHOWWINDOW = 0x0001, 0x0002, 0x0040


def window_pid(hwnd):
    pid = wt.DWORD()
    user32.GetWindowThreadProcessId(hwnd, ctypes.byref(pid))
    return pid.value


def find_window(want_pid):
    result = []

    @ctypes.WINFUNCTYPE(wt.BOOL, wt.HWND, wt.LPARAM)
    def cb(hwnd, _):
        if not user32.IsWindowVisible(hwnd):
            return True
        if window_pid(hwnd) != want_pid:
            return True
        length = user32.GetWindowTextLengthW(hwnd) + 1
        buf = ctypes.create_unicode_buffer(length)
        user32.GetWindowTextW(hwnd, buf, length)
        if "miune" in buf.value.lower():
            result.append(hwnd)
        return True

    user32.EnumWindows(cb, 0)
    return result[0] if result else None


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
    def __init__(self, hwnd):
        rect = wt.RECT()
        user32.GetWindowRect(hwnd, ctypes.byref(rect))
        self.w = rect.right - rect.left
        self.h = rect.bottom - rect.top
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


def analyze(hwnd):
    cap = Capture(hwnd)
    colors = {}
    dark = 0
    nonbg = 0
    for p in cap.pixels:
        colors[p] = colors.get(p, 0) + 1
        if p[0] < 100 and p[1] < 100 and p[2] < 100:
            dark += 1
        if p != (243, 243, 245):   # Colors.background (light theme)
            nonbg += 1
    total = cap.w * cap.h
    print(f"    window {cap.w}x{cap.h} px, distinct colors {len(colors)}, "
          f"dark px {dark} ({100 * dark / total:.2f}%), "
          f"non-background px {nonbg} ({100 * nonbg / total:.2f}%)")
    return dark, nonbg, total


def run_demo(label, args):
    print(f"[{label}] launching {args}")
    proc = subprocess.Popen(args, cwd=ROOT)
    try:
        hwnd = None
        for _ in range(200):
            hwnd = find_window(proc.pid)
            if hwnd:
                break
            time.sleep(0.1)
        if not hwnd:
            print(f"    FAIL: window not found")
            return False
        # Pin topmost so BitBlt sees it (screen is 1440px tall, demo is 1140).
        user32.SetWindowPos(hwnd, -1, 0, -280, 0, 0,
                            SWP_NOMOVE | SWP_NOSIZE | SWP_SHOWWINDOW)
        time.sleep(1.0)   # let the first frames paint
        dark, nonbg, total = analyze(hwnd)
        # Text glyphs, borders, sliders, swatches etc. must paint something.
        ok = dark > 200 and nonbg > total * 0.05
        print(f"    {'ok' if ok else 'FAIL'}: "
              f"dark={dark} nonbg={nonbg} total={total}")
        return ok
    finally:
        proc.terminate()
        try:
            proc.wait(timeout=5)
        except Exception:
            proc.kill()


def main():
    demos = [
        ("D2D", [DEMO]),
        ("Vulkan", [DEMO, "--vulkan"]),
    ]
    results = []
    for label, args in demos:
        results.append((label, run_demo(label, args)))
        time.sleep(0.5)
    print("---")
    failed = [label for label, ok in results if not ok]
    for label, ok in results:
        print(f"{label}: {'PASS' if ok else 'FAIL'}")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
