#include "core/settings.h"

#include <cmath>

namespace previewer {
namespace {

constexpr wchar_t zoom_name[] = L"ZoomPercent";
constexpr wchar_t canvas_name[] = L"DarkCanvas";
constexpr wchar_t theme_name[] = L"Theme";

}  // namespace

Settings Settings::of_user()
{
    const bool off = ::GetEnvironmentVariableW(off_variable, nullptr, 0) != 0;
    return off ? Settings{} : Settings{user_key};
}

float Settings::zoom() const noexcept
{
    return static_cast<float>(read(zoom_name, 100)) / 100.0F;
}

void Settings::set_zoom(float zoom) const noexcept
{
    write(zoom_name, static_cast<DWORD>(std::lround(zoom * 100.0F)));
}

bool Settings::dark_canvas() const noexcept
{
    return read(canvas_name, 0) != 0;
}

void Settings::set_dark_canvas(bool dark) const noexcept
{
    write(canvas_name, dark ? 1 : 0);
}

std::optional<ThemeChoice> Settings::theme() const noexcept
{
    if (key_.empty()) {
        return std::nullopt;
    }
    switch (const auto stored = static_cast<ThemeChoice>(read(theme_name, 0)); stored) {
    case ThemeChoice::light:
    case ThemeChoice::dark: return stored;
    default: return ThemeChoice::windows;
    }
}

void Settings::set_theme(ThemeChoice choice) const noexcept
{
    write(theme_name, static_cast<DWORD>(choice));
}

DWORD Settings::read(const wchar_t* name, DWORD fallback) const noexcept
{
    DWORD value = 0;
    DWORD size = sizeof(value);
    const bool found = !key_.empty() && ::RegGetValueW(HKEY_CURRENT_USER, key_.c_str(), name, RRF_RT_REG_DWORD, nullptr,
                                                       &value, &size) == ERROR_SUCCESS;
    return found ? value : fallback;
}

// A setting that cannot be stored is only forgotten.
void Settings::write(const wchar_t* name, DWORD value) const noexcept
{
    if (!key_.empty()) {
        ::RegSetKeyValueW(HKEY_CURRENT_USER, key_.c_str(), name, REG_DWORD, &value, sizeof(value));
    }
}

}  // namespace previewer
