#pragma once
// Interface between the preview window and a document format.
//
// Coordinates are DIPs at zoom 1. Document positions are doubles because long
// files exceed the exact range of float. A view paints relative to the
// viewport's top-left corner; the window only sets a scale transform.

#include "core/theme.h"
#include "core/win.h"

#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace previewer {

struct DocumentSize {
    double width = 0.0;
    double height = 0.0;
};

struct Viewport {
    double x = 0.0;
    double y = 0.0;
    float width = 0.0F;
    float height = 0.0F;
    float scale = 1.0F;  // device pixels per DIP, zoom included

    [[nodiscard]] double bottom() const noexcept { return y + static_cast<double>(height); }
};

// A place in the document, such as a heading. The view turns it into a position.
struct ScrollTarget {
    std::size_t place = 0;
};
using LinkTarget = std::variant<std::wstring, ScrollTarget>;  // or a URL

// A heading or definition in the document.
struct OutlineEntry {
    std::wstring title;  // at most 200 characters
    int level = 0;       // 0 for the outermost
    ScrollTarget target;
};

// Part of DocumentView::text().
struct TextRange {
    std::size_t begin = 0;
    std::size_t end = 0;

    [[nodiscard]] bool empty() const noexcept { return begin >= end; }
    [[nodiscard]] std::size_t size() const noexcept { return empty() ? 0 : end - begin; }
    friend bool operator==(const TextRange&, const TextRange&) = default;
};

using BracketPair = std::array<std::size_t, 2>;  // offsets in DocumentView::text()

// What to mark in the text. A match that is also the selection is the current one.
struct Highlights {
    TextRange selection;
    std::span<const std::uint32_t> matches;  // where they start, in ascending order
    std::size_t match_length = 0;
    std::optional<BracketPair> brackets;
};

struct DocumentRect {
    double x = 0.0;
    double y = 0.0;
    float width = 0.0F;
    float height = 0.0F;
};

class DocumentView {
public:
    DocumentView() = default;
    virtual ~DocumentView() = default;
    DocumentView(const DocumentView&) = delete;
    DocumentView& operator=(const DocumentView&) = delete;
    DocumentView(DocumentView&&) = delete;
    DocumentView& operator=(DocumentView&&) = delete;

    // Gives the view its device. Called again after device loss or a theme change;
    // anything made with the previous one must be dropped.
    virtual void attach_device(ID2D1RenderTarget& target, const BrushSet& brushes, const Theme& theme) = 0;
    virtual void detach_device() noexcept = 0;

    // Fits the document to the viewport size. Returns the vertical position that
    // keeps the content now at `y` at the top.
    virtual double layout(float width, float height, double y) = 0;

    // Height of the first rows if they stay in view when the rest is scrolled up. For position_at() and
    // locate() they are always at the top of the document.
    [[nodiscard]] virtual float header_height() const noexcept { return 0.0F; }

    // True if the layout width shrinks as the user zooms in (text that wraps).
    [[nodiscard]] virtual bool reflows_on_zoom() const noexcept { return false; }

    // An estimate until the layout is complete.
    [[nodiscard]] virtual DocumentSize size() const noexcept = 0;

    // Lays out the part that a viewport at `y` shows, and only that. Returns the position to show, which is
    // another one at the end of the document. A position behind the end means the end.
    virtual double lay_out_at(double y, [[maybe_unused]] float height) { return y; }

    // Places move when estimates above them are replaced: by continue_layout(), and by poll() if it returns
    // `resized`. Returns where the content is now that was at `y` before.
    [[nodiscard]] virtual double settle(double y) { return y; }

    // Goes on with an unfinished layout until the deadline. Returns true if work remains.
    virtual bool continue_layout([[maybe_unused]] std::chrono::steady_clock::time_point deadline) { return false; }

    // Creates what the next paint needs. The only place where painting may allocate.
    virtual void prepare(const Viewport& viewport) = 0;
    virtual void paint(ID2D1RenderTarget& target, const Viewport& viewport, const Highlights& highlights) const = 0;

    // For views that finish drawing after prepare(). While one is busy, the window calls
    // poll() from time to time. A view that has failed stays busy.
    enum class Progress { none, changed, resized, failed };  // resized: call settle()
    [[nodiscard]] virtual bool is_busy() const noexcept { return false; }
    virtual Progress poll() { return Progress::none; }

    // The text that can be selected, copied and searched, with '\n' between lines. Empty if there is none.
    [[nodiscard]] virtual std::wstring_view text() { return {}; }

    // Offset in text() nearest to a point of the document.
    [[nodiscard]] virtual std::size_t position_at([[maybe_unused]] double x, [[maybe_unused]] double y) { return 0; }

    // The bracket before or after a position, and the one that belongs to it.
    [[nodiscard]] virtual std::optional<BracketPair> brackets_at([[maybe_unused]] std::size_t position)
    {
        return std::nullopt;
    }

    // The user goes to this text. A view that cuts long texts shows the part with it.
    virtual void show_part([[maybe_unused]] TextRange range) {}

    // Where the character at an offset is shown. An estimate if that part is not laid out yet.
    [[nodiscard]] virtual DocumentRect locate([[maybe_unused]] std::size_t position) { return {}; }

    [[nodiscard]] virtual std::optional<LinkTarget> link_at([[maybe_unused]] double x, [[maybe_unused]] double y) const
    {
        return std::nullopt;
    }

    // Whether outline() makes sense for this kind of document. It can still be empty.
    [[nodiscard]] virtual bool has_outline() const noexcept { return false; }
    [[nodiscard]] virtual std::vector<OutlineEntry> outline() { return {}; }

    // Vertical position of a target from link_at() or outline(). Right for lay_out_at(), else an estimate.
    virtual double resolve([[maybe_unused]] ScrollTarget target) { return 0.0; }

    // Pictures show a pattern through their transparent parts. It can be light or dark, for white or black artwork.
    [[nodiscard]] virtual bool has_canvas() const noexcept { return false; }
    virtual void set_dark_canvas([[maybe_unused]] bool dark) {}
};

// A document ready to show.
struct Preview {
    std::unique_ptr<DocumentView> view;
    std::function<std::unique_ptr<DocumentView>()> make_source;  // empty if `view` already is the source
};

}  // namespace previewer
