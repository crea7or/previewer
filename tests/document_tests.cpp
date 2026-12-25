// Tests of recognition, Markdown, tables, JSON and the hex view.

#include "tests/test.h"
#include "core/graphics.h"
#include "core/page.h"
#include "formats/format.h"
#include "views/json_format.h"
#include "views/markdown_document.h"
#include "views/table_document.h"
#include "views/views.h"

#include <algorithm>
#include <chrono>
#include <random>
#include <ranges>
#include <string>
#include <vector>

namespace previewer::tests {
namespace {

void test_file_types()
{
    CHECK(find_file_type(L"C:\\x\\README.MD")->format == &markdown_format);
    CHECK(find_file_type(L"a.b.tsx")->language == Language::typescript);
    CHECK(!find_file_type(L"C:\\dir.cpp\\file"));
    CHECK(!find_file_type(L"file.xyz"));
    CHECK(language_from_fence(L"C++") == Language::cpp);
    CHECK(language_from_fence(L"rs") == Language::rust);
    CHECK(language_from_fence(L"nonsense") == Language::plain);
    CHECK(language_from_fence(L"") == Language::plain);
    CHECK(language_from_fence(L"C#") == Language::csharp);
    CHECK(language_from_fence(L"yml") == Language::yaml);
    CHECK(language_from_fence(L"svg") == Language::html);
    CHECK(find_file_type(L"C:\\a\\cmakelists.TXT")->language == Language::cmake);
    CHECK(find_file_type(L"CMakeLists.txt")->language == Language::cmake);
    CHECK(find_file_type(L"notes.txt")->language == Language::plain);
    CHECK(find_file_type(L".editorconfig")->language == Language::ini);
    CHECK(find_file_type(L"SETUP.EXE")->format == &program_format);
    CHECK(!find_file_type(L"C:\\makelists.txt.zip"));
    CHECK(language_from_fence(L"mdown") == Language::markdown);
    for (const Format* const format : all_formats()) {
        for (const FileName& file : format->file_names) {
            CHECK(find_file_type(L"C:\\folder\\x" + std::wstring{file.is_extension() ? file.name : L".txt"}).has_value());
            CHECK(find_file_type(file.name)->format == format);  // no two formats share a name
        }
    }
    CHECK(find_file_type(L"a.dll")->format == &program_format);

    const auto language = [](const wchar_t* name) { return find_file_type(name)->language; };
    CHECK(language(L"C:\\x\\Makefile") == Language::makefile && language(L"rules.mk") == Language::makefile);
    CHECK(language(L"Dockerfile") == Language::dockerfile && language(L"Dockerfile.test") == Language::dockerfile);
    CHECK(language(L".gitignore") == Language::patterns && language(L"CODEOWNERS") == Language::patterns);
    CHECK(language(L".env") == Language::ini && language(L".env.local") == Language::ini);
    CHECK(language(L"Makefile.toml") == Language::toml);  // the extension comes first
    CHECK(!find_file_type(L"LICENSE") && !find_file_type(L"notes.env.local") && !find_file_type(L"name."));
}

void test_scripts_without_extension()
{
    const auto language = [](const wchar_t* line) { return language_from_first_line(line); };
    CHECK(language(L"#!/bin/sh") == Language::shell);
    CHECK(language(L"#! /usr/bin/env bash\r") == Language::shell);
    CHECK(language(L"#!/usr/bin/env -S LANG=C python3.12 -u") == Language::python);
    CHECK(language(L"#!/usr/local/bin/node --harmony") == Language::javascript);
    CHECK(language(L"#!/usr/bin/perl") == Language::plain);
    CHECK(language(L"#!") == Language::plain && language(L"#!/usr/bin/env") == Language::plain);
    CHECK(language(L"#!/") == Language::plain && language(L"#!3.12") == Language::plain);
    CHECK(language(L"") == Language::plain && language(L"# /bin/sh") == Language::plain);

    // The outline shows that the language was found.
    constexpr const char* script = "#!/usr/bin/env python3\ndef greet():\n    pass\n";
    CHECK(preview_of(L"greet", script).view->has_outline());
    CHECK(!preview_of(L"greet.txt", script).view->has_outline());
    CHECK(!preview_of(L"LICENSE", "MIT License\n").view->has_outline());
    CHECK(preview_of(L"LICENSE", "MIT License\n").view->text() == L"MIT License\n");
}

void test_markdown()
{
    const auto text = [](const Block& block) { return block.cells.at(0).text; };

    auto document = parse_markdown(L"# Hi *there*\n\nA **b** `c` [d](https://e) &amp; &#x41;");
    REQUIRE(document.blocks.size() == 2);
    CHECK(document.blocks[0].kind == BlockKind::heading && document.blocks[0].level == 1);
    CHECK(text(document.blocks[0]) == L"Hi there");
    CHECK(text(document.blocks[1]) == L"A b c d & A");
    REQUIRE(document.blocks[1].cells[0].spans.size() == 3);
    CHECK(document.links.at(0) == L"https://e");
    CHECK(document.anchors.at(0).name == L"hi-there");

    document = parse_markdown(L"# A\n# A\n# A-1\n# A\n# a-1\n");
    std::vector<std::wstring> names;
    std::ranges::transform(document.anchors, std::back_inserter(names), &Anchor::name);
    CHECK(names == (std::vector<std::wstring>{L"a", L"a-1", L"a-1-1", L"a-2", L"a-1-2"}));

    document = parse_markdown(L"[x](https://a/?b=1&amp;c=&#50;&nothing;) <https://a/?d&amp;e>");
    CHECK(document.links == (std::vector<std::wstring>{L"https://a/?b=1&c=2&nothing;", L"https://a/?d&e"}));

    document = parse_markdown(L"3. a\n4. b\n   - c\n\n- [x] d\n- [ ] e\n-");
    REQUIRE(document.blocks.size() == 6);
    CHECK(document.blocks[0].marker.number == 3);
    CHECK(document.blocks[1].marker.number == 4);
    CHECK(document.blocks[2].marker.kind == ListMarker::Kind::bullet);
    CHECK(document.blocks[2].indent > document.blocks[1].indent);
    CHECK(document.blocks[3].marker.kind == ListMarker::Kind::checked);
    CHECK(document.blocks[4].marker.kind == ListMarker::Kind::unchecked);
    CHECK(document.blocks[5].marker.kind == ListMarker::Kind::bullet);

    document = parse_markdown(L"| a | b |\n|---|--:|\n| 1 | 2 |\n");
    REQUIRE(document.tables.size() == 1);
    CHECK(document.blocks.size() == 2 && document.blocks[0].header && !document.blocks[1].header);
    CHECK(document.blocks[1].cells.at(1).alignment == Alignment::right);

    document = parse_markdown(L"```cpp\nint a;\n\nreturn;\n```");
    REQUIRE(document.blocks.size() == 1);
    CHECK(text(document.blocks[0]) == L"int a;\n\nreturn;");
    REQUIRE(document.blocks[0].tokens.size() == 2);

    std::wstring long_code = L"```\n";
    for (int i = 0; i < 200; ++i) {
        long_code += L"x\n";
    }
    document = parse_markdown(long_code + L"```");
    REQUIRE(document.blocks.size() == 4);
    CHECK(!document.blocks[0].continues && document.blocks[1].continues);

    document = parse_markdown(L"> [!WARNING]\n> careful\n\n> plain\n> > nested");
    REQUIRE(document.blocks.size() == 4);
    CHECK(text(document.blocks[0]) == L"Warning");
    CHECK(document.blocks[0].quotes.at(0).color == ThemeColor::warning);
    REQUIRE(document.blocks[3].quotes.size() == 2);

    document = parse_markdown(L"a ![alt](x.png) b\n\n![p](data:image/png;base64,AAAA)");
    CHECK(text(document.blocks.at(0)) == L"a alt b");
    CHECK(document.blocks.size() == 2 && document.blocks[1].kind == BlockKind::image);
    CHECK(document.images.at(0).base64 == L"AAAA" && text(document.blocks[1]) == L"p");

    document = parse_markdown(L"![p](data:image/png;base64,AAAA) after");
    CHECK(document.blocks.size() == 2 && text(document.blocks[1]) == L"after");

    document = parse_markdown(L"<div>\n<b>bold</b> text\n</div>\n\n<!-- hidden -->\n\nx<br>y");
    CHECK(text(document.blocks.at(0)) == L"bold text");
    CHECK(text(document.blocks.at(1)) == L"x\ny");

    CHECK(parse_markdown(L"").blocks.empty());
    CHECK(parse_markdown(std::wstring(5000, L'>') + L"x").blocks.size() == 1);
}

// A few bytes per row must not become millions of cells.
void test_large_markdown()
{
    const auto table = [](int rows) {
        std::string text = "|";
        for (int i = 0; i < 32; ++i) {
            text += "a|";
        }
        text += "\n|";
        for (int i = 0; i < 32; ++i) {
            text += "-|";
        }
        text += '\n';
        for (int i = 0; i < rows; ++i) {
            text += "x\n";
        }
        return text;
    };
    CHECK(preview_of(L"a.md", table(1000)).make_source != nullptr);
    const std::string large = table(20'000);
    const Preview source = preview_of(L"a.md", large);
    CHECK(source.view && !source.make_source);  // the source itself
    CHECK(source.view->text().size() == large.size());
}

// Every match in a table can be seen: not in the cut part of a cell, below the search box or beside the window.
void test_matches_in_tables()
{
    const std::wstring filler(150, L'm');
    std::wstring rows = L"id\t" + filler + L"needle" + filler + L"\tneedle\n";
    for (int i = 0; i < 60; ++i) {
        rows += std::to_wstring(i) + L"\t" + (i % 3 == 0 ? L"needle " : L"") + filler + filler + filler + L"needle" +
                (i % 2 == 0 ? filler + L" needle" : std::wstring{}) + L"\tlast needle\n";
    }
    rows += L"60\t" + filler + filler + L"\xD83D\xDE00needle\tneedle";
    for (const LONG width : {300, 650}) {
        for (const LONG height : {120, 400}) {
            const Surface surface{.size = {width, height}, .dpi_scale = 1.0F};
            Page page{make_table_view(rows, L'\t', false, Graphics::shared()), 1.0F};
            DocumentView& view = *page.view();
            CHECK(view.header_height() > 0.0F);
            page.lay_out(surface);
            page.set_covered(42.0F);
            const std::wstring text{view.text()};
            std::vector<std::size_t> matches;
            for (std::size_t at = text.find(L"needle"); at != std::wstring::npos; at = text.find(L"needle", at + 1)) {
                matches.push_back(at);
            }
            CHECK(matches.size() == 2 + 20 + 60 + 30 + 60 + 2);
            const auto check_match = [&](std::size_t match) {
                page.reveal(surface, {match, match + 6});
                view.prepare(page.viewport(surface));
                const DocumentRect begin = view.locate(match);
                const DocumentRect end = view.locate(match + 6);
                const double top = begin.y - page.y();
                CHECK(top >= 42.0 - 0.01 && top + static_cast<double>(begin.height) <= static_cast<double>(height));
                CHECK(begin.x >= page.x() && end.x > begin.x + 20.0 && end.x <= page.x() + static_cast<double>(width));
                // What is there is the match, and not the ellipsis at the end of the cell.
                for (std::size_t i = 0; i < 6; ++i) {
                    const DocumentRect place = view.locate(match + i);
                    CHECK(view.position_at(place.x + static_cast<double>(place.width) * 0.3, place.y + 5.0) == match + i);
                }
            };
            std::ranges::for_each(matches, check_match);
            std::ranges::for_each(matches | std::views::reverse, check_match);
            CHECK(view.text() == text);
        }
    }
}

// However deep the quotes and lists are, their text is on the page.
void test_narrow_markdown()
{
    const auto view = preview_of(L"a.md", "> > > > > > > > > > deep\n\n- a\n  - b\n    - c\n      - d\n        - e\n").view;
    for (const float width : {90.0F, 180.0F, 600.0F}) {
        view->layout(width, 400.0F, 0.0);
        for (std::size_t i = 0; i < view->text().size(); ++i) {
            CHECK(view->locate(i).x < static_cast<double>(width));
        }
    }
}

// Without anything to show, the source is better than an empty page.
void test_blank_markdown()
{
    for (const char* const text : {"<!-- only a comment -->", "   \n\n  \n", "[a]: https://example.com\n", "#\n"}) {
        const Preview preview = preview_of(L"a.md", text);
        CHECK(preview.view && !preview.make_source);
        CHECK(preview.view->text().size() == std::string_view{text}.size());
    }
    for (const char* const text : {"---", "text", "- [ ] ", "![](data:image/png;base64,AAAA)"}) {
        CHECK(preview_of(L"a.md", text).make_source != nullptr);
    }
}

void test_markdown_autolinks()
{
    const MarkdownDocument document = parse_markdown(L"See https://example.com/a. Or http://localhost:80/b!\n");
    CHECK(document.links == std::vector<std::wstring>({L"https://example.com/a", L"http://localhost:80/b"}));

    // This took time proportional to the square of the length.
    std::wstring text = L"http://a.b/";
    for (int i = 0; i < 1'000'000; ++i) {
        text += L"a&b;)";
    }
    const auto start = std::chrono::steady_clock::now();
    CHECK(!parse_markdown(text).blocks.empty());
    CHECK(std::chrono::steady_clock::now() - start < std::chrono::seconds{2});
}

[[nodiscard]] std::vector<std::vector<std::wstring>> cells_of(const TableDocument& table)
{
    std::vector<std::vector<std::wstring>> rows;
    for (std::size_t row = 0; row < table.row_count(); ++row) {
        rows.emplace_back();
        for (std::uint32_t i = 0; i < table.cell_count(row); ++i) {
            rows.back().emplace_back(table.cell(table.rows[row] + i));
        }
    }
    return rows;
}

void test_tables()
{
    using Rows = std::vector<std::vector<std::wstring>>;
    const auto parse = [](std::wstring_view text, std::optional<wchar_t> separator = std::nullopt) {
        return cells_of(parse_table(text, separator));
    };
    CHECK(parse(L"a,b\n1,2\n") == (Rows{{L"a", L"b"}, {L"1", L"2"}}));
    CHECK(parse(L"a,b\n\n,\n1") == (Rows{{L"a", L"b"}, {L""}, {L"", L""}, {L"1"}}));
    CHECK(parse(L"\"a,\"\"b\"\"\",\"x\ny\"\n\"\",z") == (Rows{{L"a,\"b\"", L"x y"}, {L"", L"z"}}));
    CHECK(parse(L"a;b\n1,5;2,5\n") == (Rows{{L"a", L"b"}, {L"1,5", L"2,5"}}));
    CHECK(parse(L"sep=|\na,b|c") == (Rows{{L"a,b", L"c"}}));
    CHECK(parse(L"a,b\tc", L'\t') == (Rows{{L"a,b", L"c"}}));
    CHECK(parse(L"\"open,b\nc,d") == (Rows{{L"\"open", L"b"}, {L"c", L"d"}}));  // the quotation mark is not closed
    CHECK(parse(L"").empty());
    CHECK(parse_table(L"a,b\n1,2\n", {}).text == L"a\tb\n1\t2");
    CHECK(parse_table(L"a,b\n1,2", {}).has_header);
    CHECK(!parse_table(L"a,3\n1,2", {}).has_header);
    CHECK(!parse_table(L"a,b", {}).has_header);
    CHECK(parse_table(std::wstring(16'383, L',') + L"\na,b", {}).columns == 16'384);
    CHECK(parse_table(L"a,b\n" + std::wstring(16'384, L','), {}).row_count() == 0);
    CHECK(!preview_of(L"a.csv", std::string(1'000'000, ',')).make_source);  // the source itself
    for (const wchar_t* number : {L"1", L"-1.5e-3", L"57,789", L"12 %", L".5", L"1 000,50"}) {
        CHECK(is_number(number));
    }
    for (const wchar_t* text : {L"", L"-", L"2024-01-02", L"e5", L"1a", L"10:30"}) {
        CHECK(!is_number(text));
    }
}

void test_json_format()
{
    CHECK(format_json(LR"({"a":[1, 2,"x, \"]"],"b":{},"c":{"d":[[1],[]]},"e":[ ], "f" : "012345678901234567890123456"})") ==
          std::wstring{LR"({
  "a": [1, 2, "x, \"]"],
  "b": {},
  "c": {
    "d": [
      [1],
      []
    ]
  },
  "e": [],
  "f": "012345678901234567890123456"
})"});
    const std::wstring text = L"\"" + std::wstring(100, L'x') + L"\"";
    CHECK(format_json(text) == text);
    CHECK(format_json(text + L" 1  2 ,3") == text + L" 1 2,\n3");
    CHECK(!format_json(L"{\"a\":1}"));
    CHECK(!format_json(L"{\"a\":" + text + L"\n}"));
    CHECK(!format_json(L"{\"a\":" + text));
    CHECK(!format_json(L"{\"a\":" + text + L"]"));
    CHECK(!format_json(L"{\"a\":" + text + L"/**/}"));
    CHECK(!format_json(std::wstring(1'000'000, L'[')));  // would need terabytes
}

// Without the spaces between values.
[[nodiscard]] std::wstring values_of(std::wstring_view json)
{
    std::wstring values;
    wchar_t quote = L'\0';
    for (std::size_t i = 0; i < json.size(); ++i) {
        const wchar_t ch = json[i];
        if (quote == L'\0' && (ch == L' ' || ch == L'\n')) {
            continue;
        }
        values += ch;
        if (quote != L'\0' && ch == L'\\' && i + 1 < json.size()) {
            values += json[++i];
        } else if (ch == quote) {
            quote = L'\0';
        } else if (quote == L'\0' && (ch == L'"' || ch == L'\'')) {
            quote = ch;
        }
    }
    return values;
}

// The formatted view may only add and remove spaces between values, never inside of strings.
void test_json_strings()
{
    const std::wstring long_text(80, L'x');
    CHECK(format_json(L"{key:'Hello,  world: {1}',list:['a b','c,d',\"it's\",'\\' ]'],x:'" + long_text + L"'}") ==
          L"{\n  key: 'Hello,  world: {1}',\n  list: ['a b', 'c,d', \"it's\", '\\' ]'],\n  x: '" + long_text + L"'\n}");
    CHECK(!format_json(L"['" + long_text + L"]"));     // the string does not end
    CHECK(!format_json(L"[don't, " + long_text + L"]"));

    const std::vector<std::wstring> pieces{L"'a b'", L"\"c,'d: e\"", L"'\\'x , y'", L"'\"'", L"'[ {'", L"\"\\\\\"",
                                           L"1",       L",",           L":",            L" ",     L"[]",     L"{ }",
                                           L"[1, 'x y']"};
    std::mt19937 random{1};
    for (int round = 0; round < 2000; ++round) {
        std::wstring text = L"[";
        while (text.size() < 100) {
            text += pieces[random() % pieces.size()];
        }
        text += L']';
        const auto formatted = format_json(text);
        CHECK(formatted && values_of(*formatted) == values_of(text));
    }
}

// ".ts" is also a kind of video.
void test_typescript_or_video()
{
    const std::string line = "Go(); //" + std::string(179, ' ') + "\n";
    for (const wchar_t* name : {L"a.ts", L"a.tsx"}) {
        CHECK(preview_of(name, line + line + line).view->text().starts_with(L"Go();"));
    }
    std::string packet = "\x47\x40\0\x10\0"s;
    packet.resize(188, '\xFF');
    const auto video = preview_of(L"a.ts", packet + packet + packet).view;
    CHECK(!video->text().starts_with(L"G") && !video->text().starts_with(L"47"));
}

void test_hex_dump()
{
    CHECK(make_hex_dump({}).empty());
    const std::wstring dump = make_hex_dump(bytes_of("\x7F" "ELF\0abcdefghijkl\xFF"s));
    CHECK(dump == L"7F 45 4C 46 00 61 62 63  64 65 66 67 68 69 6A 6B  .ELF.abcdefghijk\n"s
                  L"6C FF" + std::wstring(45, L' ') + L"l.");
    CHECK(has(Language::hex_dump, dump, L"00", TokenKind::comment));
    CHECK(has(Language::hex_dump, dump, L".ELF.abcdefghijk", TokenKind::string));
}

}  // namespace

void run_document_tests()
{
    test_file_types();
    test_scripts_without_extension();
    test_markdown();
    test_large_markdown();
    test_markdown_autolinks();
    test_blank_markdown();
    test_narrow_markdown();
    test_matches_in_tables();
    test_tables();
    test_json_format();
    test_json_strings();
    test_typescript_or_video();
    test_hex_dump();
}

}  // namespace previewer::tests
