// Tests of PlantUML and Mermaid: reading, layout and the view.

#include "tests/test.h"
#include "core/graphics.h"
#include "diagram/drawing.h"
#include "diagram/layered_layout.h"
#include "views/markdown_document.h"
#include "views/views.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <random>
#include <string>

namespace previewer::tests {
namespace {

constexpr auto plantuml = DiagramLanguage::plantuml;
constexpr auto mermaid = DiagramLanguage::mermaid;

[[nodiscard]] DrawingSize fake_size(std::wstring_view text, LabelStyle, float)
{
    return {static_cast<float>(text.size()) * 7.0F, 16.0F};
}

[[nodiscard]] SequenceDiagram sequence(DiagramLanguage language, std::wstring_view text)
{
    const ParsedDiagrams parsed = parse_diagrams(language, text);
    REQUIRE(parsed.diagrams.size() == 1 && std::holds_alternative<SequenceDiagram>(parsed.diagrams[0]));
    return std::get<SequenceDiagram>(parsed.diagrams[0]);
}

[[nodiscard]] GraphDiagram graph(DiagramLanguage language, std::wstring_view text)
{
    const ParsedDiagrams parsed = parse_diagrams(language, text);
    REQUIRE(parsed.diagrams.size() == 1 && std::holds_alternative<GraphDiagram>(parsed.diagrams[0]));
    return std::get<GraphDiagram>(parsed.diagrams[0]);
}

[[nodiscard]] bool is_refused(DiagramLanguage language, std::wstring_view text)
{
    const ParsedDiagrams parsed = parse_diagrams(language, text);
    return parsed.diagrams.empty() && !parsed.problem.empty();
}

void test_sequences()
{
    using Kind = SequenceEvent::Kind;
    const auto a = sequence(plantuml, L"@startuml\n' comment\nactor \"Big\\nBob\" as B\nB -> A : hi\nB <-- A++ : **yes**\n"
                                      L"A ->x B\n[-> A\nnote left: x\nreturn ok\n@enduml\n");
    REQUIRE(a.participants.size() == 2);
    CHECK(a.participants[0].kind == ParticipantKind::actor && a.participants[0].label == L"Big\nBob");
    CHECK(a.events[0].from == 0 && a.events[0].to == 1 && a.events[0].text == L"hi");
    CHECK(a.events[1].from == 1 && a.events[1].to == 0 && a.events[1].line == LineStyle::dashed && a.events[1].text == L"yes");
    CHECK(a.events[2].kind == Kind::activate);
    CHECK(a.events[3].end == ArrowHead::cross);
    CHECK(a.events[4].from == left_edge);

    const auto m = sequence(mermaid, L"sequenceDiagram\nparticipant A as Alice Smith\nA->>+John Doe: Hello<br/>there #35;1\n"
                                     L"John Doe-->>-A: x\nloop often\nA-)John Doe: y\nend\nNote over A,John Doe: n\n");
    REQUIRE(m.participants.size() == 2);
    CHECK(m.participants[0].label == L"Alice Smith" && m.participants[1].label == L"John Doe");
    CHECK(m.events[0].text == L"Hello\nthere #1");
    CHECK(m.events[1].kind == Kind::activate && m.events[3].kind == Kind::deactivate);
    CHECK(m.events[4].keyword == L"loop" && m.events[4].text == L"often");
    CHECK(m.events.back().from == 0 && m.events.back().to == 1);

    CHECK(is_refused(plantuml, L"@startuml\nA -> B\nalt x\n@enduml"));  // no end
    CHECK(is_refused(plantuml, L"@startuml\n!include secret.txt\nA -> B\n@enduml"));
    CHECK(is_refused(plantuml, L"@startmindmap\n* x\n@endmindmap"));
    CHECK(is_refused(plantuml, L"@startuml\nA -> B\nend box\n@enduml"));
    CHECK(is_refused(mermaid, L"sequenceDiagram\nwhat is this\n"));
    CHECK(is_refused(mermaid, L"gantt\ntitle x\n"));
    CHECK(is_refused(mermaid, L""));
    CHECK(parse_diagrams(mermaid, L"sequenceDiagram\nA->>B: x\nwhat is this\n").problem.starts_with(L"Line 3 "));
}

void test_graphs()
{
    const auto flow = graph(mermaid, L"graph LR; A[\"One [1]\"] -->|yes| B{Two}; B -. maybe .-> C-1 & D((4)) ==> A\n"
                                     L"subgraph s [Group]\nC-1 --- E\nend\ns --> D\nstyle A fill:#fff\n");
    CHECK(flow.direction == Direction::right);
    REQUIRE(flow.nodes.size() == 5 && flow.groups.size() == 1);
    CHECK(flow.nodes[0].label == L"One [1]" && flow.nodes[1].shape == NodeShape::diamond);
    CHECK(flow.nodes[2].name == L"C-1" && flow.nodes[2].group == 0 && flow.nodes[4].group == 0);
    REQUIRE(flow.edges.size() == 7);
    CHECK(flow.edges[0].label == L"yes" && flow.edges[1].label == L"maybe" && flow.edges[1].line == LineStyle::dashed);
    CHECK(flow.edges[3].line == LineStyle::thick && flow.edges[5].end == ArrowHead::none);
    CHECK((flow.edges[6].from == GraphEnd{0, true}));

    const auto classes = graph(plantuml, L"@startuml\nclass A<T> extends B {\n +size(): int\n -count\n}\n"
                                         L"A \"1\" *-- \"many\" C : has\nD -up-|> A\n@enduml");
    REQUIRE(classes.nodes.size() == 4 && classes.edges.size() == 3);
    const auto& a = *std::ranges::find(classes.nodes, L"A", &GraphNode::name);
    CHECK(a.label == L"A<T>" && a.shape == NodeShape::members);
    CHECK(a.rows.size() == 4 && a.rows[1].text == L"-count" && a.rows[2].is_separator);
    CHECK(classes.edges[1].start == ArrowHead::filled_diamond && classes.edges[1].from_label == L"1" &&
          classes.edges[1].to_label == L"many" && classes.edges[1].label == L"has");
    CHECK(classes.edges[2].start == ArrowHead::triangle);  // turned around

    const auto more = graph(mermaid, L"classDiagram\nAnimal <|-- Duck\nAnimal : +int age\nclass Box~T~{\n<<interface>>\n+get() T\n}\n");
    CHECK(more.nodes.size() == 3 && more.nodes[2].label == L"Box<T>" && more.nodes[2].stereotype == L"interface");

    const auto states = graph(mermaid, L"stateDiagram-v2\n[*] --> Still\nStill --> Moving : go\nstate Moving {\n[*] --> Slow\n}\nMoving --> [*]\n");
    CHECK(states.groups.size() == 1 && states.nodes.size() == 5);  // two starts, an end, Still and Slow
    CHECK(states.edges[1].to.is_group);

    const auto parts = graph(plantuml, L"@startuml\npackage \"P\" {\n[One] as o\n}\n:Bob: --> (Use it)\n(Use it) ..> o\n@enduml");
    CHECK(parts.nodes[0].shape == NodeShape::component && parts.nodes[1].shape == NodeShape::actor &&
          parts.nodes[2].shape == NodeShape::ellipse);
    CHECK(is_refused(plantuml, L"@startuml\nstart\n:do it;\nstop\n@enduml"));  // the newer activity diagrams
    CHECK(is_refused(mermaid, L"graph TD\nsubgraph a\nb --> a\nend\n"));
}

void test_layers()
{
    using namespace detail;
    const std::vector<LayerBox> boxes(5, LayerBox{{60.0F, 30.0F}});
    std::array edges{LayerEdge{0, 1}, LayerEdge{0, 2}, LayerEdge{1, 3}, LayerEdge{2, 3}, LayerEdge{3, 0}, LayerEdge{0, 3}};
    find_back_edges(boxes.size(), edges);
    CHECK(edges[4].is_back && !edges[5].is_back);
    const LayeredResult result = lay_out_layers(boxes, edges, {});
    CHECK(result.boxes[0].y < result.boxes[1].y && result.boxes[1].y < result.boxes[3].y);
    CHECK(result.boxes[1].y == result.boxes[2].y);
    for (std::size_t i = 0; i < boxes.size(); ++i) {
        for (std::size_t j = 0; j < i; ++j) {
            const bool is_apart = std::abs(result.boxes[i].x - result.boxes[j].x) >= 60.0F ||
                                  std::abs(result.boxes[i].y - result.boxes[j].y) >= 30.0F;
            CHECK(is_apart);
        }
    }
    CHECK(result.routes[4].front().y > result.routes[4].back().y);  // the way back goes up
}

void test_diagram_views()
{
    const auto graphics = Graphics::shared();
    const auto view = make_diagram_view(L"@startuml\nA -> B : findme\n@enduml\n@startuml\ntitle Second\nclass X\n@enduml", plantuml, graphics);
    REQUIRE(view != nullptr);
    static_cast<void>(view->layout(500.0F, 400.0F, 0.0));
    const auto found = view->text().find(L"findme");
    REQUIRE(found != std::wstring_view::npos);
    const DocumentRect place = view->locate(found);
    CHECK(view->position_at(place.x + 1.0, place.y + 5.0) == found);
    CHECK(view->outline().size() == 2 && view->outline()[1].title == L"Second");
    CHECK(view->resolve(ScrollTarget{1}) > place.y);

    const auto refused = make_diagram_view(L"gantt\n`x`\n", mermaid, graphics);
    REQUIRE(refused != nullptr);
    CHECK(refused->text().find(L"gantt") != std::wstring_view::npos);

    const auto document = parse_markdown(L"```mermaid\ngraph TD\nA-->B\n```\n\n```mermaid\npie\n```\n");
    REQUIRE(document.blocks.size() == 2);
    CHECK(document.blocks[0].kind == BlockKind::diagram && document.blocks[1].kind == BlockKind::code);
}

void test_large_diagrams()
{
    const auto time = [](DiagramLanguage language, const std::wstring& text, bool is_drawn) {
        const auto start = std::chrono::steady_clock::now();
        const ParsedDiagrams parsed = parse_diagrams(language, text);
        const bool drawn = !parsed.diagrams.empty() && lay_out_diagrams(parsed.diagrams, fake_size);
        CHECK(drawn == is_drawn);
        CHECK(std::chrono::steady_clock::now() - start < std::chrono::seconds{2});
    };
    std::wstring chain = L"graph TD\n";
    std::wstring dense = L"graph TD\n";
    std::wstring fan = L"graph TD\n";
    for (int i = 0; i < 499; ++i) {
        chain += L"n" + std::to_wstring(i) + L" --> n" + std::to_wstring(i + 1) + L"\n";
        fan += L"n" + std::to_wstring(i) + L" --> n" + std::to_wstring(i + 1) + L"\nn0 -->|x| n" + std::to_wstring(i + 1) + L"\n";
    }
    for (int i = 0; i < 1000; ++i) {
        dense += L"a" + std::to_wstring(i * 7 % 250) + L" -->|t| b" + std::to_wstring(i * 13 % 250) + L"\n";
    }
    time(mermaid, chain, true);
    time(mermaid, dense, true);
    time(mermaid, fan, false);  // long edges need too many points
    std::wstring many = L"sequenceDiagram\n";
    for (int i = 0; i < 2900; ++i) {
        many += L"a" + std::to_wstring(i % 90) + L"->>a" + std::to_wstring(i * 7 % 90) + L": text\n";
    }
    time(mermaid, many, true);
    time(mermaid, many + many.substr(16), false);
    std::wstring deep = L"graph TD\n";
    for (int i = 0; i < 30; ++i) {
        deep += L"subgraph g" + std::to_wstring(i) + L"\n";
    }
    time(mermaid, deep, false);
    time(plantuml, std::wstring(DiagramLimits::text, L'<'), false);
    time(mermaid, L"graph TD\n" + std::wstring(200'000, L'['), false);
    time(mermaid, L"graph TD\nA" + std::wstring(200'000, L'-'), false);
}

// Statements in any order, with pieces missing or doubled.
void test_random_diagrams()
{
    constexpr auto pieces = std::to_array<std::wstring_view>({
        L"A", L"B", L"C", L"\"D e\"", L"[E]", L"(F)", L":G:", L"[*]", L"[", L"]", L"?", L" -> ", L" --> ", L"->>", L"-->>", L" <|-- ",
        L" *-- ", L"-.->", L"==>", L"---", L"~~~", L"<-->", L" -[#red]> ", L" -up- ", L"-x", L"->x ", L"-)", L"++", L"--", L"**", L"!!",
        L" : text", L"|x|", L"{", L"}", L"\n", L"\n", L"\n", L"\n", L"\nend\n", L"\n}\n", L"\nalt x\n", L"\nelse\n", L"\nloop\n", L"\nsubgraph s\n",
        L"\nnote left of A : n\n", L"\nnote over A, B : n\n", L"\nend note\n", L"\nnote right\n", L"\nstate S {\n", L"\npackage P {\n", L"\nclass K {\n",
        L"\nactivate A\n", L"\ndeactivate A\n", L"\ndestroy B\n", L"\ncreate C\n", L"\nreturn\n", L"\nbox b\n", L"\nend box\n", L"\nautonumber 5\n",
        L"\ntitle t\n", L"\n== x ==\n", L"\n...\n", L"\nref over A : r\n", L"((c))", L"{{h}}", L"[/s/]", L"[(d)]", L"@{shape: diam}", L" & ", L":::k", L";",
        L" as ", L"<<choice>>", L"~T~", L"\nparticipant ", L"\ncomponent ", L"\nstate ", L"\nclass ", L" extends ", L"\xD83D", L"\\", L"#", L"%%",
        L"/'", L"'/", L"\n@enduml\n@startuml\n",
    });
    constexpr auto starts = std::to_array<std::wstring_view>({L"graph TD\n", L"flowchart RL\n", L"sequenceDiagram\n", L"classDiagram\n",
                                                              L"stateDiagram-v2\n", L"@startuml\n", L"@startuml\n", L"@startuml\n"});
    constexpr auto statements = std::to_array<std::wstring_view>({
        L"A --> B\n", L"B --> C : t\n", L"C --> A\n", L"A --> A\n", L"D --> B\n", L"S --> D\n", L"C --> S : u\n", L"P --> S\n", L"A -> B : t\n",
        L"B -> A\n", L"A->>B: t\n", L"B->>B: t\n", L"subgraph S\n", L"subgraph P\n", L"state S {\n", L"state P {\n", L"package P {\n", L"end\n",
        L"}\n", L"loop x\n", L"alt y\n", L"else z\n", L"note over A : n\n", L"note right of A : n\n", L"activate A\n", L"deactivate A\n",
        L"create E\n", L"destroy B\n", L"[*] --> A\n", L"B --> [*]\n", L"class A\n", L"A <|-- E\n",
    });
    std::mt19937 random{4711};
    int drawn = 0;
    for (int round = 0; round < 60'000; ++round) {
        const std::size_t start = random() % starts.size();
        std::wstring text{starts[start]};
        for (auto length = random() % 12; length > 0; --length) {
            text += round % 2 == 0 ? pieces[random() % pieces.size()] : statements[random() % statements.size()];
        }
        const ParsedDiagrams parsed = parse_diagrams(start < 5 ? mermaid : plantuml, text);
        CHECK(parsed.diagrams.empty() != parsed.problem.empty());
        const auto drawing = lay_out_diagrams(parsed.diagrams, fake_size);
        if (parsed.diagrams.empty() || !drawing) {
            continue;
        }
        ++drawn;
        const auto is_inside = [&](float x, float y) {
            return x >= -1.0F && y >= -1.0F && x <= drawing->size.width + 1.0F && y <= drawing->size.height + 1.0F;
        };
        for (const DrawingShape& shape : drawing->shapes) {
            CHECK(std::ranges::all_of(shape.points, [&](DrawingPoint point) { return is_inside(point.x, point.y); }));
            CHECK(shape.kind == DrawingShape::Kind::rectangle || shape.kind == DrawingShape::Kind::ellipse || shape.points.size() >= 2);
        }
        for (const DrawingLabel& label : drawing->labels) {
            CHECK(is_inside(label.box.left, label.box.top) && is_inside(label.box.right, label.box.bottom));
        }
    }
    CHECK(drawn > 3'000);  // or else this tests only the refusals
}

}  // namespace

void run_diagram_tests()
{
    test_sequences();
    test_graphs();
    test_layers();
    test_diagram_views();
    test_large_diagrams();
    test_random_diagrams();
}

}  // namespace previewer::tests
