#pragma once
// Reads image formats that Windows cannot show: DDS, TGA, PSD and QOI.
// Runs only in the worker process.

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace previewer {

struct RasterImage {
    int width = 0;
    int height = 0;
    std::vector<std::uint32_t> pixels;  // premultiplied BGRA, from the top left, without gaps

    [[nodiscard]] bool empty() const noexcept { return pixels.empty(); }
};

// Tells the formats apart by their content. The result is empty if the image is damaged or unusual.
[[nodiscard]] RasterImage decode_image(std::span<const std::byte> bytes);

}  // namespace previewer
