// Sequence diagrams of both languages.

#include "diagram/diagram_text.h"
#include "highlight/css_color.h"
#include "highlight/language.h"

#include <algorithm>
#include <array>
#include <numeric>
#include <optional>
#include <unordered_map>
#include <utility>

namespace previewer::detail {
namespace {

using Kind = SequenceEvent::Kind;
using Side = SequenceEvent::Side;

struct KindName {
    std::wstring_view name;
    ParticipantKind kind;
};
constexpr auto participant_kinds = std::to_array<KindName>({
    {L"participant", ParticipantKind::box},
    {L"actor", ParticipantKind::actor},
    {L"boundary", ParticipantKind::boundary},
    {L"control", ParticipantKind::control},
    {L"entity", ParticipantKind::entity},
    {L"database", ParticipantKind::database},
    {L"collections", ParticipantKind::box},
    {L"queue", ParticipantKind::box},
});

struct Arrow {
    LineStyle line = LineStyle::solid;
    ArrowHead start = ArrowHead::none;
    ArrowHead end = ArrowHead::none;
};

struct MermaidArrow {
    std::wstring_view text;
    Arrow arrow;
};
// Longer ones before those they start with.
constexpr auto mermaid_arrows = std::to_array<MermaidArrow>({
    {L"<<-->>", {LineStyle::dashed, ArrowHead::filled, ArrowHead::filled}},
    {L"<<->>", {LineStyle::solid, ArrowHead::filled, ArrowHead::filled}},
    {L"-->>", {LineStyle::dashed, ArrowHead::none, ArrowHead::filled}},
    {L"->>", {LineStyle::solid, ArrowHead::none, ArrowHead::filled}},
    {L"-->", {LineStyle::dashed, ArrowHead::none, ArrowHead::none}},
    {L"->", {LineStyle::solid, ArrowHead::none, ArrowHead::none}},
    {L"--x", {LineStyle::dashed, ArrowHead::none, ArrowHead::cross}},
    {L"-x", {LineStyle::solid, ArrowHead::none, ArrowHead::cross}},
    {L"--)", {LineStyle::dashed, ArrowHead::none, ArrowHead::open}},
    {L"-)", {LineStyle::solid, ArrowHead::none, ArrowHead::open}},
});

class SequenceReader {
public:
    SequenceReader(DiagramLanguage language, std::span<const Line> lines) noexcept : language_{language}, lines_{lines} {}

    [[nodiscard]] SequenceDiagram run()
    {
        while (!lines_.done()) {
            const Line& line = lines_.take();
            if (!read_common(language_, line, lines_, common_)) {
                read(line);
            }
        }
        if (!groups_.empty()) {
            if (is_mermaid()) {
                throw DiagramError{L"A group has no end."};
            }
            // Often forgotten, and everything can be drawn.
            common_.texts.remarks.push_back(L"Line " + std::to_wstring(groups_.back().line) + L": this group has no end.");
            for (; !groups_.empty(); groups_.pop_back()) {
                add(SequenceEvent{.kind = Kind::end_group});
            }
        }
        if (box_open_) {
            end_box();
        }
        if (diagram_.participants.empty()) {
            throw DiagramError{L"The diagram has no participants."};
        }
        if (!ending_.empty()) {
            throw DiagramError{L"No message ends \x201C" + diagram_.participants[static_cast<std::size_t>(ending_.front())].name.substr(0, 40) +
                               L"\x201D, which is destroyed."};
        }
        for (SequenceEvent& event : diagram_.events) {
            if (event.kind == Kind::note && event.from < 0) {  // across all of them
                event.from = 0;
                event.to = static_cast<int>(diagram_.participants.size()) - 1;
            }
        }
        add_durations();
        sort_participants();
        diagram_.texts = std::move(common_.texts);
        diagram_.repeats_participants = common_.repeats_participants;
        return std::move(diagram_);
    }

private:
    [[nodiscard]] bool is_mermaid() const noexcept { return language_ == DiagramLanguage::mermaid; }
    [[nodiscard]] std::wstring label(std::wstring_view text) const { return label_text(language_, text); }

