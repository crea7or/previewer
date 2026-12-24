#include "core/text_decode.h"
#include "views/views.h"

namespace previewer {
namespace {

constexpr std::size_t mebibyte = 1024 * 1024;

// ".ts" is also MPEG transport stream video: 188-byte packets, each starting with 0x47.
[[nodiscard]] bool is_transport_stream(std::span<const std::byte> bytes) noexcept
{
    constexpr std::size_t packet = 188;
    constexpr std::byte sync{0x47};
    return bytes.size() > 2 * packet && bytes[0] == sync && bytes[packet] == sync && bytes[2 * packet] == sync;
}

}  // namespace

std::size_t size_limit(DocumentKind kind) noexcept
{
    switch (kind) {
    case DocumentKind::markdown: return 10 * mebibyte;
    case DocumentKind::svg: return 32 * mebibyte;
    case DocumentKind::source: break;
    }
    return 16 * mebibyte;
}

std::unique_ptr<DocumentView> make_view(const FileType& type, std::span<const std::byte> bytes, bool truncated,
                                        std::shared_ptr<Graphics> graphics)
{
    if (is_transport_stream(bytes)) {
        return make_message_view(L"This is a video file (MPEG transport stream), not TypeScript.",
                                 std::move(graphics));
    }
    auto text = decode_text(bytes);
    if (!text) {
        return make_message_view(L"This file is not text and cannot be previewed.", std::move(graphics));
    }
    if (text->empty()) {
        return make_message_view(L"This file is empty.", std::move(graphics));
    }
    if (type.kind == DocumentKind::markdown && !truncated) {
        return make_markdown_view(std::move(*text), std::move(graphics));
    }
    if (type.kind == DocumentKind::svg && !truncated) {
        if (auto view = make_svg_view(*text)) {
            return view;
        }
    }
    // Also the fallback for broken or oversized Markdown and SVG.
    return make_text_view(std::move(*text), type.language, truncated, std::move(graphics));
}

}  // namespace previewer
