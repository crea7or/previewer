// Images that Windows does not show well: DDS, TGA, PSD and QOI. The worker process reads them.

#include "formats/open_content.h"
#include "views/views.h"

#include <array>

namespace previewer {
namespace {

constexpr std::array file_names{FileName{L".dds"}, FileName{L".tga"}, FileName{L".psd"}, FileName{L".psb"},
                                FileName{L".qoi"}};

[[nodiscard]] bool is_image(std::span<const std::byte> bytes)
{
    const std::string_view text{reinterpret_cast<const char*>(bytes.data()), bytes.size()};
    constexpr std::string_view tga_end{"TRUEVISION-XFILE.\0", 18};
    return text.starts_with("DDS ") || text.starts_with("8BPS") || text.starts_with("qoif") || text.ends_with(tga_end);
}

Preview open(OpenRequest request)
{
    auto view = request.content.truncated ? nullptr : make_image_view(request.content.bytes);
    return open_bytes(std::move(request), std::move(view));
}

}  // namespace

constinit const Format image_format{.file_names = file_names,
                                    .max_bytes = 256 * mebibyte,
                                    .open = open,
                                    .recognize = is_image,
                                    .thumbnail = PictureKind::image,
                                    .needs_fonts = false};

}  // namespace previewer
