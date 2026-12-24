// Values separated by commas, semicolons or tabs.

#include "formats/open_content.h"
#include "views/views.h"

#include <array>

namespace previewer {
namespace {

constexpr FileName tab_separated{L".tsv"};
constexpr std::array file_names{FileName{L".csv"}, tab_separated};

Preview open(OpenRequest request)
{
    const auto separator = request.type.name == tab_separated.name ? std::optional{L'\t'} : std::nullopt;
    const bool truncated = request.content.truncated;
    const auto graphics = request.graphics;
    return open_text(std::move(request), [&](const std::wstring& text) {
        return make_table_view(text, separator, truncated, graphics);
    });
}

}  // namespace

constinit const Format table_format{.file_names = file_names, .max_bytes = 16 * mebibyte, .open = open};

}  // namespace previewer
