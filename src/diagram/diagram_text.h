#pragma once
// Shared by the readers of diagrams; not for use outside src/diagram.

#include "diagram/diagram.h"

#include <cstddef>
#include <exception>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace previewer::detail {

// The diagram cannot be drawn. Says why, for the user.
class DiagramError final : public std::exception {
public:
    explicit DiagramError(std::wstring problem, std::size_t line = 0) : problem_{std::move(problem)}, line_{line} {}
    [[nodiscard]] const std::wstring& problem() const noexcept { return problem_; }
    [[nodiscard]] std::size_t line() const noexcept { return line_; }  // 0 if it is not about one
    [[nodiscard]] const char* what() const noexcept override { return "the diagram cannot be drawn"; }

private:
    std::wstring problem_;
    std::size_t line_;
};

struct Line {
    std::wstring text;  // without spaces around it; not empty
    std::size_t number = 0;
};

[[noreturn]] void fail_at(const Line& line);  // it is not understood
[[noreturn]] void fail_too_large();

[[nodiscard]] std::wstring_view trimmed(std::wstring_view text) noexcept;
[[nodiscard]] bool starts_with_word(std::wstring_view text, std::wstring_view word) noexcept;  // case does not matter

// True for what is behind a name in a relation or message, such as "-->", "<|..", "->>B" or "\"1\" *-- C". A word that
// also starts a statement is a name then.
[[nodiscard]] bool starts_with_arrow(std::wstring_view text) noexcept;

// A label as it is shown: with its line breaks, without formatting.
[[nodiscard]] std::wstring label_text(DiagramLanguage language, std::wstring_view source);

// Reads one line from left to right.
class Cursor {
public:
    explicit Cursor(std::wstring_view text) noexcept : text_{text} {}

    [[nodiscard]] bool done() const noexcept { return position_ >= text_.size(); }
    [[nodiscard]] wchar_t peek(std::size_t offset = 0) const noexcept
    {
        return position_ + offset < text_.size() ? text_[position_ + offset] : L'\0';
    }
    [[nodiscard]] std::wstring_view rest() const noexcept { return text_.substr(position_); }
    [[nodiscard]] std::size_t position() const noexcept { return position_; }
    void move_to(std::size_t position) noexcept { position_ = std::min(position, text_.size()); }
    void advance(std::size_t count = 1) noexcept { move_to(position_ + count); }

    void skip_space() noexcept;
    [[nodiscard]] bool take(std::wstring_view mark) noexcept;       // exactly this text
    [[nodiscard]] bool take_word(std::wstring_view word) noexcept;  // and the spaces around it
    [[nodiscard]] std::wstring_view take_name() noexcept;           // letters, digits, '_' and inner '.' or '::'
    [[nodiscard]] std::size_t count(wchar_t ch) noexcept;           // moves past all of them

    // Moves past the next `mark` and returns what is before it; nothing if there is none.
    [[nodiscard]] std::optional<std::wstring_view> take_until(std::wstring_view mark) noexcept;
    [[nodiscard]] std::optional<std::wstring_view> take_quoted() noexcept;  // "text"

private:
    std::wstring_view text_;
    std::size_t position_ = 0;
};

class LineReader {
public:
    explicit LineReader(std::span<const Line> lines) noexcept : lines_{lines} {}

    [[nodiscard]] bool done() const noexcept { return next_ >= lines_.size(); }
    [[nodiscard]] const Line& take() noexcept { return lines_[next_++]; }

    // The lines up to one of these, which is taken too. Fails at `opening` if there is none.
    [[nodiscard]] std::wstring take_block(const Line& opening, std::span<const std::wstring_view> ends);

private:
    std::span<const Line> lines_;
    std::size_t next_ = 0;
};

// What all kinds of diagrams have.
struct CommonParts {
    DiagramTexts texts;
    bool has_include = false;
    Direction direction = Direction::down;
    bool repeats_participants = true;
};

// Titles and statements about looks. Returns false for all other lines.
[[nodiscard]] bool read_common(DiagramLanguage language, const Line& line, LineReader& lines, CommonParts& parts);

[[nodiscard]] std::optional<Direction> direction_from(std::wstring_view name) noexcept;  // "TB", "LR"

[[nodiscard]] SequenceDiagram read_sequence(DiagramLanguage language, std::span<const Line> lines);
[[nodiscard]] GraphDiagram read_flowchart(std::span<const Line> lines, Direction direction);

enum class GraphKind { unknown, classes, states, components };
[[nodiscard]] GraphDiagram read_graph(DiagramLanguage language, std::span<const Line> lines, GraphKind kind);

}  // namespace previewer::detail
