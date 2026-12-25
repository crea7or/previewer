#include "core/text_decode.h"
#include "formats/format.h"
#include "views/views.h"

#include <algorithm>
#include <array>

namespace previewer {
namespace {

constexpr std::array<const Format*, 7> formats{&source_format, &markdown_format, &table_format,  &diagram_format,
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
    if (dot == std::wstring_view::npos) {
        return std::nullopt;
    }
    const auto by_extension = find_name(name.substr(dot));
    return by_extension ? by_extension : find_name(name.substr(0, dot));  // .env.local, Dockerfile.test
}

FileType recognize_type(const FileType& type, ByteSource& file)
{
    const auto found = std::ranges::find_if(
        formats, [&file](const Format* format) { return format->is_binary() && format->recognize(file); });
    if (found == formats.end() || *found == type.format) {
        return type;
    }
    if (!type.format->is_binary()) {
        const FileContent start = read_start(file, type.format->max_bytes);
        if (decode_text(start.bytes, start.truncated)) {
            return type;
        }
    }
    return FileType{.format = *found, .name = type.name};
}

OpenedFile open_file(const FileType& type, ByteSource& file)
{
    if (read_start(file, 1).bytes.empty()) {
        return OpenedFile{.format = type.format, .make_preview = [](const std::shared_ptr<Graphics>& graphics) {
                              return Preview{.view = make_message_view(L"This file is empty.", graphics)};
                          }};
    }
    const FileType found = recognize_type(type, file);
    return OpenedFile{.format = found.format, .make_preview = found.format->open(found, file)};
}

}  // namespace previewer
