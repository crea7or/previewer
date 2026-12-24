#pragma once
// Reads CSV and TSV files into cells.

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace previewer {

struct TableDocument {
    std::wstring text;                 // the cells, separated by tabs, with '\n' between rows
    std::vector<std::uint32_t> cells;  // where each cell starts in `text`; one more entry than cells
    std::vector<std::uint32_t> rows;   // first cell of each row; one more entry than rows
    std::uint32_t columns = 0;         // of the widest row
    bool has_header = false;           // the first row names the columns

    static constexpr std::uint32_t max_columns = 16'384;  // as in Excel

    [[nodiscard]] std::size_t row_count() const noexcept { return rows.size() - 1; }
    [[nodiscard]] std::uint32_t cell_count(std::size_t row) const noexcept { return rows[row + 1] - rows[row]; }
    [[nodiscard]] std::wstring_view cell(std::size_t index) const noexcept
    {
        return std::wstring_view{text}.substr(cells[index], cells[index + 1] - cells[index] - 1);
    }
};

// Finds the separator itself if none is given. Line breaks and tabs inside a cell become spaces.
// Has no rows if one of them would be too wide.
[[nodiscard]] TableDocument parse_table(std::wstring_view source, std::optional<wchar_t> separator);

// A number as people write it: digits with separators, a sign, an exponent or a percent sign.
[[nodiscard]] bool is_number(std::wstring_view text) noexcept;

}  // namespace previewer