    void read(const Line& line)
    {
        std::wstring_view text = line.text;
        const std::size_t before = diagram_.events.size();
        const bool is_parallel = !is_mermaid() && text.starts_with(L'&');
        if (is_parallel) {
            text = trimmed(text.substr(1));
        }
        if (!is_mermaid() && text.starts_with(L'{')) {
            const auto anchor = take_anchor(text, line);
            if (read_duration(anchor, text, line)) {
                return;
            }
            anchors_.insert_or_assign(anchor, before);
        }
        read_statement(text, line);
        if (is_parallel && diagram_.events.size() > before) {
            diagram_.events[before].is_parallel = diagram_.events[before].kind == Kind::message;
        }
    }

    void read_statement(std::wstring_view text, const Line& line)
    {
        Cursor cursor{text};
        const bool is_done = read_participant(cursor, line) || read_group(cursor, line) || read_lifeline(cursor, line) ||
                             read_note(cursor, line) || read_box(cursor) || read_separator(cursor) || read_number(cursor, line);
        if (is_done) {
            return;
        }
        if (is_mermaid()) {
            read_mermaid_message(text, line);
        } else {
            read_plantuml_message(text, line);
        }
    }

    // --- times -------------------------------------------------------------

    // {name} before a message or on both sides of "<->"
    [[nodiscard]] static std::wstring take_anchor(std::wstring_view& text, const Line& line)
    {
        const auto end = text.find(L'}');
        if (!text.starts_with(L'{') || end == std::wstring_view::npos || end < 2) {
            fail_at(line);
        }
        std::wstring name{trimmed(text.substr(1, end - 1))};
        text = trimmed(text.substr(end + 1));
        return name;
    }

    [[nodiscard]] bool read_duration(const std::wstring& first, std::wstring_view text, const Line& line)
    {
        if (!text.starts_with(L"<->")) {
            return false;
        }
        text = trimmed(text.substr(3));
        std::wstring last = take_anchor(text, line);
        if (!text.empty() && !text.starts_with(L':')) {
            fail_at(line);
        }
        if (durations_.size() >= DiagramLimits::participants) {
            fail_too_large();
        }
        durations_.push_back({first, std::move(last), label(text.empty() ? text : text.substr(1)), line});
        return true;
    }

    // At the end, as the anchors can follow.
    void add_durations()
    {
        for (NamedDuration& duration : durations_) {
            const auto first = anchors_.find(duration.first);
            const auto last = anchors_.find(duration.last);
            if (first == anchors_.end() || last == anchors_.end() ||
                std::max(first->second, last->second) >= diagram_.events.size()) {
                fail_at(duration.line);
            }
            const auto [low, high] = std::minmax(first->second, last->second);
            diagram_.durations.push_back({low, high, std::move(duration.text)});
        }
    }

    // --- participants ------------------------------------------------------

    // By the numbers after "order", and without those that "hide unlinked" is about.
    void sort_participants()
    {
        const bool is_sorted = std::ranges::all_of(orders_, [](int order) { return order == 0; });
        if (is_sorted && !hides_unlinked_) {
            return;
        }
        std::vector<bool> is_shown(diagram_.participants.size(), !hides_unlinked_);
        for (const SequenceEvent& event : diagram_.events) {
            for (const int index : {event.from, event.to}) {
                if (event.kind == Kind::message && index >= 0) {
                    is_shown[static_cast<std::size_t>(index)] = true;
                }
            }
        }
        if (std::ranges::find(is_shown, true) == is_shown.end()) {
            return;
        }
        std::vector<std::size_t> sorted(diagram_.participants.size());
        std::iota(sorted.begin(), sorted.end(), std::size_t{0});
        std::ranges::stable_sort(sorted, {}, [this](std::size_t index) { return orders_[index]; });
        std::vector<int> places(sorted.size());  // hidden ones have that of the next one
        std::vector<Participant> participants;
        for (const std::size_t index : sorted) {
            places[index] = static_cast<int>(participants.size());
            if (is_shown[index]) {
                participants.push_back(std::move(diagram_.participants[index]));
            }
        }
        const int last = static_cast<int>(participants.size()) - 1;
        diagram_.participants = std::move(participants);
        const auto place_of = [&](int index) { return index < 0 ? index : std::min(places[static_cast<std::size_t>(index)], last); };
        for (SequenceEvent& event : diagram_.events) {
            const bool is_across = event.kind == Kind::note || event.kind == Kind::reference;
            const auto [from, to] = std::pair{place_of(event.from), place_of(event.to)};
            event.from = is_across ? std::min(from, to) : from;
            event.to = is_across ? std::max(from, to) : to;
        }
        for (ParticipantBox& box : diagram_.boxes) {
            const auto first = places.begin() + box.first;
            const auto [low, high] = std::ranges::minmax(std::ranges::subrange(first, places.begin() + box.last + 1));
            box.first = std::min(low, last);
            box.last = std::min(high, last);
        }
    }

