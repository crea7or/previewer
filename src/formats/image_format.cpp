// Images that Windows does not show well: DDS, TGA, PSD and QOI. The worker process reads them.

#include "formats/open_content.h"
#include "views/views.h"

#include <algorithm>
#include <array>
#include <string_view>

namespace previewer {
namespace {

constexpr std::array file_names{FileName{L".dds"}, FileName{L".tga"}, FileName{L".psd"}, FileName{L".psb"},
                                FileName{L".qoi"}};

[[nodiscard]] bool is_image(ByteSource& file)
{
    const auto has = [&file](std::uint64_t offset, std::string_view signature) {
        std::array<char, 18> bytes{};
        const auto part = std::span{bytes}.first(signature.size());
        return file.read(offset, std::as_writable_bytes(part)) == part.size() && std::ranges::equal(part, signature);
    };
    constexpr std::string_view tga_end{"TRUEVISION-XFILE.\0", 18};
    const std::uint64_t size = file.size().value_or(0);  // without one the end is not worth reading everything
    return has(0, "DDS ") || has(0, "8BPS") || has(0, "qoif") ||
           (size >= tga_end.size() && has(size - tga_end.size(), tga_end));
}

MakePreview open(const FileType& type, ByteSource& file)
{
    return open_bytes(read_start(file, type.format->max_bytes),
                      [](const FileContent& content, const std::shared_ptr<Graphics>&) {
                          return content.truncated ? nullptr : make_image_view(content.bytes);
                      });
}

}  // namespace

constinit const Format image_format{.file_names = file_names,
                                    .max_bytes = 256 * mebibyte,
                                    .open = open,
                                    .recognize = is_image,
                                    .thumbnail = PictureKind::image,
                                    .needs_fonts = false};

}  // namespace previewer
