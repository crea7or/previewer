#pragma once
// Maps file extensions and Markdown fence names to document kinds and languages.

#include <cstdint>
#include <optional>
#include <span>
#include <string_view>

namespace previewer {

enum class DocumentKind : std::uint8_t { source, markdown, svg };

enum class Language : std::uint8_t { plain, c, cpp, rust, javascript, typescript, html, css };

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
