// Class and state diagrams of both languages, component and use case diagrams of PlantUML.

#include "diagram/graph_builder.h"
#include "highlight/language.h"

#include <algorithm>
#include <array>
#include <initializer_list>
#include <utility>

namespace previewer::detail {
namespace {

struct Keyword {
    std::wstring_view name;
    GraphKind kind;
    NodeShape shape;
    std::wstring_view stereotype;
};
constexpr auto plantuml_keywords = std::to_array<Keyword>({
    {L"abstract class", GraphKind::classes, NodeShape::members, L"abstract"},
    {L"abstract", GraphKind::classes, NodeShape::members, L"abstract"},
    {L"class", GraphKind::classes, NodeShape::members, L""},
    {L"interface", GraphKind::unknown, NodeShape::members, L"interface"},
    {L"enum", GraphKind::classes, NodeShape::members, L"enumeration"},
    {L"annotation", GraphKind::classes, NodeShape::members, L"annotation"},
    {L"struct", GraphKind::classes, NodeShape::members, L"struct"},
    {L"exception", GraphKind::classes, NodeShape::members, L"exception"},
    {L"protocol", GraphKind::classes, NodeShape::members, L"protocol"},
    {L"object", GraphKind::classes, NodeShape::members, L""},
    {L"entity", GraphKind::unknown, NodeShape::members, L"entity"},
    {L"state", GraphKind::states, NodeShape::rounded, L""},
    {L"component", GraphKind::components, NodeShape::component, L""},
    {L"actor", GraphKind::components, NodeShape::actor, L""},
    {L"person", GraphKind::components, NodeShape::actor, L""},
    {L"usecase", GraphKind::components, NodeShape::ellipse, L""},
    {L"database", GraphKind::components, NodeShape::cylinder, L""},
    {L"storage", GraphKind::components, NodeShape::stadium, L""},
    {L"queue", GraphKind::components, NodeShape::stadium, L""},
    {L"cloud", GraphKind::components, NodeShape::stadium, L""},
    {L"hexagon", GraphKind::components, NodeShape::hexagon, L""},
    {L"artifact", GraphKind::components, NodeShape::rectangle, L"artifact"},
    {L"boundary", GraphKind::components, NodeShape::rounded, L"boundary"},
    {L"control", GraphKind::components, NodeShape::rounded, L"control"},
    {L"collections", GraphKind::components, NodeShape::rectangle, L"collections"},
    {L"node", GraphKind::components, NodeShape::rectangle, L""},
    {L"rectangle", GraphKind::components, NodeShape::rectangle, L""},
    {L"package", GraphKind::unknown, NodeShape::rectangle, L""},
    {L"namespace", GraphKind::classes, NodeShape::rectangle, L""},
    {L"folder", GraphKind::components, NodeShape::rectangle, L""},
    {L"frame", GraphKind::components, NodeShape::rectangle, L""},
    {L"card", GraphKind::components, NodeShape::rectangle, L""},
    {L"agent", GraphKind::components, NodeShape::rectangle, L""},
    {L"file", GraphKind::components, NodeShape::rectangle, L""},
    {L"stack", GraphKind::components, NodeShape::rectangle, L""},
});
constexpr auto mermaid_class_keywords = std::to_array<Keyword>({
    {L"class", GraphKind::classes, NodeShape::members, L""},
    {L"namespace", GraphKind::classes, NodeShape::rectangle, L""},
});
constexpr auto mermaid_state_keywords = std::to_array<Keyword>({{L"state", GraphKind::states, NodeShape::rounded, L""}});

struct HeadName {
    std::wstring_view text;
    ArrowHead head;
};
// Longer ones before those they start with.
constexpr auto left_heads = std::to_array<HeadName>({
    {L"<|", ArrowHead::triangle}, {L"<<", ArrowHead::open}, {L"<", ArrowHead::open}, {L"*", ArrowHead::filled_diamond},
    {L"o", ArrowHead::diamond}, {L"^", ArrowHead::triangle}, {L"x", ArrowHead::cross}, {L"0", ArrowHead::circle},
});
constexpr auto right_heads = std::to_array<HeadName>({
    {L"|>", ArrowHead::triangle}, {L">>", ArrowHead::open}, {L">", ArrowHead::open}, {L"*", ArrowHead::filled_diamond},
    {L"o", ArrowHead::diamond}, {L"^", ArrowHead::triangle}, {L"x", ArrowHead::cross}, {L"0", ArrowHead::circle},
});

struct Arrow {
    LineStyle line = LineStyle::solid;
    ArrowHead start = ArrowHead::none;
    ArrowHead end = ArrowHead::none;
    bool goes_up = false;
};

[[nodiscard]] constexpr bool is_line(wchar_t ch) noexcept { return ch == L'-' || ch == L'.' || ch == L'=' || ch == L'~'; }

class GraphReader {
public:
    GraphReader(DiagramLanguage language, std::span<const Line> lines, GraphKind kind) noexcept
        : language_{language}, lines_{lines}, kind_{kind}
    {
    }

