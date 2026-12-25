// Places nodes and groups. Each group is laid out on its own and is then one box of the group around it.

#include "diagram/diagram_text.h"
#include "diagram/drawing_parts.h"
#include "diagram/layered_layout.h"

#include <algorithm>
#include <cmath>
#include <iterator>
#include <numbers>

namespace previewer::detail {
namespace {

constexpr float widest_label = 260.0F;
constexpr float padding_x = 14.0F;
constexpr float padding_y = 9.0F;
constexpr float row_padding = 10.0F;
constexpr float separator_height = 9.0F;
constexpr float group_padding = 16.0F;
constexpr float self_loop = 24.0F;
constexpr float loop_distance = 24.0F;
constexpr float bar_length = 70.0F;
constexpr float document_wave = 5.0F;  // height of the lower side
constexpr float manual_slope = 10.0F;  // of the upper side

class GraphLayout {
public:
    GraphLayout(const GraphDiagram& diagram, const MeasureText& measure)
        : diagram_{diagram}, measure_{measure}, nodes_(diagram.nodes.size()), groups_(diagram.groups.size()),
          levels_(diagram.groups.size() + 1), routes_(diagram.edges.size()), labels_(diagram.edges.size())
    {
        is_horizontal_ = diagram.direction == Direction::right || diagram.direction == Direction::left;
    }

    [[nodiscard]] Drawing run()
    {
        for (std::size_t i = 0; i < nodes_.size(); ++i) {
            measure_node(i);
            level_of(diagram_.nodes[i].group).items.push_back({static_cast<int>(i), false});
        }
        for (std::size_t i = 0; i < groups_.size(); ++i) {
            groups_[i].title = diagram_.groups[i].label.empty()
                                   ? DrawingSize{}
                                   : measure_(diagram_.groups[i].label, LabelStyle::strong, widest_label);
            level_of(diagram_.groups[i].parent).items.push_back({static_cast<int>(i), true});
        }
        for (std::size_t i = 0; i < diagram_.edges.size(); ++i) {
            sort_edge(i);
        }
        plan_ports();
        // Groups are in the list after the groups around them, so the inner ones are placed first.
        for (std::size_t i = levels_.size(); i-- > 0;) {
            lay_out_level(static_cast<int>(i) - 1);
        }
        for (std::size_t i = 0; i < groups_.size(); ++i) {  // and now they learn where they are
            const int parent = diagram_.groups[i].parent;
            groups_[i].origin = add(groups_[i].origin, content_origin(parent));
        }
        for (std::size_t i = 0; i < nodes_.size(); ++i) {
            nodes_[i].middle = add(nodes_[i].middle, content_origin(diagram_.nodes[i].group));
        }
        for (std::size_t i = 0; i < groups_.size(); ++i) {
            draw_group(i);
        }
        for (std::size_t i = 0; i < diagram_.edges.size(); ++i) {
            draw_edge(i);
        }
        for (std::size_t i = 0; i < nodes_.size(); ++i) {
            draw_node(i);
        }
        fit(drawing_);
        return std::move(drawing_);
    }

private:
    struct PlacedNode {
        DrawingSize size;
        DrawingSize label;
        std::vector<DrawingSize> rows;
        std::vector<std::size_t> loops;  // arrows to itself, one after the other where no other arrows are
        DrawingPoint middle;  // in its group, later in the drawing
    };
    struct PlacedGroup {
        DrawingSize size;
        DrawingSize title;
        std::vector<std::size_t> loops;  // as those of nodes
        DrawingPoint origin;  // upper left corner, in the group around it, later in the drawing
    };
    // Where an edge from outside crosses the border of a group, on its way to or from an item inside.
    struct Port {
        std::size_t edge = 0;
        bool is_start = false;  // of the edge, or else its end
        bool is_top = false;
        GraphEnd item;
        DrawingPoint place;               // on the border of the content
        std::vector<DrawingPoint> route;  // in the direction of the edge
    };
    struct Level {
        std::vector<GraphEnd> items;
        std::vector<std::size_t> edges;
        std::vector<bool> goes_back;  // each of the edges
        std::vector<Port> ports;
        DrawingSize size;
    };

