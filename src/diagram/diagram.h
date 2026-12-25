#pragma once
// Diagrams written as text, in the languages of PlantUML and Mermaid.
//
// Both languages are read into the same two models. A statement that is not known makes the whole diagram
// fail: the source is better than a diagram with something missing. Only looks, such as colours, are ignored.

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace previewer {

// --- sequence diagrams -----------------------------------------------------

enum class ParticipantKind : std::uint8_t { box, actor, boundary, control, entity, database };

struct Participant {
    std::wstring name;  // that messages use
    std::wstring label;
    ParticipantKind kind = ParticipantKind::box;
};

// A frame around neighbouring participants.
struct ParticipantBox {
    std::wstring label;
    int first = 0;
    int last = -1;
};

enum class ArrowHead : std::uint8_t { none, filled, open, cross, circle, triangle, diamond, filled_diamond };
enum class LineStyle : std::uint8_t { solid, dashed, thick, hidden };

inline constexpr int left_edge = -1;  // in place of a participant: messages from or to the outside
inline constexpr int right_edge = -2;

struct SequenceEvent {
    enum class Kind : std::uint8_t {
        message,
        note,        // from `from` to `to`; beside it if `side` is set
        reference,   // like a note over participants
        activate,    // `from`
        deactivate,  // `from`
        create,      // `from`, by the next message to it
        destroy,     // `from`
        begin_group,
        next_part,  // "else"
        end_group,
        divider,
        delay,
    };
    enum class Side : std::uint8_t { over, left, right };

    Kind kind = Kind::message;
    int from = 0;
    int to = 0;
    std::wstring text;
    std::wstring keyword;  // of a group: "alt", "loop"
    LineStyle line = LineStyle::solid;
    ArrowHead start = ArrowHead::none;
    ArrowHead end = ArrowHead::filled;
    Side side = Side::over;
    bool is_parallel = false;  // at the same height as the message before
};

// The time between two events, shown beside the diagram.
struct SequenceDuration {
    std::size_t first = 0;  // indexes of events
    std::size_t last = 0;
    std::wstring text;
};

// What can be around every kind of diagram.
struct DiagramTexts {
    std::wstring header;  // above the title
    std::wstring title;
    std::vector<std::wstring> remarks;  // below the diagram: legend, caption, footer
};

struct SequenceDiagram {
    DiagramTexts texts;
    std::vector<Participant> participants;
    std::vector<ParticipantBox> boxes;
    std::vector<SequenceEvent> events;
    std::vector<SequenceDuration> durations;
    bool repeats_participants = true;  // at the bottom
};

// --- boxes and arrows: flowcharts, class, component, use case and state diagrams ---

enum class NodeShape : std::uint8_t {
    rectangle,
    rounded,
    stadium,
    ellipse,
    circle,
    double_circle,
    diamond,
    hexagon,
    cylinder,
    subroutine,
    slanted,       // to the right
    slanted_back,  // to the left
    trapezoid,
    trapezoid_down,  // the longer side is above
    document,
    manual_input,
    component,
    actor,
    lollipop,  // an interface of a component
    note,
    start,
    end,
    bar,
    members,  // a class: title and rows
};

struct MemberRow {
    std::wstring text;
    bool is_separator = false;  // a line, with an optional title
};

struct GraphNode {
    std::wstring name;
    std::wstring label;
    std::wstring stereotype;
    std::vector<MemberRow> rows;
    NodeShape shape = NodeShape::rectangle;
    int group = -1;
};

struct GraphGroup {
    std::wstring name;
    std::wstring label;
    int parent = -1;  // always a smaller index
};

// What an edge joins: a node or a group.
struct GraphEnd {
    int index = 0;
    bool is_group = false;

    friend bool operator==(const GraphEnd&, const GraphEnd&) = default;
};

struct GraphEdge {
    GraphEnd from;
    GraphEnd to;
    std::wstring label;
    std::wstring from_label;  // such as "1..*"
    std::wstring to_label;
    LineStyle line = LineStyle::solid;
    ArrowHead start = ArrowHead::none;
    ArrowHead end = ArrowHead::none;
};

enum class Direction : std::uint8_t { down, up, right, left };

struct GraphDiagram {
    DiagramTexts texts;
    Direction direction = Direction::down;
    std::vector<GraphNode> nodes;
    std::vector<GraphGroup> groups;
    std::vector<GraphEdge> edges;
};

using Diagram = std::variant<SequenceDiagram, GraphDiagram>;

// --- reading ---------------------------------------------------------------

struct DiagramLimits {
    static constexpr std::size_t text = 256 * 1024;  // characters
    static constexpr std::size_t participants = 100;
    static constexpr std::size_t events = 3'000;
    static constexpr std::size_t nodes = 500;
    static constexpr std::size_t rows = 5'000;  // of all nodes
    static constexpr std::size_t groups = 100;
    static constexpr std::size_t depth = 20;  // of groups inside of groups
    static constexpr std::size_t edges = 1'000;
    static constexpr std::size_t diagrams = 50;  // in one file
    static constexpr std::size_t work = 8'000;  // for all diagrams of a file or document, see work_of()
};

// One of several diagrams in a file.
struct DiagramBlock {
    std::wstring source;
    std::wstring problem;  // empty if it can be drawn
};

struct ParsedDiagrams {
    std::vector<Diagram> diagrams;  // empty if the text, or a part of it, cannot be drawn
    std::wstring problem;           // then: why, for the user
    std::vector<DiagramBlock> blocks;  // then: all of them, if some can be drawn
};

enum class DiagramLanguage : std::uint8_t { plantuml, mermaid };

// How much there is to lay out and to draw: 20 to 60 microseconds for each unit. A short text can describe a lot,
// as "A & B --> C & D" has four arrows.
[[nodiscard]] std::size_t work_of(const Diagram& diagram) noexcept;

[[nodiscard]] ParsedDiagrams parse_diagrams(DiagramLanguage language, std::wstring_view text);

}  // namespace previewer
