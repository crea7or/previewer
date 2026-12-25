#include "core/theme_watcher.h"

EXTERN_C IMAGE_DOS_HEADER __ImageBase;

namespace previewer {
namespace {

constexpr wchar_t class_name[] = L"PreviewerThemeWatcher";

[[nodiscard]] HINSTANCE module_handle() noexcept
{
    return reinterpret_cast<HINSTANCE>(&__ImageBase);
}

}  // namespace

ThemeWatcher::ThemeWatcher(HWND owner) noexcept
{
    WNDCLASSEXW window_class{};
    window_class.cbSize = sizeof(window_class);
    window_class.lpfnWndProc = &ThemeWatcher::window_proc;
    window_class.hInstance = module_handle();
    window_class.lpszClassName = class_name;
    ::RegisterClassExW(&window_class);  // fails if it is there already
    window_ = ::CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, class_name, L"", WS_POPUP, 0, 0, 0, 0, nullptr,
                                nullptr, module_handle(), nullptr);
    if (window_ != nullptr) {
        ::SetWindowLongPtrW(window_, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(owner));
    }
}

ThemeWatcher::~ThemeWatcher()
{
    if (window_ != nullptr) {
        ::DestroyWindow(window_);
    }
}

void ThemeWatcher::announce() noexcept
{
    HWND window = nullptr;
    while ((window = ::FindWindowExW(nullptr, window, class_name, nullptr)) != nullptr) {
        ::PostMessageW(window, changed, 0, 0);
    }
}

void ThemeWatcher::unregister_class() noexcept
{
    ::UnregisterClassW(class_name, module_handle());
}

LRESULT CALLBACK ThemeWatcher::window_proc(HWND window, UINT message, WPARAM wparam, LPARAM lparam) noexcept
{
    switch (message) {
    case WM_SETTINGCHANGE:
    case WM_SYSCOLORCHANGE:
    case WM_THEMECHANGED:
    case changed:
        // Only posted: Windows waits for the answer to its message.
        ::PostMessageW(reinterpret_cast<HWND>(::GetWindowLongPtrW(window, GWLP_USERDATA)), changed, 0, 0);
        break;
    default: break;
    }
    return ::DefWindowProcW(window, message, wparam, lparam);
}

}  // namespace previewer
