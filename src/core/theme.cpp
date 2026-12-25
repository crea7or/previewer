#include "core/theme.h"

#include "core/error.h"

#include <algorithm>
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

[[nodiscard]] bool wants_dark(std::optional<COLORREF> host_background, ThemeChoice choice) noexcept
{
    switch (choice) {
    case ThemeChoice::light: return false;
    case ThemeChoice::dark: return true;
    case ThemeChoice::host:
        if (host_background) {
            return is_dark(*host_background);
        }
        break;
    case ThemeChoice::windows: break;
    }
    return system_uses_dark_mode();
}

[[nodiscard]] D2D1_COLOR_F from_colorref(COLORREF color) noexcept
{
    return D2D1::ColorF(static_cast<float>(GetRValue(color)) / 255.0F, static_cast<float>(GetGValue(color)) / 255.0F,
                        static_cast<float>(GetBValue(color)) / 255.0F);
}

[[nodiscard]] float luminance(const D2D1_COLOR_F& color) noexcept
{
    const auto linear = [](float value) {
        return value <= 0.04045F ? value / 12.92F : std::pow((value + 0.055F) / 1.055F, 2.4F);
    };
    return 0.2126F * linear(color.r) + 0.7152F * linear(color.g) + 0.0722F * linear(color.b);
}

// Text keeps its colour when it is selected, so the colour behind it moves towards the
// background until the text can be read.
[[nodiscard]] D2D1_COLOR_F readable_behind(const D2D1_COLOR_F& text, const D2D1_COLOR_F& wanted,
                                           const D2D1_COLOR_F& background) noexcept
{
    constexpr float enough = 4.5F;
    constexpr int steps = 16;
    for (int step = 0; step < steps; ++step) {
        const float t = static_cast<float>(step) / static_cast<float>(steps);
        const auto mix = [t](float a, float b) { return a + (b - a) * t; };
        const D2D1_COLOR_F color = D2D1::ColorF(mix(wanted.r, background.r), mix(wanted.g, background.g),
                                                mix(wanted.b, background.b));
        if (contrast(text, color) >= enough) {
            return color;
        }
    }
    return background;
}

}  // namespace

bool system_uses_high_contrast() noexcept
{
    HIGHCONTRASTW settings{};
    settings.cbSize = sizeof(settings);
    return ::SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof(settings), &settings, 0) != FALSE &&
           (settings.dwFlags & HCF_HIGHCONTRASTON) != 0;
}

float contrast(const D2D1_COLOR_F& a, const D2D1_COLOR_F& b) noexcept
{
    const float first = luminance(a) + 0.05F;
    const float second = luminance(b) + 0.05F;
    return std::max(first, second) / std::min(first, second);
}

Theme make_contrast_theme(const ContrastColors& colors) noexcept
{
    Theme theme;
    theme.dark = is_dark(colors.background);
    const D2D1_COLOR_F background = from_colorref(colors.background);
    const D2D1_COLOR_F text = from_colorref(colors.text);
    const auto set = [&theme](ThemeColor color, const D2D1_COLOR_F& value) {
        theme.colors[static_cast<std::size_t>(color)] = value;
    };
    theme.colors.fill(text);
    set(ThemeColor::background, background);
    set(ThemeColor::code_background, background);
    set(ThemeColor::table_header, background);
    set(ThemeColor::muted, from_colorref(colors.muted));
    set(ThemeColor::link, from_colorref(colors.link));
    set(ThemeColor::selection, readable_behind(text, from_colorref(colors.highlight), background));
    set(ThemeColor::current_match, theme[ThemeColor::selection]);
    set(ThemeColor::match, readable_behind(text, from_colorref(colors.link), background));
    return theme;
}

Theme make_theme(std::optional<COLORREF> host_background, ThemeChoice choice)
{
    if (system_uses_high_contrast()) {
        return make_contrast_theme(ContrastColors{.background = ::GetSysColor(COLOR_WINDOW),
                                                  .text = ::GetSysColor(COLOR_WINDOWTEXT),
                                                  .muted = ::GetSysColor(COLOR_GRAYTEXT),
                                                  .link = ::GetSysColor(COLOR_HOTLIGHT),
                                                  .highlight = ::GetSysColor(COLOR_HIGHLIGHT)});
    }
    Theme theme;
    theme.dark = wants_dark(host_background, choice);
    const Palette& palette = theme.dark ? dark_palette : light_palette;
    for (std::size_t i = 0; i < palette.size(); ++i) {
        theme.colors[i] = D2D1::ColorF(palette[i]);
    }
    if (host_background && is_dark(*host_background) == theme.dark) {
        // Blend in with the pane around us.
        theme.colors[static_cast<std::size_t>(ThemeColor::background)] = from_colorref(*host_background);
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
