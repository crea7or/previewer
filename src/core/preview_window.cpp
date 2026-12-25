#include "core/preview_window.h"

#include "core/error.h"

#include <uxtheme.h>

#include <algorithm>
#include <chrono>
#include <limits>
#include <utility>

EXTERN_C IMAGE_DOS_HEADER __ImageBase;

namespace previewer {
namespace {

constexpr wchar_t class_name[] = L"PreviewerDocumentWindow";
constexpr auto layout_slice = std::chrono::milliseconds{8};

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

}  // namespace

PreviewWindow::PreviewWindow(HWND parent, const RECT& bounds, std::shared_ptr<Graphics> graphics,
                             std::optional<COLORREF> host_background, Settings settings)
    : graphics_{std::move(graphics)},
      host_background_{host_background},
      settings_{std::move(settings)},
      theme_choice_{settings_.theme().value_or(ThemeChoice::host)},
      theme_{make_theme(host_background_, theme_choice_)}
{
    WNDCLASSEXW window_class{};
    window_class.cbSize = sizeof(window_class);
    window_class.style = CS_DBLCLKS;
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
    surface_.dpi_scale = static_cast<float>(::GetDpiForWindow(window_)) / 96.0F;
    apply_window_theme();
    ::SetTimer(window_, watch_timer, USER_TIMER_MINIMUM, nullptr);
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
    SearchBar::unregister_class();
    OutlinePanel::unregister_class();
    ThemeWatcher::unregister_class();
}

void PreviewWindow::show(Preview preview)
{
    load_ = nullptr;
    drop_device();
    page_ = make_page(std::move(preview.view));
    other_ = Page{};
    make_source_ = std::move(preview.make_source);
    dark_canvas_ = settings_.dark_canvas();
    showing_source_ = false;
    failed_paints_ = 0;
    gave_up_ = false;
    close_outline();
    relayout();
    watch_view();
    ::ShowWindow(window_, SW_SHOWNA);
}

void PreviewWindow::show_later(std::function<Preview()> load)
{
    show(Preview{});
    load_ = std::move(load);
    ::SetTimer(window_, load_timer, USER_TIMER_MINIMUM, nullptr);
}

void PreviewWindow::load_if_ready()
{
    if (load_ && !graphics_->fonts_ready()) {
        return;
    }
    ::KillTimer(window_, load_timer);
    if (const auto load = std::exchange(load_, nullptr)) {
        show(load());
    }
}

// With the settings of the last file.
Page PreviewWindow::make_page(std::unique_ptr<DocumentView> view) const
{
    const bool has_canvas = view && view->has_canvas();
    if (has_canvas) {
        view->set_dark_canvas(settings_.dark_canvas());
    }
    return Page{std::move(view), has_canvas ? 1.0F : settings_.zoom()};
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

void PreviewWindow::set_host_background(COLORREF color)
{
    host_background_ = color;
    refresh_theme();
}

// Returns true, as the key is ours even if a contrast theme of Windows decides.
bool PreviewWindow::choose_theme(ThemeChoice choice)
{
    if (!system_uses_high_contrast()) {
        theme_choice_ = choice;
        settings_.set_theme(choice);
        refresh_theme();
        ThemeWatcher::announce();  // for the previews of other Explorer windows
    }
    return true;
}

void PreviewWindow::reload_theme()
{
    theme_choice_ = settings_.theme().value_or(theme_choice_);
    refresh_theme();
}

void PreviewWindow::refresh_theme()
{
    const Theme theme = make_theme(host_background_, theme_choice_);
    const auto same = [](const D2D1_COLOR_F& a, const D2D1_COLOR_F& b) {
        return a.r == b.r && a.g == b.g && a.b == b.b;
    };
    if (theme.dark == theme_.dark && std::ranges::equal(theme.colors, theme_.colors, same)) {
        return;  // most changes of settings are not about colours
    }
    theme_ = theme;
    apply_window_theme();
    if (search_bar_) {
        search_bar_->set_theme(theme_);
    }
    if (outline_) {
        outline_->set_theme(theme_);
    }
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

// --- device ----------------------------------------------------------------

void PreviewWindow::ensure_device()
{
    if (target_) {
        return;
    }
    // Software rendering: a GPU device adds about 100 ms to the first preview in a process and
    // needs 2 to 4 times the memory, while a software repaint takes only a few milliseconds.
    // One DIP is one pixel for the target; the scale of the page carries DPI and zoom. Presenting at once
    // keeps resizing and scrolling from waiting for the display.
    const auto properties = D2D1::RenderTargetProperties(D2D1_RENDER_TARGET_TYPE_SOFTWARE, D2D1::PixelFormat(), 96.0F,
                                                         96.0F);
    const auto size = D2D1::SizeU(static_cast<UINT32>(std::max<LONG>(1, window_size_.cx)),
                                  static_cast<UINT32>(std::max<LONG>(1, window_size_.cy)));
    check(graphics_->d2d().CreateHwndRenderTarget(properties, D2D1::HwndRenderTargetProperties(window_, size,
                                                                                   D2D1_PRESENT_OPTIONS_IMMEDIATELY),
                                                  &target_));
    brushes_.emplace(*target_.Get(), theme_);
    if (page_.view()) {
        page_.view()->attach_device(*target_.Get(), *brushes_, theme_);
    }
}

void PreviewWindow::drop_device() noexcept
{
    if (page_.view()) {
        page_.view()->detach_device();
    }
    brushes_.reset();
    target_.Reset();
}

// --- layout and scrolling --------------------------------------------------

void PreviewWindow::relayout()
{
    if (!page_.view() || surface_.size.cx <= 0 || surface_.size.cy <= 0) {
        return;
    }
    page_.set_covered(search_bar_ ? SearchBar::bottom : 0.0F);
    page_.lay_out(surface_);
    page_moved();
    ::SetTimer(window_, layout_timer, USER_TIMER_MINIMUM, nullptr);
}

void PreviewWindow::continue_layout()
{
    const bool more = page_.view() && page_.view()->continue_layout(std::chrono::steady_clock::now() + layout_slice);
    if (!more) {
        ::KillTimer(window_, layout_timer);
    }
    settle();
}

// After the view has changed sizes.
void PreviewWindow::settle()
{
    if (page_.view() && page_.settle(surface_)) {
        invalidate();
    }
    update_scroll_bars();
}

void PreviewWindow::page_moved()
{
    update_scroll_bars();
    invalidate();
}

void PreviewWindow::scroll_to(double x, double y)
{
    if (page_.view()) {
        page_.scroll_to(surface_, x, y);
        page_moved();
    }
}

void PreviewWindow::set_zoom(float zoom, POINT anchor)
{
    if (!page_.set_zoom(surface_, zoom, anchor)) {
        return;
    }
    if (!page_.view()->has_canvas()) {
        settings_.set_zoom(page_.zoom());
    }
    page_moved();
    ::SetTimer(window_, layout_timer, USER_TIMER_MINIMUM, nullptr);
}

void PreviewWindow::update_scroll_bars()
{
    if (!page_.view() || updating_scroll_bars_) {
        return;
    }
    // Showing a bar changes the client size, which sends WM_SIZE from within SetScrollInfo.
    updating_scroll_bars_ = true;
    const SIZE before = surface_.size;
    const auto apply = [this](int bar, double length, double position, LONG page) {
        const double pixels = static_cast<double>(page_.scale(surface_));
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
    const DocumentSize size = page_.view()->size();
    apply(SB_VERT, size.height, page_.y(), surface_.size.cy);
    apply(SB_HORZ, size.width, page_.x(), surface_.size.cx);
    updating_scroll_bars_ = false;
    if (before.cx != surface_.size.cx) {
        relayout();
    }
}

void PreviewWindow::on_size()
{
    RECT client{};
    ::GetClientRect(window_, &client);
    const SIZE size{client.right, client.bottom};
    const bool changed = size.cx != window_size_.cx || size.cy != window_size_.cy;
    window_size_ = size;
    if (!changed) {
        return;
    }
    if (target_ && FAILED(target_->Resize(D2D1::SizeU(static_cast<UINT32>(std::max<LONG>(1, size.cx)),
                                                      static_cast<UINT32>(std::max<LONG>(1, size.cy)))))) {
        drop_device();
    }
    arrange();
}

// Divides the window between the document and the outline.
void PreviewWindow::arrange()
{
    surface_.size = window_size_;
    if (outline_) {
        surface_.size.cx = outline_->place(window_size_, surface_.dpi_scale);
    }
    if (search_bar_) {
        search_bar_->place(surface_.size, surface_.dpi_scale);
    }
    if (!updating_scroll_bars_) {
        relayout();
    }
    invalidate();
}

// --- source and other views -----------------------------------------------

void PreviewWindow::watch_view() noexcept
{
    if (page_.view() && page_.view()->is_busy()) {
        ::SetTimer(window_, poll_timer, USER_TIMER_MINIMUM, nullptr);
    }
}

// Lets views that draw in the background go on, also the one that is not shown:
// this is what enforces their time limit.
void PreviewWindow::poll_views()
{
    if (other_.view() && other_.view()->poll() == DocumentView::Progress::failed) {
        other_ = Page{};
    }
    if (page_.view()) {
        switch (page_.view()->poll()) {
        case DocumentView::Progress::none: break;
        case DocumentView::Progress::changed: invalidate(); break;
        case DocumentView::Progress::resized:
            settle();
            invalidate();
            break;
        case DocumentView::Progress::failed: replace_with_source(); break;
        }
    }
    const auto busy = [](const Page& page) { return page.view() && page.view()->is_busy(); };
    if (!busy(page_) && !busy(other_)) {
        ::KillTimer(window_, poll_timer);
    }
}

void PreviewWindow::replace_with_source()
{
    if (!toggle_source()) {
        page_ = Page{};
        gave_up_ = true;
        close_search();
        close_outline();
        ::ShowScrollBar(window_, SB_BOTH, FALSE);
        invalidate();
    }
    // Do not go back to the view that failed.
    other_ = Page{};
    showing_source_ = false;
}

bool PreviewWindow::toggle_source()
{
    if (make_source_) {
        other_ = make_page(make_source_());
        make_source_ = nullptr;
    }
    if (!other_.view()) {
        return false;
    }
    end_drag();
    page_.view()->detach_device();
    std::swap(page_, other_);
    showing_source_ = !showing_source_;
    if (target_) {
        page_.view()->attach_device(*target_.Get(), *brushes_, theme_);
    }
    if (outline_) {
        page_.view()->has_outline() ? refresh_outline() : close_outline();
    }
    relayout();
    if (search_bar_) {
        page_.has_text() ? find_matches() : close_search();
    }
    invalidate();
    return true;
}

bool PreviewWindow::toggle_canvas()
{
    if (!page_.view() || !page_.view()->has_canvas()) {
        return false;
    }
    const bool dark = !dark_canvas_;
    page_.view()->set_dark_canvas(dark);
    dark_canvas_ = dark;
    settings_.set_dark_canvas(dark);
    invalidate();
    return true;
}

// --- painting and messages -------------------------------------------------

void PreviewWindow::on_paint()
{
    PAINTSTRUCT paint{};
    const HDC dc = ::BeginPaint(window_, &paint);
    if (gave_up_) {
        paint_failure(dc);
        ::EndPaint(window_, &paint);
        return;
    }
    const HRESULT result = guarded([this] {
        ensure_device();
        const Viewport view = page_.viewport(surface_);
        if (page_.view()) {
            page_.view()->prepare(view);
            watch_view();
        }
        target_->BeginDraw();
        target_->SetTransform(D2D1::Matrix3x2F::Identity());
        target_->Clear(theme_[ThemeColor::background]);
        if (page_.view()) {
            target_->SetTransform(D2D1::Matrix3x2F::Scale(view.scale, view.scale));
            const Highlights highlights{.selection = page_.selection(),
                                        .matches = search_.matches(),
                                        .match_length = search_.query().size(),
                                        .brackets = page_.brackets()};
            page_.view()->paint(*target_.Get(), view, highlights);
        }
        check(target_->EndDraw());
    });
    ::EndPaint(window_, &paint);
    if (SUCCEEDED(result)) {
        failed_paints_ = 0;
    } else {
        on_paint_error(result);
    }
}

Content PreviewWindow::content() const
{
    if (!page_.view()) {
        return gave_up_ ? Content::message : Content::nothing;
    }
    if (page_.view()->has_canvas()) {
        return Content::picture;
    }
    if (make_source_ && !showing_source_) {
        return Content::document;
    }
    return page_.has_text() ? Content::source : Content::message;
}

// A lost device is normal. After anything else, try again once and then show the source.
void PreviewWindow::on_paint_error(HRESULT error)
{
    drop_device();
    if (error != D2DERR_RECREATE_TARGET && ++failed_paints_ > 1) {
        failed_paints_ = 0;
        replace_with_source();
    }
    invalidate();
}

// Without Direct2D, which may be what failed.
void PreviewWindow::paint_failure(HDC dc) const noexcept
{
    RECT client{};
    ::GetClientRect(window_, &client);
    ::SetDCBrushColor(dc, to_colorref(theme_[ThemeColor::background]));
    ::FillRect(dc, &client, static_cast<HBRUSH>(::GetStockObject(DC_BRUSH)));
    ::SetBkMode(dc, TRANSPARENT);
    ::SetTextColor(dc, to_colorref(theme_[ThemeColor::muted]));
    const HGDIOBJ previous = ::SelectObject(dc, ::GetStockObject(DEFAULT_GUI_FONT));
    ::DrawTextW(dc, L"This file could not be shown.", -1, &client, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    ::SelectObject(dc, previous);
}

LRESULT PreviewWindow::handle_message(UINT message, WPARAM wparam, LPARAM lparam)
{
    if (was_translated(message, wparam, lparam)) {
        return 0;
    }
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
    case WM_LBUTTONDOWN:
        on_button_down(POINT{GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam)}, (wparam & MK_SHIFT) != 0);
        return 0;
    case WM_LBUTTONDBLCLK: on_double_click(POINT{GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam)}); return 0;
    case WM_MOUSEMOVE: drag_to(POINT{GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam)}); return 0;
    case WM_LBUTTONUP: on_button_up(POINT{GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam)}); return 0;
    case WM_CAPTURECHANGED: end_drag(); return 0;
    case WM_RBUTTONDOWN: focus(); return 0;
    case WM_CONTEXTMENU: on_context_menu(lparam); return 0;
    case SearchBar::query_changed: on_query_changed(); return 0;
    case SearchBar::key_arrived:
    case OutlinePanel::key_arrived: waiting_key_.reset(); return 0;
    case deliver_key: deliver_waiting_key(); return 0;
    case SearchBar::step: go_to_match(wparam != 0); return 0;
    case SearchBar::closed: close_search(); return 0;
    case OutlinePanel::chosen: go_to_entry(static_cast<std::size_t>(wparam)); return 0;
    case OutlinePanel::closed: close_outline(); return 0;
    case ThemeWatcher::changed: reload_theme(); return 0;
    case is_loaded: return static_cast<LRESULT>(content());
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
        if (wparam == watch_timer) {
            ::KillTimer(window_, watch_timer);
            theme_watcher_.emplace(window_);
            reload_theme();  // it may have changed in between
            return 0;
        }
        if (wparam == load_timer) {
            load_if_ready();
            return 0;
        }
        if (wparam == poll_timer) {
            poll_views();
            return 0;
        }
        if (wparam == drag_timer) {
            scroll_while_dragging();
            return 0;
        }
        break;
    case WM_DPICHANGED_AFTERPARENT:
        surface_.dpi_scale = static_cast<float>(::GetDpiForWindow(window_)) / 96.0F;
        arrange();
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
