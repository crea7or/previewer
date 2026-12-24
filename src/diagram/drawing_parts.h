#pragma once
// Shared by the layouts of diagrams; not for use outside src/diagram.

#include "diagram/drawing.h"

namespace previewer::detail {

inline constexpr float no_wrap = 100'000.0F;

[[nodiscard]] DrawingShape rectangle(const DrawingBox& box, std::optional<ThemeColor> fill,
                                     std::optional<ThemeColor> stroke, float radius = 0.0F);
[[nodiscard]] DrawingShape ellipse(const DrawingBox& box, std::optional<ThemeColor> fill, std::optional<ThemeColor> stroke);
[[nodiscard]] DrawingShape polygon(std::vector<DrawingPoint> points, std::optional<ThemeColor> fill,
                                   std::optional<ThemeColor> stroke);
[[nodiscard]] DrawingShape line(std::vector<DrawingPoint> points, ThemeColor color, bool dashed = false);

// Adds the head of an arrow that comes from `from` and ends at `tip`.
void add_head(std::vector<DrawingShape>& shapes, ArrowHead head, DrawingPoint from, DrawingPoint tip, ThemeColor color);

// A sheet with a folded corner.
void add_note(std::vector<DrawingShape>& shapes, const DrawingBox& box);

inline constexpr DrawingSize actor_size{26.0F, 44.0F};
void add_actor(std::vector<DrawingShape>& shapes, DrawingPoint top);  // the middle of its upper edge

inline constexpr float cylinder_lid = 6.0F;  // half of its height
void add_cylinder(std::vector<DrawingShape>& shapes, const DrawingBox& box);

// Moves everything so that it starts at the origin, and sets the size.
void fit(Drawing& drawing);
void move(Drawing& drawing, float x, float y);

[[nodiscard]] Drawing lay_out(const SequenceDiagram& diagram, const MeasureText& measure);
[[nodiscard]] Drawing lay_out(const GraphDiagram& diagram, const MeasureText& measure);  // throws DiagramError

}  // namespace previewer::detail
