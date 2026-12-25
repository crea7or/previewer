#pragma once
// A document format: everything the rest of the program needs to know about it. To add one, describe it
// in a file of its own and put it in the list in formats.cpp.

#include "core/byte_source.h"
#include "core/document_view.h"
#include "core/graphics.h"
#include "highlight/language.h"
#include "worker/picture_channel.h"

#include <cstddef>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string_view>

namespace previewer {

struct Format;

// What a file is shown as.
struct FileType {
    const Format* format = nullptr;
    std::wstring_view name;  // the entry of Format::file_names that fits; may be empty
    Language language = Language::plain;
};

// Makes the view, later than the file is read if the fonts are still being loaded. It has no access to
// the file any more. There is always a view: content that cannot be shown gives its source or bytes.
using MakePreview = std::function<Preview(const std::shared_ptr<Graphics>& graphics)>;

struct Format {
    std::span<const FileName> file_names;

    // How much of the start of the file is read.
    std::size_t max_bytes = 0;

    // Reads what the format needs. The file is not empty. Throws if it cannot be read.
    MakePreview (*open)(const FileType& type, ByteSource& file) = nullptr;

    // For binary formats: finds out if this is one, whatever the name of the file is.
    bool (*recognize)(ByteSource& file) = nullptr;

    // Formats that the worker process can draw have thumbnails.
    std::optional<PictureKind> thumbnail;

    // Pictures can be shown while the fonts are still being loaded.
    bool needs_fonts = true;

    [[nodiscard]] constexpr bool is_binary() const noexcept { return recognize != nullptr; }
};

extern const Format source_format;
extern const Format markdown_format;
extern const Format table_format;
extern const Format diagram_format;
extern const Format svg_format;
extern const Format image_format;
extern const Format program_format;

[[nodiscard]] std::span<const Format* const> all_formats() noexcept;

// Looks up a type by file name or path; case does not matter. Files with other names are opened as source_format,
// which looks at their content.
[[nodiscard]] std::optional<FileType> find_file_type(std::wstring_view file_name) noexcept;

// The type to show the file as. Differs from `type` if the file is not text but is recognized as another
// format, so that the bytes themselves are shown only if there is nothing better.
[[nodiscard]] FileType recognize_type(const FileType& type, ByteSource& file);

struct OpenedFile {
    const Format* format = nullptr;
    MakePreview make_preview;
};

// Reads a file, with `type` from its name, as the format that its content has.
[[nodiscard]] OpenedFile open_file(const FileType& type, ByteSource& file);

}  // namespace previewer
