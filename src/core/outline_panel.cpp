#include "core/outline_panel.h"

#include "core/error.h"

#include <commctrl.h>
#include <uxtheme.h>

#include <algorithm>
#include <array>
#include <cmath>

EXTERN_C IMAGE_DOS_HEADER __ImageBase;

namespace previewer {
namespace {

constexpr wchar_t class_name[] = L"PreviewerOutline";

// In DIPs.
constexpr float panel_width = 240.0F;
constexpr float widest_part = 0.45F;  // of the parent
constexpr float entry_height = 22.0F;
constexpr float text_size = 13.0F;
constexpr float left_padding = 10.0F;
constexpr float level_indent = 14.0F;
constexpr int deepest_indent = 6;

[[nodiscard]] HINSTANCE module_handle() noexcept
{
    return reinterpret_cast<HINSTANCE>(&__ImageBase);
}

}  // namespace

OutlinePanel::OutlinePanel(HWND parent, const Theme& theme) : parent_{parent}, theme_{theme}
{
    WNDCLASSEXW window_class{};
    window_class.cbSize = sizeof(window_class);
    window_class.lpfnWndProc = &OutlinePanel::window_proc;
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
    ::SetWindowLongPtrW(window_, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(this));
    list_ = ::CreateWindowExW(0, L"LISTBOX", L"",
                              WS_CHILD | WS_VISIBLE | WS_VSCROLL | LBS_NOTIFY | LBS_OWNERDRAWFIXED | LBS_HASSTRINGS |
                                  LBS_NOINTEGRALHEIGHT,
                              0, 0, 0, 0, window_, nullptr, module_handle(), nullptr);
    if (list_ == nullptr ||
        ::SetWindowSubclass(list_, &OutlinePanel::list_proc, 0, reinterpret_cast<DWORD_PTR>(parent)) == FALSE) {
        ::DestroyWindow(window_);
        throw HResultError{E_FAIL};
    }
    set_theme(theme);
}

OutlinePanel::~OutlinePanel()
{
    if (window_ != nullptr) {
        ::DestroyWindow(window_);
    }
}

void OutlinePanel::unregister_class() noexcept
{
    ::UnregisterClassW(class_name, module_handle());
}

int OutlinePanel::pixels(float dips) const noexcept
{
    return static_cast<int>(std::lround(dips * dpi_scale_));
}

void OutlinePanel::set_entries(std::span<const OutlineEntry> entries)
{
    ::SendMessageW(list_, WM_SETREDRAW, FALSE, 0);
    ::SendMessageW(list_, LB_RESETCONTENT, 0, 0);
    for (const OutlineEntry& entry : entries) {
        const LRESULT index = ::SendMessageW(list_, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(entry.title.c_str()));
        ::SendMessageW(list_, LB_SETITEMDATA, static_cast<WPARAM>(index), entry.level);
    }
    if (entries.empty()) {
        ::SendMessageW(list_, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"(nothing found)"));
    }
    ::SendMessageW(list_, WM_SETREDRAW, TRUE, 0);
    ::InvalidateRect(list_, nullptr, TRUE);
}

void OutlinePanel::set_theme(const Theme& theme)
{
    theme_ = theme;
    background_.reset(::CreateSolidBrush(to_colorref(theme_[ThemeColor::code_background])));
    ::SetWindowTheme(list_, theme_.dark ? L"DarkMode_Explorer" : L"Explorer", nullptr);
    ::InvalidateRect(window_, nullptr, TRUE);
    ::InvalidateRect(list_, nullptr, TRUE);
}