    [[nodiscard]] GraphDiagram run()
    {
        while (!lines_.done()) {
            const Line& line = lines_.take();
            const Direction direction = common_.direction;
            const bool can_be_common = !is_mermaid() || !starts_with_word(line.text, L"title");  // a name there
            if (!can_be_common || !read_common(language_, line, lines_, common_)) {
                read(line);
            } else if (builder_.open_group() >= 0) {
                common_.direction = direction;
            }
        }
        for (const Line& line : hidden_) {
            hide(line);
        }
        choose_shapes();
        return builder_.finish(common_);
    }

private:
    [[nodiscard]] bool is_mermaid() const noexcept { return language_ == DiagramLanguage::mermaid; }
    [[nodiscard]] std::wstring label(std::wstring_view text) const { return label_text(language_, text); }

    void read(const Line& line)
    {
        const std::wstring_view text = line.text;
        if (is_about_looks(text)) {
            return;
        }
        if (!is_mermaid() && (is_statement(text, L"hide") || is_statement(text, L"remove"))) {
            hidden_.push_back(line);  // for all that follows too
            return;
        }
        if (text == L"}") {
            if (!builder_.close()) {
                fail_at(line);
            }
            return;
        }
        if (text == L"{" || (!is_mermaid() && equals_ignore_case(text, L"together {"))) {
            builder_.open_braces();
            return;
        }
        Cursor cursor{text};
        if (read_note(cursor, line) || read_stereotype(cursor, line) || read_declaration(cursor, line)) {
            return;
        }
        read_relation(cursor, line);
    }

    [[nodiscard]] bool is_about_looks(std::wstring_view text) const noexcept
    {
        if (!is_mermaid()) {
            return is_statement(text, L"set");
        }
        constexpr auto words = std::to_array<std::wstring_view>(
            {L"style", L"classDef", L"cssClass", L"click", L"link", L"callback", L"hide"});
        if (std::ranges::any_of(words, [text](std::wstring_view word) { return is_statement(text, word); })) {
            return true;
        }
        return kind_ == GraphKind::states && is_statement(text, L"class");
    }

    // Or else a node has this name.
    [[nodiscard]] static bool is_statement(std::wstring_view text, std::wstring_view word) noexcept
    {
        const auto rest = starts_with_word(text, word) ? trimmed(text.substr(word.size())) : std::wstring_view{};
        return !rest.empty() && !rest.starts_with(L':') && !starts_with_arrow(rest);
    }