    [[nodiscard]] static DrawingPoint add(DrawingPoint a, DrawingPoint b) noexcept { return {a.x + b.x, a.y + b.y}; }
    [[nodiscard]] Level& level_of(int group) { return levels_[static_cast<std::size_t>(group + 1)]; }
    [[nodiscard]] PlacedNode& node(int index) { return nodes_[static_cast<std::size_t>(index)]; }
    [[nodiscard]] PlacedGroup& group(int index) { return groups_[static_cast<std::size_t>(index)]; }
    [[nodiscard]] int parent_of(const GraphEnd& end) const
    {
        return end.is_group ? diagram_.groups[static_cast<std::size_t>(end.index)].parent
                            : diagram_.nodes[static_cast<std::size_t>(end.index)].group;
    }
    [[nodiscard]] float title_height(const PlacedGroup& group) const noexcept
    {
        return group.title.height > 0.0F ? group.title.height + 8.0F : 0.0F;
    }

    // Where the content of a group starts, from its corner.
    [[nodiscard]] DrawingPoint content_offset(int index)
    {
        const PlacedGroup& place = group(index);
        return {(place.size.width - level_of(index).size.width) / 2.0F, group_padding + title_height(place)};
    }
    [[nodiscard]] DrawingPoint content_origin(int index)
    {
        return index < 0 ? DrawingPoint{} : add(group(index).origin, content_offset(index));
    }

    // --- sizes -------------------------------------------------------------

    void measure_node(std::size_t index)
    {
        const GraphNode& source = diagram_.nodes[index];
        PlacedNode& placed = nodes_[index];
        const std::wstring title = title_of(source);
        const DrawingSize text = title.empty() ? DrawingSize{} : measure_(title, title_style(source), widest_label);
        placed.label = text;
        DrawingSize size{text.width + 2.0F * padding_x, text.height + 2.0F * padding_y};
        switch (source.shape) {
        case NodeShape::rectangle:
        case NodeShape::rounded:
        case NodeShape::members:
        case NodeShape::note: break;
        case NodeShape::stadium: size.width += size.height * 0.4F; break;
        case NodeShape::ellipse: size = {text.width * 1.3F + 26.0F, text.height * 1.4F + 16.0F}; break;
        case NodeShape::circle:
        case NodeShape::double_circle: {
            const float side = std::hypot(text.width, text.height) + (source.shape == NodeShape::circle ? 14.0F : 22.0F);
            size = {side, side};
            break;
        }
        case NodeShape::diamond:
            size = title.empty() ? DrawingSize{28.0F, 28.0F} : DrawingSize{text.width * 1.6F + 14.0F, text.height * 2.67F + 10.0F};
            break;
        case NodeShape::hexagon:
        case NodeShape::slanted:
        case NodeShape::slanted_back:
        case NodeShape::trapezoid:
        case NodeShape::trapezoid_down: size.width += size.height * 0.8F; break;
        case NodeShape::document: size.height += 2.0F * document_wave; break;
        case NodeShape::manual_input: size.height += manual_slope; break;
        case NodeShape::cylinder: size.height += 2.0F * cylinder_lid; break;
        case NodeShape::subroutine: size.width += 12.0F; break;
        case NodeShape::component: size.width += 22.0F; break;
        case NodeShape::actor: size = {std::max(text.width, actor_size.width), actor_size.height + 4.0F + text.height}; break;
        case NodeShape::lollipop: size = {std::max(text.width, 18.0F), 22.0F + text.height}; break;
        case NodeShape::start: size = {16.0F, 16.0F}; break;
        case NodeShape::end: size = {20.0F, 20.0F}; break;
        case NodeShape::bar: size = is_horizontal_ ? DrawingSize{6.0F, bar_length} : DrawingSize{bar_length, 6.0F}; break;
        }
        for (const MemberRow& row : source.rows) {
            DrawingSize row_size = row.text.empty() ? DrawingSize{0.0F, row.is_separator ? 0.0F : 16.0F}
                                                    : measure_(row.text, LabelStyle::minor, 420.0F);
            row_size.height = row.is_separator ? std::max(row_size.height, separator_height) : row_size.height + 2.0F;
            size.width = std::max(size.width, row_size.width + 2.0F * row_padding);
            size.height += row_size.height;
            placed.rows.push_back(row_size);
        }
        if (!placed.rows.empty()) {
            size.height += source.shape == NodeShape::members ? 4.0F : 8.0F;
        }
        placed.size = {std::ceil(size.width), std::ceil(size.height)};
    }

    [[nodiscard]] static LabelStyle title_style(const GraphNode& node) noexcept
    {
        return node.shape == NodeShape::members ? LabelStyle::strong : LabelStyle::normal;
    }

