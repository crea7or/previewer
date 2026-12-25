// PlantUML and Mermaid: reading, layout and highlighting.
#include "diagram/drawing.h"
#include "highlight/lexer.h"
#include "tools/fuzz/fuzz_input.h"

#include <algorithm>
#include <string_view>
#include <vector>

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size)
{
    using namespace previewer;
    const std::wstring text = fuzz::text_of(data, size);
    const auto measure = [](std::wstring_view label, LabelStyle, float) {
        return DrawingSize{static_cast<float>(label.size()) * 7.0F, 16.0F};
    };
    for (const auto language : {DiagramLanguage::plantuml, DiagramLanguage::mermaid}) {
        const auto result = parse_diagrams(language, text);
        if (!result.diagrams.empty()) {
            static_cast<void>(lay_out_diagrams(result.diagrams, measure));
        }
    }
    for (const auto language : {Language::plantuml, Language::mermaid}) {
        std::vector<Token> tokens;
        LexState state;
        for (std::size_t start = 0; start < text.size();) {
            const std::size_t end = std::min(text.find(L'\n', start), text.size());
            state = lex_line(language, text, {start, end}, state, tokens);
            start = end + 1;
        }
    }
    return 0;
}