    [[nodiscard]] int participant(std::wstring_view name, const Line& line)
    {
        const std::wstring key{trimmed(name)};
        if (key.empty() || key.find(L"()") != std::wstring::npos) {
            fail_at(line);
        }
        const auto [found, is_new] = indexes_.try_emplace(key, static_cast<int>(diagram_.participants.size()));
        if (is_new) {
            if (diagram_.participants.size() >= DiagramLimits::participants) {
                fail_too_large();
            }
            diagram_.participants.push_back(Participant{.name = key, .label = label(key)});
            orders_.push_back(0);
        }
        return found->second;
    }

    // A name or a quoted name. Empty if there is none.
    [[nodiscard]] static std::wstring_view take_participant_name(Cursor& cursor) noexcept
    {
        cursor.skip_space();
        const auto quoted = cursor.take_quoted();
        const auto name = quoted ? *quoted : cursor.take_name();
        cursor.skip_space();
        return name;
    }

    // A PlantUML participant can have the name of a statement, such as "end -> A".
    [[nodiscard]] bool is_message(const Cursor& cursor) const noexcept
    {
        const wchar_t next = cursor.peek();
        return next == L'-' || next == L'<' || (is_mermaid() && next == L':') || (!is_mermaid() && (next == L'o' || next == L'x') && (cursor.peek(1) == L'-' || cursor.peek(1) == L'<'));
    }

    [[nodiscard]] bool read_participant(Cursor& cursor, const Line& line)
    {
        const std::size_t start = cursor.position();
        const bool is_created = cursor.take_word(L"create");
        const auto kind = std::ranges::find_if(participant_kinds, [&](const KindName& known) {
            return (!is_mermaid() || known.kind == ParticipantKind::actor || known.name == L"participant") &&
                   cursor.take_word(known.name);
        });
        if ((kind == participant_kinds.end() && !is_created) || is_message(cursor)) {
            cursor.move_to(start);
            return false;
        }
        const int index = is_mermaid() ? read_mermaid_name(cursor, line) : read_plantuml_name(cursor, line);
        if (kind != participant_kinds.end() && kind->kind != ParticipantKind::box) {
            diagram_.participants[static_cast<std::size_t>(index)].kind = kind->kind;
        }
        if (is_created) {
            add(SequenceEvent{.kind = Kind::create, .from = index});
        }
        return true;
    }

    [[nodiscard]] int read_mermaid_name(Cursor& cursor, const Line& line)
    {
        auto text = cursor.rest();
        std::wstring_view shown;
        if (const auto as = text.find(L" as "); as != std::wstring_view::npos) {
            shown = trimmed(text.substr(as + 4));
            text = text.substr(0, as);
        }
        std::wstring_view settings;
        if (const auto at = text.find(L"@{"); at != std::wstring_view::npos) {
            settings = text.substr(at);
            text = text.substr(0, at);
        }
        const int index = participant(text, line);
        Participant& found = diagram_.participants[static_cast<std::size_t>(index)];
        if (!shown.empty()) {
            found.label = label(shown);
        }
        for (const KindName& known : participant_kinds) {
            if (settings.find(known.name) != std::wstring_view::npos) {
                found.kind = known.kind;
            }
        }
        return index;
    }

