#include "core/file_type.h"

#include <algorithm>
#include <array>

namespace previewer {
namespace {

using enum DocumentKind;

constexpr auto file_types = std::to_array<FileType>({
    {L".md", markdown, Language::markdown},
    {L".markdown", markdown, Language::markdown},
    {L".mdown", markdown, Language::markdown},
    {L".mkd", markdown, Language::markdown},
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
    {L".cs", source, Language::csharp},
    {L".csx", source, Language::csharp},
    {L".java", source, Language::java},
    {L".go", source, Language::go},
    {L".py", source, Language::python},
    {L".pyw", source, Language::python},
    {L".pyi", source, Language::python},
    {L".sql", source, Language::sql},
    {L".json", source, Language::json},
    {L".jsonc", source, Language::json},
    {L".json5", source, Language::json},
    {L".geojson", source, Language::json},
    {L".jsonl", source, Language::json},
    {L".ndjson", source, Language::json},
    {L".xml", source, Language::xml},
    {L".xsd", source, Language::xml},
    {L".xsl", source, Language::xml},
    {L".xslt", source, Language::xml},
    {L".xaml", source, Language::xml},
    {L".csproj", source, Language::xml},
    {L".vcxproj", source, Language::xml},
    {L".props", source, Language::xml},
    {L".targets", source, Language::xml},
    {L".config", source, Language::xml},
    {L".resx", source, Language::xml},
    {L".yaml", source, Language::yaml},
    {L".yml", source, Language::yaml},
    {L".toml", source, Language::toml},
    {L".ini", source, Language::ini},
    {L".cfg", source, Language::ini},
    {L".conf", source, Language::ini},
    {L".properties", source, Language::ini},
    {L".editorconfig", source, Language::ini},
    {L".sh", source, Language::shell},
    {L".bash", source, Language::shell},
    {L".zsh", source, Language::shell},
    {L".ps1", source, Language::powershell},
    {L".psm1", source, Language::powershell},
    {L".psd1", source, Language::powershell},
    {L".bat", source, Language::batch},
    {L".cmd", source, Language::batch},
    {L".cmake", source, Language::cmake},
    {L".txt", source, Language::plain},
    {L".text", source, Language::plain},
    {L".log", source, Language::plain},
    {L".bin", source, Language::plain},
    {L".dat", source, Language::plain},
    {L".dds", image, Language::plain},
    {L".tga", image, Language::plain},
    {L".psd", image, Language::plain},
    {L".psb", image, Language::plain},
    {L".qoi", image, Language::plain},
    {L".csv", table, Language::plain},
    {L".tsv", table, Language::plain},
    {L".exe", program, Language::plain},
    {L".dll", program, Language::plain},
});

// Known by its whole name; its extension belongs to plain text.
constexpr FileType cmake_lists{L"CMakeLists.txt", source, Language::cmake};

struct FenceName {
    std::wstring_view name;
    Language language;
};

// Names that are not simply an extension without the dot.
constexpr auto fence_names = std::to_array<FenceName>({
    {L"c++", Language::cpp},
    {L"csharp", Language::csharp},
    {L"c#", Language::csharp},
    {L"golang", Language::go},
    {L"rust", Language::rust},
    {L"javascript", Language::javascript},
    {L"typescript", Language::typescript},
    {L"python", Language::python},
    {L"shell", Language::shell},
    {L"console", Language::shell},
    {L"powershell", Language::powershell},
    {L"batch", Language::batch},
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
    const auto name = file_name.substr(file_name.find_last_of(L"/\\") + 1);  // npos + 1 is 0
    if (equals_ignore_case(name, cmake_lists.extension)) {
        return cmake_lists;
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
        if (equals_ignore_case(type.extension.substr(1), name)) {
            return type.language;
        }
    }
    return Language::plain;
}

}  // namespace previewer
