#pragma once
// Plain text search that ignores letter case.

#include "core/document_view.h"

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace previewer {

// Start offsets of all matches, in order and without overlap. Texts are limited to 4G characters.
[[nodiscard]] std::vector<std::uint32_t> find_all(std::wstring_view text, std::wstring_view query);

// What the user searches for and where it was found.
class TextSearch {
public:
    void find(std::wstring_view text, std::wstring query);
    void clear_matches() noexcept { matches_ = {}; }  // keeps the query for the next time

    [[nodiscard]] const std::wstring& query() const noexcept { return query_; }
    [[nodiscard]] std::span<const std::uint32_t> matches() const noexcept { return matches_; }

    // The nearest match, going on at the other end of the text. There must be one.
    [[nodiscard]] TextRange from(std::size_t position) const;
    [[nodiscard]] TextRange before(std::size_t position) const;

    // Such as "2 of 5". Empty without a query.
    [[nodiscard]] std::wstring status(TextRange selection) const;

private:
    [[nodiscard]] TextRange match_at(std::uint32_t start) const noexcept { return {start, start + query_.size()}; }

    std::wstring query_;
    std::vector<std::uint32_t> matches_;
};

}  // namespace previewer
