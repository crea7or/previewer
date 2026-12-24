#include "formats/open_content.h"
#include "views/views.h"

#include <array>

namespace previewer {
namespace {

constexpr auto file_names = std::to_array<FileName>({
    {L".md", Language::markdown},
    {L".markdown", Language::markdown},
    {L".mdown", Language::markdown},
    {L".mkd", Language::markdown},
});

MakePreview open(const FileType& type, ByteSource& file)
{
    return open_text(type.language, read_start(file, type.format->max_bytes),
                     [](const std::wstring& text, bool truncated, const std::shared_ptr<Graphics>& graphics) {
                         return truncated ? nullptr : make_markdown_view(text, graphics);
                     });
}

}  // namespace

constinit const Format markdown_format{.file_names = file_names, .max_bytes = 10 * mebibyte, .open = open};

}  // namespace previewer
