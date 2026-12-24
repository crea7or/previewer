#include "highlight/lexer.h"

#include "highlight/lexer_detail.h"

namespace previewer {

LexState lex_line(Language language, std::wstring_view text, LineRange line, LexState state,
                  std::vector<Token>& tokens)
{
    switch (language) {
    case Language::c:
    case Language::cpp:
    case Language::rust:
    case Language::javascript:
    case Language::typescript: return detail::lex_clike(language, text, line, state, tokens);
    case Language::css: return detail::lex_css(text, line, state, tokens);
    case Language::html: return detail::lex_html(text, line, state, tokens);
    case Language::plain: break;
    }
    return state;
}

}  // namespace previewer
