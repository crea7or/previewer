#pragma once
// Creates the view for a document.

#include "core/document_view.h"
#include "core/file_type.h"
#include "core/graphics.h"

#include <cstddef>
#include <memory>
#include <span>
#include <string>

namespace previewer {

// Largest input read for a format, in bytes.
[[nodiscard]] std::size_t size_limit(DocumentKind kind) noexcept;

// `truncated` says the file was longer than size_limit(). Never returns null:
// content that cannot be shown gives a view with an explanation.
[[nodiscard]] std::unique_ptr<DocumentView> make_view(const FileType& type, std::span<const std::byte> bytes,
                                                      bool truncated, std::shared_ptr<Graphics> graphics);

[[nodiscard]] std::unique_ptr<DocumentView> make_message_view(std::wstring message,
                                                              std::shared_ptr<Graphics> graphics);

[[nodiscard]] std::unique_ptr<DocumentView> make_text_view(std::wstring text, Language language, bool truncated,
                                                           std::shared_ptr<Graphics> graphics);

[[nodiscard]] std::unique_ptr<DocumentView> make_markdown_view(std::wstring text, std::shared_ptr<Graphics> graphics);

// Returns null if the text is not a usable SVG.
[[nodiscard]] std::unique_ptr<DocumentView> make_svg_view(std::wstring_view text);

}  // namespace previewer
