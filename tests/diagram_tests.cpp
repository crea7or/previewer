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

    CHECK(is_refused(mermaid, L"sequenceDiagram\nA->>B: x\nalt x\n"));  // no end
    CHECK(is_refused(plantuml, L"@startuml\n!include secret.txt\n@enduml"));
    CHECK(is_refused(plantuml, L"@startuml\n!define X\nA -> B\n@enduml"));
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
    REQUIRE(document.blocks.size() == 3);  // the reason is before the source
    CHECK(document.blocks[0].kind == BlockKind::diagram && document.blocks[1].kind == BlockKind::paragraph &&
          document.blocks[2].kind == BlockKind::code);
    REQUIRE(document.blocks[1].cells.size() == 1);
    CHECK(document.blocks[1].cells[0].text.find(L"pie") != std::wstring::npos);

    // One that cannot be drawn does not hide the others.
    const auto mixed = make_diagram_view(L"@startuml\nA -> B : seen\n@enduml\n@startmindmap\n* idea\n@endmindmap\n", plantuml, graphics);
    REQUIRE(mixed != nullptr);
    CHECK(mixed->text().find(L"seen") != std::wstring_view::npos && mixed->text().find(L"A -> B") == std::wstring_view::npos);
    CHECK(mixed->text().find(L"* idea") != std::wstring_view::npos && mixed->text().find(L"mindmap") != std::wstring_view::npos);

    // Outline: a diagram without labels, and one without a title.
    const auto starts = make_diagram_view(L"@startuml\nstate s <<start>>\nstate e <<end>>\ns --> e\n@enduml\n"
                                          L"@startuml\ntitle Final\nclass Z\n@enduml\n", plantuml, graphics);
    REQUIRE(starts != nullptr);
    static_cast<void>(starts->layout(500.0F, 400.0F, 0.0));
    const auto entries = starts->outline();
    REQUIRE(entries.size() == 2);
    CHECK(entries[0].title == L"Diagram 1" && entries[1].title == L"Final");
    CHECK(starts->resolve(ScrollTarget{0}) < starts->resolve(ScrollTarget{1}));
}

// Diagrams between the texts of a Markdown document.
void test_diagrams_in_markdown()
{
    const auto graphics = Graphics::shared();
    std::wstring wide = L"text\n\n```mermaid\nflowchart LR\n";
    for (int i = 0; i < 30; ++i) {
        wide += L"hidden" + std::to_wstring(i) + L"[Step " + std::to_wstring(i) + L"] --> hidden" + std::to_wstring(i + 1) + L"\n";
    }
    wide += L"hidden30[Last]\n```\n\nbehind\n";
    const auto view = make_markdown_view(wide, graphics);
    REQUIRE(view != nullptr);
    static_cast<void>(view->layout(600.0F, 400.0F, 0.0));
    static_cast<void>(view->lay_out_at(0.0, 400.0F));
    CHECK(view->size().width > 1000.0);  // scrolled, not made too small to read
    CHECK(view->text().find(L"hidden") == std::wstring_view::npos);  // only what can be seen is found
    const auto last = view->text().find(L"Last");
    const auto first = view->text().find(L"Step 0");
    REQUIRE(last != std::wstring_view::npos && first != std::wstring_view::npos);
    const DocumentRect place = view->locate(last);
    CHECK(place.x > view->locate(first).x + 1000.0 && place.width < 50.0F);
    CHECK(view->position_at(place.x + 1.0, place.y + 3.0) == last);

    // Zooming in makes the page smaller, but not the diagram.
    static_cast<void>(view->layout(300.0F, 200.0F, 0.0));
    static_cast<void>(view->lay_out_at(0.0, 200.0F));
    CHECK(std::abs(view->locate(last).x - place.x) < 1.0);

    // Short texts that describe a lot: only some are drawn, for the others the reason is shown.
    std::wstring nodes;
    std::wstring others;
    for (int i = 0; i < 30; ++i) {
        nodes += (i == 0 ? L"a" : L" & a") + std::to_wstring(i);
        others += (i == 0 ? L"b" : L" & b") + std::to_wstring(i);
    }
    std::wstring heavy;
    for (int i = 0; i < 100; ++i) {
        heavy += L"```mermaid\ngraph TD\n" + nodes + L" --> " + others + L"\n```\n\n";
    }
    const auto document = parse_markdown(heavy);
    const auto drawn = std::ranges::count(document.blocks, BlockKind::diagram, &Block::kind);
    CHECK(drawn >= 1 && drawn < 10);
    CHECK(std::ranges::count(document.blocks, BlockKind::paragraph, &Block::kind) == 100 - drawn);
}

