#include "diagram/layered_layout.h"

#include "diagram/diagram_text.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numeric>

namespace previewer::detail {
namespace {

constexpr std::size_t most_vertices = 10'000;
constexpr float port_gap = 14.0F;

class LayeredLayout {
public:
    LayeredLayout(std::span<const LayerBox> boxes, std::span<const LayerEdge> edges, const LayerGaps& gaps)
        : boxes_{boxes}, edges_{edges}, gaps_{gaps}
    {
    }

    [[nodiscard]] LayeredResult run()
    {
        // A label is in a layer of its own. All edges then get twice as long, so that boxes stay side by side.
        has_labels_ = std::ranges::any_of(edges_, [](const LayerEdge& edge) { return edge.label.width > 0.0F; });
        choose_ranks();
        add_vertices();
        order_layers();
        place_across();
        return finish();
    }

private:
    // A box or a point where an edge crosses a layer.
    struct Vertex {
        int rank = 0;
        DrawingSize size;
        float x = 0.0F;  // the middle
        bool is_box = false;
        std::vector<int> above;
        std::vector<int> below;
        std::vector<float> above_offsets;  // where the edges meet these neighbours, from their middles
        std::vector<float> below_offsets;
    };

    [[nodiscard]] int upper(std::size_t edge) const { return edges_[edge].is_back ? edges_[edge].to : edges_[edge].from; }
    [[nodiscard]] int lower(std::size_t edge) const { return edges_[edge].is_back ? edges_[edge].from : edges_[edge].to; }
    [[nodiscard]] bool is_port(std::size_t box) const { return boxes_[box].port != LayerBox::Port::none; }
    [[nodiscard]] Vertex& vertex(int index) { return vertices_[static_cast<std::size_t>(index)]; }

    // Each box is below all boxes with an edge to it.
    void choose_ranks()
    {
        const int length = has_labels_ ? 2 : 1;
        const std::size_t count = boxes_.size();
        ranks_.assign(count, 0);
        std::vector<std::vector<int>> below(count);
        std::vector<int> waiting(count);
        std::vector<bool> has_port(count);
        for (std::size_t i = 0; i < edges_.size(); ++i) {
            const auto first = static_cast<std::size_t>(upper(i));
            const auto last = static_cast<std::size_t>(lower(i));
            if (is_port(first) || is_port(last)) {
                has_port[first] = true;
                has_port[last] = true;
                continue;
            }
            below[first].push_back(lower(i));
            ++waiting[last];
        }
        std::vector<int> sorted;
        std::vector<bool> is_source(count);
        for (std::size_t i = 0; i < count; ++i) {
            if (waiting[i] == 0) {
                is_source[i] = true;
                sorted.push_back(static_cast<int>(i));
            }
        }
        for (std::size_t i = 0; i < sorted.size(); ++i) {
            const auto box = static_cast<std::size_t>(sorted[i]);
            for (const int next : below[box]) {
                const auto target = static_cast<std::size_t>(next);
                ranks_[target] = std::max(ranks_[target], ranks_[box] + length);
                if (--waiting[target] == 0) {
                    sorted.push_back(next);
                }
            }
        }
        // Boxes without an edge to them move down to what they point at.
        std::vector<int> alone;
        int last = 0;
        for (std::size_t i = 0; i < count; ++i) {
            if (!is_source[i]) {
                last = std::max(last, ranks_[i]);
            } else if (below[i].empty()) {
                if (!has_port[i]) {
                    alone.push_back(static_cast<int>(i));
                }
            } else {
                int nearest = std::numeric_limits<int>::max();
                for (const int next : below[i]) {
                    nearest = std::min(nearest, ranks_[static_cast<std::size_t>(next)]);
                }
                ranks_[i] = nearest - length;
            }
        }
        // Boxes without any edge are in rows below the others.
        const auto columns = std::max<std::size_t>(1, static_cast<std::size_t>(std::ceil(std::sqrt(static_cast<double>(alone.size()) * 1.5))));
        const int first = alone.size() == count ? 0 : last + 1;
        for (std::size_t i = 0; i < alone.size(); ++i) {
            ranks_[static_cast<std::size_t>(alone[i])] = first + static_cast<int>(i / columns);
        }
        has_top_ = std::ranges::any_of(boxes_, [](const LayerBox& box) { return box.port == LayerBox::Port::top; });
        has_bottom_ = std::ranges::any_of(boxes_, [](const LayerBox& box) { return box.port == LayerBox::Port::bottom; });
        const int bottom = std::ranges::max(ranks_) + 1;
        for (std::size_t i = 0; i < count; ++i) {
            ranks_[i] = boxes_[i].port == LayerBox::Port::top      ? 0
                        : boxes_[i].port == LayerBox::Port::bottom ? bottom + (has_top_ ? 1 : 0)
                                                                   : ranks_[i] + (has_top_ ? 1 : 0);
        }
    }

