#pragma once
// Places boxes in layers so that most arrows point down and few of them cross.
//
// Knows only sizes. The steps are the usual ones (Sugiyama): break cycles, choose layers, order each layer,
// then place its boxes as close to their neighbours as the order allows.

#include "diagram/drawing.h"

#include <optional>
#include <vector>

namespace previewer::detail {

struct LayerBox {
    enum class Outline : std::uint8_t { rectangle, ellipse, diamond };
    // Boxes without a size where edges enter or leave. They are above or below all others.
    enum class Port : std::uint8_t { none, top, bottom };
    DrawingSize size;
    Outline outline = Outline::rectangle;
    Port port = Port::none;
    DrawingSize margin;  // on both sides, inside of the size: free for other things
};

struct LayerEdge {
    int from = 0;  // never the same box as `to`
    int to = 0;
    DrawingSize label;                 // empty if there is none
    std::optional<float> from_offset;  // where it has to meet the box, from its middle
    std::optional<float> to_offset;
    bool is_back = false;  // drawn from the bottom to the top
};

struct LayerGaps {
    float box = 32.0F;
    float layer = 48.0F;
};

struct LayeredResult {
    DrawingSize size;
    std::vector<DrawingPoint> boxes;                // their middles
    std::vector<std::vector<DrawingPoint>> routes;  // of the edges, at least two points each
    std::vector<DrawingPoint> labels;               // their middles
};

// Marks the edges that lead back to a box on the way to them. Without them there are no cycles.
void find_back_edges(std::size_t box_count, std::span<LayerEdge> edges);

// Needs edges without cycles. An edge from a port has to start at the top, one to a port has to end at the bottom.
// Throws DiagramError if the edges need too many layers.
[[nodiscard]] LayeredResult lay_out_layers(std::span<const LayerBox> boxes, std::span<const LayerEdge> edges,
                                           const LayerGaps& gaps);

}  // namespace previewer::detail