void test_statements()
{
    using Kind = SequenceEvent::Kind;
    // Several in a line. The semicolon of a character reference does not end one.
    const auto messages = sequence(mermaid, L"sequenceDiagram\nA->>B: request;B-->>A: reply\nA->>B: hash #35;\nA->>B: #59; x;\n");
    REQUIRE(messages.events.size() == 4);
    CHECK(messages.events[0].text == L"request" && messages.events[1].text == L"reply");
    CHECK(messages.events[2].text == L"hash #" && messages.events[3].text == L"; x");
    const auto styled = graph(mermaid, L"flowchart LR\nA --> B;style A fill:#ff0000;B --> C\nclassDef k fill:#abc;C --> D[\"x;y\"];D --> E[a;b]\n");
    REQUIRE(styled.nodes.size() == 5 && styled.edges.size() == 4);
    CHECK(styled.nodes[3].label == L"x;y" && styled.nodes[4].label == L"a;b");

    // Words that start a statement can be names too.
    const auto states = graph(mermaid, L"stateDiagram-v2\n[*] --> link\nlink --> Ready\nstyle --> click\nhide : Hidden\n");
    CHECK(states.nodes.size() == 6 && states.edges.size() == 3);
    CHECK(graph(mermaid, L"flowchart LR\nclick --> B\ntitle --> B\nstyle --> click\n").edges.size() == 3);
    CHECK(sequence(mermaid, L"sequenceDiagram\nlink->>B: x\ntitle->>link: y\n").events.size() == 2);

    // A note says nothing about the kind of a diagram.
    const auto noted = sequence(plantuml, L"@startuml\nparticipant C\nC -> S : send\nnote over S\nclass Account\nend note\nS --> C : ok\n@enduml");
    CHECK(noted.events.size() == 3 && noted.events[1].text == L"class Account");
    CHECK(sequence(plantuml, L"@startuml\nA -> B\nlegend\nclass X\nendlegend\n@enduml").texts.remarks.size() == 1);

    // Texts around a diagram.
    const auto texts = sequence(plantuml, L"@startuml\nheader Draft\ntitle Plan\nA -> B\nlegend right\nBeta only\nendlegend\ncaption Needs approval\n"
                                          L"footer Page\n@enduml").texts;
    CHECK(texts.header == L"Draft" && texts.title == L"Plan");
    CHECK((texts.remarks == std::vector<std::wstring>{L"Beta only", L"Needs approval", L"Page"}));

    // A diagram that is not complete.
    CHECK(parse_diagrams(plantuml, L"@startuml\nA -> B\n/' open\nB -> A\n@enduml").problem.find(L"line 3") != std::wstring::npos);
    CHECK(is_refused(plantuml, L"@startuml\nA -> B\n"));
    CHECK(is_refused(plantuml, L"@startuml\nA -> B\n@endmindmap"));
    CHECK(is_refused(plantuml, L"@startuml\nA -> B\n@startuml\nA -> B\n@enduml"));
    CHECK(is_refused(plantuml, L"A -> B\n@enduml"));
    CHECK(sequence(plantuml, L"A -> B\n/' a\nb '/\nB -> A\n").events.size() == 2);
    const auto mixed = parse_diagrams(plantuml, L"@startuml\nA -> B\n@enduml\n@startgantt\nx\n@endgantt\n");
    REQUIRE(mixed.blocks.size() == 2);
    CHECK(mixed.blocks[0].problem.empty() && mixed.blocks[1].problem.find(L"gantt") != std::wstring::npos);
    CHECK(mixed.blocks[1].source == L"@startgantt\nx\n@endgantt");

    // Labels
    CHECK(graph(mermaid, L"flowchart LR\nA[\"#128640; #55296; #1114112;\"]\n").nodes[0].label == L"\xD83D\xDE80 \xFFFD \xFFFD");
    const std::wstring filled = L"flowchart LR\nA[\"" + std::wstring(1999, L'x');  // up to the longest label
    CHECK(graph(mermaid, filled + L"\xD83D\xDE80yy\"]\n").nodes[0].label.find(L'\xD83D') == std::wstring::npos);
    const auto whole = graph(mermaid, filled + L"#128640;yy\"]\n").nodes[0].label;
    CHECK(whole.find(L"\xD83D\xDE80") == 1999 && whole.size() < 2010);
    const auto shapes = graph(mermaid, L"flowchart LR\nA[/a\\] --> B[\\b/] --> C[/c/] --> D((d)) --> E[e (f)]\n");
    REQUIRE(shapes.nodes.size() == 5);
    CHECK(shapes.nodes[0].shape == NodeShape::trapezoid && shapes.nodes[0].label == L"a");
    CHECK(shapes.nodes[1].shape == NodeShape::trapezoid_down && shapes.nodes[2].shape == NodeShape::slanted);
    CHECK(shapes.nodes[4].label == L"e (f)");
    CHECK(graph(mermaid, L"flowchart LR\nA@{ shape: doc, label: \"C\" }\n").nodes[0].shape == NodeShape::document);
    CHECK(is_refused(mermaid, L"flowchart LR\nA@{ shape: nonsense }\n"));

    // Hidden parts. The statement is also about what follows.
    const auto hidden = graph(plantuml, L"@startuml\nhide methods\nclass A {\n +id : int\n +reset()\n}\nclass Old\nA --> Old : sends\nremove Old\n@enduml");
    REQUIRE(hidden.nodes.size() == 1);
    CHECK(hidden.edges.empty() && std::ranges::none_of(hidden.nodes[0].rows, [](const MemberRow& row) { return row.text.find(L"reset") != std::wstring::npos; }));
    CHECK(std::ranges::any_of(hidden.nodes[0].rows, [](const MemberRow& row) { return row.text == L"+id : int"; }));
    CHECK(is_refused(plantuml, L"@startuml\nclass A\nhide Unknown\n@enduml"));
    CHECK(is_refused(plantuml, L"@startuml\nclass A\nshow methods\n@enduml"));
    CHECK(!sequence(plantuml, L"@startuml\nA -> B\nhide footbox\n@enduml").repeats_participants);

    // Limits
    CHECK(is_refused(plantuml, L"@startuml\nclass A\n" + std::wstring(1000, L'(') + L"() B\n@enduml"));
    std::wstring prefixes;
    for (int i = 0; i < 100'000; ++i) {
        prefixes += L"()";
    }
    CHECK(is_refused(plantuml, L"@startuml\nclass B\n" + prefixes + L" A\n@enduml"));
    std::wstring destroyed = L"sequenceDiagram\nparticipant A\n";
    for (int i = 0; i < 4'000; ++i) {
        destroyed += L"destroy A\n";
    }
    const auto once = sequence(mermaid, destroyed + L"B->>A: end\n");
    CHECK(std::ranges::count(once.events, Kind::destroy, &SequenceEvent::kind) == 1);
    CHECK(is_refused(mermaid, destroyed));
    std::wstring numbered = L"@startuml\nautonumber 999999 999999\n";
    for (int i = 0; i < 2'900; ++i) {
        numbered += L"A -> B\n";
    }
    CHECK(sequence(plantuml, numbered + L"@enduml").events.size() == 2'900);
}

void test_sequence_details()
{
    using Kind = SequenceEvent::Kind;
    // What is missing is said below the drawing.
    CHECK(sequence(plantuml, L"@startuml\n!include style.puml\nA -> B\n@enduml").texts.remarks.size() == 1);
    const auto open = sequence(plantuml, L"@startuml\nA -> B\nalt x\nopt y\nA -> B\nelse ...\n@enduml\n@enduml");
    REQUIRE(open.texts.remarks.size() == 1);
    CHECK(open.texts.remarks[0].find(L"Line 4") != std::wstring::npos);
    CHECK(std::ranges::count(open.events, Kind::end_group, &SequenceEvent::kind) == 2);

    const auto times = sequence(plantuml, L"@startuml\n!pragma teoz true\n{a} Cook -> Oven : heat\nOven -> Oven : wait\n{b} Oven -> Cook : bell\n"
                                          L"{b} <-> {a} : 20 minutes\n@enduml");
    REQUIRE(times.durations.size() == 1);
    CHECK(times.durations[0].first == 0 && times.durations[0].last == 2 && times.durations[0].text == L"20 minutes");
    CHECK(is_refused(plantuml, L"@startuml\n{a} A -> B\n{a} <-> {c} : x\n@enduml"));
    CHECK(is_refused(plantuml, L"@startuml\nA -> B\n{a}\n@enduml"));
    CHECK(is_refused(plantuml, L"@startuml\nA -> B\n{\n@enduml"));

    // At the same height only if there is room
    const std::vector<Diagram> rows{sequence(plantuml, L"@startuml\nA -> B : one\n& B -> C : two\n& C -> D : 1\\t2\n& A -> C : three\n@enduml")};
    const auto drawing = lay_out_diagrams(rows, fake_size);
    REQUIRE(drawing.has_value());
    const auto top_of = [&](std::wstring_view text) { return std::ranges::find(drawing->labels, text, &DrawingLabel::text)->box.top; };
    CHECK(top_of(L"one") == top_of(L"two") && top_of(L"one") == top_of(L"1    2") && top_of(L"three") > top_of(L"two") + 10.0F);

    const auto across = sequence(plantuml, L"@startuml\nA -> B\nnote across: all\nnote right A\nbeside\nend note\nnote left: last\nB -> C\n@enduml");
    CHECK(across.events[1].from == 0 && across.events[1].to == 2);
    CHECK(across.events[2].from == 0 && across.events[2].side == SequenceEvent::Side::right && across.events[2].text == L"beside");

    const auto declared = sequence(plantuml, L"@startuml\nparticipant Z order 30\nbox Shop\nparticipant Y order 20 [\n=Title\n----\nsmall\n]\n"
                                             L"participant X order 10\nbox end\nZ -> X : go\nnote over Z, X : n\n@enduml");
    REQUIRE(declared.participants.size() == 3 && declared.boxes.size() == 1);
    CHECK(declared.participants[0].name == L"X" && declared.participants[2].name == L"Z");
    CHECK(declared.participants[1].label == L"Title\nsmall");
    CHECK(declared.events[0].from == 2 && declared.events[0].to == 0 && declared.events[1].from == 0 && declared.events[1].to == 2);
    CHECK(declared.boxes[0].first == 0 && declared.boxes[0].last == 1);
    const auto linked = sequence(plantuml, L"@startuml\nparticipant A\nparticipant B\nparticipant C\nhide unlinked\nC -> B\nactivate A\n@enduml");
    CHECK(linked.participants.size() == 2 && linked.events[0].from == 1 && linked.events[0].to == 0);

    const auto arrows = sequence(plantuml, L"@startuml\nA ->o] : out\nA <-o]++ : in\n[o-> A\nA x-- B : lost\nA--\nA ++\nA -[hidden]->\nautonumber 1.1 \"#.#\"\n"
                                           L"A -> B : x\nA -> B : y\n@enduml");
    REQUIRE(arrows.events.size() == 9);
    CHECK(arrows.events[0].to == right_edge && arrows.events[1].from == right_edge && arrows.events[2].kind == Kind::activate);
    CHECK(arrows.events[3].from == left_edge && arrows.events[4].end == ArrowHead::cross && arrows.events[4].from == 1);
    CHECK(arrows.events[5].kind == Kind::deactivate && arrows.events[6].kind == Kind::activate);
    CHECK(arrows.events[7].text == L"1.1  x" && arrows.events[8].text == L"1.2  y");
}

// Arrows from a node or a group to itself.
void test_loops()
{
    for (const std::wstring_view direction : {L"LR", L"TD", L"RL", L"BT"}) {
        const auto parsed = parse_diagrams(mermaid, L"flowchart " + std::wstring{direction} +
                                                        L"\nA -->|retry| A\nA -->|abort it| A\nA -->|go| B\nsubgraph g\nE --> F\nend\n"
                                                        L"g -->|all| g\ng -->|again| g\nB --> g\n");
        REQUIRE(parsed.diagrams.size() == 1);
        const auto drawing = lay_out_diagrams(parsed.diagrams, fake_size);
        REQUIRE(drawing.has_value());
        CHECK(drawing->labels.size() == 10);
        for (const DrawingLabel& one : drawing->labels) {
            for (const DrawingLabel& other : drawing->labels) {
                const bool is_apart = one.box.right <= other.box.left || other.box.right <= one.box.left ||
                                      one.box.bottom <= other.box.top || other.box.bottom <= one.box.top;
                CHECK(&one == &other || is_apart);
            }
        }
    }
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
        L"\n& ", L"\n{a} ", L"\n{b} ", L"\n{a} <-> {b} : d\n", L"\nnote across : n\n", L"\nparticipant C order 5\n", L"\nhide unlinked\n", L"o]",
        L"\nhide ", L"\nremove ", L"\nhide methods\n", L"\nremove @unlinked\n", L"\nlegend\n", L"\nendlegend\n", L"\nheader h\n", L"\ncaption c\n", L"()",
        L"/'", L"'/", L"\n@enduml\n@startuml\n",
    });
    constexpr auto starts = std::to_array<std::wstring_view>({L"graph TD\n", L"flowchart RL\n", L"sequenceDiagram\n", L"classDiagram\n",
                                                              L"stateDiagram-v2\n", L"@startuml\n", L"@startuml\n", L"@startuml\n"});
    constexpr auto statements = std::to_array<std::wstring_view>({
        L"A --> B\n", L"B --> C : t\n", L"C --> A\n", L"A --> A\n", L"D --> B\n", L"S --> D\n", L"C --> S : u\n", L"P --> S\n", L"A -> B : t\n",
        L"B -> A\n", L"A->>B: t\n", L"B->>B: t\n", L"subgraph S\n", L"subgraph P\n", L"state S {\n", L"state P {\n", L"package P {\n", L"end\n",
        L"}\n", L"loop x\n", L"alt y\n", L"else z\n", L"note over A : n\n", L"note right of A : n\n", L"activate A\n", L"deactivate A\n",
        L"{a} A -> B : t\n", L"& B -> C : t\n", L"{b} C -> A : t\n", L"{a} <-> {b} : d\n", L"note across : n\n", L"participant E order 3\n",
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
        text += start < 5 ? L"" : L"\n@enduml\n";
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
    test_statements();
    test_sequence_details();
    test_loops();
    test_diagram_views();
    test_diagrams_in_markdown();
    test_large_diagrams();
    test_random_diagrams();
}

}  // namespace previewer::tests
