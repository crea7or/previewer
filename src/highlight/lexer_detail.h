#pragma once
// Shared by the lexers; not for use outside src/highlight.

#include "highlight/lexer.h"

#include <algorithm>
#include <array>
#include <optional>
#include <span>

namespace previewer::detail {

[[nodiscard]] constexpr bool is_digit(wchar_t ch) noexcept { return ch >= L'0' && ch <= L'9'; }
[[nodiscard]] constexpr bool is_upper(wchar_t ch) noexcept { return ch >= L'A' && ch <= L'Z'; }
[[nodiscard]] constexpr bool is_lower(wchar_t ch) noexcept { return ch >= L'a' && ch <= L'z'; }
[[nodiscard]] constexpr bool is_alpha(wchar_t ch) noexcept { return is_upper(ch) || is_lower(ch); }
[[nodiscard]] constexpr bool is_space(wchar_t ch) noexcept { return ch == L' ' || ch == L'\t' || ch == L'\f' || ch == L'\v'; }
[[nodiscard]] constexpr wchar_t lower(wchar_t ch) noexcept { return is_upper(ch) ? static_cast<wchar_t>(ch + (L'a' - L'A')) : ch; }
[[nodiscard]] constexpr bool is_word_start(wchar_t ch) noexcept { return is_alpha(ch) || ch == L'_' || ch == L'$' || ch >= 0x80; }
[[nodiscard]] constexpr bool is_word(wchar_t ch) noexcept { return is_word_start(ch) || is_digit(ch); }
// Like is_word, for languages where '$' is not part of a name.
[[nodiscard]] constexpr bool is_name(wchar_t ch) noexcept { return is_word(ch) && ch != L'$'; }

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

    // For searches through the rest of the line that change nothing if they fail. A line made of failing
    // searches would take time proportional to the square of its length, so there are only a few. After that some colours
    // are missing in the rest of the line, for example those of code in Markdown.
    [[nodiscard]] bool may_search() const noexcept { return failed_searches_ < max_failed_searches; }
    void search_failed() noexcept { ++failed_searches_; }

    // Adds a token from `start` to the current position.
    void emit(std::size_t start, TokenKind kind) { emit(start, position_, kind); }

    void emit(std::size_t start, std::size_t end, TokenKind kind)
    {
        if (end > start) {
            tokens_->push_back(
                Token{static_cast<std::uint32_t>(start), static_cast<std::uint32_t>(end - start), kind});
        }
    }

    // First character after any spaces; 0 at the end of the line.
    [[nodiscard]] wchar_t next_visible() const noexcept
    {
        const auto left = rest();
        const auto found = std::ranges::find_if_not(left, is_space);
        return found == left.end() ? L'\0' : *found;
    }

    [[nodiscard]] std::wstring_view since(std::size_t start) const noexcept
    {
        return text_.substr(start, position_ - start);
    }

private:
    static constexpr unsigned max_failed_searches = 16;