    // hide NAME, hide methods, hide NAME fields, remove @unlinked
    void hide(const Line& line)
    {
        const std::wstring_view text = line.text;
        const auto what = trimmed(text.substr(text.find(L' ')));
        const auto last_space = what.rfind(L' ');
        const auto last = last_space == std::wstring_view::npos ? what : what.substr(last_space + 1);
        const auto before = last_space == std::wstring_view::npos ? std::wstring_view{} : trimmed(what.substr(0, last_space));
        const auto is_last = [last](std::initializer_list<std::wstring_view> words) {
            return std::ranges::any_of(words, [last](std::wstring_view word) { return equals_ignore_case(word, last); });
        };
        if (starts_with_word(what, L"empty") || is_last({L"circle", L"circles"})) {
            return;  // they are not drawn anyway
        }
        if (is_last({L"stereotype", L"stereotypes"}) && before.empty()) {
            for (GraphNode& node : builder_.nodes()) {
                node.stereotype.clear();
            }
            return;
        }
        const bool hides_fields = is_last({L"members", L"fields", L"attributes"});
        const bool hides_methods = is_last({L"members", L"methods"});
        if (hides_fields || hides_methods) {
            const auto name = unquoted(before);
            bool is_found = false;
            for (GraphNode& node : builder_.nodes()) {
                if (name.empty() || node.name == name) {
                    is_found = true;
                    std::erase_if(node.rows, [&](const MemberRow& row) {
                        const bool is_method = row.text.find(L'(') != std::wstring::npos;
                        return row.is_separator ? hides_fields && hides_methods : is_method ? hides_methods : hides_fields;
                    });
                }
            }
            if (!is_found) {
                fail_at(line);
            }
        } else if (what == L"@unlinked") {
            builder_.remove_unlinked();
        } else if (!builder_.remove(unquoted(what))) {
            fail_at(line);
        }
    }

    [[nodiscard]] static std::wstring_view unquoted(std::wstring_view name) noexcept
    {
        const bool is_quoted = name.size() > 2 && ((name.starts_with(L'"') && name.ends_with(L'"')) ||
                                                   (name.starts_with(L'[') && name.ends_with(L']')));
        return is_quoted ? name.substr(1, name.size() - 2) : name;
    }

    void learn(GraphKind kind) noexcept
    {
        if (kind_ == GraphKind::unknown) {
            kind_ = kind;
        }
    }

    // --- names -------------------------------------------------------------

    struct Name {
        std::wstring key;
        std::wstring label;
        std::optional<NodeShape> shape;
        GraphKind kind = GraphKind::unknown;
    };

    // NAME, "text", [component], (use case), :actor:, [*] or ()
    [[nodiscard]] std::optional<Name> take_name(Cursor& cursor, bool is_target) const
    {
        cursor.skip_space();
        const auto between = [&](std::wstring_view open, std::wstring_view close, NodeShape shape) -> std::optional<Name> {
            const std::size_t start = cursor.position();
            if (cursor.take(open)) {
                const auto text = cursor.take_until(close);
                if (text && !trimmed(*text).empty()) {
                    return Name{std::wstring{trimmed(*text)}, label(*text), shape, GraphKind::components};
                }
                cursor.move_to(start);
            }
            return std::nullopt;
        };
        if (kind_ != GraphKind::classes && cursor.take(L"[*]")) {
            const std::wstring scope = std::to_wstring(builder_.open_group());
            return Name{(is_target ? L"[*] end " : L"[*] start ") + scope, L"", is_target ? NodeShape::end : NodeShape::start,
                        GraphKind::states};
        }
        if (is_mermaid()) {
            if (cursor.take(L"`")) {
                const auto text = cursor.take_until(L"`");
                return text ? std::optional{Name{std::wstring{*text}, label(*text)}} : std::nullopt;
            }
        } else if (kind_ == GraphKind::unknown || kind_ == GraphKind::components) {
            if (cursor.take(L"()")) {  // () "Interface"
                cursor.skip_space();
                const auto quoted = cursor.take_quoted();
                const std::wstring name{quoted ? *quoted : cursor.take_name()};
                return name.empty() ? std::nullopt
                                    : std::optional{Name{name, label(name), NodeShape::lollipop, GraphKind::components}};
            }
            if (auto name = between(L"[", L"]", NodeShape::component)) {
                return name;
            }
            if (auto name = between(L"(", L")", NodeShape::ellipse)) {
                return name;
            }
            if (auto name = between(L":", L":", NodeShape::actor)) {
                return name;
            }
        }
        if (const auto quoted = cursor.take_quoted()) {
            return Name{std::wstring{*quoted}, label(*quoted)};
        }
        std::wstring text{cursor.take_name()};
        while (is_mermaid() && !text.empty() && cursor.peek() == L'-' && !is_line(cursor.peek(1)) && cursor.peek(1) != L'>' &&
               cursor.peek(1) != L' ' && cursor.peek(1) != 0) {
            cursor.advance();
            text += L'-';
            text += cursor.take_name();
        }
        if (text.empty()) {
            return std::nullopt;
        }
        Name name{text, text};
        if (is_mermaid() && cursor.peek() == L'~') {  // List~int~
            const auto type = cursor.rest().substr(0, cursor.rest().find_first_of(L" \t{["));
            if (const auto end = type.rfind(L'~'); end > 1) {
                name.label += L"<" + std::wstring{type.substr(1, end - 1)} + L">";
                cursor.advance(end + 1);
            }
        }
        return name;
    }

