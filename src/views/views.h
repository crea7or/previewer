#pragma once
// Creates the view for a document.

#include "core/document_view.h"
#include "core/file_type.h"
#include "core/graphics.h"
#include "views/program_file.h"

#include <cstddef>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace previewer {

struct MarkdownDocument;

// Largest input read for a format, in bytes.
[[nodiscard]] std::size_t size_limit(DocumentKind kind) noexcept;

// The type to show the file as. Differs from `type` if the bytes are not text but have the signature of
// a program or an image, so that the bytes themselves are shown only if there is nothing better.
[[nodiscard]] FileType recognize_type(const FileType& type, std::span<const std::byte> bytes);

// `truncated` says the file was longer than size_limit(). There is always a view:
// content that cannot be shown gives one with an explanation. Of a program `bytes` may be only the
// beginning, if `program` has what was read from the whole file.
[[nodiscard]] Preview make_preview(const FileType& type, std::vector<std::byte> bytes, bool truncated,
                                   std::shared_ptr<Graphics> graphics,
                                   const std::optional<ProgramFile>& program = std::nullopt);

[[nodiscard]] std::unique_ptr<DocumentView> make_message_view(std::wstring message,
                                                              std::shared_ptr<Graphics> graphics);

[[nodiscard]] std::unique_ptr<DocumentView> make_text_view(std::wstring text, Language language, bool truncated,
                                                           std::shared_ptr<Graphics> graphics);

[[nodiscard]] std::wstring make_hex_dump(std::span<const std::byte> bytes);

// For files that are not text.
[[nodiscard]] std::unique_ptr<DocumentView> make_hex_view(std::span<const std::byte> bytes, bool truncated,
                                                          std::shared_ptr<Graphics> graphics);

[[nodiscard]] std::unique_ptr<DocumentView> make_markdown_view(std::wstring text, std::shared_ptr<Graphics> graphics);

[[nodiscard]] std::unique_ptr<DocumentView> make_document_view(MarkdownDocument document,
                                                               std::shared_ptr<Graphics> graphics);

[[nodiscard]] std::unique_ptr<DocumentView> make_program_view(const ProgramFile& program,
                                                              std::shared_ptr<Graphics> graphics);

// Looks for the separator of the cells itself if none is given. Returns null if there are no cells.
[[nodiscard]] std::unique_ptr<DocumentView> make_table_view(std::wstring_view text, std::optional<wchar_t> separator,
                                                            bool truncated, std::shared_ptr<Graphics> graphics);

// Returns null if the text is not a usable SVG.
[[nodiscard]] std::unique_ptr<DocumentView> make_svg_view(std::wstring_view text);

// For DDS, TGA, PSD and QOI. Returns null if the image cannot be shown.
[[nodiscard]] std::unique_ptr<DocumentView> make_image_view(std::span<const std::byte> bytes);

}  // namespace previewer
