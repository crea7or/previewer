#include "views/json_format.h"

#include <algorithm>
#include <vector>

namespace previewer {
namespace {

constexpr std::size_t indent_width = 2;
constexpr std::size_t short_text = 80;        // needs no formatting
constexpr std::size_t max_inline_list = 72;   // a list of plain values this long stays on one line
constexpr std::size_t max_result = std::size_t{48} << 20U;

[[nodiscard]] constexpr bool is_space(wchar_t ch) noexcept
{
    return ch == L' ' || ch == L'\t' || ch == L'\n';
}

[[nodiscard]] constexpr bool is_quote(wchar_t ch) noexcept
{
    return ch == L'"' || ch == L'\'';  // the second one only in JSON5
}

class JsonFormatter {
public:
    explicit JsonFormatter(std::wstring_view source) noexcept : source_{source} {}

    // Works on characters instead of values, so it also takes text that is not quite JSON.
    [[nodiscard]] std::optional<std::wstring> run()
    {
        result_.reserve(source_.size() + source_.size() / 2);
        while (position_ < source_.size()) {
            if (!step() || result_.size() > max_result) {
                return std::nullopt;
            }
        }
        return open_.empty() ? std::optional{std::move(result_)} : std::nullopt;
    }

private:
    [[nodiscard]] bool step()
    {
        const wchar_t ch = source_[position_];
        switch (ch) {
        case L'"':
        case L'\'': return copy_string();
        case L'/': return false;  // a comment could end anywhere
        case L'{':
        case L'[': return open(ch);
        case L'}':
        case L']': return close(ch);
        case L',':
            result_ += ch;
            ++position_;
            break_line();
            return true;
        case L':':
            result_ += L": ";
            ++position_;
            return true;
        default:
            is_space(ch) ? skip_spaces() : copy_character();
            return true;
        }
    }

    void copy_character()
    {
        result_ += source_[position_];
        ++position_;
    }

    // Keeps one between two values, which JSON does not allow but a file may still contain.
    void skip_spaces()
    {
        while (position_ < source_.size() && is_space(source_[position_])) {
            ++position_;
        }
        const auto stands_alone = [](wchar_t ch) {
            return is_space(ch) || std::wstring_view{L"[]{},:"}.find(ch) != std::wstring_view::npos;
        };
        if (position_ < source_.size() && !result_.empty() && !stands_alone(result_.back()) &&
            !stands_alone(source_[position_])) {
            result_ += L' ';
        }
    }

    // Returns false if the string does not end.
    [[nodiscard]] bool copy_string()
    {
        const std::size_t start = position_++;
        while (position_ < source_.size() && source_[position_] != source_[start]) {
            position_ += source_[position_] == L'\\' ? 2U : 1U;
        }
        if (position_ >= source_.size()) {
            return false;
        }
        ++position_;
        result_ += source_.substr(start, position_ - start);
        return true;
    }

    [[nodiscard]] bool open(wchar_t bracket)
    {
        const std::size_t end = inline_end();
        if (end != 0) {
            return copy_inline(end);
        }
        result_ += bracket;
        ++position_;
        open_.push_back(bracket == L'{' ? L'}' : L']');
        break_line();
        return true;
    }

    [[nodiscard]] bool close(wchar_t bracket)
    {
        if (open_.empty() || open_.back() != bracket) {
            return false;
        }
        open_.pop_back();
        break_line();
        result_ += bracket;
        ++position_;
        return true;
    }

    // The end of a short list without other lists in it, or of an empty object; else 0.
    [[nodiscard]] std::size_t inline_end() const noexcept
    {
        const bool is_object = source_[position_] == L'{';
        const std::size_t limit = std::min(source_.size(), position_ + max_inline_list);
        wchar_t quote = L'\0';  // of the string at this place
        for (std::size_t i = position_ + 1; i < limit; ++i) {
            const wchar_t ch = source_[i];
            if (quote != L'\0') {
                i += ch == L'\\' ? 1U : 0U;
                quote = ch == quote ? L'\0' : quote;
            } else if (ch == (is_object ? L'}' : L']')) {
                return i + 1;
            } else if ((is_object && !is_space(ch)) || ch == L'[' || ch == L'{' || ch == L'}' || ch == L'/') {
                return 0;
            } else {
                quote = is_quote(ch) ? ch : L'\0';
            }
        }
        return 0;
    }

    [[nodiscard]] bool copy_inline(std::size_t end)
    {
        while (position_ < end) {
            const wchar_t ch = source_[position_];
            if (is_quote(ch)) {
                if (!copy_string()) {
                    return false;
                }
                continue;
            }
            if (!is_space(ch)) {
                result_ += ch;
            }
            if (ch == L',') {
                result_ += L' ';
            }
            ++position_;
        }
        return true;
    }

    void break_line()
    {
        result_ += L'\n';
        result_.append(open_.size() * indent_width, L' ');
    }

    std::wstring_view source_;
    std::size_t position_ = 0;
    std::vector<wchar_t> open_;  // the brackets that must come, innermost last
    std::wstring result_;
};

}  // namespace

std::optional<std::wstring> format_json(std::wstring_view source)
{
    while (!source.empty() && is_space(source.back())) {
        source.remove_suffix(1);
    }
    if (source.size() < short_text || source.find(L'\n') != std::wstring_view::npos) {
        return std::nullopt;
    }
    return JsonFormatter{source}.run();
}

}  // namespace previewer