    [[nodiscard]] int node_of(const Name& name, bool is_declared)
    {
        const int node = builder_.node(name.key, name.label, is_declared);
        if (name.shape && !builder_.has_shape(node)) {
            builder_.set_shape(node, *name.shape);
        }
        if (name.label.size() > builder_.at(node).label.size() && builder_.at(node).label == name.key) {
            builder_.at(node).label = name.label;  // with its type parameters
        }
        return node;
    }

    // <<stereotype>>, #color and :::style behind a name
    [[nodiscard]] std::wstring take_extras(Cursor& cursor) const
    {
        std::wstring stereotype;
        for (;;) {
            cursor.skip_space();
            if (cursor.take(L"<<")) {
                stereotype = trimmed(cursor.take_until(L">>").value_or(L""));
            } else if (cursor.peek() == L'#' && !is_mermaid()) {
                cursor.advance(std::min(cursor.rest().find_first_of(L" \t{"), cursor.rest().size()));
            } else if (is_mermaid() && cursor.take(L":::")) {
                static_cast<void>(cursor.take_name());
            } else {
                return stereotype;
            }
        }
    }

    // --- declarations ------------------------------------------------------

    [[nodiscard]] std::span<const Keyword> keywords() const noexcept
    {
        if (!is_mermaid()) {
            return plantuml_keywords;
        }
        return kind_ == GraphKind::states ? std::span<const Keyword>{mermaid_state_keywords} : mermaid_class_keywords;
    }

