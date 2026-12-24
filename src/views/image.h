#pragma once

#include "core/win.h"

#include <string>

namespace previewer {

struct DecodedImage {
    ComPtr<IWICBitmapSource> pixels;  // null if the data is not a supported image
    float width = 0.0F;               // DIPs
    float height = 0.0F;
};

[[nodiscard]] DecodedImage decode_base64_image(const std::wstring& base64);

}  // namespace previewer
