#include "formats/open_content.h"

#include "core/text_decode.h"
#include "views/views.h"

#include <utility>

namespace previewer {

Preview open_text(OpenRequest request, const FormatText& format_text)
{
    auto text = decode_text(request.content.bytes);
    if (!text) {
        return open_bytes(std::move(request), nullptr);
    }
    if (text->empty()) {  // only a byte order mark
        return Preview{.view = make_message_view(L"This file is empty.", std::move(request.graphics))};
    }
    const Language language = request.type.language;
    const bool truncated = request.content.truncated;
    auto view = format_text(*text);
    if (!view) {
        return Preview{.view = make_text_view(std::move(*text), language, truncated, std::move(request.graphics))};
    }
    // Keep the bytes, not the text: they need half the memory and most users never look at the source.
    auto make_source = [language, truncated, graphics = std::move(request.graphics),
                        bytes = std::make_shared<const std::vector<std::byte>>(std::move(request.content.bytes))] {
        return make_text_view(decode_text(*bytes).value_or(std::wstring{}), language, truncated, graphics);
    };
    return Preview{.view = std::move(view), .make_source = std::move(make_source)};
}

Preview open_bytes(OpenRequest request, std::unique_ptr<DocumentView> view)
{
    auto make_dump = [truncated = request.content.truncated, graphics = std::move(request.graphics),
                      bytes = std::make_shared<const std::vector<std::byte>>(std::move(request.content.bytes))] {
        return make_hex_view(*bytes, truncated, graphics);
    };
    return view ? Preview{.view = std::move(view), .make_source = std::move(make_dump)} : Preview{.view = make_dump()};
}

}  // namespace previewer
