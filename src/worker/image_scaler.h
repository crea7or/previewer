#pragma once
// Draws an image at any size.

#include "worker/image_decoder.h"

#include <cstdint>
#include <span>
#include <vector>

namespace previewer {

class ImageScaler {
public:
    // Also makes smaller versions, so that drawing costs the same for images of any size.
    explicit ImageScaler(RasterImage image);

    [[nodiscard]] int width() const noexcept { return levels_.front().width; }
    [[nodiscard]] int height() const noexcept { return levels_.front().height; }

    // `x` and `y` are where the image starts in the target, which must be cleared.
    void draw(std::span<std::uint32_t> target, int width, int height, float scale, float x, float y) const;

private:
    std::vector<RasterImage> levels_;  // each half as large as the one before
};

}  // namespace previewer
