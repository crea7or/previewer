#pragma once
// A diagram as shapes and texts at their places, independent of the device.

#include "core/theme.h"
#include "diagram/diagram.h"

#include <functional>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace previewer {

struct DrawingPoint {
    float x = 0.0F;
    float y = 0.0F;
};

struct DrawingSize {
    float width = 0.0F;
    float height = 0.0F;
};

struct DrawingBox {
    float left = 0.0F;
    float top = 0.0F;
    float right = 0.0F;
    float bottom = 0.0F;

    [[nodiscard]] float width() const noexcept { return right - left; }
    [[nodiscard]] float height() const noexcept { return bottom - top; }
    [[nodiscard]] DrawingPoint center() const noexcept { return {(left + right) / 2.0F, (top + bottom) / 2.0F}; }
};

struct DrawingShape {
    enum class Kind : std::uint8_t { rectangle, ellipse, polygon, line };
    Kind kind = Kind::rectangle;
    DrawingBox box;                     // of rectangles and ellipses
    float radius = 0.0F;                // of the corners of rectangles and lines
    std::vector<DrawingPoint> points;   // of polygons and lines
    std::optional<ThemeColor> fill;
    std::optional<ThemeColor> stroke;
    float thickness = 1.0F;
    bool dashed = false;
};

enum class LabelStyle : std::uint8_t { normal, strong, minor, title };

struct DrawingLabel {
    std::wstring text;
    DrawingBox box;
    LabelStyle style = LabelStyle::normal;
    ThemeColor color = ThemeColor::text;
    bool centered = true;
    bool covers = false;  // hides the lines behind it
};

struct Drawing {
    DrawingSize size;
    std::vector<DrawingShape> shapes;  // from the back to the front
    std::vector<DrawingLabel> labels;  // in front of all shapes
    std::vector<std::size_t> starts;   // of each diagram: its first label
};

// The size of a text that has no more than this width.
using MeasureText = std::function<DrawingSize(std::wstring_view text, LabelStyle style, float max_width)>;

// All diagrams of a file below each other. Returns nothing if there would be too much to draw.
[[nodiscard]] std::optional<Drawing> lay_out_diagrams(std::span<const Diagram> diagrams, const MeasureText& measure);

}  // namespace previewer