    [[nodiscard]] static std::wstring title_of(const GraphNode& node)
    {
        return node.stereotype.empty() ? node.label : L"\xAB" + node.stereotype + L"\xBB\n" + node.label;
    }

    [[nodiscard]] DrawingSize edge_label_size(const GraphEdge& edge) const
    {
        if (edge.label.empty()) {
            return {};
        }
        const DrawingSize size = measure_(edge.label, LabelStyle::minor, 220.0F);
        return {size.width + 8.0F, size.height + 4.0F};
    }

    // Other arrows go from layer to layer, so loops are on the right side, or below if the layers go to the side.
    // How much of that side a loop needs:
    [[nodiscard]] float loop_length(std::size_t edge) const
    {
        const DrawingSize label = edge_label_size(diagram_.edges[edge]);
        return std::max(loop_distance, (is_horizontal_ ? label.width : label.height) + 6.0F);
    }
    [[nodiscard]] float length_of_loops(const std::vector<std::size_t>& loops) const
    {
        float length = 0.0F;
        for (const std::size_t edge : loops) {
            length += loop_length(edge);
        }
        return length;
    }
    void grow_for_loops(DrawingSize& size, const std::vector<std::size_t>& loops) const
    {
        if (loops.size() > 1) {
            float& side = is_horizontal_ ? size.width : size.height;
            side = std::max(side, length_of_loops(loops));
        }
    }
    // The room that loops need around a box of this size, on both sides.
    [[nodiscard]] DrawingSize margin_for_loops(DrawingSize size, const std::vector<std::size_t>& loops) const
    {
        if (loops.empty()) {
            return {};
        }
        float depth = 0.0F;
        for (const std::size_t edge : loops) {
            const DrawingSize label = edge_label_size(diagram_.edges[edge]);
            depth = std::max(depth, self_loop + (is_horizontal_ ? label.height : label.width));
        }
        const float excess = std::max(0.0F, (length_of_loops(loops) - (is_horizontal_ ? size.width : size.height)) / 2.0F);
        return is_horizontal_ ? DrawingSize{excess, depth} : DrawingSize{depth, excess};
    }

    // --- levels ------------------------------------------------------------

    // An edge belongs to the innermost group that has both ends.
    void sort_edge(std::size_t index)
    {
        const GraphEdge& edge = diagram_.edges[index];
        if (edge.from == edge.to) {
            (edge.from.is_group ? group(edge.from.index).loops : node(edge.from.index).loops).push_back(index);
            return;
        }
        std::vector<int> around;
        for (int at = parent_of(edge.from);; at = diagram_.groups[static_cast<std::size_t>(at)].parent) {
            around.push_back(at);
            if (at < 0) {
                break;
            }
        }
        int common = parent_of(edge.to);
        while (std::ranges::find(around, common) == around.end()) {
            common = diagram_.groups[static_cast<std::size_t>(common)].parent;
        }
        level_of(common).edges.push_back(index);
    }

    [[nodiscard]] GraphEnd lift(GraphEnd end, int level) const
    {
        while (parent_of(end) != level) {
            end = GraphEnd{parent_of(end), true};
        }
        return end;
    }

    // Edges that end inside of a group get a way of their own through it, past the nodes in front of the end.
    void plan_ports()
    {
        for (std::size_t i = 0; i < levels_.size(); ++i) {
            const int index = static_cast<int>(i) - 1;
            Level& level = levels_[i];
            const Places places = places_of(level);
            std::vector<LayerEdge> edges;
            for (const std::size_t edge : level.edges) {
                edges.push_back(LayerEdge{.from = places.of(lift(diagram_.edges[edge].from, index)),
                                          .to = places.of(lift(diagram_.edges[edge].to, index))});
            }
            find_back_edges(level.items.size(), edges);
            for (std::size_t k = 0; k < edges.size(); ++k) {
                level.goes_back.push_back(edges[k].is_back);
                const GraphEdge& edge = diagram_.edges[level.edges[k]];
                for (const bool is_start : {true, false}) {
                    GraphEnd end = is_start ? edge.from : edge.to;
                    for (int around = parent_of(end); around != index; around = parent_of(end)) {
                        level_of(around).ports.push_back(
                            Port{.edge = level.edges[k], .is_start = is_start, .is_top = is_start == edges[k].is_back, .item = end});
                        end = GraphEnd{around, true};
                    }
                }
            }
        }
    }

