// SVG: our check for hostile documents, lunasvg and plutovg.
#include "tools/fuzz/fuzz_input.h"
#include "worker/svg_guard.h"

#include <lunasvg.h>

#include <algorithm>
#include <array>
#include <new>

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size)
{
    const std::string svg{reinterpret_cast<const char*>(data), size};
    if (!previewer::is_svg_safe_to_render(svg)) {
        return 0;
    }
    try {
        const auto document = lunasvg::Document::loadFromData(svg);
        if (!document || !(document->width() > 0) || !(document->height() > 0)) {
            return 0;
        }
        constexpr int width = 64;
        constexpr int height = 48;
        static std::array<std::uint8_t, std::size_t{width} * height * 4> pixels;
        lunasvg::Bitmap bitmap{pixels.data(), width, height, width * 4};
        const float scale = std::min(width / document->width(), height / document->height());
        document->render(bitmap, lunasvg::Matrix{scale, 0, 0, scale, 0, 0});
    } catch (const std::bad_alloc&) {
        return 0;  // the worker answers with an error
    }
    return 0;
}
