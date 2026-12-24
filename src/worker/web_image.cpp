#include "worker/web_image.h"

#include <plutovg.h>

#include <cstring>
#include <limits>
#include <memory>

namespace previewer {
namespace {

struct SurfaceDeleter {
    void operator()(plutovg_surface_t* surface) const noexcept { ::plutovg_surface_destroy(surface); }
};

}  // namespace

// With the library that also draws the pictures inside SVG files.
RasterImage decode_web_image(std::span<const std::byte> bytes)
{
    RasterImage image;
    if (bytes.size() > static_cast<std::size_t>(std::numeric_limits<int>::max())) {
        return image;
    }
    const std::unique_ptr<plutovg_surface_t, SurfaceDeleter> surface{
        ::plutovg_surface_load_from_image_data(bytes.data(), static_cast<int>(bytes.size()))};
    if (!surface) {
        return image;
    }
    image.width = ::plutovg_surface_get_width(surface.get());
    image.height = ::plutovg_surface_get_height(surface.get());
    const auto width = static_cast<std::size_t>(image.width);
    const auto stride = static_cast<std::size_t>(::plutovg_surface_get_stride(surface.get()));
    image.pixels.resize(width * static_cast<std::size_t>(image.height));
    for (std::size_t y = 0; y < static_cast<std::size_t>(image.height); ++y) {
        std::memcpy(image.pixels.data() + y * width, ::plutovg_surface_get_data(surface.get()) + y * stride,
                    width * sizeof(std::uint32_t));
    }
    return image;
}

}  // namespace previewer
