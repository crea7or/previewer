// Images: DDS (with bcdec), TGA, PSD and QOI, and PNG, JPEG and GIF inside documents (stb_image).
#include "tools/fuzz/fuzz_input.h"
#include "worker/image_decoder.h"
#include "worker/web_image.h"

#include <new>
#include <span>

namespace {

void check_image(const previewer::RasterImage& image)
{
    using previewer::fuzz::require;
    if (!image.empty()) {
        require(image.width > 0 && image.height > 0);
        require(image.pixels.size() == static_cast<std::size_t>(image.width) * static_cast<std::size_t>(image.height));
    }
}

}  // namespace

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size)
{
    const auto bytes = std::as_bytes(std::span{data, size});
    try {
        check_image(previewer::decode_image(bytes));
        check_image(previewer::decode_web_image(bytes));
    } catch (const std::bad_alloc&) {
        return 0;  // the worker answers with an error
    }
    return 0;
}
