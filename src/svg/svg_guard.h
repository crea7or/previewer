#pragma once

#include <string_view>

namespace previewer {

// False for documents made to exhaust the renderer: elements nested very deeply, or a
// small file whose references (<use>, patterns, masks) expand to a huge one.
// References made from a style sheet are not seen.
[[nodiscard]] bool is_svg_safe_to_render(std::string_view svg);

}  // namespace previewer
