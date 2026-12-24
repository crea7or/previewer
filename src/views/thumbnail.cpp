#include "views/thumbnail.h"

#include "core/error.h"
#include "core/text_decode.h"
#include "views/picture_process.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <string>
#include <string_view>

namespace previewer {
namespace {

constexpr unsigned max_side = 2560;  // the largest size Windows keeps

// Less than for a preview: a folder can hold thousands of files.
constexpr PictureLimits limits{.time = std::chrono::milliseconds{3000}, .memory = std::size_t{768} << 20U};

void finish(PictureProcess& process)
{
    // The time limit of the process ends this wait, the longer one here is only for safety.
    if (process.wait(2 * limits.time) != PictureProcess::State::idle) {
        throw HResultError{E_FAIL};
    }
}

[[nodiscard]] std::string content_for_worker(std::span<const std::byte> content, PictureKind kind)
{
    if (kind == PictureKind::image) {
        return std::string{reinterpret_cast<const char*>(content.data()), content.size()};
    }
    const auto text = decode_text(content, false);
    if (!text) {
        throw HResultError{E_FAIL};
    }
    return to_utf8(*text);
}

}  // namespace

UniqueBitmap make_thumbnail(std::span<const std::byte> content, PictureKind kind, unsigned side)
{
    PictureProcess process{content_for_worker(content, kind), limits, kind};
    finish(process);

    const D2D1_SIZE_F image = process.image_size().value();
    const auto space = static_cast<float>(std::clamp(side, 1U, max_side));
    float scale = std::min(space / image.width, space / image.height);
    if (kind == PictureKind::image) {
        scale = std::min(scale, 1.0F);  // pixels do not get sharper
    }
    const auto pixels = [&](float length) {
        return static_cast<int>(std::lround(std::clamp(length * scale, 1.0F, space)));
    };
    const PictureFrame frame{.width = pixels(image.width), .height = pixels(image.height), .scale = scale};
    process.render(frame);
    finish(process);

    BITMAPINFO info{};
    info.bmiHeader.biSize = sizeof(info.bmiHeader);
    info.bmiHeader.biWidth = frame.width;
    info.bmiHeader.biHeight = -frame.height;  // from the top
    info.bmiHeader.biPlanes = 1;
    info.bmiHeader.biBitCount = 32;
    info.bmiHeader.biCompression = BI_RGB;
    void* bits = nullptr;
    UniqueBitmap bitmap{::CreateDIBSection(nullptr, &info, DIB_RGB_COLORS, &bits, nullptr, 0)};
    if (!bitmap || bits == nullptr) {
        throw HResultError{E_OUTOFMEMORY};
    }
    std::memcpy(bits, process.pixels(), std::size_t{4} * static_cast<std::size_t>(frame.width) *
                                            static_cast<std::size_t>(frame.height));
    return bitmap;
}

}  // namespace previewer