    // The index of each item in its level.
    struct Places {
        std::vector<int> nodes;
        std::vector<int> groups;

        [[nodiscard]] int of(const GraphEnd& end) const { return (end.is_group ? groups : nodes)[static_cast<std::size_t>(end.index)]; }
    };
    [[nodiscard]] Places places_of(const Level& level) const
    {
        Places places{std::vector<int>(nodes_.size(), -1), std::vector<int>(groups_.size(), -1)};
        for (std::size_t i = 0; i < level.items.size(); ++i) {
            (level.items[i].is_group ? places.groups : places.nodes)[static_cast<std::size_t>(level.items[i].index)] = static_cast<int>(i);
        }
        return places;
    }

    // Where an edge crosses the border of a group, from the middle of the group and across the direction of the layout.
    // Nothing if the edge ends at the group itself.
    [[nodiscard]] std::optional<float> offset_at(const GraphEnd& item, std::size_t edge, bool is_start)
    {
        if (!item.is_group) {
            return std::nullopt;
        }
        const Level& inner = level_of(item.index);
        const auto port = std::ranges::find_if(
            inner.ports, [&](const Port& known) { return known.edge == edge && known.is_start == is_start; });
        if (port == inner.ports.end()) {
            return std::nullopt;
        }
        const DrawingPoint origin = content_offset(item.index);
        const DrawingSize size = group(item.index).size;
        return is_horizontal_ ? origin.y + port->place.y - size.height / 2.0F : origin.x + port->place.x - size.width / 2.0F;
    }

    void lay_out_level(int index)
    {
        Level& level = level_of(index);
        std::vector<LayerBox> boxes;
        for (const GraphEnd& item : level.items) {
            DrawingSize& size = item.is_group ? group(item.index).size : node(item.index).size;
            const auto& loops = item.is_group ? group(item.index).loops : node(item.index).loops;
            grow_for_loops(size, loops);
            if (!item.is_group && is_round(diagram_.nodes[static_cast<std::size_t>(item.index)].shape)) {
                size.width = size.height = std::max(size.width, size.height);
            }
            const DrawingSize margin = margin_for_loops(size, loops);
            const DrawingSize whole{size.width + 2.0F * margin.width, size.height + 2.0F * margin.height};
            boxes.push_back(LayerBox{.size = turned(whole), .outline = outline_of(item), .margin = turned(margin)});
        }
        const Places places = places_of(level);
        std::vector<LayerEdge> edges;
        LayerGaps gaps;
        for (std::size_t i = 0; i < level.edges.size(); ++i) {
            const GraphEdge& edge = diagram_.edges[level.edges[i]];
            const GraphEnd from = lift(edge.from, index);
            const GraphEnd to = lift(edge.to, index);
            edges.push_back(LayerEdge{.from = places.of(from), .to = places.of(to), .label = turned(edge_label_size(edge)),
                                      .from_offset = offset_at(from, level.edges[i], true),
                                      .to_offset = offset_at(to, level.edges[i], false), .is_back = level.goes_back[i]});
            if (!edge.from_label.empty() || !edge.to_label.empty()) {
                gaps.layer = 72.0F;
            }
        }
        for (const Port& port : level.ports) {
            const int added = static_cast<int>(boxes.size());
            boxes.push_back(LayerBox{.port = port.is_top ? LayerBox::Port::top : LayerBox::Port::bottom});
            const int item = places.of(port.item);
            const auto offset = offset_at(port.item, port.edge, port.is_start);
            edges.push_back(LayerEdge{.from = port.is_start ? item : added, .to = port.is_start ? added : item,
                                      .from_offset = port.is_start ? offset : std::nullopt,
                                      .to_offset = port.is_start ? std::nullopt : offset, .is_back = port.is_top == port.is_start});
        }
        LayeredResult result = lay_out_layers(boxes, edges, gaps);
        level.size = turned(result.size);
        for (std::size_t i = 0; i < level.items.size(); ++i) {
            const GraphEnd& item = level.items[i];
            const DrawingPoint middle = to_page(result.boxes[i], level.size);
            if (item.is_group) {
                const DrawingSize size = group(item.index).size;
                group(item.index).origin = {middle.x - size.width / 2.0F, middle.y - size.height / 2.0F};
            } else {
                node(item.index).middle = middle;
            }
        }
        for (std::size_t i = 0; i < level.edges.size(); ++i) {
            std::vector<DrawingPoint>& route = routes_[level.edges[i]];
            route = std::move(result.routes[i]);
            for (DrawingPoint& point : route) {
                point = to_page(point, level.size);
            }
            labels_[level.edges[i]] = to_page(result.labels[i], level.size);
        }
        for (std::size_t i = 0; i < level.ports.size(); ++i) {
            Port& port = level.ports[i];
            port.place = to_page(result.boxes[level.items.size() + i], level.size);
            port.route = std::move(result.routes[level.edges.size() + i]);
            for (DrawingPoint& point : port.route) {
                point = to_page(point, level.size);
            }
        }
        edge_levels_.resize(diagram_.edges.size(), -1);
        for (const std::size_t i : level.edges) {
            edge_levels_[i] = index;
        }
        if (index >= 0) {
            PlacedGroup& placed = group(index);
            placed.size = {std::max({level.size.width, placed.title.width, 40.0F}) + 2.0F * group_padding,
                           std::max(level.size.height, 10.0F) + 2.0F * group_padding + title_height(placed)};
        }
    }