    // NAME, "text" as NAME, NAME as "text", then <<stereotype>> and #color.
    [[nodiscard]] int read_plantuml_name(Cursor& cursor, const Line& line)
    {
        const bool is_quoted = cursor.peek() == L'"';
        const auto first = take_participant_name(cursor);
        std::wstring_view name = first;
        std::wstring_view shown = first;
        if (cursor.take_word(L"as")) {
            const bool shows_second = cursor.peek() == L'"' && !is_quoted;
            const auto second = take_participant_name(cursor);
            (shows_second ? shown : name) = second;
        }
        std::wstring stereotype;
        if (cursor.take(L"<<")) {
            const auto text = cursor.take_until(L">>");
            if (!text) {
                fail_at(line);
            }
            if (!text->starts_with(L'(')) {
                stereotype = L"\xAB" + label(*text) + L"\xBB\n";
            }
            cursor.skip_space();
        }
        std::optional<int> order;
        for (;;) {
            cursor.skip_space();
            if (cursor.peek() == L'#') {
                cursor.advance(std::min(cursor.rest().find(L' '), cursor.rest().size()));
            } else if (cursor.take_word(L"order")) {
                order = take_number(cursor);
                if (!order) {
                    fail_at(line);
                }
            } else {
                break;
            }
        }
        const bool has_lines = cursor.take(L"[");  // up to a line with the other bracket
        if (!cursor.done()) {
            fail_at(line);
        }
        const std::wstring text = has_lines ? label(heading_lines(lines_.take_block(line, std::array<std::wstring_view, 1>{L"]"})))
                                            : label(shown);
        const int index = participant(name, line);
        diagram_.participants[static_cast<std::size_t>(index)].label = stereotype + text;
        orders_[static_cast<std::size_t>(index)] = order.value_or(0);
        return index;
    }

    // Without the marks of headings ("=Name") and lines ("----").
    [[nodiscard]] static std::wstring heading_lines(std::wstring_view text)
    {
        std::wstring result;
        while (!text.empty()) {
            const auto end = std::min(text.find(L'\n'), text.size());
            auto line = trimmed(text.substr(0, end));
            text.remove_prefix(std::min(end + 1, text.size()));
            line.remove_prefix(std::min(line.find_first_not_of(L'='), line.size()));
            if (line.find_first_not_of(L"-._") != std::wstring_view::npos) {
                result += (result.empty() ? L"" : L"\n") + std::wstring{trimmed(line)};
            }
        }
        return result;
    }

    // --- groups and boxes --------------------------------------------------

    [[nodiscard]] bool read_group(Cursor& cursor, const Line& line)
    {
        constexpr auto plantuml = std::to_array<std::wstring_view>({L"alt", L"opt", L"loop", L"par", L"break", L"critical", L"group"});
        constexpr auto mermaid = std::to_array<std::wstring_view>({L"alt", L"opt", L"loop", L"par", L"break", L"critical", L"rect"});
        const std::size_t start = cursor.position();
        for (const std::wstring_view word : is_mermaid() ? mermaid : plantuml) {
            if (!cursor.take_word(word)) {
                continue;
            }
            if (is_message(cursor)) {
                break;
            }
            if (groups_.size() >= DiagramLimits::depth) {
                fail_too_large();
            }
            groups_.push_back(Group{line.number});
            std::wstring text = word == L"rect" ? std::wstring{} : label(cursor.rest());
            std::wstring keyword{word};
            if (word == L"group") {  // has its text as the name
                keyword = std::exchange(text, {});
            }
            add(SequenceEvent{.kind = Kind::begin_group, .text = std::move(text), .keyword = std::move(keyword)});
            return true;
        }
        cursor.move_to(start);
        for (const std::wstring_view word : {L"else", L"and", L"option"}) {
            if ((word == L"else" || is_mermaid()) && cursor.take_word(word) && !is_message(cursor)) {
                if (groups_.empty()) {
                    fail_at(line);
                }
                add(SequenceEvent{.kind = Kind::next_part, .text = label(cursor.rest())});
                return true;
            }
            cursor.move_to(start);
        }
        if (cursor.take_word(L"end") && !is_message(cursor)) {
            if (cursor.take_word(L"box") || (is_mermaid() && groups_.empty() && box_open_)) {
                if (!box_open_) {
                    fail_at(line);
                }
                end_box();
                return true;
            }
            if (groups_.empty()) {
                fail_at(line);
            }
            groups_.pop_back();
            add(SequenceEvent{.kind = Kind::end_group});
            return true;
        }
        cursor.move_to(start);
        return false;
    }

    [[nodiscard]] bool read_box(Cursor& cursor)
    {
        const std::size_t start = cursor.position();
        if (cursor.rest() == L"box end" && !is_mermaid() && box_open_) {
            end_box();
            return true;
        }
        if (!cursor.take_word(L"box") || is_message(cursor) || box_open_) {
            cursor.move_to(start);
            return false;
        }
        std::wstring_view text = cursor.rest();
        if (is_mermaid()) {
            text = without_color(text);
        } else if (const auto quoted = cursor.take_quoted()) {
            text = *quoted;
        } else {
            text = text.substr(0, text.find(L'#'));
        }
        box_open_ = true;
        diagram_.boxes.push_back(
            ParticipantBox{.label = label(text), .first = static_cast<int>(diagram_.participants.size())});
        return true;
    }

