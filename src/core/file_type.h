#pragma once
// Maps file extensions and Markdown fence names to document kinds and languages.

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>

namespace previewer {

enum class DocumentKind : std::uint8_t { source, markdown, svg, table, image, program };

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
    hex_dump,  // what make_hex_dump() writes
    markdown,
};
inline constexpr std::size_t language_count = static_cast<std::size_t>(Language::markdown) + 1;

struct FileType {
    std::wstring_view extension;  // lower case, with the dot
    DocumentKind kind = DocumentKind::source;
    Language language = Language::plain;
};

// Every extension the previewer registers for.
[[nodiscard]] std::span<const FileType> supported_file_types() noexcept;

// Looks up a type by file name or path; case does not matter.
[[nodiscard]] std::optional<FileType> find_file_type(std::wstring_view file_name) noexcept;

// Language for a Markdown code fence such as "cpp" or "ts"; plain if unknown.
[[nodiscard]] Language language_from_fence(std::wstring_view name) noexcept;

}  // namespace previewer
