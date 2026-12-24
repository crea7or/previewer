#include "diagram/drawing.h"

#include "diagram/diagram_text.h"
#include "diagram/drawing_parts.h"

#include <algorithm>
#include <cmath>
#include <iterator>
#include <numbers>

namespace previewer {
namespace detail {

DrawingShape rectangle(const DrawingBox& box, std::optional<ThemeColor> fill, std::optional<ThemeColor> stroke, float radius)
{
    return DrawingShape{.kind = DrawingShape::Kind::rectangle, .box = box, .radius = radius, .fill = fill, .stroke = stroke};
}

DrawingShape ellipse(const DrawingBox& box, std::optional<ThemeColor> fill, std::optional<ThemeColor> stroke)
{
    return DrawingShape{.kind = DrawingShape::Kind::ellipse, .box = box, .fill = fill, .stroke = stroke};
}

DrawingShape polygon(std::vector<DrawingPoint> points, std::optional<ThemeColor> fill, std::optional<ThemeColor> stroke)
{
    return DrawingShape{.kind = DrawingShape::Kind::polygon, .points = std::move(points), .fill = fill, .stroke = stroke};
}

DrawingShape line(std::vector<DrawingPoint> points, ThemeColor color, bool dashed)
{
    return DrawingShape{.kind = DrawingShape::Kind::line, .points = std::move(points), .stroke = color, .dashed = dashed};
}

void add_head(std::vector<DrawingShape>& shapes, ArrowHead head, DrawingPoint from, DrawingPoint tip, ThemeColor color)
{
    const float length = std::hypot(tip.x - from.x, tip.y - from.y);
    if (head == ArrowHead::none || length < 0.01F) {
        return;
    }
    const DrawingPoint along{(tip.x - from.x) / length, (tip.y - from.y) / length};
    // Back from the tip and to the side.
    const auto at = [&](float back, float side) {
        return DrawingPoint{tip.x - along.x * back - along.y * side, tip.y - along.y * back + along.x * side};
    };
    constexpr auto paper = ThemeColor::background;
    switch (head) {
    case ArrowHead::none: break;
    case ArrowHead::filled: shapes.push_back(polygon({tip, at(9.0F, 4.0F), at(9.0F, -4.0F)}, color, std::nullopt)); break;
    case ArrowHead::open: shapes.push_back(line({at(9.0F, 4.5F), tip, at(9.0F, -4.5F)}, color)); break;
    case ArrowHead::cross:
        shapes.push_back(line({at(10.0F, 4.5F), at(1.0F, -4.5F)}, color));
        shapes.push_back(line({at(10.0F, -4.5F), at(1.0F, 4.5F)}, color));
        break;
    case ArrowHead::circle: {
        const DrawingPoint middle = at(4.0F, 0.0F);
        shapes.push_back(ellipse({middle.x - 4.0F, middle.y - 4.0F, middle.x + 4.0F, middle.y + 4.0F}, paper, color));
        break;
    }
    case ArrowHead::triangle: shapes.push_back(polygon({tip, at(13.0F, 7.0F), at(13.0F, -7.0F)}, paper, color)); break;
    case ArrowHead::diamond:
    case ArrowHead::filled_diamond:
        shapes.push_back(polygon({tip, at(8.0F, 4.5F), at(16.0F, 0.0F), at(8.0F, -4.5F)},
                                 head == ArrowHead::diamond ? paper : color, color));
        break;
    }
}

void add_note(std::vector<DrawingShape>& shapes, const DrawingBox& box)
{
    constexpr float fold = 8.0F;
    shapes.push_back(polygon({{box.left, box.top}, {box.right - fold, box.top}, {box.right, box.top + fold},
                              {box.right, box.bottom}, {box.left, box.bottom}},
                             ThemeColor::code_background, ThemeColor::warning));
    shapes.push_back(line({{box.right - fold, box.top}, {box.right - fold, box.top + fold}, {box.right, box.top + fold}},
                          ThemeColor::warning));
}

void add_actor(std::vector<DrawingShape>& shapes, DrawingPoint top)
{
    constexpr auto color = ThemeColor::link;
    const float x = top.x;
    const float y = top.y;
    shapes.push_back(ellipse({x - 6.0F, y + 1.0F, x + 6.0F, y + 13.0F}, ThemeColor::background, color));
    shapes.push_back(line({{x, y + 13.0F}, {x, y + 29.0F}}, color));
    shapes.push_back(line({{x - 12.0F, y + 19.0F}, {x + 12.0F, y + 19.0F}}, color));
    shapes.push_back(line({{x - 10.0F, y + 43.0F}, {x, y + 29.0F}, {x + 10.0F, y + 43.0F}}, color));
}

void add_cylinder(std::vector<DrawingShape>& shapes, const DrawingBox& box)
{
    constexpr int steps = 12;
    const DrawingPoint middle = box.center();
    const auto arc = [&](float y, float direction, std::vector<DrawingPoint>& points) {
        for (int i = 0; i <= steps; ++i) {
            const float angle = std::numbers::pi_v<float> * static_cast<float>(i) / static_cast<float>(steps);
            points.push_back({middle.x + direction * std::cos(angle) * box.width() / 2.0F,
                              y + direction * std::sin(angle) * cylinder_lid});
        }
    };
    std::vector<DrawingPoint> body;
    arc(box.top + cylinder_lid, -1.0F, body);   // the upper edge, from left to right
    arc(box.bottom - cylinder_lid, 1.0F, body);  // the lower edge, back
    shapes.push_back(polygon(std::move(body), ThemeColor::code_background, ThemeColor::link));
    std::vector<DrawingPoint> front;
    arc(box.top + cylinder_lid, 1.0F, front);
    shapes.push_back(line(std::move(front), ThemeColor::link));
}

void move(Drawing& drawing, float x, float y)
{
    const auto move_box = [x, y](DrawingBox& box) {
        box = {box.left + x, box.top + y, box.right + x, box.bottom + y};
    };
    for (DrawingShape& shape : drawing.shapes) {
        move_box(shape.box);
        for (DrawingPoint& point : shape.points) {
            point = {point.x + x, point.y + y};
        }
    }
    for (DrawingLabel& label : drawing.labels) {
        move_box(label.box);
    }
}

void fit(Drawing& drawing)
{
    DrawingBox bounds{1e9F, 1e9F, -1e9F, -1e9F};
    const auto include = [&bounds](float left, float top, float right, float bottom) {
        bounds = {std::min(bounds.left, left), std::min(bounds.top, top), std::max(bounds.right, right),
                  std::max(bounds.bottom, bottom)};
    };
    for (const DrawingShape& shape : drawing.shapes) {
        if (shape.points.empty()) {
            include(shape.box.left, shape.box.top, shape.box.right, shape.box.bottom);
        }
        for (const DrawingPoint& point : shape.points) {
            include(point.x, point.y, point.x, point.y);
        }
    }
    for (const DrawingLabel& label : drawing.labels) {
        include(label.box.left, label.box.top, label.box.right, label.box.bottom);
    }
    if (bounds.left > bounds.right) {
        bounds = {};
    }
    constexpr float edge = 1.0F;  // for the thickness of lines
    move(drawing, edge - bounds.left, edge - bounds.top);
    drawing.size = {bounds.width() + 2.0F * edge, bounds.height() + 2.0F * edge};
}

}  // namespace detail

std::optional<Drawing> lay_out_diagrams(std::span<const Diagram> diagrams, const MeasureText& measure)
{
    constexpr float space = 48.0F;
    constexpr float title_space = 16.0F;
    std::vector<Drawing> drawings;
    Drawing page;
    try {
        for (const Diagram& diagram : diagrams) {
            Drawing drawing = std::visit([&measure](const auto& kind) { return detail::lay_out(kind, measure); }, diagram);
            const std::wstring& title = std::visit([](const auto& kind) -> const std::wstring& { return kind.title; }, diagram);
            if (!title.empty()) {
                const DrawingSize size = measure(title, LabelStyle::title, std::max(drawing.size.width, 400.0F));
                const float left = (drawing.size.width - size.width) / 2.0F;
                drawing.labels.insert(drawing.labels.begin(),
                                      {.text = title, .box = {left, -title_space - size.height, left + size.width, -title_space},
                                       .style = LabelStyle::title, .color = ThemeColor::heading});
                detail::fit(drawing);
            }
            page.size.width = std::max(page.size.width, drawing.size.width);
            drawings.push_back(std::move(drawing));
        }
    } catch (const detail::DiagramError&) {
        return std::nullopt;
    }
    for (Drawing& drawing : drawings) {
        const float top = page.size.height + (page.starts.empty() ? 0.0F : space);
        page.starts.push_back(page.labels.size());
        detail::move(drawing, (page.size.width - drawing.size.width) / 2.0F, top);
        page.size.height = top + drawing.size.height;
        std::ranges::move(drawing.shapes, std::back_inserter(page.shapes));
        std::ranges::move(drawing.labels, std::back_inserter(page.labels));
    }
    return page;
}

}  // namespace previewer
