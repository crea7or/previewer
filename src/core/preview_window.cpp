#include "core/preview_window.h"

#include "core/error.h"

#include <shellapi.h>
#include <uxtheme.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <limits>

EXTERN_C IMAGE_DOS_HEADER __ImageBase;

namespace previewer {
namespace {

constexpr wchar_t class_name[] = L"PreviewerDocumentWindow";
constexpr UINT_PTR layout_timer = 1;
constexpr auto layout_slice = std::chrono::milliseconds{8};
constexpr double line_step = 20.0;    // DIPs per scroll line
constexpr double page_overlap = 40.0;
constexpr float min_zoom = 0.25F;
constexpr float max_zoom = 8.0F;
constexpr float zoom_step = 1.1F;

[[nodiscard]] HINSTANCE module_handle() noexcept
{
    return reinterpret_cast<HINSTANCE>(&__ImageBase);
}

[[nodiscard]] int width_of(const RECT& rect) noexcept
{
    return std::max<int>(0, rect.right - rect.left);
}

[[nodiscard]] int height_of(const RECT& rect) noexcept
{
    return std::max<int>(0, rect.bottom - rect.top);
}

[[nodiscard]] bool is_down(int key) noexcept
{
    return ::GetKeyState(key) < 0;
}

[[nodiscard]] bool is_safe_url(std::wstring_view url) noexcept
{
    const auto has_scheme = [url](std::wstring_view scheme) {
        return url.size() > scheme.size() &&
               ::CompareStringOrdinal(url.data(), static_cast<int>(scheme.size()), scheme.data(),
                                      static_cast<int>(scheme.size()), TRUE) == CSTR_EQUAL;
    };
    return has_scheme(L"https://") || has_scheme(L"http://") || has_scheme(L"mailto:");
}

}  // namespace

PreviewWindow::PreviewWindow(HWND parent, const RECT& bounds, std::shared_ptr<Graphics> graphics, const Theme& theme)
    : graphics_{std::move(graphics)}, theme_{theme}
{
    WNDCLASSEXW window_class{};
    window_class.cbSize = sizeof(window_class);
    window_class.lpfnWndProc = &PreviewWindow::window_proc;
    window_class.hInstance = module_handle();
    window_class.lpszClassName = class_name;
    if (::RegisterClassExW(&window_class) == 0 && ::GetLastError() != ERROR_CLASS_ALREADY_EXISTS) {
        throw_last_error();
    }
    // window_ is set in WM_NCCREATE so that messages sent during creation find it.
    if (::CreateWindowExW(0, class_name, L"", WS_CHILD | WS_CLIPCHILDREN | WS_VSCROLL | WS_HSCROLL, bounds.left,
                          bounds.top, width_of(bounds), height_of(bounds), parent, nullptr, module_handle(),
                          this) == nullptr) {
        throw_last_error();
    }
    dpi_scale_ = static_cast<float>(::GetDpiForWindow(window_)) / 96.0F;
    apply_window_theme();
    ::ShowScrollBar(window_, SB_BOTH, FALSE);
}

PreviewWindow::~PreviewWindow()
{
    if (window_ != nullptr) {
        ::DestroyWindow(window_);
    }
}

void PreviewWindow::unregister_class() noexcept
{
    ::UnregisterClassW(class_name, module_handle());
}

void PreviewWindow::show(std::unique_ptr<DocumentView> view)
{
    view_ = std::move(view);
    scroll_x_ = 0.0;
    scroll_y_ = 0.0;
    zoom_ = 1.0F;
    drop_device();
    relayout();
    ::ShowWindow(window_, SW_SHOWNA);
}

void PreviewWindow::set_parent(HWND parent, const RECT& bounds)
{
    if (parent != nullptr && parent != ::GetParent(window_)) {
        ::SetParent(window_, parent);
    }
    set_bounds(bounds);
}

void PreviewWindow::set_bounds(const RECT& bounds)
{
    ::SetWindowPos(window_, nullptr, bounds.left, bounds.top, width_of(bounds), height_of(bounds),
                   SWP_NOZORDER | SWP_NOACTIVATE);
}

void PreviewWindow::set_theme(const Theme& theme)
{
    theme_ = theme;
    apply_window_theme();
    drop_device();
    invalidate();
}

void PreviewWindow::focus() noexcept
{
    ::SetFocus(window_);
}

void PreviewWindow::apply_window_theme() noexcept
{
    ::SetWindowTheme(window_, theme_.dark ? L"DarkMode_Explorer" : L"Explorer", nullptr);
}

void PreviewWindow::invalidate() const noexcept
{
    ::InvalidateRect(window_, nullptr, FALSE);
}

Viewport PreviewWindow::viewport() const noexcept
{
    const float pixels = scale();
    return Viewport{scroll_x_, scroll_y_, static_cast<float>(client_.cx) / pixels,
                    static_cast<float>(client_.cy) / pixels, pixels};
}

// --- device ----------------------------------------------------------------

void PreviewWindow::ensure_device()
{
    if (target_) {
        return;
    }
    // Software rendering: a GPU device adds about 100 ms to the first preview in a process and
    // needs 2 to 4 times the memory, while a software repaint takes only a few milliseconds.
    // One DIP is one pixel for the target; scale() carries DPI and zoom. Presenting at once
    // keeps resizing and scrolling from waiting for the display.
    const auto properties = D2D1::RenderTargetProperties(D2D1_RENDER_TARGET_TYPE_SOFTWARE, D2D1::PixelFormat(), 96.0F,
                                                         96.0F);
    const auto size = D2D1::SizeU(static_cast<UINT32>(std::max<LONG>(1, client_.cx)),
                                  static_cast<UINT32>(std::max<LONG>(1, client_.cy)));
    check(graphics_->d2d().CreateHwndRenderTarget(properties, D2D1::HwndRenderTargetProperties(window_, size,
                                                                                   D2D1_PRESENT_OPTIONS_IMMEDIATELY),
                                                  &target_));
    brushes_.emplace(*target_.Get(), theme_);
    if (view_) {
        view_->attach_device(*target_.Get(), *brushes_, theme_);
    }
}

void PreviewWindow::drop_device() noexcept
{
    if (view_) {
        view_->detach_device();
    }
    brushes_.reset();
    target_.Reset();
}

// --- layout and scrolling --------------------------------------------------

void PreviewWindow::relayout()
{
    if (!view_ || client_.cx <= 0 || client_.cy <= 0) {
        return;
    }
    const float factor = view_->reflows_on_zoom() ? scale() : dpi_scale_;
    const double y = view_->layout(static_cast<float>(client_.cx) / factor, static_cast<float>(client_.cy) / factor,
                                   scroll_y_);
    scroll_to(scroll_x_, y);
    ::SetTimer(window_, layout_timer, USER_TIMER_MINIMUM, nullptr);
}

void PreviewWindow::continue_layout()
{
    const bool more = view_ && view_->continue_layout(std::chrono::steady_clock::now() + layout_slice);
    if (!more) {
        ::KillTimer(window_, layout_timer);
    }
    update_scroll_bars();
}

void PreviewWindow::scroll_to(double x, double y)
{
    if (!view_) {
        return;
    }
    const Viewport view = viewport();
    view_->lay_out_to(y + static_cast<double>(view.height));
    const DocumentSize size = view_->size();
    const auto clamp_and_snap = [pixels = static_cast<double>(view.scale)](double value, double limit) {
        return std::round(std::clamp(value, 0.0, std::max(0.0, limit)) * pixels) / pixels;
    };
    scroll_x_ = clamp_and_snap(x, size.width - static_cast<double>(view.width));
    scroll_y_ = clamp_and_snap(y, size.height - static_cast<double>(view.height));
    update_scroll_bars();
    invalidate();
}

void PreviewWindow::set_zoom(float zoom, POINT anchor)
{
    zoom = std::clamp(zoom, min_zoom, max_zoom);
    if (zoom == zoom_ || !view_) {
        return;
    }
    // Keep the document point under the anchor in place.
    const double old_scale = static_cast<double>(scale());
    const double x = scroll_x_ + anchor.x / old_scale;
    const double y = scroll_y_ + anchor.y / old_scale;
    zoom_ = zoom;
    if (view_->reflows_on_zoom()) {
        relayout();
    } else {
        const double new_scale = static_cast<double>(scale());
        scroll_to(x - anchor.x / new_scale, y - anchor.y / new_scale);
    }
}

void PreviewWindow::update_scroll_bars()
{
    if (!view_ || updating_scroll_bars_) {
        return;
    }
    // Showing a bar changes the client size, which sends WM_SIZE from within SetScrollInfo.
    updating_scroll_bars_ = true;
    const SIZE before = client_;
    const auto apply = [this](int bar, double length, double position, LONG page) {
        const double pixels = static_cast<double>(scale());
        constexpr double limit = std::numeric_limits<int>::max() / 2;
        SCROLLINFO info{};
        info.cbSize = sizeof(info);
        info.fMask = SIF_RANGE | SIF_PAGE | SIF_POS;
        // Half a pixel of slack keeps rounding from adding a pointless bar.
        info.nMax = std::max(0, static_cast<int>(std::min(length * pixels - 0.5, limit)) - 1);
        info.nPage = static_cast<UINT>(std::max<LONG>(page, 1));
        info.nPos = static_cast<int>(std::min(position * pixels + 0.5, limit));
        ::SetScrollInfo(window_, bar, &info, TRUE);
    };
    const DocumentSize size = view_->size();
    apply(SB_VERT, size.height, scroll_y_, client_.cy);
    apply(SB_HORZ, size.width, scroll_x_, client_.cx);
    updating_scroll_bars_ = false;
    if (before.cx != client_.cx) {
        relayout();
    }
}

void PreviewWindow::on_size()
{
    RECT client{};
    ::GetClientRect(window_, &client);
    const SIZE size{client.right, client.bottom};
    const bool changed = size.cx != client_.cx || size.cy != client_.cy;
    client_ = size;
    if (!changed) {
        return;
    }
    if (target_ && FAILED(target_->Resize(D2D1::SizeU(static_cast<UINT32>(std::max<LONG>(1, size.cx)),
                                                      static_cast<UINT32>(std::max<LONG>(1, size.cy)))))) {
        drop_device();
    }
    if (!updating_scroll_bars_) {
        relayout();
    }
    invalidate();
}

void PreviewWindow::on_scroll_bar(int bar, UINT request)
{
    const bool vertical = bar == SB_VERT;
    const Viewport view = viewport();
    const double page = static_cast<double>(vertical ? view.height : view.width);
    double position = vertical ? scroll_y_ : scroll_x_;
    switch (request) {
    case SB_LINEUP: position -= line_step; break;
    case SB_LINEDOWN: position += line_step; break;
    case SB_PAGEUP: position -= page - page_overlap; break;
    case SB_PAGEDOWN: position += page - page_overlap; break;
    case SB_THUMBTRACK:
    case SB_THUMBPOSITION: {
        SCROLLINFO info{};
        info.cbSize = sizeof(info);
        info.fMask = SIF_TRACKPOS;
        ::GetScrollInfo(window_, bar, &info);
        position = info.nTrackPos / static_cast<double>(view.scale);
        break;
    }
    default: return;
    }
    vertical ? scroll_to(scroll_x_, position) : scroll_to(position, scroll_y_);
}

void PreviewWindow::on_wheel(WPARAM wparam, LPARAM lparam, bool horizontal)
{
    const double notches = GET_WHEEL_DELTA_WPARAM(wparam) / static_cast<double>(WHEEL_DELTA);
    if (!horizontal && (GET_KEYSTATE_WPARAM(wparam) & MK_CONTROL) != 0) {
        POINT point{GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam)};
        ::ScreenToClient(window_, &point);
        set_zoom(zoom_ * std::pow(zoom_step, static_cast<float>(notches)), point);
        return;
    }
    UINT lines = 3;
    ::SystemParametersInfoW(SPI_GETWHEELSCROLLLINES, 0, &lines, 0);
    const Viewport view = viewport();
    const double distance = lines == WHEEL_PAGESCROLL ? static_cast<double>(view.height) - page_overlap
                                                      : lines * line_step / static_cast<double>(zoom_);
    if (horizontal) {
        scroll_to(scroll_x_ + notches * distance, scroll_y_);
    } else if ((GET_KEYSTATE_WPARAM(wparam) & MK_SHIFT) != 0) {
        scroll_to(scroll_x_ - notches * distance, scroll_y_);
    } else {
        scroll_to(scroll_x_, scroll_y_ - notches * distance);
    }
}

