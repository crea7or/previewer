#pragma once
// What the formats have in common: the source or the bytes of the file as the other view.

#include "formats/format.h"

#include <functional>
#include <memory>
#include <string>

namespace previewer {

inline constexpr std::size_t mebibyte = std::size_t{1} << 20U;

// Makes the formatted view of a text, or returns null if the source has to do.
using FormatText = std::function<std::unique_ptr<DocumentView>(const std::wstring& text)>;

// For text formats. Shows the bytes if the file is not text.
[[nodiscard]] Preview open_text(OpenRequest request, const FormatText& format_text);

// For binary formats, with the view that was made or null.
[[nodiscard]] Preview open_bytes(OpenRequest request, std::unique_ptr<DocumentView> view);

}  // namespace previewer
