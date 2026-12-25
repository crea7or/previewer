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

// The few colours of a contrast theme of Windows.
struct ContrastColors {
    COLORREF background = 0;
    COLORREF text = 0;
    COLORREF muted = 0;
    COLORREF link = 0;
    COLORREF highlight = 0;
};
[[nodiscard]] Theme make_contrast_theme(const ContrastColors& colors) noexcept;

// From 1 (the same) to 21 (black on white), as the accessibility guidelines of the web define it.
[[nodiscard]] float contrast(const D2D1_COLOR_F& a, const D2D1_COLOR_F& b) noexcept;

enum class ThemeChoice : std::uint8_t {
    windows,  // the setting for apps
    light,
    dark,
    host,  // as the background of the host, or else as Windows: for tests and tools
};

[[nodiscard]] bool system_uses_high_contrast() noexcept;

// A contrast theme of the system comes before every choice. The background of the host is used if it fits: Explorer
// asks for white in dark mode too, so it does not tell which theme is wanted.
[[nodiscard]] Theme make_theme(std::optional<COLORREF> host_background, ThemeChoice choice = ThemeChoice::host);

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