    [[nodiscard]] static bool is_round(NodeShape shape) noexcept
    {
        return shape == NodeShape::circle || shape == NodeShape::double_circle;
    }

    [[nodiscard]] static LayerBox::Outline outline_of(NodeShape shape) noexcept
    {
        switch (shape) {
        case NodeShape::ellipse:
        case NodeShape::circle:
        case NodeShape::double_circle:
        case NodeShape::start:
        case NodeShape::end: return LayerBox::Outline::ellipse;
        case NodeShape::diamond: return LayerBox::Outline::diamond;
        default: return LayerBox::Outline::rectangle;
        }
    }

    [[nodiscard]] LayerBox::Outline outline_of(const GraphEnd& item) const
    {
        return item.is_group ? LayerBox::Outline::rectangle : outline_of(diagram_.nodes[static_cast<std::size_t>(item.index)].shape);
    }

    // The layers go down. For the other directions the axes are exchanged or mirrored.
    [[nodiscard]] DrawingSize turned(DrawingSize size) const noexcept
    {
        return is_horizontal_ ? DrawingSize{size.height, size.width} : size;
    }
    [[nodiscard]] DrawingPoint to_page(DrawingPoint point, DrawingSize size) const noexcept
    {
        switch (diagram_.direction) {
        case Direction::down: break;
        case Direction::up: return {point.x, size.height - point.y};
        case Direction::right: return {point.y, point.x};
        case Direction::left: return {size.width - point.y, point.x};
        }
        return point;
    }

    // --- drawing -----------------------------------------------------------

    void add_text(std::wstring text, DrawingPoint top_left, DrawingSize size, LabelStyle style, ThemeColor color = ThemeColor::text,
                  bool centered = true, bool covers = false)
    {
        if (!text.empty()) {
            drawing_.labels.push_back({.text = std::move(text),
                                       .box = {top_left.x, top_left.y, top_left.x + size.width, top_left.y + size.height},
                                       .style = style, .color = color, .centered = centered, .covers = covers});
        }
    }

    void draw_group(std::size_t index)
    {
        const PlacedGroup& placed = groups_[index];
        const DrawingBox box{placed.origin.x, placed.origin.y, placed.origin.x + placed.size.width, placed.origin.y + placed.size.height};
        drawing_.shapes.push_back(rectangle(box, std::nullopt, ThemeColor::muted, 6.0F));
        add_text(diagram_.groups[index].label, {box.left + 12.0F, box.top + 8.0F}, placed.title, LabelStyle::strong,
                 ThemeColor::muted, false, true);
    }

    [[nodiscard]] DrawingBox box_of(const GraphEnd& end)
    {
        if (end.is_group) {
            const PlacedGroup& placed = group(end.index);
            return {placed.origin.x, placed.origin.y, placed.origin.x + placed.size.width, placed.origin.y + placed.size.height};
        }
        const PlacedNode& placed = node(end.index);
        return {placed.middle.x - placed.size.width / 2.0F, placed.middle.y - placed.size.height / 2.0F,
                placed.middle.x + placed.size.width / 2.0F, placed.middle.y + placed.size.height / 2.0F};
    }

