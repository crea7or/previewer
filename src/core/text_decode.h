#pragma once

#include <cstddef>
#include <optional>
#include <span>
#include <string>
#include <string_view>

namespace previewer {

// Decodes UTF-8, UTF-16 (LE/BE) or, failing that, the system ANSI code page.
// Line ends become '\n'. Returns nothing if the data is binary. `truncated` tells that the bytes are only
// the start of a file, which can end in the middle of a character.
[[nodiscard]] std::optional<std::wstring> decode_text(std::span<const std::byte> bytes, bool truncated);

// UTF-8 with '\n' line ends, for libraries that take narrow text.
[[nodiscard]] std::string to_utf8(std::wstring_view text);

}  // namespace previewer
