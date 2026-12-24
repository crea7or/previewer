#pragma once
// What the formats have in common: the source or the bytes of the file as the other view.

#include "formats/format.h"

#include <functional>
#include <memory>
#include <string>

namespace previewer {

inline constexpr std::size_t mebibyte = std::size_t{1} << 20U;

// Makes the formatted view of a text, or returns null if the source has to do.
using FormatText = std::function<std::unique_ptr<DocumentView>(const std::wstring& text, bool truncated,
                                                               const std::shared_ptr<Graphics>& graphics)>;

// For text formats. Shows the bytes if the content is not text.
[[nodiscard]] MakePreview open_text(Language language, FileContent content, FormatText format_text);

// Makes the view of a binary format, or returns null if the bytes have to do.
using FormatBytes = std::function<std::unique_ptr<DocumentView>(const FileContent& content,
                                                                const std::shared_ptr<Graphics>& graphics)>;

[[nodiscard]] MakePreview open_bytes(FileContent content, FormatBytes format_bytes);

}  // namespace previewer