    // The way of an edge through the groups around one of its ends, from the outer border on if it is the end.
    [[nodiscard]] std::vector<DrawingPoint> way_inside(std::size_t edge, bool is_start)
    {
        std::vector<DrawingPoint> way;
        const GraphEnd& end = is_start ? diagram_.edges[edge].from : diagram_.edges[edge].to;
        for (int around = parent_of(end); around != edge_levels_[edge]; around = diagram_.groups[static_cast<std::size_t>(around)].parent) {
            const Level& level = level_of(around);
            const auto port = std::ranges::find_if(
                level.ports, [&](const Port& known) { return known.edge == edge && known.is_start == is_start; });
            std::vector<DrawingPoint> part = port->route;
            for (DrawingPoint& point : part) {
                point = add(point, content_origin(around));
            }
            way.insert(is_start ? way.end() : way.begin(), part.begin(), part.end());
        }
        return way;
    }

    // Returns the route of an arrow from a node or group to itself, and sets the middle of its label.
    [[nodiscard]] std::vector<DrawingPoint> route_loop(std::size_t index, DrawingPoint& label_middle)
    {
        const GraphEnd& item = diagram_.edges[index].from;
        const DrawingBox box = box_of(item);
        const auto& loops = item.is_group ? group(item.index).loops : node(item.index).loops;
        const DrawingSize label = edge_label_size(diagram_.edges[index]);
        const float middle = is_horizontal_ ? box.center().x : box.center().y;  // along the side with the loops
        const float half = std::max((is_horizontal_ ? box.width() : box.height()) / 2.0F, 1.0F);
        const float base = is_horizontal_ ? box.center().y : box.center().x;
        const float depth = (is_horizontal_ ? box.height() : box.width()) / 2.0F;
        float at = middle - length_of_loops(loops) / 2.0F;
        for (std::size_t i = 0; loops[i] != index; ++i) {
            at += loop_length(loops[i]);
        }
        at += loop_length(index) / 2.0F;
        const auto point = [this](float along, float away) {
            return is_horizontal_ ? DrawingPoint{along, away} : DrawingPoint{away, along};
        };
        const auto border = [&](float along) {
            const float part = std::min(1.0F, std::abs(along - middle) / half);
            switch (outline_of(item)) {
            case LayerBox::Outline::ellipse: return point(along, base + depth * std::sqrt(1.0F - part * part));
            case LayerBox::Outline::diamond: return point(along, base + depth * (1.0F - part));
            case LayerBox::Outline::rectangle: break;
            }
            return point(along, base + depth);
        };
        const float step = std::min(8.0F, half / 2.0F);
        const float far_side = base + depth + self_loop - 6.0F;
        label_middle = point(at, far_side + (is_horizontal_ ? label.height : label.width) / 2.0F + 2.0F);
        return {border(at - step), point(at - step, far_side), point(at + step, far_side), border(at + step)};
    }

    void draw_edge(std::size_t index)
    {
        const GraphEdge& edge = diagram_.edges[index];
        std::vector<DrawingPoint> route = std::move(routes_[index]);
        const DrawingSize label = edge_label_size(edge);
        DrawingPoint label_middle = labels_[index];
        if (edge.from == edge.to) {
            route = route_loop(index, label_middle);
        } else {
            const DrawingPoint origin = content_origin(edge_levels_[index]);
            for (DrawingPoint& point : route) {
                point = add(point, origin);
            }
            label_middle = add(label_middle, origin);
            const std::vector<DrawingPoint> first = way_inside(index, true);
            const std::vector<DrawingPoint> last = way_inside(index, false);
            route.insert(route.begin(), first.begin(), first.end());
            route.insert(route.end(), last.begin(), last.end());
        }
        if (edge.line == LineStyle::hidden) {
            return;
        }
        const auto is_same = [](DrawingPoint a, DrawingPoint b) { return std::hypot(a.x - b.x, a.y - b.y) < 0.5F; };
        const auto repeated = std::ranges::unique(route, is_same);
        route.erase(repeated.begin(), repeated.end());
        if (route.size() < 2) {
            return;
        }
        constexpr auto color = ThemeColor::text;
        const DrawingPoint start = route.front();
        const DrawingPoint after = route[1];
        const DrawingPoint end = route.back();
        const DrawingPoint before = route[route.size() - 2];
        DrawingShape path = line(std::move(route), color, edge.line == LineStyle::dashed);
        path.radius = 12.0F;
        path.thickness = edge.line == LineStyle::thick ? 2.5F : 1.0F;
        drawing_.shapes.push_back(std::move(path));
        add_head(drawing_.shapes, edge.end, before, end, color);
        add_head(drawing_.shapes, edge.start, after, start, color);
        add_text(edge.label, {label_middle.x - label.width / 2.0F + 4.0F, label_middle.y - label.height / 2.0F + 2.0F},
                 {label.width - 8.0F, label.height - 4.0F}, LabelStyle::minor, ThemeColor::text, true, true);
        add_end_label(edge.from_label, start, after);
        add_end_label(edge.to_label, end, before);
    }

