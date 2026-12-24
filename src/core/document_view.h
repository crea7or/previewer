#pragma once
// Interface between the preview window and a document format.
//
// Coordinates are DIPs at zoom 1. Document positions are doubles because long
// files exceed the exact range of float. A view paints relative to the
// viewport's top-left corner; the window only sets a scale transform.

#include "core/theme.h"
#include "core/win.h"

#include <chrono>
#include <cstddef>
#include <optional>
#include <string>
#include <variant>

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

    // True if the layout width shrinks as the user zooms in (text that wraps).
    [[nodiscard]] virtual bool reflows_on_zoom() const noexcept { return false; }

    // Size known so far; an estimate until the layout is complete.
    [[nodiscard]] virtual DocumentSize size() const noexcept = 0;

    // Makes sure everything above `bottom` is laid out.
    virtual void lay_out_to([[maybe_unused]] double bottom) {}

    // Goes on with an unfinished layout until the deadline. Returns true if work remains.
    virtual bool continue_layout([[maybe_unused]] std::chrono::steady_clock::time_point deadline) { return false; }

    // Creates what the next paint needs. The only place where painting may allocate.
    virtual void prepare(const Viewport& viewport) = 0;
    virtual void paint(ID2D1RenderTarget& target, const Viewport& viewport) const = 0;

    [[nodiscard]] virtual std::optional<LinkTarget> link_at([[maybe_unused]] double x, [[maybe_unused]] double y) const
    {
        return std::nullopt;
    }

    // Vertical position of a link target from link_at().
    virtual double resolve([[maybe_unused]] ScrollTarget target) { return 0.0; }

    // Returns true if the key changed the view and it must be repainted.
    virtual bool on_key([[maybe_unused]] UINT virtual_key) { return false; }
};

}  // namespace previewer
