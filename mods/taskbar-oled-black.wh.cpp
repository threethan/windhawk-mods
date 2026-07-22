// ==WindhawkMod==
// @id              taskbar-oled-black
// @name            Taskbar OLED black background
// @description     Draws a solid overlay (with animated slide/fade) behind the taskbar, always or when a window is maximized.
// @version         1.0.0
// @author          threethan
// @github          https://github.com/threethan
// @include         explorer.exe
// @architecture    x86-64
// @compilerOptions -ldwmapi -lgdi32
// ==/WindhawkMod==

// Source code is published under The GNU General Public License v3.0.
//
// Based "Taskbar auto-hide when maximized" by m417z.
// (Can break until reboot when repeatedly disabled/enabled from windhawk)
// ==WindhawkModReadme==
/*
# Taskbar black box when maximized

Draws a solid, opaque overlay behind the taskbar area (bottom of the
screen) whenever a window is maximized. Can optionally be set to always
show the overlay instead.

Useful alongside Taskbar Styles w/ a tranparent taskbar on oled monitors.

The overlay animates in/out per-monitor.
*/
// ==/WindhawkModReadme==

// ==WindhawkModSettings==
/*
- showMode: maximized
  $name: Show overlay
  $description: >-
    Controls when the overlay is drawn: only while a window is maximized
    on a given monitor ("When window maximized"), or all the time
    ("Always").
  $options:
  - maximized: When window maximized
  - always: Always
- overlayHeight: 72
  $name: Overlay height (px)
  $description: >-
    Total height, in pixels, of the overlay drawn at the bottom of the
    screen, behind the taskbar. Includes the 1px top border.
- color: "000000"
  $name: Overlay color (hex RRGGBB)
  $description: >-
    Color of the overlay body, as a hex RRGGBB string. Defaults to OLED
    black.
- borderColor: "282828"
  $name: Top border color (hex RRGGBB)
  $description: >-
    Color of the 1px border drawn along the top edge.
- animationDurationMs: 180
  $name: Animation duration (ms)
  $description: >-
    How long the slide/fade in and out animation takes, in milliseconds.
    Set to 0 to disable the animation and show/hide instantly.
- animationStyleIn: fade
  $name: In animation style
  $description: >-
    How the overlay animates in (appears).
  $options:
  - none: None
  - slide: Slide
  - fade: Fade
  - slideFade: Slide + fade
- animationStyleOut: slideFade
  $name: Out animation style
  $description: >-
    How the overlay animates out (disappears).
  $options:
  - none: None
  - slide: Slide
  - fade: Fade
  - slideFade: Slide + fade
- primaryMonitorOnly: false
  $name: Primary monitor only
  $description: >-
    Only draw the overlay on the primary monitor. When disabled, the
    overlay is drawn on every monitor that currently has a maximized
    window.
*/
// ==/WindhawkModSettings==

#include <windows.h>
#include <dwmapi.h>

#include <unordered_map>
#include <string>
#include <algorithm>

// -----------------------------------------------------------------------
// Settings
// -----------------------------------------------------------------------

enum class ShowMode {
    Maximized,
    Always,
};

enum class AnimationStyle {
    None,
    Slide,
    Fade,
    SlideFade,
};

struct {
    ShowMode showMode;
    int overlayHeight;
    COLORREF color;
    COLORREF borderColor;
    int animationDurationMs;
    AnimationStyle animationStyleIn;
    AnimationStyle animationStyleOut;
    bool primaryMonitorOnly;
} g_settings;

constexpr int kBorderHeight = 1;

COLORREF ParseHexColor(PCWSTR hex, COLORREF fallback) {
    if (!hex) {
        return fallback;
    }

    if (*hex == L'#') {
        hex++;
    }

    if (wcslen(hex) != 6) {
        return fallback;
    }

    WCHAR* end = nullptr;
    unsigned long value = wcstoul(hex, &end, 16);
    if (!end || *end != L'\0') {
        return fallback;
    }

    BYTE r = (BYTE)((value >> 16) & 0xFF);
    BYTE g = (BYTE)((value >> 8) & 0xFF);
    BYTE b = (BYTE)(value & 0xFF);
    return RGB(r, g, b);
}