bool PreviewWindow::handle_key(UINT virtual_key)
{
    if (!view_ || is_down(VK_MENU)) {
        return false;
    }
    if (is_down(VK_CONTROL)) {
        const POINT origin{};
        switch (virtual_key) {
        case VK_OEM_PLUS:
        case VK_ADD: set_zoom(zoom_ * zoom_step, origin); return true;
        case VK_OEM_MINUS:
        case VK_SUBTRACT: set_zoom(zoom_ / zoom_step, origin); return true;
        case L'0':
        case VK_NUMPAD0: set_zoom(1.0F, origin); return true;
        case VK_HOME: scroll_to(0.0, 0.0); return true;
        case VK_END: scroll_to(scroll_x_, std::numeric_limits<double>::max()); return true;
        default: return false;
        }
    }
    const double page = static_cast<double>(viewport().height) - page_overlap;
    switch (virtual_key) {
    case VK_UP: scroll_to(scroll_x_, scroll_y_ - line_step); return true;
    case VK_DOWN: scroll_to(scroll_x_, scroll_y_ + line_step); return true;
    case VK_LEFT: scroll_to(scroll_x_ - line_step, scroll_y_); return true;
    case VK_RIGHT: scroll_to(scroll_x_ + line_step, scroll_y_); return true;
    case VK_PRIOR: scroll_to(scroll_x_, scroll_y_ - page); return true;
    case VK_NEXT:
    case VK_SPACE: scroll_to(scroll_x_, scroll_y_ + page); return true;
    case VK_HOME: scroll_to(0.0, 0.0); return true;
    case VK_END: scroll_to(scroll_x_, std::numeric_limits<double>::max()); return true;
    default: break;
    }
    if (view_->on_key(virtual_key)) {
        invalidate();
        return true;
    }
    return false;
}

