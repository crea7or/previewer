#pragma once
// What Previewer remembers from one file to the next.

#include "core/theme.h"
#include "core/win.h"

#include <optional>
#include <string>

namespace previewer {

class Settings {
public:
    // The place in the registry where the restricted preview process may write.
    static constexpr wchar_t user_key[] = L"Software\\AppDataLow\\Software\\Previewer";

    // Set to any value to neither read nor write the settings of the user.
    static constexpr wchar_t off_variable[] = L"PREVIEWER_NO_SETTINGS";

    Settings() = default;  // remembers nothing
    explicit Settings(std::wstring key) : key_{std::move(key)} {}  // below HKEY_CURRENT_USER
    [[nodiscard]] static Settings of_user();

    // For text. Pictures always start as large as the window.
    [[nodiscard]] float zoom() const noexcept;
    void set_zoom(float zoom) const noexcept;

    // Behind the transparent parts of pictures.
    [[nodiscard]] bool dark_canvas() const noexcept;
    void set_dark_canvas(bool dark) const noexcept;

    // Nothing if this remembers nothing.
    [[nodiscard]] std::optional<ThemeChoice> theme() const noexcept;
    void set_theme(ThemeChoice choice) const noexcept;

private:
    [[nodiscard]] DWORD read(const wchar_t* name, DWORD fallback) const noexcept;
    void write(const wchar_t* name, DWORD value) const noexcept;

    std::wstring key_;
};

}  // namespace previewer
