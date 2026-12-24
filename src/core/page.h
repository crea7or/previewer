#pragma once
// A document and what the user did in it: place, zoom and selection. It knows nothing about windows,
// so all of it can be tested without one.

#include "core/document_view.h"
#include "core/win.h"

#include <cstddef>
#include <memory>
#include <optional>
#include <string>

namespace previewer {

// The part of the window that shows the document, in pixels.
struct Surface {
    SIZE size{};
    float dpi_scale = 1.0F;
};

class Page {
public:
    static constexpr float min_zoom = 0.25F;
    static constexpr float max_zoom = 8.0F;

    Page() = default;
    Page(std::unique_ptr<DocumentView> view, float zoom) noexcept;

    [[nodiscard]] DocumentView* view() const noexcept { return view_.get(); }  // null for an empty page

    // --- place and zoom; positions are those of the document ---

    [[nodiscard]] double x() const noexcept { return x_; }
    [[nodiscard]] double y() const noexcept { return y_; }
    [[nodiscard]] float zoom() const noexcept { return zoom_; }
    [[nodiscard]] float scale(const Surface& surface) const noexcept { return surface.dpi_scale * zoom_; }
    [[nodiscard]] Viewport viewport(const Surface& surface) const noexcept;

    void lay_out(const Surface& surface);

    // Stays inside the document and on whole pixels.
    void scroll_to(const Surface& surface, double x, double y);

    // Stays there while the document is still growing, until the next scroll_to().
    void scroll_to_end(const Surface& surface);

    // Keeps the place after the view has changed sizes. Returns true if something else is in view now.
    bool settle(const Surface& surface);

    // The height at the top that something else hides, without zoom. The page can go down that far.
    void set_covered(float height) noexcept { covered_ = height; }

    // Scrolls only as far as needed.
    void reveal(const Surface& surface, TextRange range);

    // Keeps the point of the document under the anchor in place. Returns false if nothing changes.
    bool set_zoom(const Surface& surface, float zoom, POINT anchor);

    [[nodiscard]] std::optional<LinkTarget> link_under(const Surface& surface, POINT point) const;

    // --- text and selection ---

    [[nodiscard]] bool has_text() const { return view_ && !view_->text().empty(); }
    [[nodiscard]] std::size_t position_under(const Surface& surface, POINT point) const;

    [[nodiscard]] TextRange selection() const noexcept;
    [[nodiscard]] std::size_t anchor() const noexcept { return anchor_; }
    [[nodiscard]] std::size_t caret() const noexcept { return caret_; }
    [[nodiscard]] const std::optional<BracketPair>& brackets() const noexcept { return brackets_; }

    // From the anchor to the caret, in either direction.
    void select(std::size_t anchor, std::size_t caret);
    [[nodiscard]] TextRange word_at(std::size_t position) const;

    // As it is copied, with Windows line breaks.
    [[nodiscard]] std::wstring selected_text() const;

private:
    void reveal_once(const Surface& surface, TextRange range);
    [[nodiscard]] double covered() const noexcept { return static_cast<double>(covered_ / zoom_); }

    std::unique_ptr<DocumentView> view_;
    double x_ = 0.0;
    double y_ = 0.0;  // negative if something covers the top
    float covered_ = 0.0F;
    bool at_end_ = false;  // scroll_to_end() was the last move
    float zoom_ = 1.0F;
    std::size_t anchor_ = 0;
    std::size_t caret_ = 0;
    std::optional<BracketPair> brackets_;  // next to the caret
};

}  // namespace previewer
