#pragma once
// Makes JSON readable that a program wrote on one line.

#include <optional>
#include <string>
#include <string_view>

namespace previewer {

// The text with line breaks and indentation. Nothing if it already has line breaks, if its
// brackets do not match, or if the result would be huge.
[[nodiscard]] std::optional<std::wstring> format_json(std::wstring_view source);

}  // namespace previewer
