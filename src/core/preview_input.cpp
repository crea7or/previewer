// The part of PreviewWindow that answers the user: keyboard, mouse, commands, search and outline.

#include "core/desktop.h"
#include "core/preview_window.h"

#include <algorithm>
#include <cmath>
#include <optional>
#include <utility>

namespace previewer {
namespace {

constexpr double line_step = 20.0;    // DIPs per scroll line
constexpr float zoom_step = 1.1F;
constexpr std::size_t max_query_from_selection = 200;
constexpr UINT drag_interval = 30;  // milliseconds

// How far a page key goes. Two pages have a little in common, but less if few lines fit into the window.
[[nodiscard]] double page_step(float length) noexcept
{
    constexpr double overlap = 40.0;
    const auto page = static_cast<double>(length);
    return page - std::min(overlap, page / 4.0);
}

[[nodiscard]] bool is_down(int key) noexcept
{
    return ::GetKeyState(key) < 0;
}

}  // namespace

// --- keyboard ---------------------------------------------------------------

bool PreviewWindow::translate(const MSG& message)
{
    deliver_waiting_key();
    translated_key_.reset();
    if (message.hwnd == window_) {
        const bool is_done = translate_own(message);
        if (is_done) {
            translated_key_ = message;
        }
        return is_done;
    }
    const bool is_ours = (search_bar_ && search_bar_->owns(message.hwnd)) || (outline_ && outline_->owns(message.hwnd));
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
    // If the host dispatches it, it arrives before the posted message.
    waiting_key_ = message;
    ::PostMessageW(window_, deliver_key, 0, 0);
    return true;
}

void PreviewWindow::deliver_waiting_key()
{
    if (const auto message = std::exchange(waiting_key_, std::nullopt)) {
        ::TranslateMessage(&*message);
        ::DispatchMessageW(&*message);
    }
}

bool PreviewWindow::was_translated(UINT message, WPARAM wparam, LPARAM lparam) noexcept
{
    const bool is_same = translated_key_ && translated_key_->message == message && translated_key_->wParam == wparam &&
                         translated_key_->lParam == lparam && translated_key_->time == static_cast<DWORD>(::GetMessageTime());
    if (is_same) {
        translated_key_.reset();
    }
    return is_same;
}

bool PreviewWindow::translate_own(const MSG& message)
{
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

bool PreviewWindow::handle_key(UINT virtual_key)
{
    if (!page_.view() || is_down(VK_MENU)) {
        return false;
    }
    return run(command_for({.key = virtual_key, .control = is_down(VK_CONTROL), .shift = is_down(VK_SHIFT)}));
}

// --- scrolling --------------------------------------------------------------

void PreviewWindow::on_scroll_bar(int bar, UINT request)
{
    const bool vertical = bar == SB_VERT;
    const Viewport view = page_.viewport(surface_);
    const double page = page_step(vertical ? view.height : view.width);
    double position = vertical ? page_.y() : page_.x();
    switch (request) {
    case SB_LINEUP: position -= line_step; break;
    case SB_LINEDOWN: position += line_step; break;
    case SB_PAGEUP: position -= page; break;
    case SB_PAGEDOWN: position += page; break;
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
    vertical ? scroll_to(page_.x(), position) : scroll_to(position, page_.y());
}

void PreviewWindow::on_wheel(WPARAM wparam, LPARAM lparam, bool horizontal)
{
    const double notches = GET_WHEEL_DELTA_WPARAM(wparam) / static_cast<double>(WHEEL_DELTA);
    if (!horizontal && (GET_KEYSTATE_WPARAM(wparam) & MK_CONTROL) != 0) {
        POINT point{GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam)};
        ::ScreenToClient(window_, &point);
        set_zoom(page_.zoom() * std::pow(zoom_step, static_cast<float>(notches)), point);
        return;
    }
    UINT lines = 3;
    ::SystemParametersInfoW(SPI_GETWHEELSCROLLLINES, 0, &lines, 0);
    const Viewport view = page_.viewport(surface_);
    const bool sideways = horizontal || (GET_KEYSTATE_WPARAM(wparam) & MK_SHIFT) != 0;
    const double distance = lines == WHEEL_PAGESCROLL ? page_step(sideways ? view.width : view.height)
                                                      : lines * line_step / static_cast<double>(page_.zoom());
    if (horizontal) {
        scroll_to(page_.x() + notches * distance, page_.y());
    } else if (sideways) {
        scroll_to(page_.x() - notches * distance, page_.y());
    } else {
        scroll_to(page_.x(), page_.y() - notches * distance);
    }
}

// --- commands --------------------------------------------------------------

// Returns false if there is nothing to do, so that the host can have the key.
bool PreviewWindow::run(Command command)
{
    const double x = page_.x();
    const double y = page_.y();
    const double page = page_step(page_.viewport(surface_).height);
    const POINT origin{};
    switch (command) {
    case Command::none: return false;
    case Command::copy: return copy_selection();
    case Command::select_all: return select_all();
    case Command::find: return open_search({});
    case Command::next_match: return go_to_match(true);
    case Command::previous_match: return go_to_match(false);
    case Command::outline: return toggle_outline();
    case Command::source: return toggle_source();
    case Command::canvas: return toggle_canvas();
    case Command::switch_theme: return choose_theme(theme_.dark ? ThemeChoice::light : ThemeChoice::dark);
    case Command::windows_theme: return choose_theme(ThemeChoice::windows);
    case Command::light_theme: return choose_theme(ThemeChoice::light);
    case Command::dark_theme: return choose_theme(ThemeChoice::dark);
    case Command::zoom_in: set_zoom(page_.zoom() * zoom_step, origin); return true;
    case Command::zoom_out: set_zoom(page_.zoom() / zoom_step, origin); return true;
    case Command::zoom_reset: set_zoom(1.0F, origin); return true;
    case Command::line_up: scroll_to(x, y - line_step); return true;
    case Command::line_down: scroll_to(x, y + line_step); return true;
    case Command::line_left: scroll_to(x - line_step, y); return true;
    case Command::line_right: scroll_to(x + line_step, y); return true;
    case Command::page_up: scroll_to(x, y - page); return true;
    case Command::page_down: scroll_to(x, y + page); return true;
    case Command::to_start: scroll_to(0.0, 0.0); return true;
    case Command::to_end:
        page_.scroll_to_end(surface_);
        page_moved();
        return true;
    case Command::cancel: return cancel();
    }
    return false;
}

// For the commands in the menu.
CommandState PreviewWindow::state_of(Command command) const
{
    switch (command) {
    case Command::copy: return {.enabled = !page_.selection().empty()};
    case Command::select_all:
    case Command::find: return {.enabled = page_.has_text()};
    case Command::outline: return {.available = page_.view()->has_outline(), .checked = outline_ != nullptr};
    case Command::source: return {.available = make_source_ || other_.view(), .checked = showing_source_};
    case Command::canvas: return {.available = page_.view()->has_canvas(), .checked = dark_canvas_};
    case Command::windows_theme: return theme_state(ThemeChoice::windows);
    case Command::light_theme: return theme_state(ThemeChoice::light);
    case Command::dark_theme: return theme_state(ThemeChoice::dark);
    default: return {};
    }
}

CommandState PreviewWindow::theme_state(ThemeChoice choice) const
{
    return {.enabled = !system_uses_high_contrast(), .checked = theme_choice_ == choice};
}

// Closes one thing at a time.
bool PreviewWindow::cancel()
{
    if (search_bar_) {
        close_search();
    } else if (!page_.selection().empty()) {
        select(page_.caret(), page_.caret());
    } else if (outline_) {
        close_outline();
    } else {
        return false;
    }
    return true;
}

void PreviewWindow::on_context_menu(LPARAM position)
{
    if (!page_.view()) {
        return;
    }
    POINT point{GET_X_LPARAM(position), GET_Y_LPARAM(position)};
    if (point.x == -1 && point.y == -1) {  // opened with the keyboard
        point = POINT{};
        ::ClientToScreen(window_, &point);
    }
    const HWND window = window_;
    const Command command = choose_command(window, point, [this](Command item) { return state_of(item); });
    // The menu runs its own message loop, in which the host may have closed this preview.
    if (::IsWindow(window) == FALSE || ::GetWindowLongPtrW(window, GWLP_USERDATA) != reinterpret_cast<LONG_PTR>(this)) {
        return;
    }
    run(command);
}

// --- selection --------------------------------------------------------------

void PreviewWindow::select(std::size_t anchor, std::size_t caret)
{
    page_.select(anchor, caret);
    update_search_status();
    invalidate();
}

bool PreviewWindow::select_all()
{
    if (page_.has_text()) {
        select(0, page_.view()->text().size());
    }
    return page_.has_text();
}

bool PreviewWindow::copy_selection() const
{
    const std::wstring text = page_.selected_text();
    if (text.empty()) {
        return false;
    }
    copy_text(window_, text);
    return true;
}

void PreviewWindow::on_button_down(POINT point, bool extend)
{
    focus();
    if (!page_.view()) {
        return;
    }
    dragging_ = true;
    ::SetCapture(window_);
    ::SetTimer(window_, drag_timer, drag_interval, nullptr);
    const std::size_t position = page_.has_text() ? page_.position_under(surface_, point) : 0;
    select(extend ? page_.anchor() : position, position);
}

void PreviewWindow::on_double_click(POINT point)
{
    on_button_down(point, false);
    end_drag();  // or releasing the button would move the end of the selection
    if (!page_.has_text()) {
        return;
    }
    const TextRange word = page_.word_at(page_.caret());
    select(word.begin, word.end);
}

void PreviewWindow::drag_to(POINT point)
{
    if (!dragging_ || !page_.has_text()) {
        return;
    }
    point.x = std::clamp<LONG>(point.x, 0, std::max<LONG>(0, surface_.size.cx - 1));
    point.y = std::clamp<LONG>(point.y, 0, std::max<LONG>(0, surface_.size.cy - 1));
    if (const std::size_t position = page_.position_under(surface_, point); position != page_.caret()) {
        select(page_.anchor(), position);
    }
}

// The further the pointer is outside, the faster it goes.
void PreviewWindow::scroll_while_dragging()
{
    if (!dragging_ || !page_.has_text()) {
        return;
    }
    POINT point{};
    ::GetCursorPos(&point);
    ::ScreenToClient(window_, &point);
    const auto distance = [pixels = static_cast<double>(page_.scale(surface_))](LONG value, LONG size) {
        const LONG outside = value < 0 ? value : value >= size ? value - size + 1 : 0;
        return outside / pixels;
    };
    const double x = distance(point.x, surface_.size.cx);
    const double y = distance(point.y, surface_.size.cy);
    if (x != 0.0 || y != 0.0) {
        scroll_to(page_.x() + x, page_.y() + y);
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
    if (page_.selection().empty()) {
        on_click(point);
    }
}

// --- search ----------------------------------------------------------------

bool PreviewWindow::open_search(const std::wstring& query)
{
    if (!page_.has_text()) {
        return false;
    }
    const TextRange selected = page_.selection();
    std::wstring initial = query;
    if (initial.empty()) {
        const auto part = page_.view()->text().substr(selected.begin, selected.size());
        const bool usable = !part.empty() && part.size() <= max_query_from_selection &&
                            part.find(L'\n') == std::wstring_view::npos;
        initial = usable ? std::wstring{part} : search_.query();
    }
    search_origin_ = selected.begin;
    if (selected.empty()) {  // from the first line that can be seen
        const auto header = static_cast<double>(page_.view()->header_height());
        search_origin_ = page_.y() > 0.0 ? page_.view()->position_at(page_.x(), page_.y() + header) : 0;
        select(search_origin_, search_origin_);
    }
    if (!search_bar_) {
        search_bar_ = std::make_unique<SearchBar>(window_, theme_, surface_.dpi_scale);
        search_bar_->place(surface_.size, surface_.dpi_scale);
        page_.set_covered(SearchBar::bottom);
    }
    search_bar_->set_query(initial);
    search_bar_->focus();
    if (query.empty() && !initial.empty()) {
        on_query_changed();
    } else {
        find_matches();
    }
    return true;
}

void PreviewWindow::close_search()
{
    search_bar_.reset();
    search_.clear_matches();
    if (page_.view()) {
        page_.set_covered(0.0F);
        scroll_to(page_.x(), page_.y());
    }
    focus();
    invalidate();
}

void PreviewWindow::find_matches()
{
    search_.find(page_.view()->text(), search_bar_->query());
    update_search_status();
    invalidate();
}

void PreviewWindow::on_query_changed()
{
    find_matches();
    if (search_.matches().empty()) {
        select(search_origin_, search_origin_);
    } else {
        show_match(search_.from(search_origin_));
    }
}

bool PreviewWindow::go_to_match(bool forward)
{
    if (!page_.has_text()) {
        return false;
    }
    if (!search_bar_) {
        const std::wstring query = search_.query();
        if (!open_search(query) || query.empty()) {
            return true;  // the user must type something first
        }
    }
    if (!search_.matches().empty()) {
        const TextRange selected = page_.selection();
        const TextRange match = forward ? search_.from(selected.end) : search_.before(selected.begin);
        show_match(match);
        search_origin_ = match.begin;
    }
    return true;
}

void PreviewWindow::show_match(TextRange match)
{
    select(match.begin, match.end);
    page_.reveal(surface_, match);
    page_moved();
}

void PreviewWindow::update_search_status()
{
    if (search_bar_) {
        search_bar_->set_status(search_.status(page_.selection()));
    }
}

// --- outline ---------------------------------------------------------------

bool PreviewWindow::toggle_outline()
{
    if (outline_) {
        close_outline();
        return true;
    }
    if (!page_.view() || !page_.view()->has_outline()) {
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
    entries_ = page_.view()->outline();
    outline_->set_entries(entries_);
}

void PreviewWindow::go_to_entry(std::size_t index)
{
    if (page_.view() && index < entries_.size()) {
        const double y = page_.view()->resolve(entries_[index].target);
        scroll_to(0.0, y - static_cast<double>(page_.view()->header_height()));
    }
}

// --- links -----------------------------------------------------------------

void PreviewWindow::on_click(POINT point)
{
    const auto link = page_.link_under(surface_, point);
    if (!link) {
        return;
    }
    if (const auto* place = std::get_if<ScrollTarget>(&*link)) {
        scroll_to(0.0, page_.view()->resolve(*place));
    } else {
        open_link(window_, std::get<std::wstring>(*link));
    }
}

bool PreviewWindow::on_set_cursor() const
{
    POINT point{};
    ::GetCursorPos(&point);
    ::ScreenToClient(window_, &point);
    ::SetCursor(::LoadCursorW(nullptr, page_.link_under(surface_, point) ? IDC_HAND : page_.has_text() ? IDC_IBEAM : IDC_ARROW));
    return true;
}

}  // namespace previewer
