#include "core/page.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <utility>

namespace previewer {

Page::Page(std::unique_ptr<DocumentView> view, float zoom) noexcept
    : view_{std::move(view)}, zoom_{std::clamp(zoom, min_zoom, max_zoom)}
{
}

// --- place and zoom --------------------------------------------------------

Viewport Page::viewport(const Surface& surface) const noexcept
{
    const float pixels = scale(surface);
    return Viewport{x_, y_, static_cast<float>(surface.size.cx) / pixels, static_cast<float>(surface.size.cy) / pixels,
                    pixels};
}

void Page::lay_out(const Surface& surface)
{
    const float factor = view_->reflows_on_zoom() ? scale(surface) : surface.dpi_scale;
    const double y = view_->layout(static_cast<float>(surface.size.cx) / factor,
                                   static_cast<float>(surface.size.cy) / factor, y_);
    at_end_ ? scroll_to_end(surface) : scroll_to(surface, x_, y);
}

void Page::scroll_to_end(const Surface& surface)
{
    scroll_to(surface, x_, std::numeric_limits<double>::max());
    at_end_ = true;
}

bool Page::settle(const Surface& surface)
{
    const double settled = view_->settle(y_);
    if (at_end_) {
        scroll_to_end(surface);
    } else {
        // Not on whole pixels: rounding again and again would let the page drift away.
        const Viewport view = viewport(surface);
        const double last = view_->size().height - static_cast<double>(view.height);
        y_ = std::clamp(settled, -covered(), std::max(0.0, last));
    }
    return y_ != settled;
}

void Page::scroll_to(const Surface& surface, double x, double y)
{
    at_end_ = false;
    const Viewport view = viewport(surface);
    y = view_->lay_out_at(y, view.height);
    const DocumentSize size = view_->size();
    const auto clamp_and_snap = [pixels = static_cast<double>(view.scale)](double value, double first, double last) {
        return std::round(std::clamp(value, first, std::max(0.0, last)) * pixels) / pixels;
    };
    x_ = clamp_and_snap(x, 0.0, size.width - static_cast<double>(view.width));
    y_ = clamp_and_snap(y, -covered(), size.height - static_cast<double>(view.height));
}

void Page::reveal(const Surface& surface, TextRange range)
{
    view_->show_part(range);
    // The first place can be an estimate. It is exact as soon as that part has been in view.
    constexpr int attempts = 3;
    for (int i = 0; i < attempts; ++i) {
        const double x = x_;
        const double y = y_;
        reveal_once(surface, range);
        if (x_ == x && y_ == y) {
            break;
        }
    }
}

void Page::reveal_once(const Surface& surface, TextRange range)
{
    const DocumentRect place = view_->locate(range.begin);
    const DocumentRect end = view_->locate(range.end);
    const Viewport view = viewport(surface);
    const double width = static_cast<double>(view.width);
    const double height = static_cast<double>(view.height);
    const double top = std::max(static_cast<double>(view_->header_height()), covered());
    constexpr double left_side = 80.0;  // room for the line numbers
    constexpr double right_side = 16.0;
    const double right = std::max(place.x, end.x) + right_side;  // a wrapped match can end further left

    double y = y_;
    if (place.y < y + top || place.y + static_cast<double>(place.height) > view.bottom()) {
        y = place.y - std::max(height / 3.0, top);
    }
    double x = x_;
    if (place.x < x + std::min(left_side, width / 4.0) || right > x + width) {
        x = right <= width ? 0.0 : place.x - width / 2.0;
    }
    scroll_to(surface, x, y);
}

bool Page::set_zoom(const Surface& surface, float zoom, POINT anchor)
{
    zoom = std::clamp(zoom, min_zoom, max_zoom);
    if (zoom == zoom_ || !view_) {
        return false;
    }
    const double old_scale = static_cast<double>(scale(surface));
    const double x = x_ + anchor.x / old_scale;
    const double y = y_ + anchor.y / old_scale;
    zoom_ = zoom;
    if (view_->reflows_on_zoom()) {
        if (surface.size.cx > 0 && surface.size.cy > 0) {
            lay_out(surface);
        }
    } else {
        const double new_scale = static_cast<double>(scale(surface));
        scroll_to(surface, x - anchor.x / new_scale, y - anchor.y / new_scale);
    }
    return true;
}

std::optional<LinkTarget> Page::link_under(const Surface& surface, POINT point) const
{
    if (!view_) {
        return std::nullopt;
    }
    const double pixels = static_cast<double>(scale(surface));
    return view_->link_at(x_ + point.x / pixels, y_ + point.y / pixels);
}

// --- text and selection ----------------------------------------------------

std::size_t Page::position_under(const Surface& surface, POINT point) const
{
    const double pixels = static_cast<double>(scale(surface));
    const double y = point.y / pixels;
    const bool on_header = y_ > 0.0 && y < static_cast<double>(view_->header_height());
    return view_->position_at(x_ + point.x / pixels, on_header ? y : y_ + y);
}

TextRange Page::selection() const noexcept
{
    return {std::min(anchor_, caret_), std::max(anchor_, caret_)};
}

void Page::select(std::size_t anchor, std::size_t caret)
{
    anchor_ = anchor;
    caret_ = caret;
    brackets_ = anchor == caret && has_text() ? view_->brackets_at(caret) : std::nullopt;
}

TextRange Page::word_at(std::size_t position) const
{
    const auto text = view_->text();
    const auto is_word = [&text](std::size_t index) {
        return ::IsCharAlphaNumericW(text[index]) || text[index] == L'_';
    };
    TextRange word{position, position};
    while (word.begin > 0 && is_word(word.begin - 1)) {
        --word.begin;
    }
    while (word.end < text.size() && is_word(word.end)) {
        ++word.end;
    }
    return word;
}

std::wstring Page::selected_text() const
{
    std::wstring copy;
    if (!view_ || selection().empty()) {
        return copy;
    }
    const auto part = view_->text().substr(selection().begin, selection().size());
    copy.reserve(part.size() + static_cast<std::size_t>(std::ranges::count(part, L'\n')));
    for (const wchar_t ch : part) {
        if (ch == L'\n') {
            copy += L'\r';
        }
        copy += ch;
    }
    return copy;
}

}  // namespace previewer
