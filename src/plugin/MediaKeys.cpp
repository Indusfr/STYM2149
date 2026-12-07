// STYM2149 — plugin: the media keys of the keyboard, heard without the focus
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// Implementation of MediaKeys.h: system-wide media keys, on Windows only (RegisterHotKey on a message-only window);
// elsewhere start() returns nullptr.
#include "MediaKeys.h"

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

namespace stym {

#if defined(_WIN32)
// Windows only: RegisterHotKey takes the four media keys system-wide. macOS and Linux would need an event tap or a
// D-Bus/MPRIS client; not done, so start() returns nullptr there.
namespace {

// A message-only window: the hot keys post WM_HOTKEY to it, which the message loop of the application (JUCE's)
// dispatches to its procedure. The identifiers are the gemui codes.
class WinMediaKeys final : public GlobalMediaKeys {
public:
    explicit WinMediaKeys(std::function<void(int)> onKey) : onKey_(std::move(onKey)) {}
    ~WinMediaKeys() override {
        if (!hwnd_) return;
        for (int id = 1; id <= 4; ++id) UnregisterHotKey(hwnd_, id);
        DestroyWindow(hwnd_);
    }
    // Registers a hidden window class (once per process), creates the message-only window and takes as many of the four
    // keys as are free; true if at least one was taken.
    bool open() {
        const HINSTANCE inst = GetModuleHandleW(nullptr);
        WNDCLASSW wc{};
        wc.lpfnWndProc = &WinMediaKeys::proc;
        wc.hInstance = inst;
        wc.lpszClassName = L"STYM2149MediaKeys";
        RegisterClassW(&wc);  // already there: kept
        hwnd_ = CreateWindowExW(0, wc.lpszClassName, L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, inst, nullptr);
        if (!hwnd_) return false;
        SetWindowLongPtrW(hwnd_, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(this));
        const UINT keys[4] = {VK_MEDIA_PLAY_PAUSE, VK_MEDIA_STOP, VK_MEDIA_NEXT_TRACK, VK_MEDIA_PREV_TRACK};
        int taken = 0;
        for (int id = 1; id <= 4; ++id) taken += RegisterHotKey(hwnd_, id, MOD_NOREPEAT, keys[id - 1]) ? 1 : 0;
        return taken > 0;
    }

private:
    static LRESULT CALLBACK proc(HWND h, UINT msg, WPARAM w, LPARAM l) {
        if (msg == WM_HOTKEY) {
            auto* self = reinterpret_cast<WinMediaKeys*>(GetWindowLongPtrW(h, GWLP_USERDATA));
            if (self && self->onKey_ && w >= 1 && w <= 4) self->onKey_(int(w));
            return 0;
        }
        return DefWindowProcW(h, msg, w, l);
    }
    std::function<void(int)> onKey_;
    HWND hwnd_ = nullptr;
};

}  // namespace

// Windows: null if none of the keys could be taken.
std::unique_ptr<GlobalMediaKeys> GlobalMediaKeys::start(std::function<void(int)> onKey) {
    auto keys = std::make_unique<WinMediaKeys>(std::move(onKey));
    if (!keys->open()) return nullptr;
    return keys;
}
#else
std::unique_ptr<GlobalMediaKeys> GlobalMediaKeys::start(std::function<void(int)>) { return nullptr; }
#endif

}  // namespace stym
