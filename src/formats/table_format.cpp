// Values separated by commas, semicolons or tabs.

#include "formats/open_content.h"
#include "views/views.h"

#include <array>

namespace previewer {
namespace {

constexpr FileName tab_separated{L".tsv"};
constexpr std::array file_names{FileName{L".csv"}, tab_separated};

MakePreview open(const FileType& type, ByteSource& file)
{
    const auto separator = type.name == tab_separated.name ? std::optional{L'\t'} : std::nullopt;
    return open_text(type.language, read_start(file, type.format->max_bytes),
                     [separator](const std::wstring& text, bool truncated, const std::shared_ptr<Graphics>& graphics) {
                         return make_table_view(text, separator, truncated, graphics);
                     });
}

}  // namespace

constinit const Format table_format{.file_names = file_names, .max_bytes = 16 * mebibyte, .open = open};

}  // namespace previewer
