#pragma once
// Collects nodes, groups and edges by name; not for use outside src/diagram.

#include "diagram/diagram_text.h"

#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

namespace previewer::detail {

class GraphBuilder {
public:
    // The node of this name, made if needed. A node gets into the open group when it is made or declared there.
    [[nodiscard]] int node(std::wstring_view name, std::wstring_view label, bool is_declared);
    [[nodiscard]] GraphNode& at(int node) { return diagram_.nodes[static_cast<std::size_t>(node)]; }
    [[nodiscard]] std::vector<GraphNode>& nodes() noexcept { return diagram_.nodes; }

    // The shape is known, so the reader does not choose it at the end.
    void set_shape(int node, NodeShape shape);
    [[nodiscard]] bool has_shape(int node) const { return has_shape_[static_cast<std::size_t>(node)]; }

    void open_group(std::wstring_view name, std::wstring label);
    void open_braces();                     // that are no group
    [[nodiscard]] bool close();             // false if nothing is open
    [[nodiscard]] int open_group() const noexcept;  // -1 if there is none

    void add_edge(GraphEdge edge);

    // Hides a node with its edges and notes. Returns false if there is no such node.
    [[nodiscard]] bool remove(std::wstring_view name);
    void remove_unlinked();

    [[nodiscard]] GraphDiagram finish(const CommonParts& parts);

private:
    static constexpr int only_braces = -2;

    void remove_notes_of_removed();

    GraphDiagram diagram_;
    std::vector<bool> has_shape_;  // of nodes
    std::vector<bool> is_removed_;  // too
    std::vector<int> open_;
    std::unordered_map<std::wstring, int> node_indexes_;
    std::unordered_map<std::wstring, int> group_indexes_;
};

}  // namespace previewer::detail