AnimationStyle ParseAnimationStyle(PCWSTR str, AnimationStyle fallback) {
    if (!str) {
        return fallback;
    }
    if (_wcsicmp(str, L"none") == 0) {
        return AnimationStyle::None;
    }
    if (_wcsicmp(str, L"slide") == 0) {
        return AnimationStyle::Slide;
    }
    if (_wcsicmp(str, L"fade") == 0) {
        return AnimationStyle::Fade;
    }
    if (_wcsicmp(str, L"slideFade") == 0) {
        return AnimationStyle::SlideFade;
    }
    return fallback;
}

void LoadSettings() {
    PCWSTR showModeStr = Wh_GetStringSetting(L"showMode");
    g_settings.showMode = (showModeStr && _wcsicmp(showModeStr, L"always") == 0)
                               ? ShowMode::Always
                               : ShowMode::Maximized;
    Wh_FreeStringSetting(showModeStr);

    g_settings.overlayHeight = Wh_GetIntSetting(L"overlayHeight");
    if (g_settings.overlayHeight <= kBorderHeight) {
        g_settings.overlayHeight = 72;
    }

    PCWSTR colorStr = Wh_GetStringSetting(L"color");
    g_settings.color = ParseHexColor(colorStr, RGB(0, 0, 0));
    Wh_FreeStringSetting(colorStr);

    PCWSTR borderColorStr = Wh_GetStringSetting(L"borderColor");
    g_settings.borderColor = ParseHexColor(borderColorStr, RGB(0x0A, 0x0A, 0x0A));
    Wh_FreeStringSetting(borderColorStr);

    g_settings.animationDurationMs = Wh_GetIntSetting(L"animationDurationMs");
    if (g_settings.animationDurationMs < 0) {
        g_settings.animationDurationMs = 180;
    }

    PCWSTR animationStyleInStr = Wh_GetStringSetting(L"animationStyleIn");
    g_settings.animationStyleIn =
        ParseAnimationStyle(animationStyleInStr, AnimationStyle::Fade);
    Wh_FreeStringSetting(animationStyleInStr);

    PCWSTR animationStyleOutStr = Wh_GetStringSetting(L"animationStyleOut");
    g_settings.animationStyleOut =
        ParseAnimationStyle(animationStyleOutStr, AnimationStyle::SlideFade);
    Wh_FreeStringSetting(animationStyleOutStr);

    g_settings.primaryMonitorOnly = Wh_GetIntSetting(L"primaryMonitorOnly") != 0;
}

// -----------------------------------------------------------------------
// Overlay window management
// -----------------------------------------------------------------------

constexpr WCHAR kOverlayClassName[] = L"BlackTaskbarOverlay_" WH_MOD_ID;

struct OverlayInfo {
    HWND hwnd = nullptr;
    RECT monitorRect{};   // full monitor rect, used to derive the overlay's
                           // final on-screen position/size
    bool targetVisible = false;
    float progress = 0.0f;         // 0 = fully hidden, 1 = fully shown
    ULONGLONG animStartTick = 0;
    float animStartProgress = 0.0f;
};

std::unordered_map<HMONITOR, OverlayInfo> g_overlays;
HBRUSH g_overlayBrush;
HBRUSH g_borderBrush;

constexpr UINT_PTR kStateTimerId = 1;
constexpr UINT_PTR kAnimTimerId = 2;
constexpr UINT kStatePollIntervalMs = 200;
constexpr UINT kAnimIntervalMs = 15;  // ~66 Hz while animating

LRESULT CALLBACK OverlayWndProc(HWND hWnd,
                                 UINT uMsg,
                                 WPARAM wParam,
                                 LPARAM lParam) {
    switch (uMsg) {
        case WM_NCHITTEST:
            return HTTRANSPARENT;
        case WM_ERASEBKGND: {
            HDC hdc = (HDC)wParam;
            RECT rect;
            GetClientRect(hWnd, &rect);

            RECT borderRect = rect;
            borderRect.bottom = borderRect.top + kBorderHeight;
            FillRect(hdc, &borderRect, g_borderBrush);

            RECT bodyRect = rect;
            bodyRect.top += kBorderHeight;
            FillRect(hdc, &bodyRect, g_overlayBrush);

            return 1;
        }
    }

    return DefWindowProc(hWnd, uMsg, wParam, lParam);
}