    // Beside the line, at the end that touches a node.
    void add_end_label(const std::wstring& text, DrawingPoint end, DrawingPoint next)
    {
        if (text.empty()) {
            return;
        }
        const DrawingSize size = measure_(text, LabelStyle::minor, 120.0F);
        DrawingPoint place;
        if (!is_horizontal_) {
            place = {end.x + 9.0F, next.y > end.y ? end.y + 3.0F : end.y - size.height - 3.0F};
        } else {
            place = {next.x > end.x ? end.x + 6.0F : end.x - size.width - 6.0F, end.y - size.height - 7.0F};
        }
        add_text(text, place, size, LabelStyle::minor, ThemeColor::muted);
    }

    void draw_node(std::size_t index)
    {
        const GraphNode& source = diagram_.nodes[index];
        const PlacedNode& placed = nodes_[index];
        const DrawingBox box = box_of({static_cast<int>(index), false});
        const DrawingPoint middle = box.center();
        std::vector<DrawingShape>& shapes = drawing_.shapes;
        constexpr auto fill = ThemeColor::code_background;
        constexpr auto color = ThemeColor::link;
        float text_top = placed.rows.empty() ? middle.y - placed.label.height / 2.0F : box.top + padding_y;
        float text_middle = middle.x;
        const float slant = box.height() * 0.4F;
        switch (source.shape) {
        case NodeShape::rectangle: shapes.push_back(rectangle(box, fill, color, 2.0F)); break;
        case NodeShape::members: shapes.push_back(rectangle(box, fill, color, 3.0F)); break;
        case NodeShape::rounded: shapes.push_back(rectangle(box, fill, color, 9.0F)); break;
        case NodeShape::stadium: shapes.push_back(rectangle(box, fill, color, box.height() / 2.0F)); break;
        case NodeShape::ellipse:
        case NodeShape::circle: shapes.push_back(ellipse(box, fill, color)); break;
        case NodeShape::double_circle:
            shapes.push_back(ellipse(box, fill, color));
            shapes.push_back(ellipse({box.left + 4.0F, box.top + 4.0F, box.right - 4.0F, box.bottom - 4.0F}, std::nullopt, color));
            break;
        case NodeShape::diamond:
            shapes.push_back(polygon({{middle.x, box.top}, {box.right, middle.y}, {middle.x, box.bottom}, {box.left, middle.y}}, fill, color));
            break;
        case NodeShape::hexagon:
            shapes.push_back(polygon({{box.left + slant, box.top}, {box.right - slant, box.top}, {box.right, middle.y},
                                      {box.right - slant, box.bottom}, {box.left + slant, box.bottom}, {box.left, middle.y}}, fill, color));
            break;
        case NodeShape::slanted:
            shapes.push_back(polygon({{box.left + slant, box.top}, {box.right, box.top}, {box.right - slant, box.bottom},
                                      {box.left, box.bottom}}, fill, color));
            break;
        case NodeShape::slanted_back:
            shapes.push_back(polygon({{box.left, box.top}, {box.right - slant, box.top}, {box.right, box.bottom},
                                      {box.left + slant, box.bottom}}, fill, color));
            break;
        case NodeShape::trapezoid:
            shapes.push_back(polygon({{box.left + slant, box.top}, {box.right - slant, box.top}, {box.right, box.bottom},
                                      {box.left, box.bottom}}, fill, color));
            break;
        case NodeShape::trapezoid_down:
            shapes.push_back(polygon({{box.left, box.top}, {box.right, box.top}, {box.right - slant, box.bottom},
                                      {box.left + slant, box.bottom}}, fill, color));
            break;
        case NodeShape::document: {
            std::vector<DrawingPoint> points{{box.left, box.top}, {box.right, box.top}};
            constexpr int steps = 16;
            for (int i = steps; i >= 0; --i) {
                const float part = static_cast<float>(i) / static_cast<float>(steps);
                points.push_back({box.left + box.width() * part,
                                  box.bottom - document_wave + document_wave * std::sin(part * 2.0F * std::numbers::pi_v<float>)});
            }
            shapes.push_back(polygon(std::move(points), fill, color));
            text_top -= document_wave;
            break;
        }
        case NodeShape::manual_input:
            shapes.push_back(polygon({{box.left, box.top + manual_slope}, {box.right, box.top}, {box.right, box.bottom},
                                      {box.left, box.bottom}}, fill, color));
            text_top += manual_slope / 2.0F;
            break;
        case NodeShape::cylinder:
            add_cylinder(shapes, box);
            text_top += cylinder_lid / 2.0F;
            break;
        case NodeShape::subroutine:
            shapes.push_back(rectangle(box, fill, color));
            shapes.push_back(line({{box.left + 6.0F, box.top}, {box.left + 6.0F, box.bottom}}, color));
            shapes.push_back(line({{box.right - 6.0F, box.top}, {box.right - 6.0F, box.bottom}}, color));
            break;
        case NodeShape::component: {
            shapes.push_back(rectangle(box, fill, color, 2.0F));
            const float left = box.right - 18.0F;
            shapes.push_back(rectangle({left, box.top + 5.0F, left + 11.0F, box.top + 17.0F}, fill, color));
            for (const float y : {7.5F, 12.0F}) {
                shapes.push_back(rectangle({left - 3.0F, box.top + y, left + 3.0F, box.top + y + 2.5F}, fill, color));
            }
            text_middle -= 11.0F;
            break;
        }
        case NodeShape::actor:
            add_actor(shapes, {middle.x, box.top});
            text_top = box.top + actor_size.height + 4.0F;
            break;
        case NodeShape::lollipop:
            shapes.push_back(ellipse({middle.x - 8.0F, box.top + 1.0F, middle.x + 8.0F, box.top + 17.0F}, fill, color));
            text_top = box.top + 20.0F;
            break;
        case NodeShape::note: add_note(shapes, box); break;
        case NodeShape::start: shapes.push_back(ellipse(box, ThemeColor::text, std::nullopt)); break;
        case NodeShape::end:
            shapes.push_back(ellipse(box, ThemeColor::background, ThemeColor::text));
            shapes.push_back(ellipse({box.left + 4.5F, box.top + 4.5F, box.right - 4.5F, box.bottom - 4.5F}, ThemeColor::text, std::nullopt));
            break;
        case NodeShape::bar: shapes.push_back(rectangle(box, ThemeColor::text, std::nullopt, 2.0F)); break;
        }
        add_text(title_of(source), {text_middle - placed.label.width / 2.0F, text_top}, placed.label, title_style(source));
        draw_rows(source, placed, box, text_top + placed.label.height + padding_y);
    }