    void add_vertices()
    {
        for (std::size_t i = 0; i < boxes_.size(); ++i) {
            vertices_.push_back(Vertex{.rank = ranks_[i], .size = boxes_[i].size, .is_box = !is_port(i)});
        }
        chains_.resize(edges_.size());
        for (std::size_t i = 0; i < edges_.size(); ++i) {
            const int first = upper(i);
            const int last = lower(i);
            const int start = ranks_[static_cast<std::size_t>(first)];
            const int end = ranks_[static_cast<std::size_t>(last)];
            const int middle = (start + end) / 2;
            int previous = first;
            const float start_offset = offset_of(i, true).value_or(0.0F);
            const float end_offset = offset_of(i, false).value_or(0.0F);
            for (int rank = start + 1; rank < end; ++rank) {
                if (vertices_.size() >= most_vertices) {
                    fail_too_large();
                }
                const int added = static_cast<int>(vertices_.size());
                vertices_.push_back(Vertex{.rank = rank, .size = rank == middle ? edges_[i].label : DrawingSize{}});
                connect(previous, added, previous == first ? start_offset : 0.0F, 0.0F);
                chains_[i].push_back(added);
                previous = added;
            }
            connect(previous, last, previous == first ? start_offset : 0.0F, end_offset);
        }
        int most = 0;
        for (const Vertex& vertex : vertices_) {
            most = std::max(most, vertex.rank);
        }
        layers_.resize(static_cast<std::size_t>(most) + 1);
    }

    void connect(int above, int below, float above_offset, float below_offset)
    {
        vertex(above).below.push_back(below);
        vertex(above).below_offsets.push_back(below_offset);
        vertex(below).above.push_back(above);
        vertex(below).above_offsets.push_back(above_offset);
    }

    // The given place where an edge meets the box above or below it.
    [[nodiscard]] std::optional<float> offset_of(std::size_t edge, bool at_upper) const
    {
        return at_upper != edges_[edge].is_back ? edges_[edge].from_offset : edges_[edge].to_offset;
    }

    // --- order -------------------------------------------------------------

    void order_layers()
    {
        // Depth first, so that connected boxes start close to each other.
        std::vector<bool> seen(vertices_.size());
        std::vector<int> stack;
        for (std::size_t i = 0; i < boxes_.size(); ++i) {
            if (!seen[i] && vertices_[i].above.empty()) {
                stack.push_back(static_cast<int>(i));
            }
            while (!stack.empty()) {
                const int next = stack.back();
                stack.pop_back();
                if (seen[static_cast<std::size_t>(next)]) {
                    continue;
                }
                seen[static_cast<std::size_t>(next)] = true;
                layers_[static_cast<std::size_t>(vertex(next).rank)].push_back(next);
                stack.insert(stack.end(), vertex(next).below.rbegin(), vertex(next).below.rend());
            }
        }
        constexpr int sweeps = 12;
        places_.resize(vertices_.size());
        for (const auto& layer : layers_) {
            number(layer);
        }
        auto best = layers_;
        std::size_t fewest = crossings();
        for (int sweep = 0; sweep < sweeps && (fewest > 0 || sweep < 4); ++sweep) {
            if (sweep % 2 == 0) {
                for (std::size_t i = 1; i < layers_.size(); ++i) {
                    sort_layer(layers_[i], &Vertex::above, &Vertex::above_offsets);
                }
            } else {
                for (std::size_t i = layers_.size() - 1; i-- > 0;) {
                    sort_layer(layers_[i], &Vertex::below, &Vertex::below_offsets);
                }
            }
            if (const std::size_t now = crossings(); now <= fewest) {
                fewest = now;
                best = layers_;
            }
        }
        layers_ = std::move(best);
        for (const auto& layer : layers_) {
            number(layer);
        }
    }

