// PlantUML and Mermaid. Only what stands out in them: statements, arrows, texts in quotes and comments.

#include "highlight/lexer_detail.h"

namespace previewer::detail {
namespace {

using enum TokenKind;

constexpr auto plantuml_words = sorted(std::to_array<Word>({
    {L"abstract", keyword}, {L"activate", keyword}, {L"actor", keyword}, {L"agent", keyword}, {L"alt", keyword},
    {L"annotation", keyword}, {L"artifact", keyword}, {L"as", keyword}, {L"autonumber", keyword}, {L"boundary", keyword},
    {L"box", keyword}, {L"break", keyword}, {L"card", keyword}, {L"class", keyword}, {L"cloud", keyword},
    {L"collections", keyword}, {L"component", keyword}, {L"control", keyword}, {L"create", keyword}, {L"critical", keyword},
    {L"database", keyword}, {L"deactivate", keyword}, {L"destroy", keyword}, {L"else", keyword}, {L"elseif", keyword},
    {L"end", keyword}, {L"endif", keyword}, {L"endwhile", keyword}, {L"entity", keyword}, {L"enum", keyword},
    {L"extends", keyword}, {L"folder", keyword}, {L"footer", keyword}, {L"fork", keyword}, {L"frame", keyword},
    {L"group", keyword}, {L"header", keyword}, {L"hide", keyword}, {L"if", keyword}, {L"implements", keyword},
    {L"interface", keyword}, {L"left", keyword}, {L"legend", keyword}, {L"loop", keyword}, {L"namespace", keyword},
    {L"node", keyword}, {L"note", keyword}, {L"object", keyword}, {L"of", keyword}, {L"opt", keyword}, {L"over", keyword},
    {L"package", keyword}, {L"par", keyword}, {L"participant", keyword}, {L"partition", keyword}, {L"queue", keyword},
    {L"rectangle", keyword}, {L"ref", keyword}, {L"repeat", keyword}, {L"return", keyword}, {L"right", keyword},
    {L"show", keyword}, {L"skinparam", keyword}, {L"start", keyword}, {L"state", keyword}, {L"stop", keyword},
    {L"storage", keyword}, {L"then", keyword}, {L"title", keyword}, {L"together", keyword}, {L"usecase", keyword},
    {L"while", keyword},
}));

constexpr auto mermaid_words = sorted(std::to_array<Word>({
    {L"BT", constant}, {L"LR", constant}, {L"RL", constant}, {L"TB", constant}, {L"TD", constant},
    {L"activate", keyword}, {L"actor", keyword}, {L"alt", keyword}, {L"and", keyword}, {L"as", keyword},
    {L"autonumber", keyword}, {L"box", keyword}, {L"break", keyword}, {L"class", keyword}, {L"classDef", keyword},
    {L"classDiagram", type}, {L"click", keyword}, {L"create", keyword}, {L"critical", keyword}, {L"deactivate", keyword},
    {L"destroy", keyword}, {L"direction", keyword}, {L"else", keyword}, {L"end", keyword}, {L"erDiagram", type},
    {L"flowchart", type}, {L"for", keyword}, {L"gantt", type}, {L"gitGraph", type}, {L"graph", type}, {L"journey", type},
    {L"left", keyword}, {L"linkStyle", keyword}, {L"loop", keyword}, {L"mindmap", type}, {L"namespace", keyword},
    {L"note", keyword}, {L"Note", keyword}, {L"of", keyword}, {L"opt", keyword}, {L"option", keyword}, {L"over", keyword},
    {L"par", keyword}, {L"participant", keyword}, {L"pie", type}, {L"quadrantChart", type}, {L"rect", keyword},
    {L"right", keyword}, {L"section", keyword}, {L"sequenceDiagram", type}, {L"state", keyword}, {L"stateDiagram", type},
    {L"style", keyword}, {L"subgraph", keyword}, {L"timeline", type}, {L"title", keyword},
}));

constexpr std::uint8_t in_comment = 1;

[[nodiscard]] constexpr bool is_arrow(wchar_t ch) noexcept
{
    return ch == L'-' || ch == L'=' || ch == L'.' || ch == L'<' || ch == L'>' || ch == L'|' || ch == L'~' || ch == L'*';
}

}  // namespace

LexState lex_diagram(Language language, std::wstring_view text, LineRange line, LexState state, std::vector<Token>& tokens)
{
    LineScanner scanner{text, line, tokens};
    const bool is_plantuml = language == Language::plantuml;
    if (state.mode == in_comment) {
        const std::size_t start = scanner.position();
        if (scanner.skip_past(L"'/")) {
            state.mode = 0;
        }
        scanner.emit(start, comment);
    }
    scanner.skip_while(is_space);
    const std::size_t first = scanner.position();
    if (scanner.looking_at(is_plantuml ? L"'" : L"%%")) {
        scanner.move_to_end();
        scanner.emit(first, comment);
        return state;
    }
    if (is_plantuml && (scanner.peek() == L'@' || scanner.peek() == L'!')) {
        scanner.advance();
        scanner.skip_while(is_word);
        scanner.emit(first, preprocessor);
    }
    while (!scanner.done()) {
        const std::size_t start = scanner.position();
        const wchar_t ch = scanner.peek();
        if (is_plantuml && scanner.looking_at(L"/'")) {
            scanner.advance(2);
            state.mode = scanner.skip_past(L"'/") ? 0 : in_comment;
            scanner.emit(start, comment);
        } else if (ch == L'"') {
            scanner.advance();
            static_cast<void>(scanner.skip_past(L"\""));
            scanner.emit(start, string);
        } else if (scanner.looking_at(L"<<") && is_word_start(scanner.peek(2)) && scanner.may_search()) {
            if (scanner.skip_past(L">>")) {
                scanner.emit(start, attribute);
            } else {
                scanner.search_failed();
                scanner.move_to(start + 2);
            }
        } else if (is_word_start(ch)) {
            scanner.skip_while(is_word);
            const auto word = scanner.since(start);
            if (const auto kind = is_plantuml ? find_word(plantuml_words, word) : find_word(mermaid_words, word)) {
                scanner.emit(start, *kind);
            }
        } else if (is_digit(ch)) {
            skip_number(scanner);
            scanner.emit(start, number);
        } else if (is_arrow(ch)) {
            scanner.skip_while(is_arrow);
            if (scanner.position() - start > 1) {
                scanner.emit(start, function);
            }
        } else {
            scanner.advance();
        }
    }
    return state;
}

}  // namespace previewer::detail
