#pragma once
// Shared by the lexers; not for use outside src/highlight.

#include "highlight/lexer.h"

#include <algorithm>
#include <array>

namespace previewer::detail {

[[nodiscard]] constexpr bool is_digit(wchar_t ch) noexcept { return ch >= L'0' && ch <= L'9'; }
[[nodiscard]] constexpr bool is_upper(wchar_t ch) noexcept { return ch >= L'A' && ch <= L'Z'; }
[[nodiscard]] constexpr bool is_lower(wchar_t ch) noexcept { return ch >= L'a' && ch <= L'z'; }
[[nodiscard]] constexpr bool is_alpha(wchar_t ch) noexcept { return is_upper(ch) || is_lower(ch); }
[[nodiscard]] constexpr bool is_space(wchar_t ch) noexcept { return ch == L' ' || ch == L'\t' || ch == L'\f' || ch == L'\v'; }
[[nodiscard]] constexpr bool is_word_start(wchar_t ch) noexcept { return is_alpha(ch) || ch == L'_' || ch == L'$' || ch >= 0x80; }
[[nodiscard]] constexpr bool is_word(wchar_t ch) noexcept { return is_word_start(ch) || is_digit(ch); }

// Reads one line and collects its tokens.
class LineScanner {
public:
    LineScanner(std::wstring_view text, LineRange line, std::vector<Token>& tokens) noexcept
        : text_{text}, position_{line.begin}, end_{line.end}, tokens_{&tokens}
    {
    }

    [[nodiscard]] bool done() const noexcept { return position_ >= end_; }
    [[nodiscard]] std::size_t position() const noexcept { return position_; }
    [[nodiscard]] std::size_t end() const noexcept { return end_; }
    [[nodiscard]] std::wstring_view text() const noexcept { return text_; }
    [[nodiscard]] std::wstring_view rest() const noexcept { return text_.substr(position_, end_ - position_); }

    // Character at an offset from the current one; 0 outside the line.
    [[nodiscard]] wchar_t peek(std::size_t offset = 0) const noexcept
    {
        return position_ + offset < end_ ? text_[position_ + offset] : L'\0';
    }
    [[nodiscard]] bool looking_at(std::wstring_view prefix) const noexcept { return rest().starts_with(prefix); }

    void advance(std::size_t count = 1) noexcept { position_ = std::min(position_ + count, end_); }
    void move_to(std::size_t position) noexcept { position_ = std::min(position, end_); }
    void move_to_end() noexcept { position_ = end_; }

    template <typename Predicate>
    void skip_while(Predicate predicate) noexcept
    {
        while (position_ < end_ && predicate(text_[position_])) {
            ++position_;
        }
    }

    // Moves past the next `mark`. Returns false, at the end of the line, if there is none.
    bool skip_past(std::wstring_view mark) noexcept
    {
        const auto found = rest().find(mark);
        if (found == std::wstring_view::npos) {
            move_to_end();
            return false;
        }
        advance(found + mark.size());
        return true;
    }

    // Moves past the closing quote, honouring backslashes. Returns false if the line ends first.
    bool skip_quoted(wchar_t quote) noexcept
    {
        while (!done()) {
            const wchar_t ch = peek();
            advance(ch == L'\\' ? 2 : 1);
            if (ch == quote) {
                return true;
            }
        }
        return false;
    }

    // Adds a token from `start` to the current position.
    void emit(std::size_t start, TokenKind kind)
    {
        if (position_ > start) {
            tokens_->push_back(
                Token{static_cast<std::uint32_t>(start), static_cast<std::uint32_t>(position_ - start), kind});
        }
    }

private:
    std::wstring_view text_;
    std::size_t position_;
    std::size_t end_;
    std::vector<Token>* tokens_;
};

struct Word {
    std::wstring_view text;
    TokenKind kind = TokenKind::keyword;

    friend constexpr bool operator<(const Word& a, const Word& b) noexcept { return a.text < b.text; }
};

// Sorts a word list at compile time so that lookups can use binary search.
template <std::size_t Size>
[[nodiscard]] consteval std::array<Word, Size> sorted(std::array<Word, Size> words)
{
    std::ranges::sort(words, {}, &Word::text);
    return words;
}

[[nodiscard]] LexState lex_clike(Language language, std::wstring_view text, LineRange line, LexState state,
                                 std::vector<Token>& tokens);
[[nodiscard]] LexState lex_css(std::wstring_view text, LineRange line, LexState state, std::vector<Token>& tokens);
[[nodiscard]] LexState lex_html(std::wstring_view text, LineRange line, LexState state, std::vector<Token>& tokens);

}  // namespace previewer::detail