// --- links -----------------------------------------------------------------

std::optional<LinkTarget> PreviewWindow::link_under(POINT point) const
{
    if (!view_) {
        return std::nullopt;
    }
    const double pixels = static_cast<double>(scale());
    return view_->link_at(scroll_x_ + point.x / pixels, scroll_y_ + point.y / pixels);
}

void PreviewWindow::on_click(POINT point)
{
    const auto link = link_under(point);
    if (!link) {
        return;
    }
    if (const auto* place = std::get_if<ScrollTarget>(&*link)) {
        scroll_to(0.0, view_->resolve(*place));
    } else if (const auto& url = std::get<std::wstring>(*link); is_safe_url(url)) {
        ::ShellExecuteW(window_, L"open", url.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    }
}

bool PreviewWindow::on_set_cursor() const
{
    POINT point{};
    ::GetCursorPos(&point);
    ::ScreenToClient(window_, &point);
    ::SetCursor(::LoadCursorW(nullptr, link_under(point) ? IDC_HAND : IDC_ARROW));
    return true;
}

// --- painting and messages -------------------------------------------------

void PreviewWindow::on_paint()
{
    PAINTSTRUCT paint{};
    ::BeginPaint(window_, &paint);
    const HRESULT result = guarded([this] {
        ensure_device();
        const Viewport view = viewport();
        if (view_) {
            view_->prepare(view);
        }
        target_->BeginDraw();
        target_->SetTransform(D2D1::Matrix3x2F::Identity());
        target_->Clear(theme_[ThemeColor::background]);
        if (view_) {
            target_->SetTransform(D2D1::Matrix3x2F::Scale(view.scale, view.scale));
            view_->paint(*target_.Get(), view);
        }
        check(target_->EndDraw());
    });
    ::EndPaint(window_, &paint);
    if (FAILED(result)) {
        drop_device();
    }
    if (result == D2DERR_RECREATE_TARGET) {
        invalidate();
    }
}

LRESULT PreviewWindow::handle_message(UINT message, WPARAM wparam, LPARAM lparam)
{
    switch (message) {
    case WM_ERASEBKGND: return 1;
    case WM_DESTROY:
        // The host may destroy our parent before calling Unload. Let go of the device
        // while the window it draws to still exists.
        drop_device();
        return 0;
    case WM_PAINT: on_paint(); return 0;
    case WM_SIZE: on_size(); return 0;
    case WM_VSCROLL: on_scroll_bar(SB_VERT, LOWORD(wparam)); return 0;
    case WM_HSCROLL: on_scroll_bar(SB_HORZ, LOWORD(wparam)); return 0;
    case WM_MOUSEWHEEL: on_wheel(wparam, lparam, false); return 0;
    case WM_MOUSEHWHEEL: on_wheel(wparam, lparam, true); return 0;
    case WM_LBUTTONDOWN: focus(); return 0;
    case WM_LBUTTONUP: on_click(POINT{GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam)}); return 0;
    case WM_SETCURSOR:
        if (LOWORD(lparam) == HTCLIENT && on_set_cursor()) {
            return TRUE;
        }
        break;
    case WM_KEYDOWN:
        if (handle_key(static_cast<UINT>(wparam))) {
            return 0;
        }
        break;
    case WM_TIMER:
        if (wparam == layout_timer) {
            continue_layout();
            return 0;
        }
        break;
    case WM_DPICHANGED_AFTERPARENT:
        dpi_scale_ = static_cast<float>(::GetDpiForWindow(window_)) / 96.0F;
        relayout();
        return 0;
    default: break;
    }
    return ::DefWindowProcW(window_, message, wparam, lparam);
}

LRESULT CALLBACK PreviewWindow::window_proc(HWND window, UINT message, WPARAM wparam, LPARAM lparam) noexcept
{
    if (message == WM_NCCREATE) {
        const auto* create = reinterpret_cast<const CREATESTRUCTW*>(lparam);
        auto* self = static_cast<PreviewWindow*>(create->lpCreateParams);
        self->window_ = window;
        ::SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
    }
    auto* self = reinterpret_cast<PreviewWindow*>(::GetWindowLongPtrW(window, GWLP_USERDATA));
    if (self == nullptr) {
        return ::DefWindowProcW(window, message, wparam, lparam);
    }
    if (message == WM_NCDESTROY) {
        ::SetWindowLongPtrW(window, GWLP_USERDATA, 0);
        self->window_ = nullptr;
        return ::DefWindowProcW(window, message, wparam, lparam);
    }
    LRESULT result = 0;
    static_cast<void>(guarded([&] { result = self->handle_message(message, wparam, lparam); }));
    return result;
}

}  // namespace previewer
