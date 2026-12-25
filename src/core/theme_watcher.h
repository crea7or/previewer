#pragma once
// Tells a window that the colours may have to change. Windows announces that only to top-level windows, and a
// preview is a child window of another process, so this keeps a hidden top-level window.

#include "core/win.h"

namespace previewer {

class ThemeWatcher {
public:
    // Posted to the owner after a change of the settings of Windows, or after announce().
    static constexpr UINT changed = WM_APP + 10;

    // Without the hidden window, if it cannot be made, the next preview has the new colours.
    explicit ThemeWatcher(HWND owner) noexcept;
    ~ThemeWatcher();
    ThemeWatcher(const ThemeWatcher&) = delete;
    ThemeWatcher& operator=(const ThemeWatcher&) = delete;
    ThemeWatcher(ThemeWatcher&&) = delete;
    ThemeWatcher& operator=(ThemeWatcher&&) = delete;

    // Tells all open previews, those of other processes too.
    static void announce() noexcept;

    static void unregister_class() noexcept;

private:
    static LRESULT CALLBACK window_proc(HWND window, UINT message, WPARAM wparam, LPARAM lparam) noexcept;

    HWND window_ = nullptr;
};

}  // namespace previewer
