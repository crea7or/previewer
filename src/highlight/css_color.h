#pragma once
// Finds colours in style sheets.

#include "highlight/lexer.h"

#include <cstdint>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

namespace previewer {

inline constexpr std::uint32_t max_color_length = 80;  // of rgb() and the like, in characters

struct CssColor {
    std::uint8_t r = 0;
    std::uint8_t g = 0;
    std::uint8_t b = 0;
    float alpha = 1.0F;
};

struct ColorSpan {
    std::uint32_t start = 0;  // in the whole text
    std::uint32_t length = 0;
    CssColor color;
};

// "#f80", "rgb(255 128 0 / 50%)", "hsl(30, 100%, 50%)" or "orange".
[[nodiscard]] std::optional<CssColor> parse_css_color(std::wstring_view text);

// The colours among the tokens of one line.
[[nodiscard]] std::vector<ColorSpan> find_css_colors(std::wstring_view text, LineRange line, std::span<const Token> tokens);

}  // namespace previewer
