#pragma once
// Creates the views of all kinds. Which one a file gets is decided in formats/.

#include "core/document_view.h"
#include "core/graphics.h"
#include "diagram/diagram.h"
#include "highlight/language.h"
#include "views/program_file.h"

#include <chrono>
#include <cstddef>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace previewer {

struct MarkdownDocument;

[[nodiscard]] std::unique_ptr<DocumentView> make_message_view(std::wstring message,
                                                              std::shared_ptr<Graphics> graphics);

[[nodiscard]] std::unique_ptr<DocumentView> make_text_view(std::wstring text, Language language, bool truncated,
                                                           std::shared_ptr<Graphics> graphics);

[[nodiscard]] std::wstring make_hex_dump(std::span<const std::byte> bytes);

// For files that are not text.
[[nodiscard]] std::unique_ptr<DocumentView> make_hex_view(std::span<const std::byte> bytes, bool truncated,
                                                          std::shared_ptr<Graphics> graphics);

// Returns null if the document would be too large or has nothing to show.
[[nodiscard]] std::unique_ptr<DocumentView> make_markdown_view(std::wstring text, std::shared_ptr<Graphics> graphics);

// A zero wait leaves all embedded images for poll() after the first layout.
[[nodiscard]] std::unique_ptr<DocumentView> make_document_view(
    MarkdownDocument document, std::shared_ptr<Graphics> graphics,
    std::chrono::milliseconds image_wait = std::chrono::milliseconds{100});

[[nodiscard]] std::unique_ptr<DocumentView> make_program_view(const ProgramFile& program,
                                                              std::shared_ptr<Graphics> graphics);

// Diagrams that cannot be drawn are shown as their source with the reason. Returns null for very long texts.
[[nodiscard]] std::unique_ptr<DocumentView> make_diagram_view(const std::wstring& text, DiagramLanguage language,
                                                              std::shared_ptr<Graphics> graphics);

// Looks for the separator of the cells itself if none is given. Returns null if there are no cells or
// too many columns.
[[nodiscard]] std::unique_ptr<DocumentView> make_table_view(std::wstring_view text, std::optional<wchar_t> separator,
                                                            bool truncated, std::shared_ptr<Graphics> graphics);

// Returns null if the text is not a usable SVG.
[[nodiscard]] std::unique_ptr<DocumentView> make_svg_view(std::wstring_view text);

// For DDS, TGA, PSD and QOI. Returns null if the image cannot be shown.
[[nodiscard]] std::unique_ptr<DocumentView> make_image_view(std::span<const std::byte> bytes);

}  // namespace previewer
