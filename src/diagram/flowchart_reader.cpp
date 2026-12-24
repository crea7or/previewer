// Flowcharts of Mermaid.

#include "diagram/graph_builder.h"

#include <algorithm>
#include <array>

namespace previewer::detail {
namespace {

struct Brackets {
    std::wstring_view open;
    std::wstring_view close;
    NodeShape shape;
};
// Longer ones before those they start with.
constexpr auto brackets = std::to_array<Brackets>({
    {L"(((", L")))", NodeShape::double_circle},
    {L"((", L"))", NodeShape::circle},
    {L"([", L"])", NodeShape::stadium},
    {L"[[", L"]]", NodeShape::subroutine},
    {L"[(", L")]", NodeShape::cylinder},
    {L"{{", L"}}", NodeShape::hexagon},
    {L"[/", L"/]", NodeShape::slanted},
    {L"[/", L"\\]", NodeShape::hexagon},
    {L"[\\", L"\\]", NodeShape::slanted_back},
    {L"[\\", L"/]", NodeShape::hexagon},
    {L"[", L"]", NodeShape::rectangle},
    {L"(", L")", NodeShape::rounded},
    {L"{", L"}", NodeShape::diamond},
    {L">", L"]", NodeShape::rectangle},
});

struct ShapeName {
    std::wstring_view name;
    NodeShape shape;
};
constexpr auto shape_names = std::to_array<ShapeName>({
    {L"rect", NodeShape::rectangle}, {L"rounded", NodeShape::rounded}, {L"stadium", NodeShape::stadium},
    {L"circle", NodeShape::circle}, {L"circ", NodeShape::circle}, {L"diam", NodeShape::diamond},
    {L"diamond", NodeShape::diamond}, {L"decision", NodeShape::diamond}, {L"hex", NodeShape::hexagon},
    {L"cyl", NodeShape::cylinder}, {L"db", NodeShape::cylinder}, {L"database", NodeShape::cylinder},
    {L"subproc", NodeShape::subroutine}, {L"lean-r", NodeShape::slanted}, {L"lean-l", NodeShape::slanted_back},
    {L"dbl-circ", NodeShape::double_circle},
});

struct Link {
    LineStyle line = LineStyle::solid;
    ArrowHead start = ArrowHead::none;
    ArrowHead end = ArrowHead::none;
    std::wstring label;
};

class FlowchartReader {
public:
    FlowchartReader(std::span<const Line> lines, Direction direction) noexcept : lines_{lines}
    {
        common_.direction = direction;
    }

    [[nodiscard]] GraphDiagram run()
    {
        while (!lines_.done()) {
            Line line = lines_.take();
            // A quoted label can have several lines.
            while (std::ranges::count(line.text, L'"') % 2 != 0 && !lines_.done()) {
                line.text += L"\n" + lines_.take().text;
            }
            read(line);
        }
        for (GraphNode& node : builder_.nodes()) {
            if (node.label.empty()) {
                node.label = node.name;
            }
        }
        return builder_.finish(common_);
    }

private:
    void read(const Line& line)
    {
        // Only for the whole diagram. Inside of a subgraph it is about looks.
        const Direction direction = common_.direction;
        if (read_common(DiagramLanguage::mermaid, line, lines_, common_)) {
            if (builder_.open_group() >= 0) {
                common_.direction = direction;
            }
            return;
        }
        constexpr auto ignored = std::to_array<std::wstring_view>({L"style", L"linkStyle", L"classDef", L"class", L"click"});
        if (std::ranges::any_of(ignored, [&line](std::wstring_view word) {
                return line.text.starts_with(word) && line.text.size() > word.size() && line.text[word.size()] == L' ';
            })) {
            return;
        }
        Cursor cursor{line.text};
        while (!cursor.done()) {
            read_statement(cursor, line);
            cursor.skip_space();
            if (!cursor.done() && !cursor.take(L";")) {
                fail_at(line);
            }
            cursor.skip_space();
        }
    }

