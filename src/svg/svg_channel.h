#pragma once
// What the previewer and its SVG worker process share.
//
// The worker gets three handles on its command line: a section that starts with an
// SvgChannel followed by the SVG text, an event for "request" and one for "reply".
// The worker reads untrusted files, so nothing it writes here can be trusted.

#include <cstddef>
#include <cstdint>

namespace previewer {

enum class SvgRequest : std::uint32_t { load, render };
enum class SvgStatus : std::uint32_t { working, done, failed };

struct SvgChannel {
    std::uint64_t text_size = 0;
    SvgRequest request = SvgRequest::load;
    SvgStatus status = SvgStatus::working;

    // Reply to load.
    float image_width = 0.0F;
    float image_height = 0.0F;

    // For render: premultiplied BGRA goes to `pixels`, a section handle the worker must close.
    std::uint64_t pixels = 0;
    std::int32_t width = 0;
    std::int32_t height = 0;
    float scale = 1.0F;
    float x = 0.0F;
    float y = 0.0F;
};

inline constexpr std::size_t svg_text_offset = 256;
static_assert(sizeof(SvgChannel) <= svg_text_offset);

}  // namespace previewer