    void end_box()
    {
        box_open_ = false;
        ParticipantBox& box = diagram_.boxes.back();
        box.last = static_cast<int>(diagram_.participants.size()) - 1;
        if (box.last < box.first) {
            diagram_.boxes.pop_back();
        }
    }

    [[nodiscard]] static std::wstring_view without_color(std::wstring_view text)
    {
        const auto bracket = text.find(L')');
        const bool is_function = text.starts_with(L"rgb") || text.starts_with(L"hsl");
        const auto end = is_function && bracket != std::wstring_view::npos ? bracket + 1 : std::min(text.find(L' '), text.size());
        const auto color = text.substr(0, end);
        const bool is_color = color == L"transparent" || (color.size() <= max_color_length && parse_css_color(color));
        return is_color ? trimmed(text.substr(end)) : text;
    }

    // --- other statements --------------------------------------------------

    [[nodiscard]] bool read_lifeline(Cursor& cursor, const Line& line)
    {
        const std::size_t start = cursor.position();
        struct Word {
            std::wstring_view name;
            Kind kind;
        };
        constexpr auto words = std::to_array<Word>(
            {{L"activate", Kind::activate}, {L"deactivate", Kind::deactivate}, {L"destroy", Kind::destroy}});
        for (const Word& word : words) {
            if (cursor.take_word(word.name) && !is_message(cursor)) {
                const auto name = is_mermaid() ? cursor.rest() : take_participant_name(cursor);
                const int index = participant(name, line);
                if (word.kind == Kind::activate) {
                    activate(index);
                } else if (word.kind == Kind::destroy && is_mermaid()) {
                    if (std::ranges::find(ending_, index) == ending_.end()) {
                        ending_.push_back(index);  // the next message is its last one
                    }
                } else {
                    end_activation(index, word.kind);
                }
                return true;
            }
            cursor.move_to(start);
        }
        if (is_mermaid()) {
            const bool is_link = (cursor.take_word(L"links") || cursor.take_word(L"link")) && !is_message(cursor);
            cursor.move_to(is_link ? cursor.position() : start);
            return is_link;
        }
        if (cursor.take_word(L"autoactivate")) {
            is_automatic_ = cursor.take_word(L"on");
            return true;
        }
        if (cursor.take_word(L"return") && !is_message(cursor)) {
            if (active_.empty()) {
                fail_at(line);
            }
            const Activation active = active_.back();
            add_message(SequenceEvent{.from = active.participant, .to = active.caller, .text = label(cursor.rest()),
                                      .line = LineStyle::dashed});
            end_activation(active.participant, Kind::deactivate);
            return true;
        }
        cursor.move_to(start);
        if (equals_ignore_case(cursor.rest(), L"hide unlinked")) {
            hides_unlinked_ = true;
            return true;
        }
        // NAME++ and NAME-- on lines of their own
        const auto name = take_participant_name(cursor);
        if (!name.empty() && (cursor.rest() == L"++" || cursor.rest() == L"--")) {
            const int index = participant(name, line);
            if (cursor.peek() == L'+') {
                activate(index);
            } else {
                end_activation(index, Kind::deactivate);
            }
            return true;
        }
        cursor.move_to(start);
        return false;
    }

    [[nodiscard]] bool read_note(Cursor& cursor, const Line& line)
    {
        const std::size_t start = cursor.position();
        SequenceEvent event{.kind = Kind::note};
        if (!is_mermaid() && cursor.take_word(L"ref")) {
            event.kind = Kind::reference;
        } else if (!cursor.take_word(L"note") && (is_mermaid() || !(cursor.take_word(L"rnote") || cursor.take_word(L"hnote")))) {
            return false;
        }
        if (is_message(cursor)) {
            cursor.move_to(start);
            return false;
        }
        event.side = cursor.take_word(L"left") ? Side::left : cursor.take_word(L"right") ? Side::right : Side::over;
        const bool is_across = !is_mermaid() && event.kind == Kind::note && event.side == Side::over && cursor.take_word(L"across");
        if (event.side == Side::over && !is_across && !cursor.take_word(L"over")) {
            fail_at(line);
        }
        if (event.kind == Kind::reference && event.side != Side::over) {
            fail_at(line);
        }
        if (is_across) {
            event.from = left_edge;  // until all participants are known
            event.to = right_edge;
        } else {
            read_note_place(cursor, event, line);
        }
        if (cursor.peek() == L'#' && !is_mermaid()) {
            cursor.advance(std::min(cursor.rest().find_first_of(L" :"), cursor.rest().size()));
            cursor.skip_space();
        }
        if (cursor.take(L":")) {
            event.text = label(cursor.rest());
        } else if (cursor.done() && !is_mermaid()) {
            constexpr auto ends = std::to_array<std::wstring_view>(
                {L"end note", L"endnote", L"end rnote", L"endrnote", L"end hnote", L"endhnote", L"end ref", L"endref"});
            event.text = label(lines_.take_block(line, ends));
        } else {
            fail_at(line);
        }
        add(std::move(event));
        return true;
    }

