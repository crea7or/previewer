#include "shell/thumbnail_provider.h"

#include "core/error.h"
#include "core/stream_source.h"
#include "formats/format.h"
#include "views/thumbnail.h"

#include <algorithm>

namespace previewer {
namespace {

constexpr std::size_t max_image_bytes = std::size_t{64} << 20U;  // several files are read at once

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
        const auto content = read_start(source, std::min(image_format.max_bytes, max_image_bytes));
        if (content.truncated) {
            throw HResultError{HRESULT_FROM_WIN32(ERROR_FILE_TOO_LARGE)};
        }
        const auto type = find_file_type(stream_name(*stream_.Get()));
        // Without a name: images never begin with the "<" or the byte order mark of an SVG file.
        const bool looks_like_svg = !content.bytes.empty() && (content.bytes.front() == std::byte{'<'} ||
                                                               content.bytes.front() >= std::byte{0xEF});
        const bool is_svg = type ? type->format == &svg_format : looks_like_svg;
        if (is_svg && content.bytes.size() > svg_format.max_bytes) {
            throw HResultError{HRESULT_FROM_WIN32(ERROR_FILE_TOO_LARGE)};
        }
        *bitmap = make_thumbnail(content.bytes, is_svg ? PictureKind::svg : PictureKind::image, side).release();
        *alpha = WTSAT_ARGB;
    });
}

}  // namespace previewer
