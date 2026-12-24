#include "core/theme.h"

#include "core/error.h"

#include <cmath>

namespace previewer {
namespace {

using Palette = std::array<std::uint32_t, theme_color_count>;

// Same order as ThemeColor.
constexpr Palette light_palette{
    0xFFFFFF, 0x1F2328, 0x656D76, 0x1F2328, 0x0969DA, 0xF6F8FA, 0xD1D9E0, 0xD1D9E0, 0xF6F8FA,
    0x0000FF, 0x267F99, 0xA31515, 0x098658, 0x008000, 0xAF00DB, 0x795E26, 0x0070C1, 0x800000, 0xC72E0F,
    0x0969DA, 0x1A7F37, 0x8250DF, 0x9A6700, 0xCF222E,
    0xADD6FF, 0xFFE69A, 0xFFA94D,
};
constexpr Palette dark_palette{
    0x1E1E1E, 0xD4D4D4, 0x8B949E, 0xF0F6FC, 0x58A6FF, 0x2A2D2E, 0x3D444D, 0x4A525C, 0x2A2D2E,
    0x569CD6, 0x4EC9B0, 0xCE9178, 0xB5CEA8, 0x6A9955, 0xC586C0, 0xDCDCAA, 0x4FC1FF, 0x569CD6, 0x9CDCFE,
    0x58A6FF, 0x3FB950, 0xAB7DF8, 0xD29922, 0xF85149,
    0x264F78, 0x5C4B14, 0x9A5B00,
};

[[nodiscard]] bool system_uses_dark_mode() noexcept
{
    DWORD light = 1;
    DWORD size = sizeof(light);
    const LSTATUS status =
        ::RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                       L"AppsUseLightTheme", RRF_RT_REG_DWORD, nullptr, &light, &size);
    return status == ERROR_SUCCESS && light == 0;
}

[[nodiscard]] constexpr bool is_dark(COLORREF color) noexcept
{
    const int luminance = GetRValue(color) * 299 + GetGValue(color) * 587 + GetBValue(color) * 114;
    return luminance < 128 * 1000;
}

}  // namespace

Theme make_theme(std::optional<COLORREF> host_background)
{
    Theme theme;
    theme.dark = host_background ? is_dark(*host_background) : system_uses_dark_mode();
    const Palette& palette = theme.dark ? dark_palette : light_palette;
    for (std::size_t i = 0; i < palette.size(); ++i) {
        theme.colors[i] = D2D1::ColorF(palette[i]);
    }
    if (host_background) {
        // Blend in with the pane around us.
        const COLORREF color = *host_background;
        theme.colors[static_cast<std::size_t>(ThemeColor::background)] =
            D2D1::ColorF(static_cast<float>(GetRValue(color)) / 255.0F, static_cast<float>(GetGValue(color)) / 255.0F,
                         static_cast<float>(GetBValue(color)) / 255.0F);
    }
    return theme;
}

COLORREF to_colorref(const D2D1_COLOR_F& color) noexcept
{
    const auto channel = [](float value) { return static_cast<BYTE>(std::lround(value * 255.0F)); };
    return RGB(channel(color.r), channel(color.g), channel(color.b));
}

ThemeColor color_of(TokenKind kind) noexcept
{
    switch (kind) {
    case TokenKind::keyword: return ThemeColor::keyword;
    case TokenKind::type: return ThemeColor::type;
    case TokenKind::string: return ThemeColor::string;
    case TokenKind::number: return ThemeColor::number;
    case TokenKind::comment: return ThemeColor::comment;
    case TokenKind::preprocessor: return ThemeColor::preprocessor;
    case TokenKind::function: return ThemeColor::function;
    case TokenKind::constant: return ThemeColor::constant;
    case TokenKind::tag: return ThemeColor::tag;
    case TokenKind::attribute: return ThemeColor::attribute;
    }
    return ThemeColor::text;
}

BrushSet::BrushSet(ID2D1RenderTarget& target, const Theme& theme)
{
    for (std::size_t i = 0; i < brushes_.size(); ++i) {
        check(target.CreateSolidColorBrush(theme.colors[i], &brushes_[i]));
    }
}

}  // namespace previewer