    void read_note_place(Cursor& cursor, SequenceEvent& event, const Line& line)
    {
        const wchar_t next_sign = cursor.peek();  // "of" can be missing
        const bool has_name = event.side == Side::over || cursor.take_word(L"of") ||
                              (!is_mermaid() && !cursor.done() && next_sign != L':' && next_sign != L'#');
        if (!has_name) {  // beside the last message
            if (is_mermaid() || !last_message_) {
                fail_at(line);
            }
            const SequenceEvent& message = diagram_.events[*last_message_];
            const auto [low, high] = std::minmax(message.from, message.to);
            event.from = low < 0 ? high : event.side == Side::left ? low : high;
            event.to = event.from;
            return;
        }
        const auto next = [&] {
            const auto text = cursor.rest();
            if (!is_mermaid()) {
                return participant(take_participant_name(cursor), line);
            }
            const auto end = std::min(text.find_first_of(L",:"), text.size());
            cursor.advance(end);
            return participant(text.substr(0, end), line);
        };
        event.from = next();
        event.to = event.from;
        while (event.side == Side::over && cursor.take(L",")) {
            const int other = next();
            event.from = std::min(event.from, other);
            event.to = std::max(event.to, other);
        }
    }

    [[nodiscard]] bool read_separator(Cursor& cursor)
    {
        const auto text = cursor.rest();
        if (is_mermaid()) {
            return false;
        }
        if (text.starts_with(L"==") && text.ends_with(L"==") && text.size() >= 4) {
            const auto first = text.find_first_not_of(L'=');
            const auto last = text.find_last_not_of(L'=');
            const auto name = first == std::wstring_view::npos ? std::wstring_view{} : text.substr(first, last + 1 - first);
            add(SequenceEvent{.kind = Kind::divider, .text = label(name)});
            return true;
        }
        if (text.starts_with(L"...")) {
            const auto name = text.size() >= 6 && text.ends_with(L"...") ? text.substr(3, text.size() - 6) : std::wstring_view{};
            add(SequenceEvent{.kind = Kind::delay, .text = label(name)});
            return true;
        }
        return (text.starts_with(L"||") && text.ends_with(L"||") && text.size() >= 3) || text == L"newpage";  // only space
    }

    [[nodiscard]] bool read_number(Cursor& cursor, const Line& line)
    {
        const std::size_t start = cursor.position();
        if (!cursor.take_word(L"autonumber") || is_message(cursor)) {
            cursor.move_to(start);
            return false;
        }
        if (cursor.take_word(L"stop") || cursor.take_word(L"off")) {
            is_numbered_ = false;
            return true;
        }
        const bool goes_on = cursor.take_word(L"resume");
        is_numbered_ = true;
        number_prefix_.clear();
        auto first = take_number(cursor);
        while (first && cursor.take(L".")) {  // 1.1: only the last one is counted
            if (number_prefix_.size() > 20) {
                fail_at(line);
            }
            number_prefix_ += std::to_wstring(*first) + L".";
            first = take_number(cursor);
        }
        const auto second = take_number(cursor);
        if (!goes_on) {
            number_ = first.value_or(1);
            step_ = second.value_or(1);
        } else {
            step_ = first.value_or(step_);
        }
        if (cursor.peek() == L'"') {  // how it looks
            static_cast<void>(cursor.take_quoted());
        }
        if (!cursor.done()) {
            fail_at(line);
        }
        return true;
    }

