#include "formats/open_content.h"
#include "views/views.h"

#include <array>

namespace previewer {
namespace {

constexpr std::array file_names{FileName{L".svg", Language::html}};

MakePreview open(const FileType& type, ByteSource& file)
{
    return open_text(type.language, read_start(file, type.format->max_bytes),
                     [](const std::wstring& text, bool truncated, const std::shared_ptr<Graphics>&) {
                         return truncated ? nullptr : make_svg_view(text);
                     });
}

}  // namespace

constinit const Format svg_format{.file_names = file_names,
                                  .max_bytes = 32 * mebibyte,
                                  .open = open,
                                  .thumbnail = PictureKind::svg,
                                  .needs_fonts = false};

}  // namespace previewer