    std::wstring_view text_;
    std::size_t position_;
    std::size_t end_;
    unsigned failed_searches_ = 0;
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

[[nodiscard]] inline std::optional<TokenKind> find_word(std::span<const Word> words, std::wstring_view text) noexcept
{
    const auto found = std::ranges::lower_bound(words, text, {}, &Word::text);
    return found != words.end() && found->text == text ? std::optional{found->kind} : std::nullopt;
}

// For word lists in lower case.
[[nodiscard]] inline std::optional<TokenKind> find_word_ignore_case(std::span<const Word> words,
                                                                    std::wstring_view text) noexcept
{
    std::array<wchar_t, 32> buffer{};
    if (text.size() > buffer.size()) {
        return std::nullopt;
    }
    std::ranges::transform(text, buffer.begin(), lower);
    return find_word(words, std::wstring_view{buffer.data(), text.size()});
}

// MAX_SIZE is a constant, HttpClient a type, anything else has no colour.
[[nodiscard]] inline std::optional<TokenKind> guess_from_case(std::wstring_view word) noexcept
{
    if (word.size() < 2 || !is_upper(word.front())) {
        return std::nullopt;
    }
    return std::ranges::any_of(word, is_lower) ? TokenKind::type : TokenKind::constant;
}

// Moves past a number that starts here: 12, 0xFF, 1_000, 1.5e-3, 10px.
inline void skip_number(LineScanner& scanner) noexcept
{
    const bool hex = scanner.peek() == L'0' && lower(scanner.peek(1)) == L'x';
    while (!scanner.done()) {
        const wchar_t ch = scanner.peek();
        const wchar_t next = scanner.peek(1);
        if (!hex && lower(ch) == L'e' && (next == L'+' || next == L'-')) {
            scanner.advance(2);
        } else if (is_name(ch) || (ch == L'.' && is_digit(next))) {
            scanner.advance();
        } else {
            break;
        }
    }
}

// True if the whole text is one number. Versions such as 1.2.3 are not.
[[nodiscard]] constexpr bool is_number(std::wstring_view text) noexcept
{
    if (text.starts_with(L'+') || text.starts_with(L'-')) {
        text.remove_prefix(1);
    }
    if (text.size() > 2 && text[0] == L'0' && lower(text[1]) == L'x') {
        return text.find_first_not_of(L"0123456789abcdefABCDEF_", 2) == std::wstring_view::npos;
    }
    bool digit = false;
    bool point = false;
    for (std::size_t i = 0; i < text.size(); ++i) {
        const wchar_t ch = text[i];
        if (is_digit(ch)) {
            digit = true;
        } else if (ch == L'.' && !point) {
            point = true;
        } else if (digit && lower(ch) == L'e') {
            const auto exponent = text.substr(i + 1);
            const auto digits = exponent.substr(exponent.starts_with(L'+') || exponent.starts_with(L'-') ? 1 : 0);
            return !digits.empty() && std::ranges::all_of(digits, is_digit);
        } else if (ch != L'_') {
            return false;
        }
    }
    return digit;
}

enum class Markup : std::uint8_t { html, xml };  // xml has no script and style elements

[[nodiscard]] LexState lex_clike(Language language, std::wstring_view text, LineRange line, LexState state,
                                 std::vector<Token>& tokens);
[[nodiscard]] LexState lex_css(std::wstring_view text, LineRange line, LexState state, std::vector<Token>& tokens);
[[nodiscard]] LexState lex_markup(Markup markup, std::wstring_view text, LineRange line, LexState state,
                                  std::vector<Token>& tokens);
[[nodiscard]] LexState lex_markdown(std::wstring_view text, LineRange line, LexState state,
                                    std::vector<Token>& tokens);

[[nodiscard]] LexState lex_python(std::wstring_view text, LineRange line, LexState state, std::vector<Token>& tokens);
[[nodiscard]] LexState lex_sql(std::wstring_view text, LineRange line, LexState state, std::vector<Token>& tokens);
[[nodiscard]] LexState lex_shell(std::wstring_view text, LineRange line, LexState state, std::vector<Token>& tokens);
[[nodiscard]] LexState lex_powershell(std::wstring_view text, LineRange line, LexState state,
                                      std::vector<Token>& tokens);
[[nodiscard]] LexState lex_batch(std::wstring_view text, LineRange line, LexState state, std::vector<Token>& tokens);
[[nodiscard]] LexState lex_cmake(std::wstring_view text, LineRange line, LexState state, std::vector<Token>& tokens);

[[nodiscard]] LexState lex_makefile(std::wstring_view text, LineRange line, LexState state, std::vector<Token>& tokens);
[[nodiscard]] LexState lex_dockerfile(std::wstring_view text, LineRange line, LexState state,
                                      std::vector<Token>& tokens);
[[nodiscard]] LexState lex_patterns(std::wstring_view text, LineRange line, LexState state, std::vector<Token>& tokens);

[[nodiscard]] LexState lex_diagram(Language language, std::wstring_view text, LineRange line, LexState state,
                                   std::vector<Token>& tokens);

[[nodiscard]] LexState lex_hex_dump(std::wstring_view text, LineRange line, LexState state, std::vector<Token>& tokens);
[[nodiscard]] LexState lex_json(std::wstring_view text, LineRange line, LexState state, std::vector<Token>& tokens);
[[nodiscard]] LexState lex_yaml(std::wstring_view text, LineRange line, LexState state, std::vector<Token>& tokens);
[[nodiscard]] LexState lex_toml(std::wstring_view text, LineRange line, LexState state, std::vector<Token>& tokens);
[[nodiscard]] LexState lex_ini(std::wstring_view text, LineRange line, LexState state, std::vector<Token>& tokens);

}  // namespace previewer::detail
