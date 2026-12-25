#include "views/diagram_picture.h"

#include "core/error.h"
#include "views/highlights.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <functional>
#include <iterator>
#include <map>
#include <tuple>
#include <utility>

namespace previewer {
namespace {

struct Font {
    float size;
    DWRITE_FONT_WEIGHT weight;
};
// In the order of LabelStyle.
constexpr std::array<Font, 4> fonts{{{13.0F, DWRITE_FONT_WEIGHT_NORMAL}, {13.0F, DWRITE_FONT_WEIGHT_SEMI_BOLD},
                                     {12.0F, DWRITE_FONT_WEIGHT_NORMAL}, {18.0F, DWRITE_FONT_WEIGHT_SEMI_BOLD}}};
using Formats = std::array<ComPtr<IDWriteTextFormat>, fonts.size()>;

[[nodiscard]] Formats make_formats(const Graphics& graphics)
{
    Formats formats;
    std::ranges::transform(fonts, formats.begin(),
                           [&graphics](const Font& font) { return graphics.make_format(L"Segoe UI", font.size, font.weight); });
    return formats;
}

[[nodiscard]] IDWriteTextFormat& format_of(const Formats& formats, LabelStyle style) noexcept
{
    return *formats[static_cast<std::size_t>(style)].Get();
}

[[nodiscard]] D2D1_POINT_2F to_d2d(DrawingPoint point) noexcept { return D2D1::Point2F(point.x, point.y); }
[[nodiscard]] D2D1_RECT_F to_d2d(const DrawingBox& box) noexcept
{
    return D2D1::RectF(box.left, box.top, box.right, box.bottom);
}

// A point on the way from `from` to `to`, at most half of the way.
[[nodiscard]] DrawingPoint on_the_way(DrawingPoint from, DrawingPoint to, float distance) noexcept
{
    const float length = std::hypot(to.x - from.x, to.y - from.y);
    const float part = length > 0.0F ? std::min(0.5F, distance / length) : 0.0F;
    return {from.x + (to.x - from.x) * part, from.y + (to.y - from.y) * part};
}

[[nodiscard]] DrawingBox bounds_of(const DrawingShape& shape) noexcept
{
    if (shape.points.empty()) {
        return shape.box;
    }
    const auto [left, right] = std::ranges::minmax(shape.points, {}, &DrawingPoint::x);
    const auto [top, bottom] = std::ranges::minmax(shape.points, {}, &DrawingPoint::y);
    return {left.x, top.y, right.x, bottom.y};
}

}  // namespace

std::shared_ptr<const DiagramPicture> DiagramPicture::make(std::span<const Diagram> diagrams, const Graphics& graphics)
{
    const Formats formats = make_formats(graphics);
    // The layout asks several times for the same text.
    std::map<std::tuple<LabelStyle, float, std::wstring>, DrawingSize, std::less<>> known;
    const auto measure = [&](std::wstring_view text, LabelStyle style, float max_width) {
        const auto place = known.lower_bound(std::tuple{style, max_width, text});
        if (place != known.end() && place->first == std::tuple{style, max_width, text}) {
            return place->second;
        }
        const auto metrics = metrics_of(*graphics.make_layout(text, format_of(formats, style), max_width).Get());
        // Rounded up, or the text could wrap again at exactly its own width.
        const DrawingSize size{std::ceil(metrics.width) + 1.0F, std::ceil(metrics.height)};
        known.emplace_hint(place, std::tuple{style, max_width, std::wstring{text}}, size);
        return size;
    };
    auto drawing = lay_out_diagrams(diagrams, measure);
    return drawing ? std::make_shared<const DiagramPicture>(std::move(*drawing), graphics) : nullptr;
}

DiagramPicture::DiagramPicture(Drawing drawing, const Graphics& graphics) : drawing_{std::move(drawing)}
{
    const Formats formats = make_formats(graphics);
    outlines_.reserve(drawing_.shapes.size());
    for (const DrawingShape& shape : drawing_.shapes) {
        outlines_.push_back({shape.points.empty() ? nullptr : make_path(shape, graphics.d2d()), bounds_of(shape)});
    }
    layouts_.reserve(drawing_.labels.size());
    for (const DrawingLabel& label : drawing_.labels) {
        auto layout = graphics.make_layout(label.text, format_of(formats, label.style), std::max(label.box.width(), 1.0F));
        if (label.centered) {
            check(layout->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER));
        }
        layouts_.push_back(std::move(layout));
        text_ += positions_.empty() ? L"" : L"\n";
        positions_.push_back(text_.size());
        text_ += label.text;
    }
    constexpr std::array<float, 2> lengths{5.0F, 4.0F};
    check(graphics.d2d().CreateStrokeStyle(
        D2D1::StrokeStyleProperties(D2D1_CAP_STYLE_FLAT, D2D1_CAP_STYLE_FLAT, D2D1_CAP_STYLE_FLAT, D2D1_LINE_JOIN_MITER, 10.0F,
                                    D2D1_DASH_STYLE_CUSTOM),
        lengths.data(), static_cast<UINT32>(lengths.size()), &dashes_));
}

