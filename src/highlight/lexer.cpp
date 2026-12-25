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
    case Language::typescript:
    case Language::csharp:
    case Language::java:
    case Language::go: return detail::lex_clike(language, text, line, state, tokens);
    case Language::css: return detail::lex_css(text, line, state, tokens);
    case Language::html: return detail::lex_markup(detail::Markup::html, text, line, state, tokens);
    case Language::xml: return detail::lex_markup(detail::Markup::xml, text, line, state, tokens);
    case Language::markdown: return detail::lex_markdown(text, line, state, tokens);
    case Language::python: return detail::lex_python(text, line, state, tokens);
    case Language::sql: return detail::lex_sql(text, line, state, tokens);
    case Language::shell: return detail::lex_shell(text, line, state, tokens);
    case Language::powershell: return detail::lex_powershell(text, line, state, tokens);
    case Language::batch: return detail::lex_batch(text, line, state, tokens);
    case Language::cmake: return detail::lex_cmake(text, line, state, tokens);
    case Language::makefile: return detail::lex_makefile(text, line, state, tokens);
    case Language::dockerfile: return detail::lex_dockerfile(text, line, state, tokens);
    case Language::patterns: return detail::lex_patterns(text, line, state, tokens);
    case Language::plantuml:
    case Language::mermaid: return detail::lex_diagram(language, text, line, state, tokens);
    case Language::hex_dump: return detail::lex_hex_dump(text, line, state, tokens);
    case Language::json: return detail::lex_json(text, line, state, tokens);
    case Language::yaml: return detail::lex_yaml(text, line, state, tokens);
    case Language::toml: return detail::lex_toml(text, line, state, tokens);
    case Language::ini: return detail::lex_ini(text, line, state, tokens);
    case Language::plain: break;
    }
    return state;
}

}  // namespace previewer
