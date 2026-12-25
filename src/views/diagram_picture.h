#pragma once
// A drawing with its fonts and outlines, ready to be painted by the view of a diagram or of a document.

#include "core/document_view.h"
#include "core/graphics.h"
#include "diagram/drawing.h"

#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace previewer {

class DiagramPicture {
public:
    static constexpr float least_scale = 0.6F;  // wider diagrams are scrolled, so that the text can be read

    // Returns null if there is too much to draw.
    [[nodiscard]] static std::shared_ptr<const DiagramPicture> make(std::span<const Diagram> diagrams, const Graphics& graphics);

    DiagramPicture(Drawing drawing, const Graphics& graphics);

    [[nodiscard]] DrawingSize size() const noexcept { return drawing_.size; }
    [[nodiscard]] const Drawing& drawing() const noexcept { return drawing_; }

    // All labels, on lines of their own.
    [[nodiscard]] const std::wstring& text() const noexcept { return text_; }
    [[nodiscard]] std::size_t position_at(float x, float y) const;
    [[nodiscard]] DrawingBox locate(std::size_t position) const;

    // `origin` is where the upper left corner gets in the target. What is outside of `area`, in the
    // coordinates of the target, is left out. The highlights are for a text in which that of the picture starts
    // at `text_start`.
    void paint(ID2D1RenderTarget& target, const BrushSet& brushes, D2D1_POINT_2F origin, float scale,
               const D2D1_RECT_F& area, const Highlights& highlights, std::size_t text_start = 0) const;

private:
    struct Outline {
        ComPtr<ID2D1Geometry> geometry;  // of lines and polygons
        DrawingBox bounds;
    };

    [[nodiscard]] ComPtr<ID2D1Geometry> make_path(const DrawingShape& shape, ID2D1Factory& factory) const;
    void paint_shape(ID2D1RenderTarget& target, const BrushSet& brushes, std::size_t index) const;

    Drawing drawing_;
    std::vector<Outline> outlines_;                    // of the shapes
    std::vector<ComPtr<IDWriteTextLayout>> layouts_;   // of the labels
    std::vector<std::size_t> positions_;               // where they start in the text
    std::wstring text_;
    ComPtr<ID2D1StrokeStyle> dashes_;
};

}  // namespace previewer
