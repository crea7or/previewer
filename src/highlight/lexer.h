#pragma once
// Line-by-line syntax highlighting.
//
// lex_line() colours one line and returns the state the next line starts with.
// A view keeps one small state per line, so it lexes only the lines it shows.

#include "highlight/language.h"

#include <cstddef>
#include <cstdint>
#include <string_view>
#include <vector>

namespace previewer {

enum class TokenKind : std::uint8_t {
    keyword,
    type,
    string,
    number,
    comment,
    preprocessor,
    function,
    constant,
    tag,
    attribute,
};

struct Token {
    std::uint32_t start = 0;  // offset in the whole text
    std::uint32_t length = 0;
    TokenKind kind = TokenKind::keyword;
};

// Opaque to callers; each lexer gives the fields its own meaning. A default
// constructed state is the start of a document.
struct LexState {
    std::uint32_t data = 0;
    std::uint16_t count = 0;
    std::uint8_t mode = 0;
    std::uint8_t outer = 0;

    friend bool operator==(const LexState&, const LexState&) = default;
};

inline constexpr std::size_t hex_line_bytes = 16;  // on each line of a hex dump

struct LineRange {
    std::size_t begin = 0;
    std::size_t end = 0;  // without the line break
};

// Appends the tokens of one line, in order and without overlap. Plain text gets none.
// `text` is the whole document: a state may refer to earlier text by offset.
[[nodiscard]] LexState lex_line(Language language, std::wstring_view text, LineRange line, LexState state,
                                std::vector<Token>& tokens);

}  // namespace previewer
