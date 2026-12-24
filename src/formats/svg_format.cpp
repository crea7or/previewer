#include "formats/open_content.h"
#include "views/views.h"

#include <array>

namespace previewer {
namespace {

constexpr std::array file_names{FileName{L".svg", Language::html}};

Preview open(OpenRequest request)
{
    const bool truncated = request.content.truncated;
    return open_text(std::move(request),
                     [&](const std::wstring& text) { return truncated ? nullptr : make_svg_view(text); });
}

}  // namespace

constinit const Format svg_format{.file_names = file_names,
                                  .max_bytes = 32 * mebibyte,
                                  .open = open,
                                  .thumbnail = PictureKind::svg,
                                  .needs_fonts = false};

}  // namespace previewer
