#include "core/text_decode.h"
#include "formats/format.h"
#include "views/views.h"

#include <algorithm>
#include <array>

namespace previewer {
namespace {

constexpr std::array<const Format*, 6> formats{&source_format, &markdown_format, &table_format,
                                               &svg_format,    &image_format,    &program_format};

[[nodiscard]] std::optional<FileType> find_name(std::wstring_view name) noexcept
{
    for (const Format* const format : formats) {
        for (const FileName& known : format->file_names) {
            if (equals_ignore_case(known.name, name)) {
                return FileType{.format = format, .name = known.name, .language = known.language};
            }
        }
    }
    return std::nullopt;
}

}  // namespace

std::span<const Format* const> all_formats() noexcept { return formats; }

std::optional<FileType> find_file_type(std::wstring_view file_name) noexcept
{
    const auto name = file_name.substr(file_name.find_last_of(L"/\\") + 1);  // npos + 1 is 0
    if (const auto whole = find_name(name)) {
        return whole;
    }
    const auto dot = name.rfind(L'.');
    return dot == std::wstring_view::npos ? std::nullopt : find_name(name.substr(dot));
}

FileType recognize_type(const FileType& type, std::span<const std::byte> bytes)
{
    const auto found = std::ranges::find_if(
        formats, [bytes](const Format* format) { return format->is_binary() && format->recognize(bytes); });
    if (found == formats.end() || *found == type.format) {
        return type;
    }
    if (!type.format->is_binary() && decode_text(bytes)) {
        return type;
    }
    return FileType{.format = *found, .name = type.name};
}

Preview make_preview(OpenRequest request)
{
    if (request.content.bytes.empty()) {
        return Preview{.view = make_message_view(L"This file is empty.", std::move(request.graphics))};
    }
    return request.type.format->open(std::move(request));
}

}  // namespace previewer