    [[nodiscard]] bool read_declaration(Cursor& cursor, const Line& line)
    {
        const std::size_t start = cursor.position();
        const auto known = std::ranges::find_if(keywords(), [&](const Keyword& word) { return cursor.take_word(word.name); });
        if (known == keywords().end()) {
            return read_short_declaration(cursor, line);
        }
        if (is_line(cursor.peek()) || cursor.peek() == L'<') {  // a node with this name
            cursor.move_to(start);
            return false;
        }
        const bool is_group_word = known->name == L"package" || known->name == L"namespace";
        if (cursor.peek() == L'{' && cursor.peek(1) == 0 && known->shape != NodeShape::members) {
            learn(known->kind);
            builder_.open_group(L"group " + std::to_wstring(++unnamed_), L"");
            return true;
        }
        auto name = take_name(cursor, false);
        if (!name) {
            fail_at(line);
        }
        learn(known->kind);
        name->shape.reset();
        read_alias(cursor, *name, line);
        if (!is_mermaid() && known->shape == NodeShape::members && cursor.peek() == L'<' && cursor.peek(1) != L'<') {
            cursor.advance();
            if (const auto type = cursor.take_until(L">")) {
                name->label += L"<" + std::wstring{*type} + L">";
            }
        }
        if (is_mermaid() && cursor.take(L"[")) {  // class A["text"]
            const auto text = cursor.take_until(L"]");
            if (!text || text->size() < 2) {
                fail_at(line);
            }
            name->label = label(text->substr(1, text->size() - 2));
        }
        std::wstring stereotype = take_extras(cursor);
        if (known->shape == NodeShape::members) {
            read_parents(cursor, *name, line);
        }
        const bool has_body = cursor.take(L"{");
        cursor.skip_space();
        const bool is_closed = has_body && cursor.take(L"}");

        const bool is_group = is_group_word || (has_body && known->shape != NodeShape::members);
        if (is_group) {
            if (!has_body || !cursor.done()) {
                fail_at(line);
            }
            builder_.open_group(name->key, stereotype.empty() ? name->label : name->label + L" \xAB" + stereotype + L"\xBB");
            if (is_closed) {
                static_cast<void>(builder_.close());
            }
            return true;
        }
        const int node = node_of(*name, true);
        builder_.at(node).label = name->label;
        NodeShape shape = known->shape;
        if (known->kind == GraphKind::states) {
            shape = stereotype == L"choice" ? NodeShape::diamond
                    : stereotype == L"fork" || stereotype == L"join" ? NodeShape::bar
                    : stereotype == L"start" ? NodeShape::start
                    : stereotype == L"end" ? NodeShape::end
                                           : NodeShape::rounded;
            if (shape != NodeShape::rounded) {
                stereotype.clear();
                builder_.at(node).label.clear();
            }
        }
        builder_.set_shape(node, shape);
        builder_.at(node).stereotype = !stereotype.empty() ? stereotype : std::wstring{known->stereotype};
        if (has_body && !is_closed) {
            if (!cursor.done()) {  // class A { +int size }
                const auto last = cursor.rest();
                if (!last.ends_with(L'}')) {
                    fail_at(line);
                }
                add_member(node, trimmed(last.substr(0, last.size() - 1)));
                return true;
            }
            read_members(node, line);
        } else if (cursor.take(L":")) {
            add_description(node, cursor.rest());
        } else if (!cursor.done()) {
            fail_at(line);
        }
        return true;
    }

    // "text" as NAME or NAME as "text"
    void read_alias(Cursor& cursor, Name& name, const Line& line) const
    {
        cursor.skip_space();
        if (!cursor.take_word(L"as")) {
            return;
        }
        const bool shows_second = cursor.peek() == L'"' || (cursor.peek() == L'[' && name.key == name.label);
        const auto other = take_name(cursor, false);
        if (!other) {
            fail_at(line);
        }
        if (shows_second) {
            name.label = other->label;
        } else {
            name.key = other->key;
        }
        cursor.skip_space();
    }

    // [Component] as C, (Use case), :Actor:, () "Interface"
    [[nodiscard]] bool read_short_declaration(Cursor& cursor, const Line& line)
    {
        const std::size_t start = cursor.position();
        if (is_mermaid()) {
            if (auto name = take_name(cursor, false); name && !name->shape && cursor.done()) {  // only a name
                static_cast<void>(node_of(*name, true));
                return true;
            }
            cursor.move_to(start);
            return false;
        }
        auto name = take_name(cursor, false);
        if (!name || name->kind != GraphKind::components) {
            cursor.move_to(start);
            return false;
        }
        read_alias(cursor, *name, line);
        const std::wstring stereotype = take_extras(cursor);
        if (!cursor.done()) {
            cursor.move_to(start);
            return false;
        }
        learn(GraphKind::components);
        const int node = node_of(*name, true);
        builder_.at(node).label = name->label;
        builder_.at(node).stereotype = stereotype;
        return true;
    }

    // class A extends B, C implements D
    void read_parents(Cursor& cursor, const Name& name, const Line& line)
    {
        for (;;) {
            const bool extends = cursor.take_word(L"extends");
            if (!extends && !cursor.take_word(L"implements")) {
                return;
            }
            do {
                const auto parent = take_name(cursor, false);
                if (!parent) {
                    fail_at(line);
                }
                if (cursor.peek() == L'<') {
                    cursor.advance();
                    static_cast<void>(cursor.take_until(L">"));
                }
                cursor.skip_space();
                builder_.add_edge(GraphEdge{.from = {node_of(*parent, false)}, .to = {node_of(name, true)},
                                            .line = extends ? LineStyle::solid : LineStyle::dashed,
                                            .start = ArrowHead::triangle});
            } while (cursor.take(L","));
        }
    }

