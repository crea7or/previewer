#pragma once
// Reads PNG, JPEG and GIF, for pictures inside documents. Runs only in the worker process.

#include "worker/image_decoder.h"

#include <cstddef>
#include <span>

namespace previewer {

// The result is empty if the image is damaged, or larger than 8192 pixels on a side.
[[nodiscard]] RasterImage decode_web_image(std::span<const std::byte> bytes);

}  // namespace previewer
