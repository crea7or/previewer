#pragma once
// Colours for light and dark mode, and the Direct2D brushes made from them.

#include "core/win.h"
#include "highlight/lexer.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>

namespace previewer {

enum class ThemeColor : std::uint8_t {
    background,
    text,
    muted,
    heading,
    link,
    code_background,
    border,
    quote_bar,
    table_header,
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
    note,
    tip,
    important,
    warning,
    caution,
    selection,
    match,
    current_match,
};
inline constexpr std::size_t theme_color_count = static_cast<std::size_t>(ThemeColor::current_match) + 1;

struct Theme {
    bool dark = false;
    std::array<D2D1_COLOR_F, theme_color_count> colors{};

    [[nodiscard]] const D2D1_COLOR_F& operator[](ThemeColor color) const noexcept
    {
        return colors[static_cast<std::size_t>(color)];
    }
};

// Picks light or dark from the host background if given, else from the system setting.
[[nodiscard]] Theme make_theme(std::optional<COLORREF> host_background);

[[nodiscard]] COLORREF to_colorref(const D2D1_COLOR_F& color) noexcept;

[[nodiscard]] ThemeColor color_of(TokenKind kind) noexcept;

class BrushSet {
public:
    BrushSet(ID2D1RenderTarget& target, const Theme& theme);

    [[nodiscard]] ID2D1SolidColorBrush* operator[](ThemeColor color) const noexcept
    {
        return brushes_[static_cast<std::size_t>(color)].Get();
    }

private:
    std::array<ComPtr<ID2D1SolidColorBrush>, theme_color_count> brushes_;
};

}  // namespace previewer