    // --- members -----------------------------------------------------------

    void read_members(int node, const Line& opening)
    {
        while (!lines_.done()) {
            const Line& line = lines_.take();
            if (line.text == L"}") {
                return;
            }
            add_member(node, line.text);
        }
        fail_at(opening);
    }

    void add_description(int node, std::wstring_view text)
    {
        if (++rows_ > DiagramLimits::rows) {
            fail_too_large();
        }
        builder_.at(node).rows.push_back(MemberRow{label(text)});
    }

    void add_member(int node, std::wstring_view text)
    {
        text = trimmed(text);
        GraphNode& target = builder_.at(node);
        if (++rows_ > DiagramLimits::rows) {
            fail_too_large();
        }
        if (is_mermaid() && text.starts_with(L"<<") && text.ends_with(L">>")) {
            target.stereotype = text.substr(2, text.size() - 4);
            return;
        }
        for (const std::wstring_view mark : {L"--", L"..", L"==", L"__"}) {
            if (!is_mermaid() && text.starts_with(mark)) {
                const auto first = text.find_first_not_of(mark.front());
                const auto last = text.find_last_not_of(mark.front());
                const auto title = first == std::wstring_view::npos ? std::wstring_view{} : text.substr(first, last + 1 - first);
                target.rows.push_back(MemberRow{label(title), true});
                return;
            }
        }
        std::wstring row = label(text);
        if (is_mermaid()) {
            if (row.ends_with(L'$') || (row.ends_with(L'*') && row.size() > 1)) {  // static, abstract
                row.pop_back();
            }
            bool is_open = false;
            for (std::size_t i = row.starts_with(L'~') ? 1 : 0; i < row.size(); ++i) {
                if (row[i] == L'~') {
                    is_open = !is_open;
                    row[i] = is_open ? L'<' : L'>';
                }
            }
        } else {
            for (const std::wstring_view mark : {L"{static}", L"{abstract}", L"{field}", L"{method}", L"{classifier}"}) {
                if (const auto found = row.find(mark); found != std::wstring::npos) {
                    row.erase(found, mark.size());
                }
            }
        }
        target.rows.push_back(MemberRow{std::wstring{trimmed(row)}});
    }

    // <<interface>> Name
    [[nodiscard]] bool read_stereotype(Cursor& cursor, const Line& line)
    {
        if (!is_mermaid() || !cursor.take(L"<<")) {
            return false;
        }
        const auto text = cursor.take_until(L">>");
        const auto name = take_name(cursor, false);
        if (!text || !name || !cursor.done()) {
            fail_at(line);
        }
        builder_.at(node_of(*name, false)).stereotype = trimmed(*text);
        return true;
    }

    // --- notes -------------------------------------------------------------

