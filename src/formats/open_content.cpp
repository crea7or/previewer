#include "formats/open_content.h"

#include "core/text_decode.h"
#include "views/views.h"

#include <utility>

namespace previewer {
namespace {

using SharedContent = std::shared_ptr<const FileContent>;  // of the preview and its other view

[[nodiscard]] Preview show_text(Language language, const SharedContent& content, const FormatText& format_text,
                                const std::shared_ptr<Graphics>& graphics)
{
    auto text = decode_text(content->bytes, content->truncated);
    if (!text) {
        return Preview{.view = make_hex_view(content->bytes, content->truncated, graphics)};
    }
    if (text->empty()) {  // only a byte order mark
        return Preview{.view = make_message_view(L"This file is empty.", graphics)};
    }
    auto view = format_text(*text, content->truncated, graphics);
    if (!view) {
        return Preview{.view = make_text_view(std::move(*text), language, content->truncated, graphics)};
    }
    // Keep the bytes, not the text: they need half the memory and most users never look at the source.
    return Preview{.view = std::move(view), .make_source = [language, content, graphics] {
                       return make_text_view(decode_text(content->bytes, content->truncated).value_or(std::wstring{}),
                                             language, content->truncated, graphics);
                   }};
}

}  // namespace

MakePreview open_text(Language language, FileContent content, FormatText format_text)
{
    return [language, content = std::make_shared<const FileContent>(std::move(content)),
            format_text = std::move(format_text)](const std::shared_ptr<Graphics>& graphics) {
        return show_text(language, content, format_text, graphics);
    };
}

MakePreview open_bytes(FileContent content, FormatBytes format_bytes)
{
    return [content = std::make_shared<const FileContent>(std::move(content)),
            format_bytes = std::move(format_bytes)](const std::shared_ptr<Graphics>& graphics) {
        auto make_dump = [content, graphics] { return make_hex_view(content->bytes, content->truncated, graphics); };
        auto view = format_bytes(*content, graphics);
        return view ? Preview{.view = std::move(view), .make_source = std::move(make_dump)}
                    : Preview{.view = make_dump()};
    };
}

}  // namespace previewer
