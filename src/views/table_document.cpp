#include "views/table_document.h"

#include <algorithm>
#include <array>

namespace previewer {
namespace {

constexpr std::array<wchar_t, 4> separators{L',', L';', L'\t', L'|'};
constexpr std::size_t sampled_rows = 20;
constexpr std::size_t sampled_characters = 64 * 1024;

// The separator that occurs equally often in most of the first rows.
[[nodiscard]] wchar_t guess_separator(std::wstring_view source)
{
    using Counts = std::array<std::size_t, separators.size()>;
    std::vector<Counts> rows(1);
    bool quoted = false;
    for (const wchar_t ch : source.substr(0, sampled_characters)) {
        if (ch == L'"') {
            quoted = !quoted;
        } else if (quoted) {
            continue;
        } else if (ch == L'\n') {
            if (rows.size() == sampled_rows) {
                break;
            }
            rows.emplace_back();
        } else if (const auto found = std::ranges::find(separators, ch); found != separators.end()) {
            ++rows.back()[static_cast<std::size_t>(found - separators.begin())];
        }
    }
    wchar_t best = separators.front();
    std::size_t best_rows = 0;
    for (std::size_t i = 0; i < separators.size(); ++i) {
        const std::size_t expected = rows.front()[i];
        const auto matching =
            static_cast<std::size_t>(std::ranges::count_if(rows, [&](const Counts& row) { return row[i] == expected; }));
        if (expected > 0 && matching > best_rows) {
            best = separators[i];
            best_rows = matching;
        }
    }
    return best;
}

class TableParser {
public:
    TableParser(std::wstring_view source, wchar_t separator) noexcept : source_{source}, separator_{separator} {}

    [[nodiscard]] TableDocument run()
    {
        table_.text.reserve(source_.size());
        table_.rows.push_back(0);
        while (position_ < source_.size()) {
            read_row();
            if (table_.columns > TableDocument::max_columns) {
                return TableDocument{.cells = {1}, .rows = {0}};
            }
        }
        table_.cells.push_back(static_cast<std::uint32_t>(table_.text.size()) + 1);
        return std::move(table_);
    }

private:
    [[nodiscard]] bool at_end_of_cell() const noexcept
    {
        return position_ >= source_.size() || source_[position_] == separator_ || source_[position_] == L'\n';
    }

    void read_row()
    {
        if (table_.rows.size() > 1) {
            table_.text += L'\n';
        }
        for (;;) {
            table_.cells.push_back(static_cast<std::uint32_t>(table_.text.size()));
            read_cell();
            const bool more = position_ < source_.size() && source_[position_] == separator_;
            ++position_;
            if (!more) {
                break;
            }
            if (table_.cells.size() - table_.rows.back() > TableDocument::max_columns) {
                break;
            }
            table_.text += L'\t';
        }
        const auto end = static_cast<std::uint32_t>(table_.cells.size());
        table_.columns = std::max(table_.columns, end - table_.rows.back());
        table_.rows.push_back(end);
    }

    void read_cell()
    {
        if (!quotes_broken_ && position_ < source_.size() && source_[position_] == L'"') {
            read_quoted();
        }
        while (!at_end_of_cell()) {
            append(source_[position_++]);
        }
    }

    void read_quoted()
    {
        const std::size_t start = position_;
        const std::size_t length = table_.text.size();
        ++position_;
        while (position_ < source_.size()) {
            const wchar_t ch = source_[position_++];
            if (ch != L'"') {
                append(ch);
            } else if (position_ < source_.size() && source_[position_] == L'"') {
                append(ch);
                ++position_;
            } else {
                return;
            }
        }
        // Never closed: a quotation mark that belongs to the text would swallow the rest of the file.
        quotes_broken_ = true;
        position_ = start;
        table_.text.resize(length);
    }

    void append(wchar_t ch) { table_.text += ch < L' ' ? L' ' : ch; }

    std::wstring_view source_;
    wchar_t separator_;
    std::size_t position_ = 0;
    bool quotes_broken_ = false;
    TableDocument table_;
};

[[nodiscard]] bool has_header(const TableDocument& table) noexcept
{
    if (table.row_count() < 2) {
        return false;
    }
    bool any = false;
    for (std::uint32_t i = 0; i < table.cell_count(0); ++i) {
        const auto cell = table.cell(i);
        if (is_number(cell)) {
            return false;
        }
        any = any || !cell.empty();
    }
    return any;
}

}  // namespace

bool is_number(std::wstring_view text) noexcept
{
    bool has_digit = false;
    wchar_t previous = L' ';
    for (const wchar_t ch : text) {
        const bool digit = ch >= L'0' && ch <= L'9';
        const bool sign = (ch == L'-' || ch == L'+') && (!has_digit || previous == L'e' || previous == L'E');
        const bool exponent = (ch == L'e' || ch == L'E') && has_digit;
        const bool other = ch == L'.' || ch == L',' || ch == L' ' || ch == L'\xA0' || ch == L'\'' ||
                           (ch == L'%' && has_digit);
        if (!digit && !sign && !exponent && !other) {
            return false;
        }
        has_digit = has_digit || digit;
        previous = ch;
    }
    return has_digit;
}

TableDocument parse_table(std::wstring_view source, std::optional<wchar_t> separator)
{
    // Excel lets a file name its separator in the first line.
    constexpr std::wstring_view prefix = L"sep=";
    if (source.starts_with(prefix) && source.size() > prefix.size() + 1 && source[prefix.size() + 1] == L'\n') {
        separator = source[prefix.size()];
        source.remove_prefix(prefix.size() + 2);
    }
    TableDocument table = TableParser{source, separator ? *separator : guess_separator(source)}.run();
    table.has_header = has_header(table);
    return table;
}

}  // namespace previewer