    void number(const std::vector<int>& layer)
    {
        for (std::size_t i = 0; i < layer.size(); ++i) {
            places_[static_cast<std::size_t>(layer[i])] = static_cast<int>(i);
        }
    }

    // By the average place of the neighbours, and where on them the edges end.
    void sort_layer(std::vector<int>& layer, std::vector<int> Vertex::*neighbours, std::vector<float> Vertex::*offsets)
    {
        struct Entry {
            float place;
            int vertex;
        };
        std::vector<Entry> entries;
        for (const int index : layer) {
            const std::vector<int>& others = vertex(index).*neighbours;
            float sum = 0.0F;
            for (std::size_t i = 0; i < others.size(); ++i) {
                const float width = std::max(vertex(others[i]).size.width, 1.0F);
                sum += static_cast<float>(places_[static_cast<std::size_t>(others[i])]) + (vertex(index).*offsets)[i] / width;
            }
            const float own = static_cast<float>(places_[static_cast<std::size_t>(index)]);
            entries.push_back({others.empty() ? own : sum / static_cast<float>(others.size()), index});
        }
        std::ranges::stable_sort(entries, {}, &Entry::place);
        std::ranges::transform(entries, layer.begin(), &Entry::vertex);
        number(layer);
    }

    [[nodiscard]] std::size_t crossings()
    {
        std::size_t count = 0;
        std::vector<std::size_t> tree;  // Fenwick: how many edges end at a place or before it
        std::vector<int> ends;
        for (std::size_t i = 0; i + 1 < layers_.size(); ++i) {
            tree.assign(layers_[i + 1].size() + 1, 0);
            std::size_t added = 0;
            for (const int index : layers_[i]) {
                ends.clear();
                for (const int other : vertex(index).below) {
                    ends.push_back(places_[static_cast<std::size_t>(other)]);
                }
                for (const int end : ends) {
                    std::size_t before = 0;
                    for (auto at = static_cast<std::size_t>(end) + 1; at > 0; at &= at - 1) {
                        before += tree[at];
                    }
                    count += added - before;
                }
                for (const int end : ends) {
                    for (auto at = static_cast<std::size_t>(end) + 1; at < tree.size(); at += at & (~at + 1)) {
                        ++tree[at];
                    }
                }
                added += ends.size();
            }
        }
        return count;
    }

    // --- places ------------------------------------------------------------

    void place_across()
    {
        for (auto& layer : layers_) {
            float x = 0.0F;
            for (std::size_t i = 0; i < layer.size(); ++i) {
                x += i == 0 ? 0.0F : distance(layer[i - 1], layer[i]);
                vertex(layer[i]).x = x;
            }
            // Layers start in the middle of each other.
            for (const int index : layer) {
                vertex(index).x -= x / 2.0F;
            }
        }
        constexpr int rounds = 10;
        for (int round = 0; round < rounds; ++round) {
            for (std::size_t i = 1; i < layers_.size(); ++i) {
                pull(layers_[i], true, round >= rounds - 3);
            }
            for (std::size_t i = layers_.size() - 1; i-- > 0;) {
                pull(layers_[i], round >= rounds - 3, true);
            }
        }
    }

    // Between the middles of two neighbours in a layer.
    [[nodiscard]] float distance(int left, int right)
    {
        const Vertex& a = vertex(left);
        const Vertex& b = vertex(right);
        const float gap = a.is_box && b.is_box ? gaps_.box : gaps_.box * 0.6F;
        return (a.size.width + b.size.width) / 2.0F + gap;
    }

