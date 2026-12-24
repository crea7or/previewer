#include "highlight/lexer_detail.h"

namespace previewer::detail {
namespace {

using enum TokenKind;

// LexState::mode. count = open blocks; data = 1 while inside a property value.
enum Mode : std::uint8_t { code, block_comment };

[[nodiscard]] constexpr bool is_css_word(wchar_t ch) noexcept { return is_word(ch) || ch == L'-'; }
[[nodiscard]] constexpr bool is_hex(wchar_t ch) noexcept
{
    return is_digit(ch) || (ch >= L'a' && ch <= L'f') || (ch >= L'A' && ch <= L'F');
}

class CssLexer {
public:
    CssLexer(LineScanner scanner, LexState state) noexcept : scanner_{scanner}, state_{state} {}

    [[nodiscard]] LexState run()
    {
        while (!scanner_.done()) {
            if (state_.mode == block_comment) {
                continue_comment(scanner_.position());
            } else {
                lex_code();
            }
        }
        return state_;
    }

private:
    void continue_comment(std::size_t start)
    {
        state_.mode = scanner_.skip_past(L"*/") ? code : block_comment;
        scanner_.emit(start, comment);
    }

    void lex_code()
    {
        const std::size_t start = scanner_.position();
        const wchar_t ch = scanner_.peek();
        const wchar_t next = scanner_.peek(1);
        const bool in_value = state_.data != 0;

        if (ch == L'/' && next == L'*') {
            scanner_.advance(2);
            continue_comment(start);
        } else if (ch == L'"' || ch == L'\'') {
            scanner_.advance();
            scanner_.skip_quoted(ch);
            scanner_.emit(start, string);
        } else if (ch == L'@') {
            scanner_.advance();
            scanner_.skip_while(is_css_word);
            scanner_.emit(start, preprocessor);
        } else if (ch == L'!') {
            scanner_.advance();
            scanner_.skip_while(is_css_word);
            scanner_.emit(start, keyword);
        } else if (ch == L'#' && in_value) {
            scanner_.advance();
            scanner_.skip_while(is_hex);
            scanner_.emit(start, number);
        } else if ((ch == L'#' || ch == L'.') && !in_value && (is_word_start(next) || next == L'-')) {
            scanner_.advance();
            scanner_.skip_while(is_css_word);
            scanner_.emit(start, type);
        } else if (is_digit(ch) || ((ch == L'.' || ch == L'-' || ch == L'+') && is_digit(next)) ||
                   (ch == L'-' && next == L'.')) {
            scanner_.advance();
            scanner_.skip_while([](wchar_t c) { return is_word(c) || c == L'.' || c == L'%'; });
            scanner_.emit(start, number);
        } else if (is_word_start(ch) || (ch == L'-' && (is_word_start(next) || next == L'-'))) {
            lex_word(start, in_value);
        } else {
            lex_punctuation(ch);
        }
    }

    void lex_word(std::size_t start, bool in_value)
    {
        scanner_.skip_while(is_css_word);
        const auto word = scanner_.text().substr(start, scanner_.position() - start);
        if (scanner_.peek() == L'(') {
            scanner_.emit(start, function);
            if (word == L"url" && scanner_.peek(1) != L'"' && scanner_.peek(1) != L'\'') {
                scanner_.advance();
                const std::size_t address = scanner_.position();
                scanner_.skip_while([](wchar_t c) { return c != L')'; });
                scanner_.emit(address, string);
            }
        } else if (word.starts_with(L"--")) {
            scanner_.emit(start, constant);
        } else if (in_value) {
            scanner_.emit(start, constant);
        } else if (state_.count > 0 && is_declaration()) {
            scanner_.emit(start, attribute);
        } else {
            scanner_.emit(start, tag);
        }
    }

    // "color: red" is a declaration, "a:hover {" a nested selector.
    [[nodiscard]] bool is_declaration() noexcept
    {
        const auto rest = scanner_.rest();
        const auto colon = std::ranges::find_if_not(rest, is_space);
        if (colon == rest.end() || *colon != L':') {
            return false;
        }
        if (!next_stop_ || *next_stop_ < scanner_.position()) {
            next_stop_ = scanner_.position() + std::min(rest.find_first_of(L"{;}"), rest.size());
        }
        return *next_stop_ >= scanner_.end() || scanner_.text()[*next_stop_] != L'{';
    }

    void lex_punctuation(wchar_t ch) noexcept
    {
        if (ch == L':' && state_.count > 0 && is_declaration()) {
            state_.data = 1;
        } else if (ch == L'{') {
            state_.data = 0;
            if (state_.count < 0xFFFF) {
                ++state_.count;
            }
        } else if (ch == L'}') {
            state_.data = 0;
            if (state_.count > 0) {
                --state_.count;
            }
        } else if (ch == L';') {
            state_.data = 0;
        }
        scanner_.advance();
    }

    LineScanner scanner_;
    LexState state_;
    std::optional<std::size_t> next_stop_;  // the next of "{;}", or the end of the line
};

}  // namespace

LexState lex_css(std::wstring_view text, LineRange line, LexState state, std::vector<Token>& tokens)
{
    return CssLexer{LineScanner{text, line, tokens}, state}.run();
}

}  // namespace previewer::detail
