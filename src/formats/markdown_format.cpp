#include "formats/open_content.h"
#include "views/views.h"

#include <array>

namespace previewer {
namespace {

constexpr auto file_names = std::to_array<FileName>({
    {L".md", Language::markdown},
    {L".markdown", Language::markdown},
    {L".mdown", Language::markdown},
    {L".mkd", Language::markdown},
});

Preview open(OpenRequest request)
{
    const bool truncated = request.content.truncated;
    const auto graphics = request.graphics;
    return open_text(std::move(request), [&](const std::wstring& text) {
        return truncated ? nullptr : make_markdown_view(text, graphics);
    });
}

}  // namespace

constinit const Format markdown_format{.file_names = file_names, .max_bytes = 10 * mebibyte, .open = open};

}  // namespace previewer