    // Moves the vertices of a layer to the middle of their neighbours. Where they would get too close, a group of them
    // goes to the place that is best for all (isotonic regression).
    void pull(const std::vector<int>& layer, bool to_above, bool to_below)
    {
        struct Group {
            float sum;
            float weight;
            std::size_t count;

            [[nodiscard]] float place() const noexcept { return sum / weight; }
        };
        std::vector<Group> groups;
        std::vector<float> shifts;  // from the first vertex if all are as close as possible
        for (std::size_t i = 0; i < layer.size(); ++i) {
            shifts.push_back(i == 0 ? 0.0F : shifts.back() + distance(layer[i - 1], layer[i]));
            const Vertex& moved = vertex(layer[i]);
            float sum = 0.0F;
            float weight = 0.0F;
            const auto add = [&](const std::vector<int>& others, const std::vector<float>& offsets) {
                for (std::size_t k = 0; k < others.size(); ++k) {
                    const Vertex& other = vertex(others[k]);
                    const float pulls = !moved.is_box && !other.is_box ? 4.0F : 1.0F;  // long edges are straight
                    sum += (other.x + offsets[k]) * pulls;
                    weight += pulls;
                }
            };
            if (to_above) {
                add(moved.above, moved.above_offsets);
            }
            if (to_below) {
                add(moved.below, moved.below_offsets);
            }
            const float wanted = weight > 0.0F ? sum / weight : moved.x;
            const float strength = weight > 0.0F ? weight : 0.1F;
            groups.push_back({(wanted - shifts.back()) * strength, strength, 1});
            while (groups.size() > 1 && groups[groups.size() - 2].place() > groups.back().place()) {
                const Group last = groups.back();
                groups.pop_back();
                groups.back().sum += last.sum;
                groups.back().weight += last.weight;
                groups.back().count += last.count;
            }
        }
        std::size_t i = 0;
        for (const Group& group : groups) {
            for (std::size_t end = i + group.count; i < end; ++i) {
                vertex(layer[i]).x = group.place() + shifts[i];
            }
        }
    }

    // --- result ------------------------------------------------------------

    // How far the border is above or below the middle of a box, at a distance from the middle.
    [[nodiscard]] float reach(int box, float offset) const
    {
        const LayerBox& shape = boxes_[static_cast<std::size_t>(box)];
        const float half = shape.size.height / 2.0F - shape.margin.height;
        const float part = std::min(1.0F, std::abs(offset) / std::max(shape.size.width / 2.0F - shape.margin.width, 1.0F));
        switch (shape.outline) {
        case LayerBox::Outline::ellipse: return half * std::sqrt(1.0F - part * part);
        case LayerBox::Outline::diamond: return half * (1.0F - part);
        case LayerBox::Outline::rectangle: break;
        }
        return half;
    }

    // Where the edges meet a box: side by side, in the order of the places they come from.
    void spread(std::vector<float>& offsets, bool at_bottom)
    {
        struct End {
            std::size_t edge;
            float x;
        };
        std::vector<std::vector<End>> ends(boxes_.size());
        for (std::size_t i = 0; i < edges_.size(); ++i) {
            const auto& chain = chains_[i];
            const int box = at_bottom ? upper(i) : lower(i);
            const int other = chain.empty() ? (at_bottom ? lower(i) : upper(i)) : (at_bottom ? chain.front() : chain.back());
            ends[static_cast<std::size_t>(box)].push_back({i, vertex(other).x});
        }
        for (std::size_t box = 0; box < boxes_.size(); ++box) {
            std::ranges::stable_sort(ends[box], {}, &End::x);
            const float width = std::min((boxes_[box].size.width - 2.0F * boxes_[box].margin.width) * 0.7F, static_cast<float>(ends[box].size()) * 40.0F);
            for (std::size_t i = 0; i < ends[box].size(); ++i) {
                const std::size_t edge = ends[box][i].edge;
                const float place = (static_cast<float>(i) + 0.5F) / static_cast<float>(ends[box].size()) - 0.5F;
                offsets[edge] = offset_of(edge, at_bottom).value_or(place * width);
            }
        }
    }

