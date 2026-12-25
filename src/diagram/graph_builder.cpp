#include "diagram/graph_builder.h"

#include <algorithm>
#include <ranges>
#include <utility>

namespace previewer::detail {

int GraphBuilder::node(std::wstring_view name, std::wstring_view label, bool is_declared)
{
    const std::wstring key{name};
    const auto [found, is_new] = node_indexes_.try_emplace(key, static_cast<int>(diagram_.nodes.size()));
    if (is_new) {
        if (diagram_.nodes.size() >= DiagramLimits::nodes) {
            fail_too_large();
        }
        diagram_.nodes.push_back(GraphNode{.name = key, .label = std::wstring{label}, .group = open_group()});
        has_shape_.push_back(false);
        is_removed_.push_back(false);
    } else if (is_declared && at(found->second).group < 0) {
        at(found->second).group = open_group();
    }
    return found->second;
}

void GraphBuilder::set_shape(int node, NodeShape shape)
{
    at(node).shape = shape;
    has_shape_[static_cast<std::size_t>(node)] = true;
}

void GraphBuilder::open_group(std::wstring_view name, std::wstring label)
{
    if (open_.size() >= DiagramLimits::depth || diagram_.groups.size() >= DiagramLimits::groups) {
        fail_too_large();
    }
    const int parent = open_group();
    const auto [found, is_new] = group_indexes_.try_emplace(std::wstring{name}, static_cast<int>(diagram_.groups.size()));
    if (is_new) {
        diagram_.groups.push_back(GraphGroup{.name = std::wstring{name}, .label = std::move(label), .parent = parent});
    } else if (diagram_.groups[static_cast<std::size_t>(found->second)].parent != parent) {
        throw DiagramError{L"Two groups have the name " + found->first.substr(0, 40) + L"."};
    }
    open_.push_back(found->second);
}

void GraphBuilder::open_braces()
{
    if (open_.size() >= DiagramLimits::depth) {
        fail_too_large();
    }
    open_.push_back(only_braces);
}

bool GraphBuilder::close()
{
    if (open_.empty()) {
        return false;
    }
    open_.pop_back();
    return true;
}

int GraphBuilder::open_group() const noexcept
{
    const auto groups = open_ | std::views::reverse;
    const auto found = std::ranges::find_if(groups, [](int group) { return group != only_braces; });
    return found == groups.end() ? -1 : *found;
}

void GraphBuilder::add_edge(GraphEdge edge)
{
    if (diagram_.edges.size() >= DiagramLimits::edges) {
        fail_too_large();
    }
    diagram_.edges.push_back(std::move(edge));
}

bool GraphBuilder::remove(std::wstring_view name)
{
    const std::wstring key{name};
    const auto found = node_indexes_.find(key);
    if (found == node_indexes_.end() || group_indexes_.contains(key)) {
        return false;
    }
    is_removed_[static_cast<std::size_t>(found->second)] = true;
    return true;
}

void GraphBuilder::remove_unlinked()
{
    std::vector<bool> is_linked(diagram_.nodes.size());
    for (const GraphEdge& edge : diagram_.edges) {
        is_linked[static_cast<std::size_t>(edge.from.index)] = true;
        is_linked[static_cast<std::size_t>(edge.to.index)] = true;
    }
    for (std::size_t i = 0; i < is_linked.size(); ++i) {
        is_removed_[i] = is_removed_[i] || !is_linked[i];
    }
}

void GraphBuilder::remove_notes_of_removed()
{
    const std::vector<bool> was_removed = is_removed_;
    std::vector<bool> has_subject(diagram_.nodes.size());
    std::vector<bool> had_subject(diagram_.nodes.size());
    for (const GraphEdge& edge : diagram_.edges) {
        for (const auto& [note, subject] : {std::pair{edge.from.index, edge.to.index}, std::pair{edge.to.index, edge.from.index}}) {
            const bool is_gone = was_removed[static_cast<std::size_t>(subject)];
            has_subject[static_cast<std::size_t>(note)] = has_subject[static_cast<std::size_t>(note)] || !is_gone;
            had_subject[static_cast<std::size_t>(note)] = had_subject[static_cast<std::size_t>(note)] || is_gone;
        }
    }
    for (std::size_t i = 0; i < diagram_.nodes.size(); ++i) {
        is_removed_[i] = was_removed[i] || (diagram_.nodes[i].shape == NodeShape::note && had_subject[i] && !has_subject[i]);
    }
}

GraphDiagram GraphBuilder::finish(const CommonParts& parts)
{
    if (!open_.empty()) {
        throw DiagramError{L"A group has no end."};
    }
    remove_notes_of_removed();
    std::erase_if(diagram_.edges, [this](const GraphEdge& edge) {
        return is_removed_[static_cast<std::size_t>(edge.from.index)] || is_removed_[static_cast<std::size_t>(edge.to.index)];
    });
    // Edges can name a group, even before it is there. It looked like a node until now.
    std::vector<GraphNode> nodes;
    std::vector<GraphEnd> ends(diagram_.nodes.size());
    for (std::size_t i = 0; i < diagram_.nodes.size(); ++i) {
        if (is_removed_[i]) {
            continue;
        }
        if (const auto group = group_indexes_.find(diagram_.nodes[i].name); group != group_indexes_.end()) {
            ends[i] = GraphEnd{group->second, true};
        } else {
            ends[i] = GraphEnd{static_cast<int>(nodes.size()), false};
            nodes.push_back(std::move(diagram_.nodes[i]));
        }
    }
    diagram_.nodes = std::move(nodes);
    const auto is_inside = [this](const GraphEnd& inner, const GraphEnd& outer) {
        int group = inner.is_group ? inner.index : diagram_.nodes[static_cast<std::size_t>(inner.index)].group;
        while (outer.is_group && group >= 0) {
            if (group == outer.index) {
                return true;
            }
            group = diagram_.groups[static_cast<std::size_t>(group)].parent;
        }
        return false;
    };
    for (GraphEdge& edge : diagram_.edges) {
        edge.from = ends[static_cast<std::size_t>(edge.from.index)];
        edge.to = ends[static_cast<std::size_t>(edge.to.index)];
        const bool is_loop = edge.from == edge.to;
        if (!is_loop && (is_inside(edge.from, edge.to) || is_inside(edge.to, edge.from))) {
            throw DiagramError{L"An arrow between a group and its own content is not supported."};
        }
    }
    if (diagram_.nodes.empty()) {
        throw DiagramError{L"The diagram has nothing to draw."};
    }
    diagram_.texts = parts.texts;
    diagram_.direction = parts.direction;
    return std::move(diagram_);
}

}  // namespace previewer::detail