    void read_statement(Cursor& cursor, const Line& line)
    {
        if (cursor.take_word(L"subgraph")) {
            read_subgraph(cursor);
            return;
        }
        if (cursor.rest() == L"end" || cursor.rest().starts_with(L"end;")) {
            cursor.advance(3);
            if (!builder_.close()) {
                fail_at(line);
            }
            return;
        }
        std::vector<int> from = read_nodes(cursor, line);
        for (;;) {
            cursor.skip_space();
            if (cursor.done() || cursor.peek() == L';') {
                return;
            }
            const Link link = read_link(cursor, line);
            const std::vector<int> to = read_nodes(cursor, line);
            for (const int first : from) {
                for (const int second : to) {
                    builder_.add_edge(GraphEdge{.from = {first}, .to = {second}, .label = link.label, .line = link.line,
                                                .start = link.start, .end = link.end});
                }
            }
            from = to;
        }
    }

    // subgraph NAME, NAME [text], "text" or some words
    void read_subgraph(Cursor& cursor)
    {
        const auto text = cursor.rest();
        cursor.move_to(cursor.position() + text.size());
        const auto bracket = text.find(L'[');
        if (bracket != std::wstring_view::npos && bracket > 0 && text.ends_with(L']')) {
            builder_.open_group(trimmed(text.substr(0, bracket)), label(text.substr(bracket + 1, text.size() - bracket - 2)));
            return;
        }
        const std::wstring name = text.empty() ? L"subgraph " + std::to_wstring(++unnamed_) : std::wstring{text};
        builder_.open_group(name, label(text));
    }

    [[nodiscard]] static std::wstring label(std::wstring_view text)
    {
        text = trimmed(text);
        if (text.size() >= 2 && text.starts_with(L'"') && text.ends_with(L'"')) {
            text = text.substr(1, text.size() - 2);
        }
        std::wstring result = label_text(DiagramLanguage::mermaid, text);
        // Icons of a font that is not here: "fa:fa-car".
        for (std::size_t start = result.find(L"fa:fa-"); start != std::wstring::npos; start = result.find(L"fa:fa-", start)) {
            result.erase(start, result.find_first_of(L" \n", start) - start);
        }
        return std::wstring{trimmed(result)};
    }

    // A, or A & B & C
    [[nodiscard]] std::vector<int> read_nodes(Cursor& cursor, const Line& line)
    {
        std::vector<int> nodes;
        do {
            cursor.skip_space();
            nodes.push_back(read_node(cursor, line));
            cursor.skip_space();
            if (nodes.size() > DiagramLimits::nodes) {
                fail_too_large();
            }
        } while (cursor.take(L"&"));
        return nodes;
    }

    // Names can have a '-' that does not start a link.
    [[nodiscard]] static std::wstring take_node_name(Cursor& cursor)
    {
        std::wstring name;
        for (;;) {
            name += cursor.take_name();
            const wchar_t next = cursor.peek(1);
            const bool goes_on = cursor.peek() == L'-' && !name.empty() && next != L'-' && next != L'.' && next != L' ' && next != 0;
            if (!goes_on) {
                return name;
            }
            name += L'-';
            cursor.advance();
        }
    }

    [[nodiscard]] int read_node(Cursor& cursor, const Line& line)
    {
        const std::wstring name = take_node_name(cursor);
        if (name.empty()) {
            fail_at(line);
        }
        const int node = builder_.node(name, L"", true);
        if (cursor.take(L"@{")) {
            read_settings(cursor, node, line);
        } else {
            read_shape(cursor, node, line);
        }
        if (cursor.take(L":::")) {
            static_cast<void>(cursor.take_name());
        }
        return node;
    }

    void read_shape(Cursor& cursor, int node, const Line& line)
    {
        const std::size_t start = cursor.position();
        bool is_open = false;
        for (const Brackets& known : brackets) {
            if (!cursor.take(known.open)) {
                continue;
            }
            is_open = true;
            cursor.skip_space();
            const std::size_t inside = cursor.position();
            if (const auto quoted = cursor.take_quoted()) {
                cursor.skip_space();
                if (cursor.take(known.close)) {
                    finish_shape(node, known.shape, *quoted);
                    return;
                }
                cursor.move_to(inside);
            }
            const auto text = cursor.take_until(known.close);
            if (text && text->find(L'"') == std::wstring_view::npos) {
                finish_shape(node, known.shape, *text);
                return;
            }
            cursor.move_to(start);
        }
        if (is_open) {
            fail_at(line);
        }
    }

