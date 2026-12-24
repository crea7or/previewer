#include "core/file_type.h"

#include <algorithm>
#include <array>

namespace previewer {
namespace {

using enum DocumentKind;

constexpr auto file_types = std::to_array<FileType>({
    {L".md", markdown, Language::plain},
    {L".markdown", markdown, Language::plain},
    {L".mdown", markdown, Language::plain},
    {L".mkd", markdown, Language::plain},
    {L".svg", svg, Language::html},
    {L".c", source, Language::c},
    {L".h", source, Language::cpp},
    {L".cpp", source, Language::cpp},
    {L".cc", source, Language::cpp},
    {L".cxx", source, Language::cpp},
    {L".hpp", source, Language::cpp},
    {L".hh", source, Language::cpp},
    {L".hxx", source, Language::cpp},
    {L".inl", source, Language::cpp},
    {L".ipp", source, Language::cpp},
    {L".ixx", source, Language::cpp},
    {L".cppm", source, Language::cpp},
    {L".rs", source, Language::rust},
    {L".js", source, Language::javascript},
    {L".mjs", source, Language::javascript},
    {L".cjs", source, Language::javascript},
    {L".jsx", source, Language::javascript},
    {L".ts", source, Language::typescript},
    {L".mts", source, Language::typescript},
    {L".cts", source, Language::typescript},
    {L".tsx", source, Language::typescript},
    {L".html", source, Language::html},
    {L".htm", source, Language::html},
    {L".css", source, Language::css},
});

struct FenceName {
    std::wstring_view name;
    Language language;
};

// Names that are not simply an extension without the dot.
constexpr auto fence_names = std::to_array<FenceName>({
    {L"c++", Language::cpp},
    {L"rust", Language::rust},
    {L"javascript", Language::javascript},
    {L"json", Language::javascript},
    {L"jsonc", Language::javascript},
    {L"typescript", Language::typescript},
    {L"xml", Language::html},
    {L"svg", Language::html},
});

constexpr wchar_t to_lower_ascii(wchar_t ch) noexcept
{
    return (ch >= L'A' && ch <= L'Z') ? static_cast<wchar_t>(ch + (L'a' - L'A')) : ch;
}

constexpr bool equals_ignore_case(std::wstring_view a, std::wstring_view b) noexcept
{
    return std::ranges::equal(a, b, {}, to_lower_ascii, to_lower_ascii);
}

}  // namespace

std::span<const FileType> supported_file_types() noexcept
{
    return file_types;
}

std::optional<FileType> find_file_type(std::wstring_view file_name) noexcept
{
    const auto dot = file_name.find_last_of(L"./\\");
    if (dot == std::wstring_view::npos || file_name[dot] != L'.') {
        return std::nullopt;
    }
    const auto extension = file_name.substr(dot);
    const auto found = std::ranges::find_if(
        file_types, [&](const FileType& type) { return equals_ignore_case(type.extension, extension); });
    return found == file_types.end() ? std::nullopt : std::optional{*found};
}

Language language_from_fence(std::wstring_view name) noexcept
{
    for (const auto& fence : fence_names) {
        if (equals_ignore_case(fence.name, name)) {
            return fence.language;
        }
    }
    for (const auto& type : file_types) {
        if (type.kind == source && equals_ignore_case(type.extension.substr(1), name)) {
            return type.language;
        }
    }
    return Language::plain;
}

}  // namespace previewer
