// Tests of random input for the lexers and parsers.

#include "tests/test.h"
#include "core/graphics.h"
#include "highlight/outline.h"
#include "views/markdown_document.h"
#include "views/views.h"

#include <array>
#include <random>
#include <string>

namespace previewer::tests {
namespace {

// Random input built from fragments that matter to the lexers and parsers.
void test_random_input()
{
    constexpr auto fragments = std::to_array<std::wstring_view>({
        L"\"", L"'", L"`", L"${", L"{", L"}", L"/*", L"*/", L"//", L"/", L"\\", L"\n", L"\n\n", L"R\"x(", L")x\"",
        L"r#\"", L"\"#", L"#", L"<", L">", L"<!--", L"-->", L"<script>", L"</script>", L"<style>", L"</style>",
        L"<a b=", L"&amp;", L"&#x110000;", L"(", L")", L"[", L"]", L"](", L"![", L"**", L"_", L"~~", L"|", L"|--|",
        L"- ", L"1. ", L"> ", L"> [!NOTE]\n", L"    ", L"\t", L"```", L"a", L"if", L"0x", L"1.", L"'a", L"@", L":",
        L";", L"url(", L"data:image/png;base64,", L"[^1]", L"[^1]: ", L"\"\"\"", L"'''", L"@\"", L"\"@", L"$", L"$(", L"%", L"!", L"%~", L"<<", L"<<E\n", L"E\n",
        L"<#", L"#>", L"#[=[", L"]=]", L"--", L"-", L"=", L"---", L"  ", L": ", L": |\n", L"<![CDATA[", L"]]>",
        L"\xD83D\xDE00", L"\xD83D", L" ",
    });
    std::mt19937 random{12345};
    for (int round = 0; round < 20'000; ++round) {
        std::wstring text;
        for (auto length = random() % 40; length > 0; --length) {
            text += fragments[random() % fragments.size()];
        }
        static_cast<void>(lex(static_cast<Language>(random() % language_count), text));
        if (round % 20 == 0) {
            const auto view = make_text_view(text, static_cast<Language>(random() % language_count), false,
                                             Graphics::shared());
            for (std::size_t i = 0; i <= text.size(); ++i) {
                static_cast<void>(view->brackets_at(i));
            }
        }
        static_cast<void>(outline_of(static_cast<Language>(random() % language_count), text));
        for (const Block& block : parse_markdown(text).blocks) {
            for (const RichText& cell : block.cells) {
                for (const TextSpan& span : cell.spans) {
                    CHECK(span.start + span.length <= cell.text.size());
                }
            }
            for (const Token& token : block.tokens) {
                CHECK(token.start + token.length <= block.cells.at(0).text.size());
            }
        }
    }
}

}  // namespace

void run_random_tests()
{
    test_random_input();
}

}  // namespace previewer::tests