    void finish_shape(int node, NodeShape shape, std::wstring_view text)
    {
        builder_.set_shape(node, shape);
        builder_.at(node).label = label(text);
    }

    // A@{ shape: diam, label: "text" }
    void read_settings(Cursor& cursor, int node, const Line& line)
    {
        for (;;) {
            cursor.skip_space();
            if (cursor.take(L"}")) {
                return;
            }
            const auto key = cursor.take_until(L":");
            if (!key) {
                fail_at(line);
            }
            cursor.skip_space();
            const auto quoted = cursor.take_quoted();
            const auto value = quoted ? *quoted : trimmed(cursor.rest().substr(0, cursor.rest().find_first_of(L",}")));
            cursor.advance(quoted ? 0 : value.size());
            if (trimmed(*key) == L"label") {
                builder_.at(node).label = label(value);
            } else if (trimmed(*key) == L"shape") {
                const auto shape = std::ranges::find(shape_names, value, &ShapeName::name);
                builder_.set_shape(node, shape == shape_names.end() ? NodeShape::rectangle : shape->shape);
            }
            cursor.skip_space();
            static_cast<void>(cursor.take(L","));
        }
    }

    [[nodiscard]] static ArrowHead take_head(Cursor& cursor, bool is_long) noexcept
    {
        if (cursor.take(L">")) {
            return ArrowHead::filled;
        }
        const wchar_t mark = cursor.peek();
        const wchar_t next = cursor.peek(1);
        if ((mark == L'x' || mark == L'o') && (is_long || next == L' ' || next == L'|' || next == 0)) {
            cursor.advance();
            return mark == L'x' ? ArrowHead::cross : ArrowHead::circle;
        }
        return ArrowHead::none;
    }

    // "-->", "---", "-.->", "==>", "<-->", "--o", "~~~", with a text as "-- text -->" or "-->|text|"
    [[nodiscard]] Link read_link(Cursor& cursor, const Line& line)
    {
        Link link;
        if (cursor.count(L'~') >= 3) {
            link.line = LineStyle::hidden;
            return link;
        }
        const wchar_t next = cursor.peek(1);
        if (next == L'-' || next == L'=') {
            if (cursor.take(L"<")) {
                link.start = ArrowHead::filled;
            } else if (cursor.take(L"x")) {
                link.start = ArrowHead::cross;
            } else if (cursor.take(L"o")) {
                link.start = ArrowHead::circle;
            }
        }
        std::optional<std::wstring_view> text;
        if (cursor.peek() == L'-' && cursor.peek(1) == L'.') {
            link.line = LineStyle::dashed;
            cursor.advance();
            static_cast<void>(cursor.count(L'.'));
            if (cursor.count(L'-') == 0) {
                text = cursor.take_until(L".-");
                if (!text) {
                    fail_at(line);
                }
            }
            link.end = take_head(cursor, false);
        } else {
            const wchar_t mark = cursor.peek() == L'=' ? L'=' : L'-';
            link.line = mark == L'=' ? LineStyle::thick : LineStyle::solid;
            const std::size_t length = cursor.count(mark);
            if (length < 2) {
                fail_at(line);
            }
            link.end = take_head(cursor, length > 2);
            if (length == 2 && link.end == ArrowHead::none) {
                text = cursor.take_until(mark == L'=' ? L"==" : L"--");
                if (!text) {
                    fail_at(line);
                }
                link.end = take_head(cursor, cursor.count(mark) > 0);
            }
        }
        if (text) {
            while (text->ends_with(L'.')) {
                text->remove_suffix(1);
            }
            link.label = label(*text);
        }
        cursor.skip_space();
        if (cursor.take(L"|")) {
            const auto inside = cursor.take_until(L"|");
            if (!inside) {
                fail_at(line);
            }
            link.label = label(*inside);
        }
        return link;
    }

    LineReader lines_;
    CommonParts common_;
    GraphBuilder builder_;
    int unnamed_ = 0;
};

}  // namespace

GraphDiagram read_flowchart(std::span<const Line> lines, Direction direction)
{
    return FlowchartReader{lines, direction}.run();
}

}  // namespace previewer::detail
