#pragma once
// Creates the view for a document.

#include "core/document_view.h"
#include "core/file_type.h"
#include "core/graphics.h"

#include <cstddef>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace previewer {

// Largest input read for a format, in bytes.
[[nodiscard]] std::size_t size_limit(DocumentKind kind) noexcept;

// `truncated` says the file was longer than size_limit(). There is always a view:
// content that cannot be shown gives one with an explanation.
[[nodiscard]] Preview make_preview(const FileType& type, std::vector<std::byte> bytes, bool truncated,
                                   std::shared_ptr<Graphics> graphics);

[[nodiscard]] std::unique_ptr<DocumentView> make_message_view(std::wstring message,
                                                              std::shared_ptr<Graphics> graphics);

[[nodiscard]] std::unique_ptr<DocumentView> make_text_view(std::wstring text, Language language, bool truncated,
                                                           std::shared_ptr<Graphics> graphics);

[[nodiscard]] std::wstring make_hex_dump(std::span<const std::byte> bytes);

// For files that are not text.
[[nodiscard]] std::unique_ptr<DocumentView> make_hex_view(std::span<const std::byte> bytes, bool truncated,
                                                          std::shared_ptr<Graphics> graphics);

[[nodiscard]] std::unique_ptr<DocumentView> make_markdown_view(std::wstring text, std::shared_ptr<Graphics> graphics);

// Looks for the separator of the cells itself if none is given. Returns null if there are no cells.
[[nodiscard]] std::unique_ptr<DocumentView> make_table_view(std::wstring_view text, std::optional<wchar_t> separator,
                                                            bool truncated, std::shared_ptr<Graphics> graphics);

// Returns null if the text is not a usable SVG.
[[nodiscard]] std::unique_ptr<DocumentView> make_svg_view(std::wstring_view text);

// For DDS, TGA, PSD and QOI. Returns null if the image cannot be shown.
[[nodiscard]] std::unique_ptr<DocumentView> make_image_view(std::span<const std::byte> bytes);

}  // namespace previewer
