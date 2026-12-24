#pragma once
// Small pictures of SVG files and images for folder windows.

#include "core/win.h"
#include "worker/picture_channel.h"

#include <cstddef>
#include <memory>
#include <span>
#include <type_traits>

namespace previewer {

struct BitmapDeleter {
    void operator()(HBITMAP bitmap) const noexcept { ::DeleteObject(bitmap); }
};
using UniqueBitmap = std::unique_ptr<std::remove_pointer_t<HBITMAP>, BitmapDeleter>;

// Draws the picture to fit a square with this side: premultiplied BGRA, from the top row down.
// Waits for the worker process, a few seconds at most. Throws if the file cannot be shown.
[[nodiscard]] UniqueBitmap make_thumbnail(std::span<const std::byte> content, PictureKind kind, unsigned side);

}  // namespace previewer
