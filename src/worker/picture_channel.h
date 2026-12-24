#pragma once
// What the previewer and its worker process for pictures share.
//
// The worker gets three handles on its command line: a section that starts with a
// PictureChannel followed by the content of the file, an event for "request" and one for "reply".
// The worker reads untrusted files, so nothing it writes here can be trusted.

#include <cstddef>
#include <cstdint>

namespace previewer {

enum class PictureKind : std::uint32_t {
    svg,
    image,      // what decode_image() reads
    web_image,  // what decode_web_image() reads
};
enum class PictureRequest : std::uint32_t { load, render };
enum class PictureStatus : std::uint32_t { working, done, failed };

struct PictureChannel {
    std::uint64_t content_size = 0;
    PictureKind kind = PictureKind::svg;
    PictureRequest request = PictureRequest::load;
    PictureStatus status = PictureStatus::working;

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

inline constexpr std::size_t content_offset = 256;
static_assert(sizeof(PictureChannel) <= content_offset);

}  // namespace previewer