bool IsWindowClassName(HWND hWnd, PCWSTR className) {
    WCHAR buffer[64];
    return GetClassName(hWnd, buffer, ARRAYSIZE(buffer)) &&
           _wcsicmp(buffer, className) == 0;
}

// Finds the taskbar window (primary or secondary) that lives on the given
// monitor, if any, so the overlay can be placed directly behind it.
HWND FindTaskbarForMonitor(HMONITOR monitor) {
    struct EnumParam {
        HMONITOR monitor;
        HWND result;
    } param{monitor, nullptr};

    EnumWindows(
        [](HWND hWnd, LPARAM lParam) -> BOOL {
            auto& p = *reinterpret_cast<EnumParam*>(lParam);

            if (!IsWindowClassName(hWnd, L"Shell_TrayWnd") &&
                !IsWindowClassName(hWnd, L"Shell_SecondaryTrayWnd")) {
                return TRUE;
            }

            if (MonitorFromWindow(hWnd, MONITOR_DEFAULTTONEAREST) ==
                p.monitor) {
                p.result = hWnd;
                return FALSE;
            }

            return TRUE;
        },
        reinterpret_cast<LPARAM>(&param));

    return param.result;
}

HWND CreateOverlayWindow() {
    return CreateWindowEx(
        WS_EX_LAYERED | WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
        kOverlayClassName, L"", WS_POPUP, 0, 0, 0, 0, nullptr, nullptr,
        GetModuleHandle(nullptr), nullptr);
}

// Which animation style applies right now: the "in" style while animating
// toward visible, the "out" style while animating toward hidden.
AnimationStyle CurrentAnimationStyle(const OverlayInfo& info) {
    return info.targetVisible ? g_settings.animationStyleIn
                               : g_settings.animationStyleOut;
}

// Positions/sizes/fades an overlay according to its current animation
// progress. Doesn't touch z-order (that's handled separately, less often).
void ApplyOverlayVisual(const OverlayInfo& info) {
    AnimationStyle style = CurrentAnimationStyle(info);
    bool useSlide =
        style == AnimationStyle::Slide || style == AnimationStyle::SlideFade;
    bool useFade =
        style == AnimationStyle::Fade || style == AnimationStyle::SlideFade;

    int height = g_settings.overlayHeight;
    int width = info.monitorRect.right - info.monitorRect.left;
    int x = info.monitorRect.left;
    int finalY = info.monitorRect.bottom - height;

    // Slide up into place from just below the screen when appearing;
    // slide back down when disappearing. When sliding is disabled the
    // overlay just stays pinned at its final position.
    int slideOffset =
        useSlide ? (int)((1.0f - info.progress) * height) : 0;
    int y = finalY + slideOffset;

    SetWindowPos(info.hwnd, nullptr, x, y, width, height,
                 SWP_NOZORDER | SWP_NOACTIVATE | SWP_SHOWWINDOW);

    // When fading is disabled, stay fully opaque the moment the overlay is
    // visible at all (progress > 0); otherwise fade alpha with progress.
    BYTE alpha = useFade ? (BYTE)std::clamp(info.progress * 255.0f, 0.0f, 255.0f)
                          : (BYTE)(info.progress > 0.0f ? 255 : 0);
    SetLayeredWindowAttributes(info.hwnd, 0, alpha, LWA_ALPHA);
}