    [[nodiscard]] LayeredResult finish()
    {
        LayeredResult result;
        const float layer_gap = has_labels_ ? gaps_.layer / 2.0F : gaps_.layer;
        std::vector<float> tops;
        std::vector<float> bottoms;
        float y = 0.0F;
        for (const auto& layer : layers_) {
            float height = 0.0F;
            for (const int index : layer) {
                height = std::max(height, vertex(index).size.height);
            }
            tops.push_back(y);
            bottoms.push_back(y + height);
            const bool is_beside_ports = (has_top_ && tops.size() == 1) || (has_bottom_ && tops.size() + 1 == layers_.size());
            y += height + (is_beside_ports ? port_gap : layer_gap);
        }
        float left = std::numeric_limits<float>::max();
        float right = std::numeric_limits<float>::lowest();
        for (const Vertex& vertex : vertices_) {
            left = std::min(left, vertex.x - vertex.size.width / 2.0F);
            right = std::max(right, vertex.x + vertex.size.width / 2.0F);
        }
        for (Vertex& vertex : vertices_) {
            vertex.x -= left;
        }
        result.size = {right - left, bottoms.back()};
        const auto middle_of = [&](int index) {
            const auto rank = static_cast<std::size_t>(vertex(index).rank);
            return DrawingPoint{vertex(index).x, (tops[rank] + bottoms[rank]) / 2.0F};
        };
        for (std::size_t i = 0; i < boxes_.size(); ++i) {
            result.boxes.push_back(middle_of(static_cast<int>(i)));
        }

        std::vector<float> starts(edges_.size());
        std::vector<float> ends(edges_.size());
        spread(starts, true);
        spread(ends, false);
        for (std::size_t i = 0; i < edges_.size(); ++i) {
            const DrawingPoint start = middle_of(upper(i));
            const DrawingPoint end = middle_of(lower(i));
            // Edges leave and reach boxes straight, for the heads of arrows.
            const auto stub_at = [&](int box) { return is_port(static_cast<std::size_t>(box)) ? 0.0F : std::min(14.0F, layer_gap * 0.4F); };
            const float start_x = start.x + starts[i];
            const float end_x = end.x + ends[i];
            std::vector<DrawingPoint> route{{start_x, start.y + reach(upper(i), starts[i])},
                                            {start_x, bottoms[static_cast<std::size_t>(vertex(upper(i)).rank)] + stub_at(upper(i))}};
            DrawingPoint label{(start_x + end_x) / 2.0F, (start.y + end.y) / 2.0F};
            for (const int index : chains_[i]) {
                const auto rank = static_cast<std::size_t>(vertex(index).rank);
                route.push_back({vertex(index).x, tops[rank]});
                route.push_back({vertex(index).x, bottoms[rank]});
                if (vertex(index).size.width > 0.0F) {
                    label = middle_of(index);
                }
            }
            route.push_back({end_x, tops[static_cast<std::size_t>(vertex(lower(i)).rank)] - stub_at(lower(i))});
            route.push_back({end_x, end.y - reach(lower(i), ends[i])});
            if (edges_[i].is_back) {
                std::ranges::reverse(route);
            }
            result.routes.push_back(std::move(route));
            result.labels.push_back(label);
        }
        return result;
    }

    std::span<const LayerBox> boxes_;
    std::span<const LayerEdge> edges_;
    LayerGaps gaps_;
    bool has_labels_ = false;
    bool has_top_ = false;     // ports
    bool has_bottom_ = false;
    std::vector<int> ranks_;      // of the boxes
    std::vector<Vertex> vertices_;  // the boxes first
    std::vector<std::vector<int>> chains_;  // the vertices between the ends of each edge
    std::vector<std::vector<int>> layers_;
    std::vector<int> places_;  // of the vertices in their layers
};

}  // namespace

void find_back_edges(std::size_t box_count, std::span<LayerEdge> edges)
{
        std::vector<std::vector<std::size_t>> outgoing(box_count);
    std::vector<int> incoming(box_count);
    for (std::size_t i = 0; i < edges.size(); ++i) {
        outgoing[static_cast<std::size_t>(edges[i].from)].push_back(i);
        ++incoming[static_cast<std::size_t>(edges[i].to)];
    }
    enum class State : std::uint8_t { fresh, open, done };
    std::vector<State> states(box_count, State::fresh);
    struct Step {
        std::size_t box;
        std::size_t next;
    };
    const auto visit = [&](std::size_t first) {
        std::vector<Step> path{{first, 0}};
        states[first] = State::open;
        while (!path.empty()) {
            Step& step = path.back();
            if (step.next == outgoing[step.box].size()) {
                states[step.box] = State::done;
                path.pop_back();
                continue;
            }
            const std::size_t edge = outgoing[step.box][step.next++];
            const auto target = static_cast<std::size_t>(edges[edge].to);
            if (states[target] == State::open) {
                edges[edge].is_back = true;
            } else if (states[target] == State::fresh) {
                states[target] = State::open;
                path.push_back({target, 0});
            }
        }
    };
    for (const bool only_sources : {true, false}) {
        for (std::size_t i = 0; i < box_count; ++i) {
            if (states[i] == State::fresh && (!only_sources || incoming[i] == 0)) {
                visit(i);
            }
        }
    }
}

LayeredResult lay_out_layers(std::span<const LayerBox> boxes, std::span<const LayerEdge> edges, const LayerGaps& gaps)
{
    return boxes.empty() ? LayeredResult{} : LayeredLayout{boxes, edges, gaps}.run();
}

}  // namespace previewer::detail
