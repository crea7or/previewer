#include "core/preview_window.h"

#include "core/error.h"
#include "core/text_search.h"

#include <shellapi.h>
#include <uxtheme.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <limits>
#include <type_traits>
#include <utility>

EXTERN_C IMAGE_DOS_HEADER __ImageBase;

namespace previewer {
namespace {

constexpr wchar_t class_name[] = L"PreviewerDocumentWindow";
constexpr UINT_PTR layout_timer = 1;
constexpr UINT_PTR drag_timer = 2;
constexpr UINT_PTR poll_timer = 3;
constexpr UINT_PTR load_timer = 4;
constexpr UINT drag_interval = 30;  // milliseconds
constexpr auto layout_slice = std::chrono::milliseconds{8};
constexpr double line_step = 20.0;    // DIPs per scroll line
constexpr double page_overlap = 40.0;
constexpr float min_zoom = 0.25F;
constexpr float max_zoom = 8.0F;
constexpr float zoom_step = 1.1F;
constexpr std::size_t max_query_from_selection = 200;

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

PreviewWindow::PreviewWindow(HWND parent, const RECT& bounds, std::shared_ptr<Graphics> graphics, const Theme& theme,
                             Settings settings)
    : graphics_{std::move(graphics)}, theme_{theme}, settings_{std::move(settings)}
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
    SearchBar::unregister_class();
    OutlinePanel::unregister_class();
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
PreviewWindow::Page PreviewWindow::make_page(std::unique_ptr<DocumentView> view) const
{
    Page page{.view = std::move(view)};
    if (page.view && page.view->has_canvas()) {
        page.view->set_dark_canvas(settings_.dark_canvas());
    } else {
        page.zoom = std::clamp(settings_.zoom(), min_zoom, max_zoom);
    }
    return page;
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
    if (search_) {
        search_->set_theme(theme_);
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

Viewport PreviewWindow::viewport() const noexcept
{
    const float pixels = scale();
    return Viewport{page_.x, page_.y, static_cast<float>(client_.cx) / pixels,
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
    const auto size = D2D1::SizeU(static_cast<UINT32>(std::max<LONG>(1, window_size_.cx)),
                                  static_cast<UINT32>(std::max<LONG>(1, window_size_.cy)));
    check(graphics_->d2d().CreateHwndRenderTarget(properties, D2D1::HwndRenderTargetProperties(window_, size,
                                                                                   D2D1_PRESENT_OPTIONS_IMMEDIATELY),
                                                  &target_));
    brushes_.emplace(*target_.Get(), theme_);
    if (page_.view) {
        page_.view->attach_device(*target_.Get(), *brushes_, theme_);
    }
}

void PreviewWindow::drop_device() noexcept
{
    if (page_.view) {
        page_.view->detach_device();
    }
    brushes_.reset();
    target_.Reset();
}

// --- layout and scrolling --------------------------------------------------

void PreviewWindow::relayout()
{
    if (!page_.view || client_.cx <= 0 || client_.cy <= 0) {
        return;
    }
    const float factor = page_.view->reflows_on_zoom() ? scale() : dpi_scale_;
    const double y = page_.view->layout(static_cast<float>(client_.cx) / factor, static_cast<float>(client_.cy) / factor,
                                   page_.y);
    scroll_to(page_.x, y);
    ::SetTimer(window_, layout_timer, USER_TIMER_MINIMUM, nullptr);
}

void PreviewWindow::continue_layout()
{
    const bool more = page_.view && page_.view->continue_layout(std::chrono::steady_clock::now() + layout_slice);
    if (!more) {
        ::KillTimer(window_, layout_timer);
    }
    update_scroll_bars();
}

void PreviewWindow::scroll_to(double x, double y)
{
    if (!page_.view) {
        return;
    }
    const Viewport view = viewport();
    page_.view->lay_out_to(y + static_cast<double>(view.height));
    const DocumentSize size = page_.view->size();
    const auto clamp_and_snap = [pixels = static_cast<double>(view.scale)](double value, double limit) {
        return std::round(std::clamp(value, 0.0, std::max(0.0, limit)) * pixels) / pixels;
    };
    page_.x = clamp_and_snap(x, size.width - static_cast<double>(view.width));
    page_.y = clamp_and_snap(y, size.height - static_cast<double>(view.height));
    update_scroll_bars();
    invalidate();
}

void PreviewWindow::set_zoom(float zoom, POINT anchor)
{
    zoom = std::clamp(zoom, min_zoom, max_zoom);
    if (zoom == page_.zoom || !page_.view) {
        return;
    }
    // Keep the document point under the anchor in place.
    const double old_scale = static_cast<double>(scale());
    const double x = page_.x + anchor.x / old_scale;
    const double y = page_.y + anchor.y / old_scale;
    page_.zoom = zoom;
    if (!page_.view->has_canvas()) {
        settings_.set_zoom(zoom);
    }
    if (page_.view->reflows_on_zoom()) {
        relayout();
    } else {
        const double new_scale = static_cast<double>(scale());
        scroll_to(x - anchor.x / new_scale, y - anchor.y / new_scale);
    }
}

void PreviewWindow::update_scroll_bars()
{
    if (!page_.view || updating_scroll_bars_) {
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
    const DocumentSize size = page_.view->size();
    apply(SB_VERT, size.height, page_.y, client_.cy);
    apply(SB_HORZ, size.width, page_.x, client_.cx);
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
    client_ = window_size_;
    if (outline_) {
        client_.cx = outline_->place(window_size_, dpi_scale_);
    }
    if (search_) {
        search_->place(client_, dpi_scale_);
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
    double position = vertical ? page_.y : page_.x;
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
    vertical ? scroll_to(page_.x, position) : scroll_to(position, page_.y);
}

void PreviewWindow::on_wheel(WPARAM wparam, LPARAM lparam, bool horizontal)
{
    const double notches = GET_WHEEL_DELTA_WPARAM(wparam) / static_cast<double>(WHEEL_DELTA);
    if (!horizontal && (GET_KEYSTATE_WPARAM(wparam) & MK_CONTROL) != 0) {
        POINT point{GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam)};
        ::ScreenToClient(window_, &point);
        set_zoom(page_.zoom * std::pow(zoom_step, static_cast<float>(notches)), point);
        return;
    }
    UINT lines = 3;
    ::SystemParametersInfoW(SPI_GETWHEELSCROLLLINES, 0, &lines, 0);
    const Viewport view = viewport();
    const double distance = lines == WHEEL_PAGESCROLL ? static_cast<double>(view.height) - page_overlap
                                                      : lines * line_step / static_cast<double>(page_.zoom);
    if (horizontal) {
        scroll_to(page_.x + notches * distance, page_.y);
    } else if ((GET_KEYSTATE_WPARAM(wparam) & MK_SHIFT) != 0) {
        scroll_to(page_.x - notches * distance, page_.y);
    } else {
        scroll_to(page_.x, page_.y - notches * distance);
    }
}

bool PreviewWindow::translate(const MSG& message)
{
    if (message.hwnd == window_) {
        // Explorer would open the menu of the file. Posted, because the menu waits for the user
        // and Explorer waits for us.
        const bool menu_key = message.wParam == VK_APPS && (message.message == WM_KEYDOWN || message.message == WM_KEYUP);
        const bool shift_f10 = message.message == WM_SYSKEYDOWN && message.wParam == VK_F10 && is_down(VK_SHIFT);
        if (menu_key || shift_f10) {
            if (message.message != WM_KEYDOWN) {
                ::PostMessageW(window_, WM_CONTEXTMENU, reinterpret_cast<WPARAM>(window_), MAKELPARAM(-1, -1));
            }
            return true;
        }
        return message.message == WM_KEYDOWN && handle_key(static_cast<UINT>(message.wParam));
    }
    const bool is_ours = (search_ && search_->owns(message.hwnd)) || (outline_ && outline_->owns(message.hwnd));
    if (!is_ours) {
        return false;
    }
    // Explorer has its own plans for keys such as Backspace and Delete, so typing must not reach it.
    const bool leaves = message.message == WM_KEYDOWN && (message.wParam == VK_TAB || message.wParam == VK_F6);
    const bool is_typing =
        message.message == WM_KEYDOWN || message.message == WM_KEYUP || message.message == WM_CHAR;
    if (!is_typing || leaves) {
        return false;
    }
    ::TranslateMessage(&message);
    ::DispatchMessageW(&message);
    return true;
}

bool PreviewWindow::handle_key(UINT virtual_key)
{
    if (!page_.view || is_down(VK_MENU)) {
        return false;
    }
    if (is_down(VK_CONTROL)) {
        const POINT origin{};
        switch (virtual_key) {
        case VK_OEM_PLUS:
        case VK_ADD: set_zoom(page_.zoom * zoom_step, origin); return true;
        case VK_OEM_MINUS:
        case VK_SUBTRACT: set_zoom(page_.zoom / zoom_step, origin); return true;
        case L'0':
        case VK_NUMPAD0: set_zoom(1.0F, origin); return true;
        case VK_HOME: scroll_to(0.0, 0.0); return true;
        case VK_END: scroll_to(page_.x, std::numeric_limits<double>::max()); return true;
        case L'A': select_all(); return has_text();
        case L'C':
        case VK_INSERT: return copy_selection();
        case L'F': return open_search({});
        default: return false;
        }
    }
    const double page = static_cast<double>(viewport().height) - page_overlap;
    switch (virtual_key) {
    case VK_UP: scroll_to(page_.x, page_.y - line_step); return true;
    case VK_DOWN: scroll_to(page_.x, page_.y + line_step); return true;
    case VK_LEFT: scroll_to(page_.x - line_step, page_.y); return true;
    case VK_RIGHT: scroll_to(page_.x + line_step, page_.y); return true;
    case VK_PRIOR: scroll_to(page_.x, page_.y - page); return true;
    case VK_NEXT:
    case VK_SPACE: scroll_to(page_.x, page_.y + page); return true;
    case VK_HOME: scroll_to(0.0, 0.0); return true;
    case VK_END: scroll_to(page_.x, std::numeric_limits<double>::max()); return true;
    case VK_F3: return go_to_match(!is_down(VK_SHIFT));
    case VK_ESCAPE:
        if (search_) {
            close_search();
            return true;
        }
        if (!selection().empty()) {
            select(TextRange{page_.caret, page_.caret});
            return true;
        }
        if (outline_) {
            close_outline();
            return true;
        }
        return false;  // lets the host have it
    case L'S':
        if (toggle_source()) {
            return true;
        }
        break;
    case L'O':
        if (toggle_outline()) {
            return true;
        }
        break;
    case L'B':
        if (toggle_canvas()) {
            return true;
        }
        break;
    default: break;
    }
    return false;
}

// --- selection --------------------------------------------------------------

TextRange PreviewWindow::selection() const noexcept
{
    return {std::min(page_.anchor, page_.caret), std::max(page_.anchor, page_.caret)};
}

std::size_t PreviewWindow::position_under(POINT point) const
{
    const double pixels = static_cast<double>(scale());
    const double y = point.y / pixels;
    const bool on_header = y < static_cast<double>(page_.view->header_height());
    return page_.view->position_at(page_.x + point.x / pixels, on_header ? y : page_.y + y);
}

void PreviewWindow::select(TextRange range)
{
    page_.anchor = range.begin;
    page_.caret = range.end;
    page_.brackets = range.empty() && has_text() ? page_.view->brackets_at(range.begin) : std::nullopt;
    update_search_status();
    invalidate();
}

void PreviewWindow::select_all()
{
    if (has_text()) {
        select(TextRange{0, page_.view->text().size()});
    }
}

std::wstring PreviewWindow::selected_text() const
{
    std::wstring copy;
    if (!page_.view || selection().empty()) {
        return copy;
    }
    const auto part = page_.view->text().substr(selection().begin, selection().size());
    copy.reserve(part.size() + static_cast<std::size_t>(std::ranges::count(part, L'\n')));
    for (const wchar_t ch : part) {
        if (ch == L'\n') {
            copy += L'\r';
        }
        copy += ch;
    }
    return copy;
}

bool PreviewWindow::copy_selection() const
{
    const std::wstring text = selected_text();
    if (text.empty()) {
        return false;
    }
    // Another program may hold the clipboard for a moment.
    constexpr int attempts = 5;
    for (int attempt = 0; ::OpenClipboard(window_) == FALSE; ++attempt) {
        if (attempt == attempts) {
            throw_last_error();
        }
        ::Sleep(10);
    }
    const HRESULT result = guarded([&text] {
        const std::size_t size = (text.size() + 1) * sizeof(wchar_t);
        struct GlobalDeleter {
            void operator()(void* memory) const noexcept { ::GlobalFree(memory); }
        };
        std::unique_ptr<void, GlobalDeleter> memory{::GlobalAlloc(GMEM_MOVEABLE, size)};
        void* target = memory ? ::GlobalLock(memory.get()) : nullptr;
        if (target == nullptr) {
            throw_last_error();
        }
        std::memcpy(target, text.c_str(), size);
        ::GlobalUnlock(memory.get());
        if (::EmptyClipboard() == FALSE || ::SetClipboardData(CF_UNICODETEXT, memory.get()) == nullptr) {
            throw_last_error();
        }
        static_cast<void>(memory.release());  // now owned by the clipboard
    });
    ::CloseClipboard();
    check(result);
    return true;
}

void PreviewWindow::on_button_down(POINT point, bool extend)
{
    focus();
    if (!page_.view) {
        return;
    }
    dragging_ = true;
    ::SetCapture(window_);
    ::SetTimer(window_, drag_timer, drag_interval, nullptr);
    const std::size_t position = has_text() ? position_under(point) : 0;
    select(TextRange{extend ? page_.anchor : position, position});
}

void PreviewWindow::on_double_click(POINT point)
{
    on_button_down(point, false);
    end_drag();  // or releasing the button would move the end of the selection
    if (!has_text()) {
        return;
    }
    const auto text = page_.view->text();
    const auto is_word = [&text](std::size_t index) { return ::IsCharAlphaNumericW(text[index]) || text[index] == L'_'; };
    TextRange word{page_.caret, page_.caret};
    while (word.begin > 0 && is_word(word.begin - 1)) {
        --word.begin;
    }
    while (word.end < text.size() && is_word(word.end)) {
        ++word.end;
    }
    select(word);
}

void PreviewWindow::drag_to(POINT point)
{
    if (!dragging_ || !has_text()) {
        return;
    }
    point.x = std::clamp<LONG>(point.x, 0, std::max<LONG>(0, client_.cx - 1));
    point.y = std::clamp<LONG>(point.y, 0, std::max<LONG>(0, client_.cy - 1));
    if (const std::size_t position = position_under(point); position != page_.caret) {
        select(TextRange{page_.anchor, position});
    }
}

// The further the pointer is outside, the faster it goes.
void PreviewWindow::scroll_while_dragging()
{
    if (!dragging_ || !has_text()) {
        return;
    }
    POINT point{};
    ::GetCursorPos(&point);
    ::ScreenToClient(window_, &point);
    const auto distance = [pixels = static_cast<double>(scale())](LONG value, LONG size) {
        const LONG outside = value < 0 ? value : value >= size ? value - size + 1 : 0;
        return outside / pixels;
    };
    const double x = distance(point.x, client_.cx);
    const double y = distance(point.y, client_.cy);
    if (x != 0.0 || y != 0.0) {
        scroll_to(page_.x + x, page_.y + y);
        drag_to(point);
    }
}

void PreviewWindow::end_drag() noexcept
{
    if (dragging_) {
        dragging_ = false;
        ::KillTimer(window_, drag_timer);
        ::ReleaseCapture();
    }
}

void PreviewWindow::on_button_up(POINT point)
{
    if (!dragging_) {
        return;
    }
    drag_to(point);
    end_drag();
    if (selection().empty()) {
        on_click(point);
    }
}

// Scrolls only as far as needed.
void PreviewWindow::reveal(TextRange range)
{
    const DocumentRect place = page_.view->locate(range.begin);
    const DocumentRect end = page_.view->locate(range.end);
    const Viewport view = viewport();
    const double width = static_cast<double>(view.width);
    const double height = static_cast<double>(view.height);
    const double covered = static_cast<double>(
        std::max(page_.view->header_height(), search_ ? SearchBar::bottom / page_.zoom : 0.0F));
    constexpr double left_side = 80.0;  // room for the line numbers
    constexpr double right_side = 16.0;
    const double right = std::max(place.x, end.x) + right_side;  // a wrapped match can end further left

    double y = page_.y;
    if (place.y < y + covered || place.y + static_cast<double>(place.height) > view.bottom()) {
        y = place.y - height / 3.0;
    }
    double x = page_.x;
    if (place.x < x + std::min(left_side, width / 4.0) || right > x + width) {
        x = right <= width ? 0.0 : place.x - width / 2.0;
    }
    scroll_to(x, y);
}

// --- search ----------------------------------------------------------------

bool PreviewWindow::open_search(const std::wstring& query)
{
    if (!has_text()) {
        return false;
    }
    const auto text = page_.view->text();
    std::wstring initial = query;
    if (initial.empty()) {
        const auto selected = text.substr(selection().begin, std::min(selection().size(), max_query_from_selection + 1));
        const bool usable = !selected.empty() && selected.size() <= max_query_from_selection &&
                            selected.find(L'\n') == std::wstring_view::npos;
        initial = usable ? std::wstring{selected} : query_;
    }
    search_origin_ = selection().empty() ? page_.view->position_at(page_.x, page_.y + static_cast<double>(page_.view->header_height())) : selection().begin;
    if (selection().empty()) {
        select(TextRange{search_origin_, search_origin_});
    }
    if (!search_) {
        search_ = std::make_unique<SearchBar>(window_, theme_, dpi_scale_);
        search_->place(client_, dpi_scale_);
    }
    search_->set_query(initial);
    search_->focus();
    find_matches();
    if (query.empty() && !initial.empty()) {
        on_query_changed();
    }
    return true;
}

void PreviewWindow::close_search()
{
    search_.reset();
    matches_ = {};
    focus();
    invalidate();
}

void PreviewWindow::find_matches()
{
    query_ = search_->query();
    matches_ = find_all(page_.view->text(), query_);
    update_search_status();
    invalidate();
}

void PreviewWindow::on_query_changed()
{
    find_matches();
    if (matches_.empty()) {
        select(TextRange{search_origin_, search_origin_});
        return;
    }
    const auto found = std::ranges::lower_bound(matches_, search_origin_);
    const std::size_t match = found == matches_.end() ? matches_.front() : *found;
    select(TextRange{match, match + query_.size()});
    reveal(selection());
}

bool PreviewWindow::go_to_match(bool forward)
{
    if (!has_text()) {
        return false;
    }
    if (!search_) {
        const std::wstring query = query_;
        if (!open_search(query) || query.empty()) {
            return true;  // the user must type something first
        }
    }
    if (matches_.empty()) {
        return true;
    }
    std::size_t match = 0;
    if (forward) {
        const auto next = std::ranges::lower_bound(matches_, selection().end);
        match = next == matches_.end() ? matches_.front() : *next;
    } else {
        const auto next = std::ranges::lower_bound(matches_, selection().begin);
        match = next == matches_.begin() ? matches_.back() : *std::prev(next);
    }
    select(TextRange{match, match + query_.size()});
    search_origin_ = match;
    reveal(selection());
    return true;
}

void PreviewWindow::update_search_status()
{
    if (!search_) {
        return;
    }
    std::wstring status;
    if (!query_.empty()) {
        const auto found = std::ranges::lower_bound(matches_, selection().begin);
        const bool on_match = found != matches_.end() && *found == selection().begin &&
                              selection().size() == query_.size();
        status = matches_.empty() ? L"No results"
                 : on_match       ? std::to_wstring(found - matches_.begin() + 1) + L" of " + std::to_wstring(matches_.size())
                                  : std::to_wstring(matches_.size()) + L" found";
    }
    search_->set_status(std::move(status));
}

// --- outline ---------------------------------------------------------------

bool PreviewWindow::toggle_outline()
{
    if (outline_) {
        close_outline();
        return true;
    }
    if (!page_.view || !page_.view->has_outline()) {
        return false;
    }
    outline_ = std::make_unique<OutlinePanel>(window_, theme_);
    refresh_outline();
    arrange();
    outline_->focus();
    return true;
}

void PreviewWindow::close_outline()
{
    if (!outline_) {
        return;
    }
    const bool had_focus = outline_->owns(::GetFocus());
    outline_.reset();
    entries_ = {};
    arrange();
    if (had_focus) {
        focus();
    }
}

void PreviewWindow::refresh_outline()
{
    entries_ = page_.view->outline();
    outline_->set_entries(entries_);
}

void PreviewWindow::go_to_entry(std::size_t index)
{
    if (page_.view && index < entries_.size()) {
        const double y = page_.view->resolve(entries_[index].target);
        scroll_to(0.0, y - static_cast<double>(page_.view->header_height()));
    }
}

// --- source and menu -------------------------------------------------------

void PreviewWindow::watch_view() noexcept
{
    if (page_.view && page_.view->is_busy()) {
        ::SetTimer(window_, poll_timer, USER_TIMER_MINIMUM, nullptr);
    }
}

// Lets views that draw in the background go on, also the one that is not shown:
// this is what enforces their time limit.
void PreviewWindow::poll_views()
{
    if (other_.view && other_.view->poll() == DocumentView::Progress::failed) {
        other_ = Page{};
    }
    if (page_.view) {
        switch (page_.view->poll()) {
        case DocumentView::Progress::none: break;
        case DocumentView::Progress::changed: invalidate(); break;
        case DocumentView::Progress::failed: replace_with_source(); break;
        }
    }
    const auto busy = [](const Page& page) { return page.view && page.view->is_busy(); };
    if (!busy(page_) && !busy(other_)) {
        ::KillTimer(window_, poll_timer);
    }
}

void PreviewWindow::replace_with_source()
{
    if (!toggle_source()) {
        page_ = Page{};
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
    if (!other_.view) {
        return false;
    }
    end_drag();
    page_.view->detach_device();
    std::swap(page_, other_);
    showing_source_ = !showing_source_;
    if (target_) {
        page_.view->attach_device(*target_.Get(), *brushes_, theme_);
    }
    if (outline_) {
        page_.view->has_outline() ? refresh_outline() : close_outline();
    }
    relayout();
    if (search_) {
        has_text() ? find_matches() : close_search();
    }
    invalidate();
    return true;
}

bool PreviewWindow::toggle_canvas()
{
    if (!page_.view || !page_.view->has_canvas()) {
        return false;
    }
    const bool dark = !dark_canvas_;
    page_.view->set_dark_canvas(dark);
    dark_canvas_ = dark;
    settings_.set_dark_canvas(dark);
    invalidate();
    return true;
}

void PreviewWindow::on_context_menu(LPARAM position)
{
    enum Command : UINT { none, copy, all, find, outline, source, canvas };
    struct MenuDeleter {
        void operator()(HMENU menu) const noexcept { ::DestroyMenu(menu); }
    };
    const std::unique_ptr<std::remove_pointer_t<HMENU>, MenuDeleter> menu{::CreatePopupMenu()};
    if (!menu || !page_.view) {
        return;
    }
    const auto add = [&menu](Command command, const wchar_t* text, bool enabled) {
        ::AppendMenuW(menu.get(), MF_STRING | (enabled ? MF_ENABLED : MF_GRAYED), command, text);
    };
    add(copy, L"&Copy\tCtrl+C", !selection().empty());
    add(all, L"Select &all\tCtrl+A", has_text());
    add(find, L"&Find\tCtrl+F", has_text());
    const bool can_outline = page_.view->has_outline();
    const bool has_source = make_source_ || other_.view;
    if (can_outline || has_source) {
        ::AppendMenuW(menu.get(), MF_SEPARATOR, 0, nullptr);
    }
    if (can_outline) {
        add(outline, L"&Outline\tO", true);
        ::CheckMenuItem(menu.get(), outline, outline_ ? MF_CHECKED : MF_UNCHECKED);
    }
    if (has_source) {
        add(source, L"&Source\tS", true);
        ::CheckMenuItem(menu.get(), source, showing_source_ ? MF_CHECKED : MF_UNCHECKED);
    }
    if (page_.view->has_canvas()) {
        add(canvas, L"Dark &background\tB", true);
        ::CheckMenuItem(menu.get(), canvas, dark_canvas_ ? MF_CHECKED : MF_UNCHECKED);
    }
    POINT point{GET_X_LPARAM(position), GET_Y_LPARAM(position)};
    if (point.x == -1 && point.y == -1) {  // opened with the keyboard
        point = POINT{};
        ::ClientToScreen(window_, &point);
    }
    const HWND window = window_;
    const auto command = static_cast<Command>(
        ::TrackPopupMenu(menu.get(), TPM_RETURNCMD | TPM_RIGHTBUTTON, point.x, point.y, 0, window, nullptr));
    // The menu runs its own message loop, in which the host may have closed this preview.
    if (::IsWindow(window) == FALSE || ::GetWindowLongPtrW(window, GWLP_USERDATA) != reinterpret_cast<LONG_PTR>(this)) {
        return;
    }
    switch (command) {
    case copy: copy_selection(); break;
    case all: select_all(); break;
    case find: open_search({}); break;
    case outline: toggle_outline(); break;
    case source: toggle_source(); break;
    case canvas: toggle_canvas(); break;
    case none: break;
    }
}

// --- links -----------------------------------------------------------------

std::optional<LinkTarget> PreviewWindow::link_under(POINT point) const
{
    if (!page_.view) {
        return std::nullopt;
    }
    const double pixels = static_cast<double>(scale());
    return page_.view->link_at(page_.x + point.x / pixels, page_.y + point.y / pixels);
}

void PreviewWindow::on_click(POINT point)
{
    const auto link = link_under(point);
    if (!link) {
        return;
    }
    if (const auto* place = std::get_if<ScrollTarget>(&*link)) {
        scroll_to(0.0, page_.view->resolve(*place));
    } else if (const auto& url = std::get<std::wstring>(*link); is_safe_url(url)) {
        ::ShellExecuteW(window_, L"open", url.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    }
}

bool PreviewWindow::on_set_cursor() const
{
    POINT point{};
    ::GetCursorPos(&point);
    ::ScreenToClient(window_, &point);
    ::SetCursor(::LoadCursorW(nullptr, link_under(point) ? IDC_HAND : has_text() ? IDC_IBEAM : IDC_ARROW));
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
        if (page_.view) {
            page_.view->prepare(view);
            watch_view();
        }
        target_->BeginDraw();
        target_->SetTransform(D2D1::Matrix3x2F::Identity());
        target_->Clear(theme_[ThemeColor::background]);
        if (page_.view) {
            target_->SetTransform(D2D1::Matrix3x2F::Scale(view.scale, view.scale));
            const Highlights highlights{.selection = selection(),
                                        .matches = matches_,
                                        .match_length = query_.size(),
                                        .brackets = page_.brackets};
            page_.view->paint(*target_.Get(), view, highlights);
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
    case SearchBar::step: go_to_match(wparam != 0); return 0;
    case SearchBar::closed: close_search(); return 0;
    case OutlinePanel::chosen: go_to_entry(static_cast<std::size_t>(wparam)); return 0;
    case OutlinePanel::closed: close_outline(); return 0;
    case is_loaded: return page_.view ? 1 : 0;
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
        dpi_scale_ = static_cast<float>(::GetDpiForWindow(window_)) / 96.0F;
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
