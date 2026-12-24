#pragma once
// Plain text search that ignores letter case.

#include <cstdint>
#include <string_view>
#include <vector>

namespace previewer {

// Start offsets of all matches, in order and without overlap. Texts are limited to 4G characters.
[[nodiscard]] std::vector<std::uint32_t> find_all(std::wstring_view text, std::wstring_view query);

}  // namespace previewer