    [[nodiscard]] bool read_note(Cursor& cursor, const Line& line)
    {
        const std::size_t start = cursor.position();
        if (!cursor.take_word(L"note")) {
            return false;
        }
        if (is_line(cursor.peek())) {
            cursor.move_to(start);
            return false;
        }
        const auto take_text = [&] {
            const auto quoted = cursor.take_quoted();
            if (!quoted) {
                fail_at(line);
            }
            return std::wstring{*quoted};
        };
        const auto add_note = [&](std::wstring_view name, std::wstring_view text) {
            const int node = builder_.node(name, L"", true);
            builder_.set_shape(node, NodeShape::note);
            builder_.at(node).label = label(text);
            return node;
        };
        constexpr auto ends = std::to_array<std::wstring_view>({L"end note", L"endnote"});
        const std::wstring unnamed = L"note " + std::to_wstring(++unnamed_);
        if (cursor.take_word(L"as")) {  // note as N
            const std::wstring name{cursor.take_name()};
            static_cast<void>(take_extras(cursor));
            if (name.empty() || !cursor.done()) {
                fail_at(line);
            }
            static_cast<void>(add_note(name, lines_.take_block(line, ends)));
            return true;
        }
        if (cursor.peek() == L'"') {
            const std::wstring text = take_text();
            const std::wstring name{cursor.take_word(L"as") ? cursor.take_name() : std::wstring_view{unnamed}};
            static_cast<void>(take_extras(cursor));
            if (name.empty() || !cursor.done()) {
                fail_at(line);
            }
            static_cast<void>(add_note(name, text));
            return true;
        }
        std::optional<Name> target;
        std::wstring text;
        if (is_mermaid() && cursor.take_word(L"for")) {
            target = take_name(cursor, false);
            cursor.skip_space();
            text = take_text();
        } else {
            const bool has_side = cursor.take_word(L"left") || cursor.take_word(L"right") || cursor.take_word(L"top") ||
                                  cursor.take_word(L"bottom");
            if (!has_side || !cursor.take_word(L"of")) {
                fail_at(line);
            }
            target = take_name(cursor, false);
            static_cast<void>(take_extras(cursor));
            if (cursor.take(L":")) {
                text = cursor.rest();
            } else if (cursor.done()) {
                text = lines_.take_block(line, ends);
            } else {
                fail_at(line);
            }
        }
        if (!target) {
            fail_at(line);
        }
        const int about = node_of(*target, false);
        const int note = add_note(unnamed, text);
        builder_.at(note).group = builder_.at(about).group;
        builder_.add_edge(GraphEdge{.from = {note}, .to = {about}, .line = LineStyle::dashed});
        return true;
    }

    // --- relations ---------------------------------------------------------

    // A "1" --> "*" B : text, or A : text
    void read_relation(Cursor& cursor, const Line& line)
    {
        const auto from = take_name(cursor, false);
        if (!from) {
            fail_at(line);
        }
        learn(from->kind);
        static_cast<void>(take_extras(cursor));
        if (cursor.take(L":")) {
            const int node = node_of(*from, false);
            if (kind_ == GraphKind::states) {
                add_description(node, cursor.rest());
            } else if (kind_ != GraphKind::components) {
                learn(GraphKind::classes);
                add_member(node, cursor.rest());
            } else {
                fail_at(line);
            }
            return;
        }
        GraphEdge edge;
        if (const auto quoted = cursor.take_quoted()) {
            edge.from_label = label(*quoted);
            cursor.skip_space();
        }
        const Arrow arrow = read_arrow(cursor, line);
        cursor.skip_space();
        const std::size_t before = cursor.position();
        if (const auto quoted = cursor.take_quoted()) {
            cursor.skip_space();
            if (cursor.done() || cursor.peek() == L':') {
                cursor.move_to(before);  // it is the name
            } else {
                edge.to_label = label(*quoted);
            }
        }
        const auto to = take_name(cursor, true);
        if (!to) {
            fail_at(line);
        }
        learn(to->kind);
        static_cast<void>(take_extras(cursor));
        if (cursor.take(L":")) {
            edge.label = label(cursor.rest());
        } else if (!cursor.done()) {
            fail_at(line);
        }
        edge.from = {node_of(*from, false)};
        edge.to = {node_of(*to, false)};
        edge.line = arrow.line;
        edge.start = arrow.start;
        edge.end = arrow.end;
        if (arrow.goes_up) {
            std::swap(edge.from, edge.to);
            std::swap(edge.start, edge.end);
            std::swap(edge.from_label, edge.to_label);
        }
        builder_.add_edge(std::move(edge));
    }

