#include "core/text_search.h"

#include "core/error.h"

#include <algorithm>
#include <numeric>
#include <string>

namespace previewer {
namespace {

// Lower case of every UTF-16 code unit. A table is many times faster than asking Windows
// for each character, and a search looks at all of them after every key press.
class LowerCaseTable {
public:
    LowerCaseTable()
    {
        std::vector<wchar_t> units(size);
        std::iota(units.begin(), units.end(), L'\0');
        if (::LCMapStringEx(LOCALE_NAME_INVARIANT, LCMAP_LOWERCASE, units.data(), size, lower_.data(), size, nullptr,
                            nullptr, 0) != size) {
            throw_last_error();
        }
    }
    [[nodiscard]] wchar_t operator[](wchar_t ch) const noexcept { return lower_[ch]; }

private:
    static constexpr int size = 0x10000;
    std::vector<wchar_t> lower_ = std::vector<wchar_t>(size);
};

}  // namespace

std::vector<std::uint32_t> find_all(std::wstring_view text, std::wstring_view query)
{
    std::vector<std::uint32_t> matches;
    if (query.empty() || query.size() > text.size()) {
        return matches;
    }
    static const LowerCaseTable lower;
    std::wstring wanted{query};
    std::ranges::transform(wanted, wanted.begin(), [](wchar_t ch) { return lower[ch]; });

    const std::size_t last = text.size() - wanted.size();
    for (std::size_t i = 0; i <= last;) {
        const auto candidate = text.substr(i, wanted.size());
        if (lower[candidate.front()] == wanted.front() &&
            std::ranges::equal(candidate, wanted, {}, [](wchar_t ch) { return lower[ch]; })) {
            matches.push_back(static_cast<std::uint32_t>(i));
            i += wanted.size();
        } else {
            ++i;
        }
    }
    return matches;
}

void TextSearch::find(std::wstring_view text, std::wstring query)
{
    query_ = std::move(query);
    matches_ = find_all(text, query_);
}

TextRange TextSearch::from(std::size_t position) const
{
    const auto next = std::ranges::lower_bound(matches_, position);
    return match_at(next == matches_.end() ? matches_.front() : *next);
}

TextRange TextSearch::before(std::size_t position) const
{
    const auto next = std::ranges::lower_bound(matches_, position);
    return match_at(next == matches_.begin() ? matches_.back() : *std::prev(next));
}

std::wstring TextSearch::status(TextRange selection) const
{
    if (query_.empty()) {
        return {};
    }
    if (matches_.empty()) {
        return L"No results";
    }
    const std::wstring count = std::to_wstring(matches_.size());
    const auto found = std::ranges::lower_bound(matches_, selection.begin);
    const bool on_match = found != matches_.end() && match_at(*found) == selection;
    return on_match ? std::to_wstring(found - matches_.begin() + 1) + L" of " + count : count + L" found";
}

}  // namespace previewer
