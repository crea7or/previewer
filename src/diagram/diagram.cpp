// Finds the diagrams in a text and their kind.

#include "diagram/diagram.h"

#include "diagram/diagram_text.h"
#include "highlight/language.h"

#include <algorithm>
#include <array>

namespace previewer {
namespace {

using namespace detail;

struct Source {
    std::vector<Line> lines;
    std::wstring title;    // Mermaid can have it before the diagram
    std::wstring problem;  // if it cannot be read
    std::size_t begin = 0;  // in the text
    std::size_t end = 0;
};

// Calls `action` with each line, without the spaces around it, and its number.
template <typename Action>
void for_each_line(std::wstring_view text, Action action)
{
    std::size_t number = 1;
    for (std::size_t begin = 0; begin < text.size(); ++number) {
        const std::size_t end = std::min(text.find(L'\n', begin), text.size());
        action(trimmed(text.substr(begin, end - begin)), number);
        begin = end + 1;
    }
}

[[noreturn]] void fail_without_end(std::wstring_view what, std::size_t line)
{
    throw DiagramError{L"The " + std::wstring{what} + L" that starts in line " + std::to_wstring(line) + L" has no end."};
}

[[nodiscard]] std::wstring unsupported_kind(std::wstring_view kind)
{
    return L"Diagrams of the kind \x201C" + std::wstring{kind.substr(0, 40)} + L"\x201D are not supported.";
}

// Finds the diagrams between @startuml and @enduml, or takes the whole text if there is none. Without comments.
class PlantumlSplitter {
public:
    explicit PlantumlSplitter(std::wstring_view text) noexcept : text_{text} {}

    [[nodiscard]] std::vector<Source> run()
    {
        for_each_line(text_, [this](std::wstring_view line, std::size_t number) { read(line, number); });
        if (comment_ != 0) {
            fail_without_end(L"comment", comment_);
        }
        if (start_ != 0) {
            fail_without_end(L"diagram", start_);
        }
        if (sources_.empty()) {
            sources_.push_back(std::move(whole_));
        }
        return std::move(sources_);
    }

private:
    void read(std::wstring_view line, std::size_t number)
    {
        const bool is_other_kind = start_ != 0 && kind_ != L"uml";
        if (!is_other_kind) {
            line = without_comment(line, number);
        }
        if (line.starts_with(L"@start") || line.starts_with(L"@end")) {
            read_mark(line, number);
        } else if (!line.empty() && !is_other_kind && (start_ != 0 || sources_.empty())) {
            std::vector<Line>& lines = start_ != 0 ? sources_.back().lines : whole_.lines;
            if (goes_on_ && !lines.empty()) {
                lines.back().text.back() = L' ';
                lines.back().text += line;
            } else {
                lines.push_back(Line{std::wstring{line}, number});
            }
            goes_on_ = line.ends_with(L'\\') && !line.ends_with(L"\\\\");
        }
    }

    [[nodiscard]] std::wstring_view without_comment(std::wstring_view line, std::size_t number)
    {
        const bool starts = comment_ == 0 && line.starts_with(L"/'");
        if (starts) {
            comment_ = number;
            line.remove_prefix(2);
        }
        if (comment_ != 0) {
            const auto end = line.find(L"'/");
            if (end == std::wstring_view::npos) {
                return {};
            }
            comment_ = 0;
            line = trimmed(line.substr(end + 2));
        }
        return line.starts_with(L'\'') ? std::wstring_view{} : line;
    }

    void read_mark(std::wstring_view line, std::size_t number)
    {
        const bool is_start = line.starts_with(L"@start");
        const auto name = line.substr(is_start ? 6 : 4);
        const auto is_letter = [](wchar_t ch) { return ch >= L'a' && ch <= L'z'; };
        const auto kind = name.substr(0, static_cast<std::size_t>(std::ranges::find_if_not(name, is_letter) - name.begin()));
        goes_on_ = false;
        if (is_start) {
            if (start_ != 0) {
                fail_without_end(L"diagram", start_);
            }
            start_ = number;
            kind_ = kind;
            Source& source = sources_.emplace_back();
            source.begin = static_cast<std::size_t>(line.data() - text_.data());
            source.problem = kind == L"uml" ? std::wstring{} : unsupported_kind(kind);
            return;
        }
        if (start_ == 0 && !sources_.empty()) {
            return;  // one too many: nothing is missing
        }
        if (start_ == 0 || kind != kind_) {
            throw DiagramError{L"The end of a diagram in line " + std::to_wstring(number) + L" has no beginning."};
        }
        start_ = 0;
        sources_.back().end = static_cast<std::size_t>(line.data() - text_.data()) + line.size();
    }