// Runs at ~66 Hz. Advances each overlay's animation progress toward its
// target and updates its position/alpha. Cheap: no window enumeration.
void AnimateOverlays() {
    ULONGLONG now = GetTickCount64();

    for (auto& [monitor, info] : g_overlays) {
        float target = info.targetVisible ? 1.0f : 0.0f;

        if (info.progress == target) {
            if (target == 0.0f && IsWindowVisible(info.hwnd)) {
                ShowWindow(info.hwnd, SW_HIDE);
            }
            continue;
        }

        int duration = CurrentAnimationStyle(info) == AnimationStyle::None
                           ? 0
                           : g_settings.animationDurationMs;
        if (duration <= 0) {
            info.progress = target;
        } else {
            ULONGLONG elapsed = now - info.animStartTick;
            float t = std::clamp((float)elapsed / (float)duration, 0.0f, 1.0f);
            info.progress =
                info.animStartProgress + (target - info.animStartProgress) * t;
        }

        ApplyOverlayVisual(info);
    }
}

// Used when showMode is Always: every monitor (subject to
// primaryMonitorOnly) needs an overlay, regardless of maximized state.
BOOL CALLBACK CollectAllMonitorsProc(HMONITOR hMonitor,
                                     HDC /*hdcMonitor*/,
                                     LPRECT /*lprcMonitor*/,
                                     LPARAM lParam) {
    auto& result = *reinterpret_cast<std::unordered_map<HMONITOR, RECT>*>(lParam);

    if (g_settings.primaryMonitorOnly &&
        hMonitor != MonitorFromPoint({0, 0}, MONITOR_DEFAULTTOPRIMARY)) {
        return TRUE;
    }

    MONITORINFO mi{.cbSize = sizeof(MONITORINFO)};
    GetMonitorInfo(hMonitor, &mi);
    result[hMonitor] = mi.rcMonitor;

    return TRUE;
}

// Used when showMode is Maximized: only monitors currently displaying a
// maximized window need an overlay.
void CollectMonitorsWithMaximizedWindow(
    std::unordered_map<HMONITOR, RECT>& result) {
    EnumWindows(
        [](HWND hWnd, LPARAM lParam) -> BOOL {
            auto& result =
                *reinterpret_cast<std::unordered_map<HMONITOR, RECT>*>(lParam);

            if (IsWindowClassName(hWnd, kOverlayClassName)) {
                return TRUE;
            }

            if (!IsWindowVisible(hWnd) || IsIconic(hWnd)) {
                return TRUE;
            }

            BOOL isCloaked = FALSE;
            DwmGetWindowAttribute(hWnd, DWMWA_CLOAKED, &isCloaked,
                                   sizeof(isCloaked));
            if (isCloaked) {
                return TRUE;
            }

            WINDOWPLACEMENT wp{.length = sizeof(WINDOWPLACEMENT)};
            if (!GetWindowPlacement(hWnd, &wp) ||
                wp.showCmd != SW_SHOWMAXIMIZED) {
                return TRUE;
            }

            HMONITOR monitor = MonitorFromWindow(hWnd, MONITOR_DEFAULTTONEAREST);
            if (!monitor) {
                return TRUE;
            }

            if (g_settings.primaryMonitorOnly &&
                monitor != MonitorFromPoint({0, 0}, MONITOR_DEFAULTTOPRIMARY)) {
                return TRUE;
            }

            if (result.contains(monitor)) {
                return TRUE;
            }

            MONITORINFO mi{.cbSize = sizeof(MONITORINFO)};
            GetMonitorInfo(monitor, &mi);
            result[monitor] = mi.rcMonitor;

            return TRUE;
        },
        reinterpret_cast<LPARAM>(&result));
}