LONG OutlinePanel::place(SIZE parent_size, float dpi_scale)
{
    if (dpi_scale != dpi_scale_) {
        dpi_scale_ = dpi_scale;
        UniqueObject<HFONT> font{::CreateFontW(-pixels(text_size), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                                               DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                                               CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI")};
        ::SendMessageW(list_, WM_SETFONT, reinterpret_cast<WPARAM>(font.get()), FALSE);
        ::SendMessageW(list_, LB_SETITEMHEIGHT, 0, pixels(entry_height));
        font_ = std::move(font);
    }
    const auto widest = static_cast<int>(static_cast<float>(parent_size.cx) * widest_part);
    const int width = std::min(pixels(panel_width), widest);
    const int left = static_cast<int>(parent_size.cx) - width;
    ::SetWindowPos(window_, HWND_TOP, left, 0, width, parent_size.cy, SWP_NOACTIVATE | SWP_SHOWWINDOW);
    ::SetWindowPos(list_, nullptr, 1, 0, std::max(0, width - 1), parent_size.cy, SWP_NOACTIVATE | SWP_NOZORDER);
    return left;
}

void OutlinePanel::focus() noexcept
{
    ::SetFocus(list_);
}

// The line between the document and the list.
void OutlinePanel::on_paint() const noexcept
{
    PAINTSTRUCT paint{};
    const HDC dc = ::BeginPaint(window_, &paint);
    RECT client{};
    ::GetClientRect(window_, &client);
    const UniqueObject<HBRUSH> border{::CreateSolidBrush(to_colorref(theme_[ThemeColor::border]))};
    ::FillRect(dc, &client, border.get());
    ::EndPaint(window_, &paint);
}

void OutlinePanel::draw_entry(const DRAWITEMSTRUCT& item) const noexcept
{
    if (item.itemID == static_cast<UINT>(-1)) {
        return;
    }
    const bool selected = (item.itemState & ODS_SELECTED) != 0;
    const UniqueObject<HBRUSH> selection{::CreateSolidBrush(to_colorref(theme_[ThemeColor::selection]))};
    ::FillRect(item.hDC, &item.rcItem, selected ? selection.get() : background_.get());

    std::array<wchar_t, 256> title{};  // titles are shorter, see OutlineEntry
    if (::SendMessageW(list_, LB_GETTEXTLEN, item.itemID, 0) < static_cast<LRESULT>(title.size())) {
        ::SendMessageW(list_, LB_GETTEXT, item.itemID, reinterpret_cast<LPARAM>(title.data()));
    }
    const int level = std::clamp(static_cast<int>(item.itemData), 0, deepest_indent);
    RECT area = item.rcItem;
    area.left += pixels(left_padding + static_cast<float>(level) * level_indent);
    area.right -= pixels(4.0F);
    ::SetBkMode(item.hDC, TRANSPARENT);
    ::SetTextColor(item.hDC, to_colorref(theme_[level == 0 ? ThemeColor::text : ThemeColor::muted]));
    ::DrawTextW(item.hDC, title.data(), -1, &area,
                DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
}

LRESULT OutlinePanel::handle_message(UINT message, WPARAM wparam, LPARAM lparam) noexcept
{
    switch (message) {
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: on_paint(); return 0;
    case WM_CTLCOLORLISTBOX: return reinterpret_cast<LRESULT>(background_.get());
    case WM_DRAWITEM: draw_entry(*reinterpret_cast<const DRAWITEMSTRUCT*>(lparam)); return TRUE;
    case WM_COMMAND:
        if (HIWORD(wparam) == LBN_SELCHANGE) {
            const LRESULT index = ::SendMessageW(list_, LB_GETCURSEL, 0, 0);
            if (index != LB_ERR) {
                ::SendMessageW(parent_, chosen, static_cast<WPARAM>(index), 0);
            }
        }
        return 0;
    default: return ::DefWindowProcW(window_, message, wparam, lparam);
    }
}

LRESULT CALLBACK OutlinePanel::window_proc(HWND window, UINT message, WPARAM wparam, LPARAM lparam) noexcept
{
    auto* self = reinterpret_cast<OutlinePanel*>(::GetWindowLongPtrW(window, GWLP_USERDATA));
    if (self == nullptr) {
        return ::DefWindowProcW(window, message, wparam, lparam);
    }
    if (message == WM_NCDESTROY) {
        // The host can destroy our parent, and us with it, before it lets go of the preview.
        ::SetWindowLongPtrW(window, GWLP_USERDATA, 0);
        self->window_ = nullptr;
        self->list_ = nullptr;
        return ::DefWindowProcW(window, message, wparam, lparam);
    }
    return self->handle_message(message, wparam, lparam);
}

LRESULT CALLBACK OutlinePanel::list_proc(HWND list, UINT message, WPARAM wparam, LPARAM lparam, UINT_PTR id,
                                         DWORD_PTR parent) noexcept
{
    const auto owner = reinterpret_cast<HWND>(parent);
    if (message == WM_KEYDOWN || message == WM_KEYUP || message == WM_CHAR) {
        ::SendMessageW(owner, key_arrived, 0, 0);
    }
    switch (message) {
    case WM_KEYDOWN:
        if (wparam == VK_ESCAPE) {
            // Posted: the parent destroys this window, which must not happen while it handles a message.
            ::PostMessageW(owner, closed, 0, 0);
            return 0;
        }
        if (wparam == VK_RETURN) {
            ::SetFocus(owner);
            return 0;
        }
        break;
    case WM_NCDESTROY: ::RemoveWindowSubclass(list, &OutlinePanel::list_proc, id); break;
    default: break;
    }
    return ::DefSubclassProc(list, message, wparam, lparam);
}

}  // namespace previewer
