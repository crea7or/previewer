// Markdown shown as source.

#include "highlight/lexer_detail.h"

namespace previewer::detail {
namespace {

using enum TokenKind;

// A fence keeps its character in LexState::outer and its length in LexState::count.
enum Mode : std::uint8_t { text_content, fenced, html_comment };

class MarkdownLexer {
public:
    MarkdownLexer(LineScanner scanner, LexState state) noexcept : scanner_{scanner}, state_{state} {}

    [[nodiscard]] LexState run()
    {
        if (state_.mode == html_comment) {
            continue_comment(scanner_.position());
        } else if (lex_fence()) {
            return state_;
        } else {
            lex_line_start();
        }
        while (!scanner_.done()) {
            lex_inline();
        }
        return state_;
    }

private:
    // Handles the lines of a fenced code block, its first and last line included.
    [[nodiscard]] bool lex_fence()
    {
        const std::size_t start = scanner_.position();
        const bool inside = state_.mode == fenced;
        scanner_.skip_while(is_space);
        const wchar_t mark = scanner_.peek();
        const std::size_t run = scanner_.position();
        scanner_.skip_while([mark](wchar_t ch) { return ch == mark; });
        const std::size_t length = scanner_.position() - run;
        const bool is_fence = (mark == L'`' || mark == L'~') && length >= 3;

        if (inside) {
            if (is_fence && mark == static_cast<wchar_t>(state_.outer) && length >= state_.count &&
                scanner_.next_visible() == L'\0') {
                state_ = LexState{};
            }
        } else if (is_fence && scanner_.rest().find(L'`') == std::wstring_view::npos) {
            state_ = LexState{.count = static_cast<std::uint16_t>(std::min<std::size_t>(length, 0xFFFF)),
                              .mode = fenced,
                              .outer = static_cast<std::uint8_t>(mark)};
        } else {
            scanner_.move_to(start);
            return false;
        }
        scanner_.move_to_end();
        scanner_.emit(start, string);
        return true;
    }

    // Quote and list markers, which can be nested, and headings.
    void lex_line_start()
    {
        while (true) {
            scanner_.skip_while(is_space);
            const std::size_t start = scanner_.position();
            const wchar_t ch = scanner_.peek();
            const wchar_t next = scanner_.peek(1);
            if (ch == L'>') {
                scanner_.advance();
                scanner_.emit(start, keyword);
            } else if ((ch == L'-' || ch == L'*' || ch == L'+') && is_space(next)) {
                scanner_.advance();
                scanner_.emit(start, keyword);
            } else if (is_digit(ch)) {
                scanner_.skip_while(is_digit);
                if ((scanner_.peek() != L'.' && scanner_.peek() != L')') || !is_space(scanner_.peek(1))) {
                    scanner_.move_to(start);
                    return;
                }
                scanner_.advance();
                scanner_.emit(start, keyword);
            } else {
                if (ch == L'#') {
                    lex_heading();
                }
                return;
            }
        }
    }

    void lex_heading()
    {
        const std::size_t start = scanner_.position();
        scanner_.skip_while([](wchar_t ch) { return ch == L'#'; });
        if (scanner_.position() - start > 6 || !(scanner_.done() || is_space(scanner_.peek()))) {
            scanner_.move_to(start);
            return;
        }
        scanner_.move_to_end();
        scanner_.emit(start, type);
    }

    void lex_inline()
    {
        const std::size_t start = scanner_.position();
        switch (scanner_.peek()) {
        case L'\\': scanner_.advance(2); break;
        case L'`': lex_code_span(); break;
        case L'<':
            if (scanner_.looking_at(L"<!--")) {
                scanner_.advance(4);
                continue_comment(start);
            } else if (scanner_.looking_at(L"<http")) {
                scanner_.skip_past(L">");
                scanner_.emit(start, constant);
            } else {
                scanner_.advance();
            }
            break;
        case L']':
            scanner_.advance();
            if (scanner_.peek() == L'(' || scanner_.looking_at(L": ")) {
                const bool in_text = scanner_.peek() == L'(';
                scanner_.advance();
                scanner_.skip_while(is_space);
                const std::size_t address = scanner_.position();
                scanner_.skip_while([in_text](wchar_t ch) { return !is_space(ch) && !(in_text && ch == L')'); });
                scanner_.emit(address, constant);
            }
            break;
        default:
            scanner_.advance();
            scanner_.skip_while([](wchar_t ch) { return ch != L'\\' && ch != L'`' && ch != L'<' && ch != L']'; });
            break;
        }
    }

    // `code` or ``co`de``: ends at a run of as many backticks as it starts with.
    void lex_code_span()
    {
        constexpr auto is_tick = [](wchar_t ch) { return ch == L'`'; };
        const std::size_t start = scanner_.position();
        scanner_.skip_while(is_tick);
        const std::size_t after = scanner_.position();
        while (scanner_.may_search() && !scanner_.done()) {
            scanner_.skip_while([](wchar_t ch) { return ch != L'`'; });
            const std::size_t run = scanner_.position();
            scanner_.skip_while(is_tick);
            if (scanner_.position() - run == after - start) {
                scanner_.emit(start, string);
                return;
            }
        }
        scanner_.move_to(after);
        scanner_.search_failed();
    }

    void continue_comment(std::size_t start)
    {
        state_.mode = scanner_.skip_past(L"-->") ? text_content : html_comment;
        scanner_.emit(start, comment);
    }

    LineScanner scanner_;
    LexState state_;
};

}  // namespace

LexState lex_markdown(std::wstring_view text, LineRange line, LexState state, std::vector<Token>& tokens)
{
    return MarkdownLexer{LineScanner{text, line, tokens}, state}.run();
}

}  // namespace previewer::detail