// Runs every 200ms. Figures out which monitors currently need an overlay
// (either "has a maximized window" or "always", depending on showMode),
// creates overlay windows as needed, keeps them behind the taskbar in
// z-order, and kicks off show/hide animations when the target state
// changes.
void UpdateTargets() {
    std::unordered_map<HMONITOR, RECT> monitorsNeedingOverlay;

    if (g_settings.showMode == ShowMode::Always) {
        EnumDisplayMonitors(nullptr, nullptr, CollectAllMonitorsProc,
                             reinterpret_cast<LPARAM>(&monitorsNeedingOverlay));
    } else {
        CollectMonitorsWithMaximizedWindow(monitorsNeedingOverlay);
    }

    ULONGLONG now = GetTickCount64();

    // Monitors that need an overlay: create/update and target = visible.
    for (const auto& [monitor, monitorRect] : monitorsNeedingOverlay) {
        auto it = g_overlays.find(monitor);
        if (it == g_overlays.end()) {
            OverlayInfo info;
            info.hwnd = CreateOverlayWindow();
            info.monitorRect = monitorRect;
            it = g_overlays.emplace(monitor, info).first;
        }

        OverlayInfo& info = it->second;
        info.monitorRect = monitorRect;

        if (!info.targetVisible) {
            info.targetVisible = true;
            info.animStartTick = now;
            info.animStartProgress = info.progress;
        }

        HWND hTaskbar = FindTaskbarForMonitor(monitor);
        HWND insertAfter = hTaskbar ? hTaskbar : HWND_TOPMOST;
        SetWindowPos(info.hwnd, insertAfter, 0, 0, 0, 0,
                     SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    }

    // Monitors that no longer need an overlay: target = hidden.
    for (auto& [monitor, info] : g_overlays) {
        if (!monitorsNeedingOverlay.contains(monitor) && info.targetVisible) {
            info.targetVisible = false;
            info.animStartTick = now;
            info.animStartProgress = info.progress;
        }
    }
}

void CALLBACK StateTimerProc(HWND, UINT, UINT_PTR, DWORD) {
    UpdateTargets();
}

void CALLBACK AnimTimerProc(HWND, UINT, UINT_PTR, DWORD) {
    AnimateOverlays();
}

// -----------------------------------------------------------------------
// Mod entry points
// -----------------------------------------------------------------------

BOOL Wh_ModInit() {
    Wh_Log(L"Init");

    LoadSettings();

    g_overlayBrush = CreateSolidBrush(g_settings.color);
    g_borderBrush = CreateSolidBrush(g_settings.borderColor);

    WNDCLASS wc{};
    wc.lpfnWndProc = OverlayWndProc;
    wc.hInstance = GetModuleHandle(nullptr);
    wc.lpszClassName = kOverlayClassName;
    if (!RegisterClass(&wc)) {
        Wh_Log(L"Failed to register overlay window class");
        return FALSE;
    }

    SetTimer(nullptr, kStateTimerId, kStatePollIntervalMs, StateTimerProc);
    SetTimer(nullptr, kAnimTimerId, kAnimIntervalMs, AnimTimerProc);

    // Run an initial check immediately instead of waiting for the first
    // timer tick.
    UpdateTargets();

    return TRUE;
}

void Wh_ModUninit() {
    Wh_Log(L"Uninit");

    KillTimer(nullptr, kStateTimerId);
    KillTimer(nullptr, kAnimTimerId);

    for (auto& [monitor, info] : g_overlays) {
        DestroyWindow(info.hwnd);
    }
    g_overlays.clear();

    UnregisterClass(kOverlayClassName, GetModuleHandle(nullptr));

    if (g_overlayBrush) {
        DeleteObject(g_overlayBrush);
        g_overlayBrush = nullptr;
    }
    if (g_borderBrush) {
        DeleteObject(g_borderBrush);
        g_borderBrush = nullptr;
    }
}

void Wh_ModSettingsChanged() {
    Wh_Log(L"Settings changed");

    LoadSettings();

    // Overlay windows paint themselves via WM_ERASEBKGND, which reads
    // g_overlayBrush/g_borderBrush directly, so swapping the brushes here
    // is enough for a changed color to take effect on the next repaint.
    HBRUSH oldOverlayBrush = g_overlayBrush;
    g_overlayBrush = CreateSolidBrush(g_settings.color);
    if (oldOverlayBrush) {
        DeleteObject(oldOverlayBrush);
    }

    HBRUSH oldBorderBrush = g_borderBrush;
    g_borderBrush = CreateSolidBrush(g_settings.borderColor);
    if (oldBorderBrush) {
        DeleteObject(oldBorderBrush);
    }

    for (auto& [monitor, info] : g_overlays) {
        if (IsWindowVisible(info.hwnd)) {
            InvalidateRect(info.hwnd, nullptr, TRUE);
        }
    }

    UpdateTargets();
}
