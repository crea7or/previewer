#include "core/search_bar.h"

#include "core/error.h"

#include <commctrl.h>

#include <algorithm>
#include <cmath>
#include <utility>

EXTERN_C IMAGE_DOS_HEADER __ImageBase;

namespace previewer {
namespace {

constexpr wchar_t class_name[] = L"PreviewerSearchBar";
constexpr WPARAM max_query = 200;

// In DIPs.
constexpr float bar_width = 320.0F;
constexpr float bar_height = 34.0F;
constexpr float margin = 8.0F;
constexpr float text_height = 20.0F;
constexpr float status_width = 104.0F;

[[nodiscard]] HINSTANCE module_handle() noexcept
{
    return reinterpret_cast<HINSTANCE>(&__ImageBase);
}

[[nodiscard]] bool is_down(int key) noexcept
{
    return ::GetKeyState(key) < 0;
}

[[nodiscard]] COLORREF to_colorref(const D2D1_COLOR_F& color) noexcept
{
    const auto channel = [](float value) { return static_cast<BYTE>(std::lround(value * 255.0F)); };
    return RGB(channel(color.r), channel(color.g), channel(color.b));
}

}  // namespace

SearchBar::SearchBar(HWND parent, const Theme& theme, float dpi_scale)
    : parent_{parent}, theme_{theme}, dpi_scale_{dpi_scale}
{
    WNDCLASSEXW window_class{};
    window_class.cbSize = sizeof(window_class);
    window_class.lpfnWndProc = &SearchBar::window_proc;
    window_class.hInstance = module_handle();
    window_class.hCursor = ::LoadCursorW(nullptr, IDC_ARROW);
    window_class.lpszClassName = class_name;
    if (::RegisterClassExW(&window_class) == 0 && ::GetLastError() != ERROR_CLASS_ALREADY_EXISTS) {
        throw_last_error();
    }
    window_ = ::CreateWindowExW(0, class_name, L"", WS_CHILD | WS_CLIPCHILDREN | WS_CLIPSIBLINGS, 0, 0, 0, 0, parent,
                                nullptr, module_handle(), nullptr);
    if (window_ == nullptr) {
        throw_last_error();
    }
    edit_ = ::CreateWindowExW(0, L"EDIT", L"", WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL, 0, 0, 0, 0, window_, nullptr,
                              module_handle(), nullptr);
    if (edit_ == nullptr ||
        ::SetWindowSubclass(edit_, &SearchBar::edit_proc, 0, reinterpret_cast<DWORD_PTR>(parent)) == FALSE) {
        ::DestroyWindow(window_);
        throw HResultError{E_FAIL};
    }
    ::SendMessageW(edit_, EM_SETLIMITTEXT, max_query, 0);
    ::SetWindowLongPtrW(window_, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(this));
    set_theme(theme);
}

SearchBar::~SearchBar()
{
    if (window_ != nullptr) {
        ::DestroyWindow(window_);
    }
}

void SearchBar::unregister_class() noexcept
{
    ::UnregisterClassW(class_name, module_handle());
}

void SearchBar::place(SIZE parent_size, float dpi_scale)
{
    const auto pixels = [dpi_scale](float dips) { return static_cast<int>(std::lround(dips * dpi_scale)); };
    if (!font_ || dpi_scale != dpi_scale_) {
        dpi_scale_ = dpi_scale;
        UniqueObject<HFONT> font{::CreateFontW(-pixels(14.0F), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                                               OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                                               DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI")};
        ::SendMessageW(edit_, WM_SETFONT, reinterpret_cast<WPARAM>(font.get()), TRUE);
        font_ = std::move(font);
    }
    const int width = std::max(0, std::min(pixels(bar_width), static_cast<int>(parent_size.cx) - 2 * pixels(margin)));
    const int height = pixels(bar_height);
    ::SetWindowPos(window_, HWND_TOP, static_cast<int>(parent_size.cx) - width - pixels(margin), pixels(margin), width,
                   height, SWP_NOACTIVATE | SWP_SHOWWINDOW);
    const int edit_width = std::max(0, width - pixels(margin) - pixels(status_width));
    ::SetWindowPos(edit_, nullptr, pixels(margin), (height - pixels(text_height)) / 2, edit_width, pixels(text_height),
                   SWP_NOACTIVATE | SWP_NOZORDER);
    ::InvalidateRect(window_, nullptr, TRUE);
}

void SearchBar::set_theme(const Theme& theme)
{
    theme_ = theme;
    background_.reset(::CreateSolidBrush(to_colorref(theme_[ThemeColor::code_background])));
    ::InvalidateRect(window_, nullptr, TRUE);
    ::InvalidateRect(edit_, nullptr, TRUE);
}

void SearchBar::set_status(std::wstring status)
{
    status_ = std::move(status);
    ::InvalidateRect(window_, nullptr, TRUE);
}

std::wstring SearchBar::query() const
{
    std::wstring text(static_cast<std::size_t>(::GetWindowTextLengthW(edit_)) + 1, L'\0');
    text.resize(static_cast<std::size_t>(::GetWindowTextW(edit_, text.data(), static_cast<int>(text.size()))));
    return text;
}

void SearchBar::set_query(const std::wstring& query)
{
    quiet_ = true;
    ::SetWindowTextW(edit_, query.c_str());
    quiet_ = false;
}

void SearchBar::focus() noexcept
{
    ::SetFocus(edit_);
    ::SendMessageW(edit_, EM_SETSEL, 0, -1);
}

void SearchBar::on_paint() noexcept
{
    PAINTSTRUCT paint{};
    const HDC dc = ::BeginPaint(window_, &paint);
    RECT client{};
    ::GetClientRect(window_, &client);
    ::FillRect(dc, &client, background_.get());
    const UniqueObject<HBRUSH> border{::CreateSolidBrush(to_colorref(theme_[ThemeColor::border]))};
    ::FrameRect(dc, &client, border.get());

    const auto inset = static_cast<LONG>(std::lround(margin * dpi_scale_));
    const auto width = static_cast<LONG>(std::lround(status_width * dpi_scale_));
    RECT area{std::max(client.left, client.right - width), client.top, client.right - inset, client.bottom};
    const HGDIOBJ previous = ::SelectObject(dc, font_.get());
    ::SetBkMode(dc, TRANSPARENT);
    ::SetTextColor(dc, to_colorref(theme_[ThemeColor::muted]));
    ::DrawTextW(dc, status_.c_str(), static_cast<int>(status_.size()), &area,
                DT_RIGHT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
    ::SelectObject(dc, previous);
    ::EndPaint(window_, &paint);
}

LRESULT SearchBar::handle_message(UINT message, WPARAM wparam, LPARAM lparam) noexcept
{
    switch (message) {
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: on_paint(); return 0;
    case WM_CTLCOLOREDIT: {
        const auto dc = reinterpret_cast<HDC>(wparam);
        ::SetTextColor(dc, to_colorref(theme_[ThemeColor::text]));
        ::SetBkColor(dc, to_colorref(theme_[ThemeColor::code_background]));
        return reinterpret_cast<LRESULT>(background_.get());
    }
    case WM_COMMAND:
        if (HIWORD(wparam) == EN_CHANGE && !quiet_) {
            ::SendMessageW(parent_, query_changed, 0, 0);
        }
        return 0;
    default: return ::DefWindowProcW(window_, message, wparam, lparam);
    }
}

LRESULT CALLBACK SearchBar::window_proc(HWND window, UINT message, WPARAM wparam, LPARAM lparam) noexcept
{
    auto* self = reinterpret_cast<SearchBar*>(::GetWindowLongPtrW(window, GWLP_USERDATA));
    if (self == nullptr) {
        return ::DefWindowProcW(window, message, wparam, lparam);
    }
    if (message == WM_NCDESTROY) {
        // The host can destroy our parent, and us with it, before it lets go of the preview.
        ::SetWindowLongPtrW(window, GWLP_USERDATA, 0);
        self->window_ = nullptr;
        self->edit_ = nullptr;
        return ::DefWindowProcW(window, message, wparam, lparam);
    }
    return self->handle_message(message, wparam, lparam);
}

LRESULT CALLBACK SearchBar::edit_proc(HWND edit, UINT message, WPARAM wparam, LPARAM lparam, UINT_PTR id,
                                      DWORD_PTR parent) noexcept
{
    const auto owner = reinterpret_cast<HWND>(parent);
    switch (message) {
    case WM_GETDLGCODE: return DLGC_WANTALLKEYS | ::DefSubclassProc(edit, message, wparam, lparam);
    case WM_KEYDOWN:
        switch (wparam) {
        case VK_RETURN:
        case VK_F3: ::SendMessageW(owner, step, is_down(VK_SHIFT) ? 0 : 1, 0); return 0;
        case VK_ESCAPE:
            // Posted: the parent destroys this window, which must not happen while it handles a message.
            ::PostMessageW(owner, closed, 0, 0);
            return 0;
        case L'A':
        case L'F':
            if (is_down(VK_CONTROL) && !is_down(VK_MENU)) {
                ::SendMessageW(edit, EM_SETSEL, 0, -1);
                return 0;
            }
            break;
        default: break;
        }
        break;
    case WM_CHAR:
        if (wparam == L'\r' || wparam == VK_ESCAPE || wparam == 'A' - '@' || wparam == 'F' - '@') {
            return 0;  // already handled above; the edit control would beep
        }
        break;
    case WM_NCDESTROY: ::RemoveWindowSubclass(edit, &SearchBar::edit_proc, id); break;
    default: break;
    }
    return ::DefSubclassProc(edit, message, wparam, lparam);
}

}  // namespace previewer
