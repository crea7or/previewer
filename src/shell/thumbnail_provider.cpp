#include "shell/thumbnail_provider.h"

#include "core/error.h"
#include "core/stream_source.h"
#include "formats/format.h"
#include "views/thumbnail.h"

#include <algorithm>

namespace previewer {
namespace {

constexpr std::size_t max_image_bytes = std::size_t{64} << 20U;  // several files are read at once

[[nodiscard]] const Format& picture_format(const std::optional<FileType>& named, ByteSource& file)
{
    if (named && named->format->thumbnail) {
        return *named->format;
    }
    // Without a name: images never begin with the "<" or the byte order mark of an SVG file.
    const auto start = read_start(file, 1).bytes;
    const bool is_svg = !start.empty() && (start.front() == std::byte{'<'} || start.front() >= std::byte{0xEF});
    return is_svg ? svg_format : image_format;
}

}  // namespace

IFACEMETHODIMP ThumbnailProvider::Initialize(IStream* stream, DWORD) noexcept
{
    if (stream == nullptr) {
        return E_INVALIDARG;
    }
    if (stream_) {
        return HRESULT_FROM_WIN32(ERROR_ALREADY_INITIALIZED);
    }
    stream_ = stream;
    return S_OK;
}

IFACEMETHODIMP ThumbnailProvider::GetThumbnail(UINT side, HBITMAP* bitmap, WTS_ALPHATYPE* alpha) noexcept
{
    if (bitmap == nullptr || alpha == nullptr) {
        return E_POINTER;
    }
    *bitmap = nullptr;
    *alpha = WTSAT_UNKNOWN;
    if (!stream_) {
        return E_UNEXPECTED;
    }
    return guarded([&] {
        StreamSource source{*stream_.Get()};
        const Format& format = picture_format(find_file_type(stream_name(*stream_.Get())), source);
        const auto content = read_start(source, std::min(format.max_bytes, max_image_bytes));
        if (content.truncated) {
            throw HResultError{HRESULT_FROM_WIN32(ERROR_FILE_TOO_LARGE)};
        }
        *bitmap = make_thumbnail(content.bytes, format.thumbnail.value(), side).release();
        *alpha = WTSAT_ARGB;
    });
}

}  // namespace previewer
