#include "highlight/language.h"

#include <algorithm>
#include <array>

namespace previewer {
namespace {

constexpr auto file_names = std::to_array<FileName>({
    {L".c", Language::c},
    {L".h", Language::cpp},
    {L".cpp", Language::cpp},
    {L".cc", Language::cpp},
    {L".cxx", Language::cpp},
    {L".hpp", Language::cpp},
    {L".hh", Language::cpp},
    {L".hxx", Language::cpp},
    {L".inl", Language::cpp},
    {L".ipp", Language::cpp},
    {L".ixx", Language::cpp},
    {L".cppm", Language::cpp},
    {L".rs", Language::rust},
    {L".js", Language::javascript},
    {L".mjs", Language::javascript},
    {L".cjs", Language::javascript},
    {L".jsx", Language::javascript},
    {L".ts", Language::typescript},
    {L".mts", Language::typescript},
    {L".cts", Language::typescript},
    {L".tsx", Language::typescript},
    {L".html", Language::html},
    {L".htm", Language::html},
    {L".css", Language::css},
    {L".cs", Language::csharp},
    {L".csx", Language::csharp},
    {L".java", Language::java},
    {L".go", Language::go},
    {L".py", Language::python},
    {L".pyw", Language::python},
    {L".pyi", Language::python},
    {L".sql", Language::sql},
    {L".json", Language::json},
    {L".jsonc", Language::json},
    {L".json5", Language::json},
    {L".geojson", Language::json},
    {L".jsonl", Language::json},
    {L".ndjson", Language::json},
    {L".xml", Language::xml},
    {L".xsd", Language::xml},
    {L".xsl", Language::xml},
    {L".xslt", Language::xml},
    {L".xaml", Language::xml},
    {L".csproj", Language::xml},
    {L".vcxproj", Language::xml},
    {L".props", Language::xml},
    {L".targets", Language::xml},
    {L".config", Language::xml},
    {L".resx", Language::xml},
    {L".yaml", Language::yaml},
    {L".yml", Language::yaml},
    {L".toml", Language::toml},
    {L".ini", Language::ini},
    {L".cfg", Language::ini},
    {L".conf", Language::ini},
    {L".properties", Language::ini},
    {L".editorconfig", Language::ini},
    {L".sh", Language::shell},
    {L".bash", Language::shell},
    {L".zsh", Language::shell},
    {L".ps1", Language::powershell},
    {L".psm1", Language::powershell},
    {L".psd1", Language::powershell},
    {L".bat", Language::batch},
    {L".cmd", Language::batch},
    {L".cmake", Language::cmake},
    {L".txt", Language::plain},
    {L".text", Language::plain},
    {L".log", Language::plain},
    {L".bin", Language::plain},
    {L".dat", Language::plain},
    {L"CMakeLists.txt", Language::cmake},
});

struct FenceName {
    std::wstring_view name;
    Language language;
};

// Names that are not simply an extension in the list above without its dot.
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
    {L"markdown", Language::markdown},
    {L"md", Language::markdown},
    {L"mdown", Language::markdown},
    {L"mkd", Language::markdown},
    {L"svg", Language::html},
    {L"plantuml", Language::plantuml},
    {L"puml", Language::plantuml},
    {L"mermaid", Language::mermaid},
    {L"mmd", Language::mermaid},
});

constexpr wchar_t to_lower_ascii(wchar_t ch) noexcept
{
    return (ch >= L'A' && ch <= L'Z') ? static_cast<wchar_t>(ch + (L'a' - L'A')) : ch;
}

}  // namespace

std::span<const FileName> source_file_names() noexcept { return file_names; }

bool equals_ignore_case(std::wstring_view a, std::wstring_view b) noexcept
{
    return std::ranges::equal(a, b, {}, to_lower_ascii, to_lower_ascii);
}

Language language_from_fence(std::wstring_view name) noexcept
{
    for (const FenceName& fence : fence_names) {
        if (equals_ignore_case(fence.name, name)) {
            return fence.language;
        }
    }
    for (const FileName& file : file_names) {
        if (file.is_extension() && equals_ignore_case(file.name.substr(1), name)) {
            return file.language;
        }
    }
    return Language::plain;
}

}  // namespace previewer