ComPtr<ID2D1Geometry> DiagramPicture::make_path(const DrawingShape& shape, ID2D1Factory& factory) const
{
    ComPtr<ID2D1PathGeometry> path;
    check(factory.CreatePathGeometry(&path));
    ComPtr<ID2D1GeometrySink> sink;
    check(path->Open(&sink));
    const auto& points = shape.points;
    const bool is_closed = shape.kind == DrawingShape::Kind::polygon;
    sink->BeginFigure(to_d2d(points.front()), is_closed ? D2D1_FIGURE_BEGIN_FILLED : D2D1_FIGURE_BEGIN_HOLLOW);
    for (std::size_t i = 1; i < points.size(); ++i) {
        if (shape.radius > 0.0F && i + 1 < points.size()) {
            sink->AddLine(to_d2d(on_the_way(points[i], points[i - 1], shape.radius)));
            sink->AddQuadraticBezier(
                D2D1::QuadraticBezierSegment(to_d2d(points[i]), to_d2d(on_the_way(points[i], points[i + 1], shape.radius))));
        } else {
            sink->AddLine(to_d2d(points[i]));
        }
    }
    sink->EndFigure(is_closed ? D2D1_FIGURE_END_CLOSED : D2D1_FIGURE_END_OPEN);
    check(sink->Close());
    return path;
}

std::size_t DiagramPicture::position_at(float x, float y) const
{
    std::size_t nearest = 0;
    float least = std::numeric_limits<float>::max();
    for (std::size_t i = 0; i < drawing_.labels.size(); ++i) {
        const DrawingBox& box = drawing_.labels[i].box;
        const float distance = std::hypot(std::max({box.left - x, 0.0F, x - box.right}), std::max({box.top - y, 0.0F, y - box.bottom}));
        if (distance < least) {
            least = distance;
            nearest = i;
        }
    }
    if (layouts_.empty()) {
        return 0;
    }
    const DrawingLabel& label = drawing_.labels[nearest];
    return positions_[nearest] + std::min(offset_at(*layouts_[nearest].Get(), x - label.box.left, y - label.box.top), label.text.size());
}

DrawingBox DiagramPicture::locate(std::size_t position) const
{
    if (positions_.empty()) {
        return {};
    }
    const auto index = static_cast<std::size_t>(std::prev(std::ranges::upper_bound(positions_, position)) - positions_.begin());
    float x = 0.0F;
    float y = 0.0F;
    DWRITE_HIT_TEST_METRICS hit{};
    check(layouts_[index]->HitTestTextPosition(static_cast<UINT32>(position - positions_[index]), FALSE, &x, &y, &hit));
    const DrawingBox& box = drawing_.labels[index].box;
    return {box.left + x, box.top + y, box.left + x + hit.width, box.top + y + hit.height};
}