    void draw_rows(const GraphNode& source, const PlacedNode& placed, const DrawingBox& box, float y)
    {
        if (source.shape != NodeShape::members && !source.rows.empty()) {
            drawing_.shapes.push_back(line({{box.left, y}, {box.right, y}}, ThemeColor::link));
            y += 4.0F;
        }
        for (std::size_t i = 0; i < source.rows.size(); ++i) {
            const DrawingSize size = placed.rows[i];
            const std::wstring& text = source.rows[i].text;
            if (source.rows[i].is_separator) {
                const bool is_first = i == 0;
                const float middle = is_first && text.empty() ? y : y + size.height / 2.0F;
                drawing_.shapes.push_back(line({{box.left, middle}, {box.right, middle}}, ThemeColor::link));
                add_text(text, {box.center().x - size.width / 2.0F, y}, size, LabelStyle::minor, ThemeColor::muted, true, true);
            } else {
                add_text(text, {box.left + row_padding, y}, size, LabelStyle::minor, ThemeColor::text, false);
            }
            y += size.height;
        }
    }

    const GraphDiagram& diagram_;
    const MeasureText& measure_;
    bool is_horizontal_ = false;
    std::vector<PlacedNode> nodes_;
    std::vector<PlacedGroup> groups_;
    std::vector<Level> levels_;  // the whole diagram first, then each group
    std::vector<std::vector<DrawingPoint>> routes_;  // of the edges
    std::vector<DrawingPoint> labels_;               // the middles of their labels
    std::vector<int> edge_levels_;
    Drawing drawing_;
};

}  // namespace

Drawing lay_out(const GraphDiagram& diagram, const MeasureText& measure)
{
    return GraphLayout{diagram, measure}.run();
}

}  // namespace previewer::detail
