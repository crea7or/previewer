#pragma once
// A document format: everything the rest of the program needs to know about it. To add one, describe it
// in a file of its own and put it in the list in formats.cpp.

#include "core/document_view.h"
#include "core/graphics.h"
#include "core/stream_reader.h"
#include "highlight/language.h"
#include "views/program_file.h"
#include "worker/picture_channel.h"

#include <cstddef>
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

struct OpenRequest {
    FileType type;
    StreamContent content;               // at most Format::max_bytes, never empty
    std::optional<ProgramFile> program;  // read from the whole file, of which `content` may be the beginning
    std::shared_ptr<Graphics> graphics;
};

struct Format {
    std::span<const FileName> file_names;
    std::size_t max_bytes = 0;

    // Makes the view. There is always one: content that cannot be shown gives its source or bytes.
    Preview (*open)(OpenRequest request) = nullptr;

    // For binary formats: finds out if this is one, whatever the name of the file is.
    bool (*recognize)(std::span<const std::byte> bytes) = nullptr;

    // Formats that the worker process can draw have thumbnails.
    std::optional<PictureKind> thumbnail;

    // Pictures can be shown while the fonts are still being loaded.
    bool needs_fonts = true;

    [[nodiscard]] constexpr bool is_binary() const noexcept { return recognize != nullptr; }
};

extern const Format source_format;
extern const Format markdown_format;
extern const Format table_format;
extern const Format svg_format;
extern const Format image_format;
extern const Format program_format;

[[nodiscard]] std::span<const Format* const> all_formats() noexcept;

// Looks up a type by file name or path; case does not matter.
[[nodiscard]] std::optional<FileType> find_file_type(std::wstring_view file_name) noexcept;

// The type to show the file as. Differs from `type` if the bytes are not text but are recognized as another
// format, so that the bytes themselves are shown only if there is nothing better.
[[nodiscard]] FileType recognize_type(const FileType& type, std::span<const std::byte> bytes);

[[nodiscard]] Preview make_preview(OpenRequest request);

}  // namespace previewer