    [[nodiscard]] static std::optional<int> take_number(Cursor& cursor) noexcept
    {
        int value = 0;
        std::size_t digits = 0;
        for (; cursor.peek() >= L'0' && cursor.peek() <= L'9' && digits < 6; ++digits) {
            value = value * 10 + (cursor.peek() - L'0');
            cursor.advance();
        }
        cursor.skip_space();
        return digits > 0 ? std::optional{value} : std::nullopt;
    }

    // --- messages ----------------------------------------------------------

    void read_mermaid_message(std::wstring_view text, const Line& line)
    {
        const auto colon = std::min(text.find(L':'), text.size());
        const auto head = text.substr(0, colon);
        for (std::size_t i = 1; i < head.size(); ++i) {
            const auto found = std::ranges::find_if(
                mermaid_arrows, [&](const MermaidArrow& known) { return head.substr(i).starts_with(known.text); });
            if (found == mermaid_arrows.end()) {
                continue;
            }
            auto target = trimmed(head.substr(i + found->text.size()));
            const bool starts = target.starts_with(L'+');
            const bool ends = target.starts_with(L'-');
            target.remove_prefix(starts || ends ? 1 : 0);
            const int from = participant(head.substr(0, i), line);
            const int to = participant(target, line);
            add_message(SequenceEvent{.from = from, .to = to,
                                      .text = label(colon < text.size() ? text.substr(colon + 1) : std::wstring_view{}),
                                      .line = found->arrow.line, .start = found->arrow.start, .end = found->arrow.end});
            if (starts) {
                activate(to);
            } else if (ends) {
                end_activation(from, Kind::deactivate);
            }
            for (const int index : {from, to}) {
                if (std::erase(ending_, index) > 0) {
                    end_activation(index, Kind::destroy);
                }
            }
            return;
        }
        fail_at(line);
    }

    void read_plantuml_message(std::wstring_view text, const Line& line)
    {
        Cursor cursor{text};
        const auto end_of = [&](bool is_left) {
            cursor.skip_space();
            if (cursor.take(is_left ? L"[" : L"]") || cursor.take(L"?")) {
                return is_left ? left_edge : right_edge;
            }
            const auto name = take_participant_name(cursor);
            if (name.empty()) {
                fail_at(line);
            }
            if (cursor.peek() == L'(') {
                fail_at(line);
            }
            return participant(name, line);
        };
        int from = end_of(true);
        Arrow arrow = read_arrow(cursor, line);
        cursor.skip_space();
        if (arrow.line == LineStyle::hidden && cursor.done()) {
            return;  // only space
        }
        int to = end_of(false);
        const bool is_back = arrow.start != ArrowHead::none && arrow.end == ArrowHead::none;
        if (is_back) {  // "A <- B"
            std::swap(from, to);
            std::swap(arrow.start, arrow.end);
        }
        if (from < 0 && to < 0) {
            fail_at(line);
        }
        cursor.skip_space();
        bool starts = false;
        bool ends = false;
        bool destroys = false;
        for (;;) {
            if (cursor.take(L"++")) {
                starts = true;
            } else if (cursor.take(L"--")) {
                ends = true;
            } else if (cursor.take(L"**")) {
                if (to >= 0) {
                    add(SequenceEvent{.kind = Kind::create, .from = to});
                }
            } else if (cursor.take(L"!!")) {
                destroys = true;
            } else {
                break;
            }
            cursor.skip_space();
        }
        if (cursor.peek() == L'#') {
            cursor.advance(std::min(cursor.rest().find_first_of(L" :"), cursor.rest().size()));
            cursor.skip_space();
        }
        if (!cursor.done() && !cursor.take(L":")) {
            fail_at(line);
        }
        const bool is_call = is_automatic_ && arrow.line == LineStyle::solid && from != to;
        add_message(SequenceEvent{.from = from, .to = to, .text = label(cursor.rest()), .line = arrow.line,
                                  .start = arrow.start, .end = arrow.end});
        if (ends && from >= 0) {
            end_activation(from, Kind::deactivate);
        }
        if ((starts || is_call) && to >= 0) {
            activate(to);
        }
        if (destroys && to >= 0) {
            end_activation(to, Kind::destroy);
        }
    }

