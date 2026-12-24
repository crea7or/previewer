// Source code, plain text, and binary files of unknown kind.

#include "formats/open_content.h"
#include "views/json_format.h"
#include "views/views.h"

namespace previewer {
namespace {

// ".ts" is also MPEG transport stream video: 188-byte packets, each starting with 0x47.
[[nodiscard]] bool is_transport_stream(std::span<const std::byte> bytes) noexcept
{
    constexpr std::size_t packet = 188;
    constexpr std::byte sync{0x47};
    return bytes.size() > 2 * packet && bytes[0] == sync && bytes[packet] == sync && bytes[2 * packet] == sync;
}

Preview open(OpenRequest request)
{
    if (request.type.language == Language::typescript && is_transport_stream(request.content.bytes)) {
        return Preview{.view = make_message_view(L"This is a video file (MPEG transport stream), not TypeScript.",
                                                 std::move(request.graphics))};
    }
    const bool can_format = request.type.language == Language::json && !request.content.truncated;
    const auto graphics = request.graphics;
    return open_text(std::move(request), [&](const std::wstring& text) -> std::unique_ptr<DocumentView> {
        auto formatted = can_format ? format_json(text) : std::nullopt;
        return formatted ? make_text_view(std::move(*formatted), Language::json, false, graphics) : nullptr;
    });
}

}  // namespace

const Format source_format{.file_names = source_file_names(), .max_bytes = 16 * mebibyte, .open = open};

}  // namespace previewer