void DiagramPicture::paint(ID2D1RenderTarget& target, const BrushSet& brushes, D2D1_POINT_2F origin, float scale,
                           const D2D1_RECT_F& area, const Highlights& highlights, std::size_t text_start) const
{
    D2D1_MATRIX_3X2_F before{};
    target.GetTransform(&before);
    target.SetTransform(D2D1::Matrix3x2F::Scale(scale, scale) * D2D1::Matrix3x2F::Translation(origin.x, origin.y) *
                        *D2D1::Matrix3x2F::ReinterpretBaseType(&before));
    constexpr float outside = 3.0F;  // of the thickness of lines
    const DrawingBox shown{(area.left - origin.x) / scale - outside, (area.top - origin.y) / scale - outside,
                           (area.right - origin.x) / scale + outside, (area.bottom - origin.y) / scale + outside};
    const auto is_shown = [&shown](const DrawingBox& box) {
        return box.right >= shown.left && box.left <= shown.right && box.bottom >= shown.top && box.top <= shown.bottom;
    };
    for (std::size_t i = 0; i < outlines_.size(); ++i) {
        if (is_shown(outlines_[i].bounds)) {
            paint_shape(target, brushes, i);
        }
    }
    for (std::size_t i = 0; i < layouts_.size(); ++i) {
        const DrawingLabel& label = drawing_.labels[i];
        if (!is_shown(label.box)) {
            continue;
        }
        if (label.covers) {
            target.FillRectangle(D2D1::RectF(label.box.left - 2.0F, label.box.top, label.box.right + 2.0F, label.box.bottom),
                                 brushes[ThemeColor::background]);
        }
        const D2D1_POINT_2F place = D2D1::Point2F(label.box.left, label.box.top);
        const std::size_t start = text_start + positions_[i];
        paint_highlights(target, brushes, highlights, *layouts_[i].Get(), TextRange{start, start + label.text.size()}, place);
        target.DrawTextLayout(place, layouts_[i].Get(), brushes[label.color], D2D1_DRAW_TEXT_OPTIONS_ENABLE_COLOR_FONT);
    }
    target.SetTransform(before);
}

void DiagramPicture::paint_shape(ID2D1RenderTarget& target, const BrushSet& brushes, std::size_t index) const
{
    const DrawingShape& shape = drawing_.shapes[index];
    ID2D1StrokeStyle* const style = shape.dashed ? dashes_.Get() : nullptr;
    ID2D1SolidColorBrush* const fill = shape.fill ? brushes[*shape.fill] : nullptr;
    ID2D1SolidColorBrush* const stroke = shape.stroke ? brushes[*shape.stroke] : nullptr;
    switch (shape.kind) {
    case DrawingShape::Kind::rectangle: {
        const auto box = D2D1::RoundedRect(to_d2d(shape.box), shape.radius, shape.radius);
        if (fill != nullptr) {
            target.FillRoundedRectangle(box, fill);
        }
        if (stroke != nullptr) {
            target.DrawRoundedRectangle(box, stroke, shape.thickness, style);
        }
        break;
    }
    case DrawingShape::Kind::ellipse: {
        const auto ellipse = D2D1::Ellipse(to_d2d(shape.box.center()), shape.box.width() / 2.0F, shape.box.height() / 2.0F);
        if (fill != nullptr) {
            target.FillEllipse(ellipse, fill);
        }
        if (stroke != nullptr) {
            target.DrawEllipse(ellipse, stroke, shape.thickness, style);
        }
        break;
    }
    case DrawingShape::Kind::polygon:
    case DrawingShape::Kind::line:
        if (fill != nullptr) {
            target.FillGeometry(outlines_[index].geometry.Get(), fill);
        }
        if (stroke != nullptr) {
            target.DrawGeometry(outlines_[index].geometry.Get(), stroke, shape.thickness, style);
        }
        break;
    }
}

}  // namespace previewer