    // "<|--", "..>", "*-down-", "-[#red,dashed]->", "--"
    [[nodiscard]] Arrow read_arrow(Cursor& cursor, const Line& line) const
    {
        Arrow arrow;
        const auto left = std::ranges::find_if(left_heads, [&](const HeadName& known) {
            const wchar_t next = cursor.peek(known.text.size());
            return cursor.rest().starts_with(known.text) && (is_line(next) || next == L'[');
        });
        if (left != left_heads.end()) {
            arrow.start = left->head;
            cursor.advance(left->text.size());
        }
        const wchar_t mark = cursor.peek();
        if (!is_line(mark)) {
            fail_at(line);
        }
        arrow.line = mark == L'-' ? LineStyle::solid : mark == L'=' ? LineStyle::thick : LineStyle::dashed;
        static_cast<void>(cursor.count(mark));
        if (!is_mermaid()) {
            if (cursor.take(L"[")) {
                const auto style = cursor.take_until(L"]");
                if (!style) {
                    fail_at(line);
                }
                const auto has = [&style](std::wstring_view word) { return style->find(word) != std::wstring_view::npos; };
                arrow.line = has(L"hidden") ? LineStyle::hidden
                             : has(L"dashed") || has(L"dotted") ? LineStyle::dashed
                             : has(L"bold") || has(L"thickness") ? LineStyle::thick
                                                                 : arrow.line;
            }
            struct Way {
                std::wstring_view name;
                bool is_up;
            };
            constexpr auto ways = std::to_array<Way>({{L"up", true}, {L"u", true}, {L"down", false}, {L"do", false},
                {L"d", false}, {L"left", false}, {L"le", false}, {L"l", false}, {L"right", false}, {L"ri", false}, {L"r", false}});
            for (const Way& way : ways) {
                if (cursor.rest().starts_with(way.name) && cursor.peek(way.name.size()) == mark) {
                    arrow.goes_up = way.is_up;
                    cursor.advance(way.name.size());
                    break;
                }
            }
            static_cast<void>(cursor.count(mark));
        }
        const auto right = std::ranges::find_if(right_heads, [&](const HeadName& known) {
            const wchar_t next = cursor.peek(known.text.size());
            const bool is_letter = known.head == ArrowHead::diamond || known.head == ArrowHead::cross || known.head == ArrowHead::circle;
            return cursor.rest().starts_with(known.text) && (!is_letter || next == L' ' || next == L'"');
        });
        if (right != right_heads.end()) {
            arrow.end = right->head;
            cursor.advance(right->text.size());
        }
        return arrow;
    }

    // Nodes that only relations name look like the others in this kind of diagram.
    void choose_shapes()
    {
        const NodeShape usual = kind_ == GraphKind::states       ? NodeShape::rounded
                                : kind_ == GraphKind::components ? NodeShape::rectangle
                                                                 : NodeShape::members;
        for (std::size_t i = 0; i < builder_.nodes().size(); ++i) {
            const int index = static_cast<int>(i);
            GraphNode& node = builder_.at(index);
            if (!builder_.has_shape(index)) {
                node.shape = usual;
            } else if (node.shape == NodeShape::members && kind_ == GraphKind::components && node.rows.empty()) {
                node.shape = node.stereotype == L"interface" ? NodeShape::lollipop : NodeShape::rectangle;
                node.stereotype = node.shape == NodeShape::lollipop ? std::wstring{} : node.stereotype;
            }
            if (node.shape == NodeShape::members) {
                sort_members(node);
            }
        }
    }

    // Fields above methods, with a line between them, unless the source has lines of its own.
    static void sort_members(GraphNode& node)
    {
        if (std::ranges::any_of(node.rows, &MemberRow::is_separator)) {
            node.rows.insert(node.rows.begin(), node.rows.front().is_separator ? 0U : 1U, MemberRow{L"", true});
            return;
        }
        const auto methods = std::ranges::stable_partition(
            node.rows, [](const MemberRow& row) { return row.text.find(L'(') == std::wstring::npos; });
        if (!methods.empty()) {
            node.rows.insert(methods.begin(), MemberRow{L"", true});
        }
        if (!node.rows.empty() && !node.rows.front().is_separator) {
            node.rows.insert(node.rows.begin(), MemberRow{L"", true});
        }
    }

    DiagramLanguage language_;
    LineReader lines_;
    GraphKind kind_;
    CommonParts common_;
    GraphBuilder builder_;
    std::vector<Line> hidden_;  // statements about what not to show
    int unnamed_ = 0;
    std::size_t rows_ = 0;
};

}  // namespace

GraphDiagram read_graph(DiagramLanguage language, std::span<const Line> lines, GraphKind kind)
{
    return GraphReader{language, lines, kind}.run();
}

}  // namespace previewer::detail