    std::wstring_view text_;
    std::vector<Source> sources_;
    Source whole_;
    std::wstring_view kind_;   // of the open diagram
    std::size_t start_ = 0;    // its line, or 0
    std::size_t comment_ = 0;  // line of the open comment, or 0
    bool goes_on_ = false;     // the last line ended with a backslash
};

// Statements of Mermaid end with the line or a semicolon, except in quotes and brackets.
class StatementSplitter {
public:
    // Calls `action` with the statements of a line.
    template <typename Action>
    void split(std::wstring_view line, Action action)
    {
        if (kind_.empty()) {
            kind_ = line.substr(0, line.find_first_of(L" \t;"));
        }
        const bool is_state = kind_.starts_with(L"stateDiagram");
        if (is_state && in_note_) {
            in_note_ = !starts_with_word(line, L"end note");
            action(line);
            return;
        }
        in_note_ = is_state && starts_with_word(line, L"note") && line.find_first_of(L":\"") == std::wstring_view::npos;
        const bool has_quotes = kind_ != L"sequenceDiagram";
        const bool is_flowchart = kind_ == L"graph" || kind_.starts_with(L"flowchart");
        is_quoted_ = is_quoted_ && is_flowchart;  // only there texts have several lines
        int depth = 0;
        bool in_link_text = false;
        std::size_t start = 0;
        for (std::size_t i = 0; i < line.size(); ++i) {
            const wchar_t ch = line[i];
            if (ch == L'"' && has_quotes) {
                is_quoted_ = !is_quoted_;
            }
            if (is_quoted_) {
                continue;
            }
            if (is_flowchart) {
                depth += ch == L'(' || ch == L'[' || ch == L'{' ? 1 : 0;
                depth -= depth > 0 && (ch == L')' || ch == L']' || ch == L'}') ? 1 : 0;
                in_link_text = in_link_text != (ch == L'|');
            }
            if (ch == L'#' && !is_about_looks(line.substr(start))) {
                i += entity_length(line.substr(i));
            } else if (ch == L';' && depth == 0 && !in_link_text) {
                action(trimmed(line.substr(start, i - start)));
                start = i + 1;
            }
        }
        action(trimmed(line.substr(start)));
    }

private:
    // There a '#' starts a colour.
    [[nodiscard]] static bool is_about_looks(std::wstring_view statement) noexcept
    {
        statement = trimmed(statement);
        return starts_with_word(statement, L"style") || starts_with_word(statement, L"classDef") ||
               starts_with_word(statement, L"linkStyle");
    }

    // Of "#35;" or "#quot;", without the last character. 0 if there is none.
    [[nodiscard]] static std::size_t entity_length(std::wstring_view text) noexcept
    {
        const auto end = text.substr(0, 10).find(L';');
        const auto is_name = [](wchar_t ch) {
            return (ch >= L'0' && ch <= L'9') || (ch >= L'a' && ch <= L'z') || (ch >= L'A' && ch <= L'Z');
        };
        const bool is_entity = end != std::wstring_view::npos && end > 1 && std::ranges::all_of(text.substr(1, end - 1), is_name);
        return is_entity ? end : 0;
    }

