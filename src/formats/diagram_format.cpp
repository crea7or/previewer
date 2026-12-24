// PlantUML and Mermaid.

#include "formats/open_content.h"
#include "views/views.h"

#include <array>

namespace previewer {
namespace {

constexpr auto file_names = std::to_array<FileName>({
    {L".puml", Language::plantuml},
    {L".plantuml", Language::plantuml},
    {L".pu", Language::plantuml},
    {L".iuml", Language::plantuml},
    {L".wsd", Language::plantuml},
    {L".mmd", Language::mermaid},
    {L".mermaid", Language::mermaid},
});

MakePreview open(const FileType& type, ByteSource& file)
{
    const auto language = type.language == Language::mermaid ? DiagramLanguage::mermaid : DiagramLanguage::plantuml;
    return open_text(type.language, read_start(file, type.format->max_bytes),
                     [language](const std::wstring& text, bool truncated, const std::shared_ptr<Graphics>& graphics) {
                         return truncated ? nullptr : make_diagram_view(text, language, graphics);
                     });
}

}  // namespace

constinit const Format diagram_format{.file_names = file_names, .max_bytes = 4 * mebibyte, .open = open};

}  // namespace previewer
