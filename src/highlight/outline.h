#pragma once
// Finds what a source file defines: classes, functions, headings, sections.
//
// This is not a parser. It reads the code between comments and strings and knows how
// definitions usually look, so unusual code can lead to a missing or extra entry.

#include "highlight/language.h"

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

namespace previewer {

struct Symbol {
    std::wstring title;
    int level = 0;
    std::size_t position = 0;  // in the text
};

[[nodiscard]] bool has_symbols(Language language) noexcept;

[[nodiscard]] std::vector<Symbol> find_symbols(Language language, std::wstring_view text);

}  // namespace previewer