    std::wstring kind_;  // of the diagram
    bool is_quoted_ = false;
    bool in_note_ = false;
};

[[nodiscard]] Source read_mermaid_lines(std::wstring_view text)
{
    Source source;
    StatementSplitter splitter;
    bool in_settings = false;
    std::size_t directive = 0;  // line of the open one, or 0
    for_each_line(text, [&](std::wstring_view line, std::size_t number) {
        if (line == L"---" && (in_settings || source.lines.empty())) {
            in_settings = !in_settings;
        } else if (in_settings) {
            if (line.starts_with(L"title:")) {
                Cursor cursor{trimmed(line.substr(6))};
                const auto quoted = cursor.take_quoted();
                source.title = label_text(DiagramLanguage::mermaid, quoted.value_or(cursor.rest()));
            }
        } else if (directive != 0 || line.starts_with(L"%%{")) {
            const bool is_open = line.find(L"}%%") == std::wstring_view::npos;
            directive = !is_open ? 0 : directive != 0 ? directive : number;
        } else if (!line.empty() && !line.starts_with(L"%%")) {
            splitter.split(line, [&](std::wstring_view statement) {
                if (!statement.empty()) {
                    source.lines.push_back(Line{std::wstring{statement}, number});
                }
            });
        }
    });
    if (directive != 0) {
        fail_without_end(L"directive", directive);
    }
    return source;
}

// The statements of a PlantUML diagram that tell its kind: not the texts of notes and legends.
[[nodiscard]] std::vector<std::wstring_view> kind_statements(const std::vector<Line>& lines)
{
    std::vector<std::wstring_view> statements;
    std::wstring_view block;  // the word that has opened it
    for (const Line& line : lines) {
        const std::wstring_view text = line.text;
        if (!block.empty()) {
            const bool is_end = starts_with_word(text, L"end") ? starts_with_word(trimmed(text.substr(3)), block)
                                                               : starts_with_word(text, L"end" + std::wstring{block});
            block = is_end ? std::wstring_view{} : block;
            continue;
        }
        const auto word = text.substr(0, text.find(L' '));
        const auto rest = trimmed(text.substr(word.size()));
        if (starts_with_arrow(rest) || rest.starts_with(L':')) {
            continue;  // the word is a name
        }
        const auto is_one_of = [word](std::span<const std::wstring_view> words) {
            return std::ranges::any_of(words, [word](std::wstring_view known) { return equals_ignore_case(known, word); });
        };
        constexpr auto notes = std::to_array<std::wstring_view>({L"note", L"rnote", L"hnote", L"ref"});
        constexpr auto texts = std::to_array<std::wstring_view>({L"title", L"header", L"footer", L"caption"});
        const bool is_note_block = is_one_of(notes) && rest.find_first_of(L":\"") == std::wstring_view::npos;
        if (is_note_block || (is_one_of(texts) && rest.empty()) || equals_ignore_case(word, L"legend")) {
            block = word;
        } else {
            statements.push_back(text);
        }
    }
    return statements;
}

// The statements themselves tell the kind of a PlantUML diagram.
[[nodiscard]] Diagram read_plantuml(const Source& source)
{
    if (source.lines.empty()) {
        throw DiagramError{L"The diagram is empty."};
    }
    constexpr auto sequence_words = std::to_array<std::wstring_view>(
        {L"participant", L"activate", L"deactivate", L"autonumber", L"alt", L"opt", L"loop", L"return"});
    constexpr auto graph_words = std::to_array<std::wstring_view>({L"class", L"interface", L"enum", L"abstract", L"state",
                                                                   L"component", L"usecase", L"package", L"object", L"node"});
    const auto statements = kind_statements(source.lines);
    const auto has_any = [&statements](std::span<const std::wstring_view> words) {
        return std::ranges::any_of(statements, [words](std::wstring_view statement) {
            return std::ranges::any_of(words, [statement](std::wstring_view word) { return starts_with_word(statement, word); });
        });
    };
    if (has_any(sequence_words)) {
        return read_sequence(DiagramLanguage::plantuml, source.lines);
    }
    if (!has_any(graph_words)) {
        try {
            return read_sequence(DiagramLanguage::plantuml, source.lines);
        } catch (const DiagramError& as_sequence) {  // messages and relations look alike
            try {
                return read_graph(DiagramLanguage::plantuml, source.lines, GraphKind::unknown);
            } catch (const DiagramError& as_graph) {
                // The right reader has come further.
                throw DiagramError{as_graph.line() > as_sequence.line() ? as_graph : as_sequence};
            }
        }
    }
    return read_graph(DiagramLanguage::plantuml, source.lines, GraphKind::unknown);
}

[[nodiscard]] Diagram read_mermaid(const Source& source)
{
    if (source.lines.empty()) {
        throw DiagramError{L"The diagram is empty."};
    }
    const std::span<const Line> lines{source.lines};
    const std::wstring_view first = lines.front().text;
    const auto kind = first.substr(0, first.find_first_of(L" \t"));
    const auto rest = trimmed(first.substr(kind.size()));
    const auto body = lines.subspan(1);
    if (kind == L"sequenceDiagram") {
        return read_sequence(DiagramLanguage::mermaid, body);
    }
    if (kind == L"graph" || kind == L"flowchart" || kind == L"flowchart-elk") {
        const auto direction = rest.empty() ? Direction::down : direction_from(rest);
        if (!direction) {
            fail_at(lines.front());
        }
        return read_flowchart(body, *direction);
    }
    if (kind == L"classDiagram" || kind == L"classDiagram-v2") {
        return read_graph(DiagramLanguage::mermaid, body, GraphKind::classes);
    }
    if (kind == L"stateDiagram" || kind == L"stateDiagram-v2") {
        return read_graph(DiagramLanguage::mermaid, body, GraphKind::states);
    }
    throw DiagramError{unsupported_kind(kind)};
}

[[nodiscard]] ParsedDiagrams parse_plantuml(std::wstring_view text)
{
    std::vector<Source> sources = PlantumlSplitter{text}.run();
    if (sources.size() > DiagramLimits::diagrams) {
        fail_too_large();
    }
    ParsedDiagrams result;
    for (Source& source : sources) {
        if (source.problem.empty()) {
            try {
                result.diagrams.push_back(read_plantuml(source));
            } catch (const DiagramError& error) {
                source.problem = error.problem();
                // The names in an included file are often what is not known here.
                const auto include = std::ranges::find_if(
                    source.lines, [](const Line& line) { return starts_with_word(line.text, L"!include"); });
                if (include != source.lines.end() && (error.line() == 0 || include->number < error.line())) {
                    source.problem = L"Line " + std::to_wstring(include->number) + L" uses \x201C!include\x201D. Other files are not opened" +
                                     (error.line() == 0 ? L", and the rest cannot be drawn alone." : L". " + source.problem);
                }
            }
        }
        if (result.problem.empty()) {
            result.problem = source.problem;
        }
    }
    if (!result.problem.empty()) {
        if (!result.diagrams.empty()) {
            for (Source& source : sources) {
                result.blocks.push_back({std::wstring{text.substr(source.begin, source.end - source.begin)}, std::move(source.problem)});
            }
        }
        result.diagrams.clear();
    }
    return result;
}

[[nodiscard]] std::size_t length_of(const DiagramTexts& texts) noexcept
{
    std::size_t length = texts.header.size() + texts.title.size();
    for (const std::wstring& remark : texts.remarks) {
        length += remark.size();
    }
    return length;
}

}  // namespace

std::size_t work_of(const Diagram& diagram) noexcept
{
    constexpr std::size_t characters = 50;  // take as long as an arrow
    std::size_t length = std::visit([](const auto& kind) { return length_of(kind.texts); }, diagram);
    if (const auto* const sequence = std::get_if<SequenceDiagram>(&diagram)) {
        for (const Participant& participant : sequence->participants) {
            length += participant.label.size();
        }
        for (const SequenceEvent& event : sequence->events) {
            length += event.text.size();
        }
        for (const SequenceDuration& duration : sequence->durations) {
            length += duration.text.size();
        }
        return 1 + sequence->participants.size() + sequence->events.size() + sequence->durations.size() + length / characters;
    }
    const auto& graph = std::get<GraphDiagram>(diagram);
    std::size_t rows = 0;
    for (const GraphNode& node : graph.nodes) {
        length += node.label.size();
        rows += node.rows.size();
        for (const MemberRow& row : node.rows) {
            length += row.text.size();
        }
    }
    for (const GraphGroup& group : graph.groups) {
        length += group.label.size();
    }
    for (const GraphEdge& edge : graph.edges) {
        length += edge.label.size() + edge.from_label.size() + edge.to_label.size();
    }
    return 1 + graph.nodes.size() + graph.groups.size() + graph.edges.size() + rows + length / characters;
}

ParsedDiagrams parse_diagrams(DiagramLanguage language, std::wstring_view text)
{
    ParsedDiagrams result;
    try {
        if (text.size() > DiagramLimits::text) {
            fail_too_large();
        }
        if (language == DiagramLanguage::mermaid) {
            const Source source = read_mermaid_lines(text);
            result.diagrams.push_back(read_mermaid(source));
            std::visit([&source](auto& diagram) {
                if (diagram.texts.title.empty()) {
                    diagram.texts.title = source.title;
                }
            }, result.diagrams.back());
        } else {
            result = parse_plantuml(text);
        }
        std::size_t work = 0;
        for (const Diagram& diagram : result.diagrams) {
            work += work_of(diagram);
        }
        if (work > DiagramLimits::work) {
            fail_too_large();
        }
    } catch (const DiagramError& error) {
        result = {};
        result.problem = error.problem();
    }
    return result;
}

}  // namespace previewer
