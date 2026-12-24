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
    std::wstring title;  // Mermaid can have it before the diagram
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

// The diagrams between @startuml and @enduml, or the whole text if there is none. Without comments.
[[nodiscard]] std::vector<Source> split_plantuml(std::wstring_view text)
{
    std::vector<Source> sources;
    Source whole;
    bool in_comment = false;
    bool in_diagram = false;
    bool goes_on = false;  // the last line ended with a backslash
    for_each_line(text, [&](std::wstring_view line, std::size_t number) {
        if (in_comment) {
            const auto end = line.find(L"'/");
            if (end == std::wstring_view::npos) {
                return;
            }
            in_comment = false;
            line = trimmed(line.substr(end + 2));
        }
        if (line.starts_with(L"/'")) {
            const auto end = line.find(L"'/", 2);
            in_comment = end == std::wstring_view::npos;
            line = in_comment ? std::wstring_view{} : trimmed(line.substr(end + 2));
        }
        if (line.empty() || line.starts_with(L'\'')) {
            return;
        }
        if (line.starts_with(L"@start")) {
            if (!starts_with_word(line, L"@startuml")) {
                throw DiagramError{L"Diagrams of the kind \x201C" + std::wstring{line.substr(6, line.find(L' ') - 6).substr(0, 40)} +
                                   L"\x201D are not supported."};
            }
            sources.emplace_back();
            in_diagram = true;
            return;
        }
        if (line.starts_with(L"@end")) {
            in_diagram = false;
            return;
        }
        if (!in_diagram && !sources.empty()) {
            return;
        }
        std::vector<Line>& lines = in_diagram ? sources.back().lines : whole.lines;
        if (goes_on && !lines.empty()) {
            lines.back().text.back() = L' ';
            lines.back().text += line;
        } else {
            lines.push_back(Line{std::wstring{line}, number});
        }
        goes_on = line.ends_with(L'\\') && !line.ends_with(L"\\\\");
    });
    if (sources.empty()) {
        sources.push_back(std::move(whole));
    }
    return sources;
}

[[nodiscard]] Source read_mermaid_lines(std::wstring_view text)
{
    Source source;
    bool in_settings = false;
    bool in_directive = false;
    for_each_line(text, [&](std::wstring_view line, std::size_t number) {
        if (line == L"---" && (in_settings || source.lines.empty())) {
            in_settings = !in_settings;
        } else if (in_settings) {
            if (starts_with_word(line, L"title:") || line.starts_with(L"title:")) {
                Cursor cursor{trimmed(line.substr(6))};
                const auto quoted = cursor.take_quoted();
                source.title = label_text(DiagramLanguage::mermaid, quoted.value_or(cursor.rest()));
            }
        } else if (in_directive || line.starts_with(L"%%{")) {
            in_directive = line.find(L"}%%") == std::wstring_view::npos;
        } else if (!line.empty() && !line.starts_with(L"%%")) {
            // "graph TD; A-->B"
            const auto end = source.lines.empty() ? line.find(L';') : std::wstring_view::npos;
            source.lines.push_back(Line{std::wstring{trimmed(line.substr(0, end))}, number});
            if (end != std::wstring_view::npos && !trimmed(line.substr(end + 1)).empty()) {
                source.lines.push_back(Line{std::wstring{trimmed(line.substr(end + 1))}, number});
            }
        }
    });
    return source;
}

// The statements themselves tell the kind of a PlantUML diagram.
[[nodiscard]] Diagram read_plantuml(const Source& source)
{
    if (source.lines.empty()) {
        throw DiagramError{L"The diagram is empty."};
    }
    const auto is_graph_word = [](const Line& line) {
        constexpr std::array words{L"class", L"interface", L"enum", L"abstract", L"state", L"component", L"usecase",
                                   L"package", L"object", L"node"};
        return std::ranges::any_of(words, [&line](std::wstring_view word) { return starts_with_word(line.text, word); });
    };
    std::wstring problem;
    if (std::ranges::none_of(source.lines, is_graph_word)) {
        try {
            return read_sequence(DiagramLanguage::plantuml, source.lines);
        } catch (const DiagramError& error) {
            problem = error.problem();
        }
    }
    try {
        return read_graph(DiagramLanguage::plantuml, source.lines, GraphKind::unknown);
    } catch (const DiagramError&) {
        // Messages with names of participants belong to a sequence diagram, so its problem is the one to tell.
        const bool is_sequence = std::ranges::any_of(source.lines, [](const Line& line) {
            return starts_with_word(line.text, L"participant") || starts_with_word(line.text, L"activate") ||
                   starts_with_word(line.text, L"autonumber") || starts_with_word(line.text, L"alt");
        });
        if (is_sequence && !problem.empty()) {
            throw DiagramError{problem};
        }
        throw;
    }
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
    throw DiagramError{L"Diagrams of the kind \x201C" + std::wstring{kind.substr(0, 40)} + L"\x201D are not supported."};
}

}  // namespace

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
                if (diagram.title.empty()) {
                    diagram.title = source.title;
                }
            }, result.diagrams.back());
            return result;
        }
        const std::vector<Source> sources = split_plantuml(text);
        if (sources.size() > DiagramLimits::diagrams) {
            fail_too_large();
        }
        for (const Source& source : sources) {
            result.diagrams.push_back(read_plantuml(source));
        }
    } catch (const DiagramError& error) {
        result.diagrams.clear();
        result.problem = error.problem();
    }
    return result;
}

}  // namespace previewer
