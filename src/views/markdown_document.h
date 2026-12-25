#pragma once
// Markdown parsed into a flat list of blocks, independent of fonts and window size.

#include "core/theme.h"
#include "diagram/diagram.h"
#include "highlight/lexer.h"

#include <cstddef>
#include <cstdint>
#include <exception>
#include <limits>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace previewer {

inline constexpr std::uint32_t no_index = std::numeric_limits<std::uint32_t>::max();

struct SpanStyle {
    bool bold : 1 = false;
    bool italic : 1 = false;
    bool strike : 1 = false;
    bool code : 1 = false;
    bool muted : 1 = false;

    friend bool operator==(const SpanStyle&, const SpanStyle&) = default;
};

struct TextSpan {
    std::uint32_t start = 0;
    std::uint32_t length = 0;
    SpanStyle style;
    std::uint32_t link = no_index;  // index into MarkdownDocument::links
};

enum class Alignment : std::uint8_t { left, center, right };

struct RichText {
    std::wstring text;
    std::vector<TextSpan> spans;
    Alignment alignment = Alignment::left;
};

enum class BlockKind : std::uint8_t { paragraph, heading, code, rule, table_row, image, diagram };

struct ListMarker {
    enum class Kind : std::uint8_t { none, bullet, number, unchecked, checked };
    Kind kind = Kind::none;
    std::uint32_t number = 0;
};

struct QuoteBar {
    std::uint32_t id = 0;  // blocks of the same quote share it
    float x = 0.0F;
    ThemeColor color = ThemeColor::quote_bar;
};

struct Block {
    BlockKind kind = BlockKind::paragraph;
    std::uint8_t level = 0;  // heading level
    bool continues = false;  // code or table row that joins the block above
    bool header = false;     // table header row
    float indent = 0.0F;
    float space_before = 0.0F;
    ThemeColor color = ThemeColor::text;
    ListMarker marker;
    std::vector<QuoteBar> quotes;
    std::vector<RichText> cells;  // one entry, except for table rows; the caption of an image, the labels of a diagram
    std::vector<Token> tokens;    // code only
    std::uint32_t table = no_index;
    std::uint32_t image = no_index;
    std::uint32_t diagram = no_index;
};

struct Table {
    std::uint32_t first_row = 0;
    std::uint32_t row_count = 0;
    std::uint32_t columns = 0;
};

struct Anchor {
    std::wstring name;
    std::uint32_t block = 0;
};

struct EmbeddedImage {
    std::wstring base64;  // from a "data:" address
};

struct MarkdownDocument {
    std::vector<Block> blocks;
    std::vector<std::wstring> links;
    std::vector<Table> tables;
    std::vector<EmbeddedImage> images;
    std::vector<std::vector<Diagram>> diagrams;  // of a code block each
    std::vector<Anchor> anchors;  // headings, for "#name" links
};

// Small files can describe huge documents: short table rows are filled up with empty cells.
class MarkdownTooLarge final : public std::exception {
public:
    static constexpr std::size_t max_pieces = 500'000;  // blocks and table cells

    [[nodiscard]] const char* what() const noexcept override { return "too many blocks"; }
};

// Behind the language of a code block: a diagram that is shown as its source.
inline constexpr std::wstring_view diagram_source_suffix = L"-source";

// Throws MarkdownTooLarge.
[[nodiscard]] MarkdownDocument parse_markdown(std::wstring_view text);

}  // namespace previewer
