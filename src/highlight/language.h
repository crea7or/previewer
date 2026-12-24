#pragma once
// The languages with highlighting, and the files and Markdown fences that use them.

#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>

namespace previewer {

enum class Language : std::uint8_t {
    plain,
    c,
    cpp,
    csharp,
    java,
    go,
    rust,
    javascript,
    typescript,
    python,
    sql,
    html,  // also SVG
    css,
    json,
    xml,
    yaml,
    toml,
    ini,
    shell,
    powershell,
    batch,
    cmake,
    plantuml,
    mermaid,
    hex_dump,  // what make_hex_dump() writes
    markdown,
};
inline constexpr std::size_t language_count = static_cast<std::size_t>(Language::markdown) + 1;

// An extension with its dot, in lower case, or the whole name of a file.
struct FileName {
    std::wstring_view name;
    Language language = Language::plain;

    [[nodiscard]] constexpr bool is_extension() const noexcept { return name.starts_with(L'.'); }
};

// Files that are shown as source code or plain text.
[[nodiscard]] std::span<const FileName> source_file_names() noexcept;

// Language for a Markdown code fence such as "cpp" or "ts"; plain if unknown.
[[nodiscard]] Language language_from_fence(std::wstring_view name) noexcept;

[[nodiscard]] bool equals_ignore_case(std::wstring_view a, std::wstring_view b) noexcept;  // ASCII letters only

}  // namespace previewer
