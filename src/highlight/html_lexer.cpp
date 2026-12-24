// HTML, SVG and XML. In HTML and SVG, scripts and styles are lexed as JavaScript and CSS.

#include "highlight/lexer_detail.h"

namespace previewer::detail {
namespace {

using enum TokenKind;

// LexState::mode while the lexer is in markup.
enum Mode : std::uint8_t { text_content, block_comment, in_tag, value_double, value_single, cdata };

// Raw-text elements. While a tag is open, LexState::data says which one it starts.
enum Element : std::uint8_t { none, script, style };

[[nodiscard]] constexpr bool is_tag_word(wchar_t ch) noexcept
{
    return is_word(ch) || ch == L'-' || ch == L':' || ch == L'.';
}

[[nodiscard]] bool equals(std::wstring_view a, std::wstring_view b) noexcept
{
    return std::ranges::equal(a, b, {}, lower);
}

// Embedded lexers use `outer` themselves (comment depth, quote character), so the
// element is packed into the top bits of `mode`, which has only a few values.
constexpr unsigned element_shift = 6;

[[nodiscard]] constexpr Element element_of(LexState state) noexcept
{
    return static_cast<Element>(state.mode >> element_shift);
}

class HtmlLexer {
public:
    HtmlLexer(Markup markup, LineScanner scanner, std::vector<Token>& tokens, LexState state) noexcept
        : markup_{markup}, scanner_{scanner}, tokens_{&tokens}, state_{state}
    {
    }

    [[nodiscard]] LexState run()
    {
        do {
            if (element_of(state_) != none) {
                lex_embedded();
            } else {
                lex_markup();
            }
        } while (!scanner_.done());
        return state_;
    }

private:
    void lex_embedded()
    {
        const Element element = element_of(state_);
        const std::size_t close = find_close(element == script ? L"</script" : L"</style");
        const LineRange range{scanner_.position(), close};

        LexState inner = state_;
        inner.mode = static_cast<std::uint8_t>(inner.mode & ((1U << element_shift) - 1U));
        inner = element == script ? lex_clike(Language::javascript, scanner_.text(), range, inner, *tokens_)
                                  : lex_css(scanner_.text(), range, inner, *tokens_);
        scanner_.move_to(close);
        if (scanner_.done()) {
            inner.mode = static_cast<std::uint8_t>(inner.mode | (element << element_shift));
            state_ = inner;
        } else {
            state_ = LexState{};
        }
    }

    [[nodiscard]] std::size_t find_close(std::wstring_view mark) const noexcept
    {
        const auto rest = scanner_.rest();
        const auto found = std::ranges::search(rest, mark, {}, lower);
        return scanner_.position() + static_cast<std::size_t>(found.begin() - rest.begin());
    }

    void lex_markup()
    {
        while (!scanner_.done() && element_of(state_) == none) {
            switch (state_.mode) {
            case block_comment: continue_comment(scanner_.position()); break;
            case cdata: continue_cdata(scanner_.position()); break;
            case in_tag: lex_in_tag(); break;
            case value_double: continue_value(scanner_.position(), L'"'); break;
            case value_single: continue_value(scanner_.position(), L'\''); break;
            default: lex_text(); break;
            }
        }
    }

    void continue_comment(std::size_t start)
    {
        state_.mode = scanner_.skip_past(L"-->") ? text_content : block_comment;
        scanner_.emit(start, comment);
    }

    void continue_cdata(std::size_t start)
    {
        state_.mode = scanner_.skip_past(L"]]>") ? text_content : cdata;
        scanner_.emit(start, string);
    }

    void lex_text()
    {
        const std::size_t start = scanner_.position();
        const wchar_t ch = scanner_.peek();
        const wchar_t next = scanner_.peek(1);
        if (scanner_.looking_at(L"<!--")) {
            scanner_.advance(4);
            continue_comment(start);
        } else if (scanner_.looking_at(L"<![CDATA[")) {
            scanner_.advance(9);
            continue_cdata(start);
        } else if (ch == L'<' && (is_word_start(next) || next == L'/' || next == L'!' || next == L'?')) {
            scanner_.advance(next == L'/' || next == L'!' || next == L'?' ? 2 : 1);
            const std::size_t name_start = scanner_.position();
            scanner_.skip_while(is_tag_word);
            const auto name = scanner_.text().substr(name_start, scanner_.position() - name_start);
            const Element element = next == L'/' || markup_ == Markup::xml ? none
                                    : equals(name, L"script") ? script
                                    : equals(name, L"style")  ? style
                                                              : none;
            scanner_.emit(start, next == L'!' || next == L'?' ? preprocessor : tag);
            state_ = LexState{.data = element, .mode = in_tag};
        } else if (ch == L'&') {
            scanner_.advance();
            scanner_.skip_while([](wchar_t c) { return is_word(c) || c == L'#'; });
            if (scanner_.peek() == L';') {
                scanner_.advance();
                scanner_.emit(start, constant);
            }
        } else {
            scanner_.advance();
            scanner_.skip_while([](wchar_t c) { return c != L'<' && c != L'&'; });
        }
    }

    void lex_in_tag()
    {
        const std::size_t start = scanner_.position();
        const wchar_t ch = scanner_.peek();
        if (ch == L'>') {
            scanner_.advance();
            scanner_.emit(start, tag);
            state_ = LexState{.mode = static_cast<std::uint8_t>(state_.data << element_shift)};
        } else if ((ch == L'/' || ch == L'?') && scanner_.peek(1) == L'>') {
            scanner_.advance(2);
            scanner_.emit(start, tag);
            state_ = LexState{};
        } else if (ch == L'"' || ch == L'\'') {
            scanner_.advance();
            state_.mode = ch == L'"' ? value_double : value_single;
            continue_value(start, ch);
        } else if (ch == L'=') {
            scanner_.advance();
            scanner_.skip_while(is_space);
            const std::size_t value = scanner_.position();
            if (scanner_.peek() != L'"' && scanner_.peek() != L'\'') {
                scanner_.skip_while([](wchar_t c) { return !is_space(c) && c != L'>'; });
                scanner_.emit(value, string);
            }
        } else if (is_tag_word(ch)) {
            scanner_.skip_while(is_tag_word);
            scanner_.emit(start, attribute);
        } else {
            scanner_.advance();
        }
    }

    void continue_value(std::size_t start, wchar_t quote)
    {
        scanner_.skip_while([quote](wchar_t c) { return c != quote; });
        if (!scanner_.done()) {
            scanner_.advance();
            state_.mode = in_tag;
        }
        scanner_.emit(start, string);
    }

    Markup markup_;
    LineScanner scanner_;
    std::vector<Token>* tokens_;
    LexState state_;
};

}  // namespace

LexState lex_markup(Markup markup, std::wstring_view text, LineRange line, LexState state, std::vector<Token>& tokens)
{
    return HtmlLexer{markup, LineScanner{text, line, tokens}, tokens, state}.run();
}

}  // namespace previewer::detail