    // "->", "-->>", "<-", "-[#red]>", "->x", "-\" and so on.
    [[nodiscard]] static Arrow read_arrow(Cursor& cursor, const Line& line)
    {
        Arrow arrow;
        if ((cursor.peek() == L'x' || cursor.peek() == L'o') && (cursor.peek(1) == L'<' || cursor.peek(1) == L'-')) {
            arrow.start = cursor.peek() == L'x' ? ArrowHead::cross : ArrowHead::none;
            cursor.advance();
        }
        const bool is_cross = arrow.start == ArrowHead::cross;
        if (cursor.take(L"<<") || cursor.take(L"//") || cursor.take(L"\\\\")) {
            arrow.start = ArrowHead::open;
        } else if (cursor.take(L"<") || cursor.take(L"/") || cursor.take(L"\\")) {
            arrow.start = ArrowHead::filled;
        }
        arrow.start = is_cross ? ArrowHead::cross : arrow.start;

        std::size_t dashes = cursor.count(L'-');
        if (cursor.take(L"[")) {
            const auto style = cursor.take_until(L"]");
            if (!style) {
                fail_at(line);
            }
            arrow.line = style->find(L"hidden") != std::wstring_view::npos ? LineStyle::hidden : LineStyle::solid;
            dashes += cursor.count(L'-');
        }
        if (dashes == 0) {
            fail_at(line);
        }
        if (dashes > 1 && arrow.line == LineStyle::solid) {
            arrow.line = LineStyle::dashed;
        }
        if (cursor.take(L">>") || cursor.take(L"//") || cursor.take(L"\\\\")) {
            arrow.end = ArrowHead::open;
        } else if (cursor.take(L">") || cursor.take(L"/") || cursor.take(L"\\")) {
            arrow.end = ArrowHead::filled;
        }
        const wchar_t mark = cursor.peek();
        if ((mark == L'x' || mark == L'o') && (cursor.peek(1) == L' ' || cursor.peek(1) == L'"' || cursor.peek(1) == L']')) {
            arrow.end = mark == L'x' ? ArrowHead::cross : arrow.end;
            cursor.advance();
        }
        return arrow;
    }

    // --- events ------------------------------------------------------------

    void add(SequenceEvent event)
    {
        if (diagram_.events.size() >= DiagramLimits::events) {
            fail_too_large();
        }
        diagram_.events.push_back(std::move(event));
    }

    void add_message(SequenceEvent event)
    {
        if (is_numbered_) {
            event.text = number_prefix_ + std::to_wstring(number_) + (event.text.empty() ? L"" : L"  ") + event.text;
            number_ += step_;
        }
        last_message_ = diagram_.events.size();
        caller_ = event.from;
        called_ = event.to;
        add(std::move(event));
    }

    struct Activation {
        int participant = 0;
        int caller = 0;
    };

    void activate(int index)
    {
        active_.push_back(Activation{index, called_ == index ? caller_ : left_edge});
        add(SequenceEvent{.kind = Kind::activate, .from = index});
    }

    void end_activation(int index, Kind kind)
    {
        const auto last = std::ranges::find(active_.rbegin(), active_.rend(), index, &Activation::participant);
        if (last != active_.rend()) {
            active_.erase(std::next(last).base());
        }
        add(SequenceEvent{.kind = kind, .from = index});
    }

    DiagramLanguage language_;
    LineReader lines_;
    CommonParts common_;
    SequenceDiagram diagram_;
    std::unordered_map<std::wstring, int> indexes_;  // of participants
    std::vector<int> orders_;                        // of participants, 0 without a number
    struct Group {
        std::size_t line = 0;
    };
    std::vector<Group> groups_;  // that are open
    struct NamedDuration {
        std::wstring first;
        std::wstring last;
        std::wstring text;
        Line line;
    };
    std::vector<NamedDuration> durations_;
    std::unordered_map<std::wstring, std::size_t> anchors_;  // the next event
    std::wstring number_prefix_;
    bool hides_unlinked_ = false;
    std::vector<Activation> active_;
    std::vector<int> ending_;  // participants that are destroyed after their next message
    std::optional<std::size_t> last_message_;  // index of the event
    int caller_ = left_edge;
    int called_ = left_edge;
    std::int64_t number_ = 1;  // cannot overflow: at most 3,000 steps of 6 digits
    int step_ = 1;
    bool is_numbered_ = false;
    bool is_automatic_ = false;
    bool box_open_ = false;
};

}  // namespace

SequenceDiagram read_sequence(DiagramLanguage language, std::span<const Line> lines)
{
    return SequenceReader{language, lines}.run();
}

}  // namespace previewer::detail
