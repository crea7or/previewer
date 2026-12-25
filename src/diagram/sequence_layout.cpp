// Places participants from left to right and events from top to bottom.

#include "diagram/drawing_parts.h"

#include <algorithm>
#include <cmath>
#include <iterator>
#include <limits>
#include <numeric>
#include <utility>

namespace previewer::detail {
namespace {

using Kind = SequenceEvent::Kind;
using Side = SequenceEvent::Side;

constexpr float header_padding_x = 14.0F;
constexpr float header_padding_y = 8.0F;
constexpr float participant_gap = 24.0F;
constexpr float text_gap = 12.0F;  // beside the text of a message
constexpr float event_gap = 14.0F;
constexpr float bar_width = 10.0F;  // of an activation
constexpr float loop_width = 34.0F;  // of a message to oneself
constexpr float loop_height = 18.0F;
constexpr float note_padding = 8.0F;
constexpr float note_distance = 10.0F;  // from the lifeline
constexpr float widest_note = 260.0F;
constexpr float widest_message = 420.0F;
constexpr float frame_padding = 12.0F;
constexpr float outside_length = 60.0F;  // of a message from or to the outside

class SequenceLayout {
public:
    SequenceLayout(const SequenceDiagram& diagram, const MeasureText& measure) : diagram_{diagram}, measure_{measure}
    {
    }

    [[nodiscard]] Drawing run()
    {
        measure_all();
        place_columns();
        const float boxes_top = 0.0F;
        const bool has_box_names = std::ranges::any_of(diagram_.boxes, [](const ParticipantBox& box) { return !box.label.empty(); });
        const float header_top = diagram_.boxes.empty() ? 0.0F : has_box_names ? 30.0F : 10.0F;
        y_ = header_top + header_height_;
        for (std::size_t i = 0; i < columns_.size(); ++i) {
            columns_[i].top = y_;
        }
        place_created();
        for (std::size_t i = 0; i < columns_.size(); ++i) {
            if (!columns_[i].is_created) {
                add_header(i, y_ - columns_[i].size.height);
            }
        }
        y_ += event_gap;
        for (std::size_t i = 0; i < diagram_.events.size(); ++i) {
            add_event(i);
            event_lines_.push_back(last_line_);
        }
        y_ += event_gap;
        finish_lifelines();
        add_boxes(boxes_top);
        add_durations();

        Drawing drawing;
        for (std::vector<DrawingShape>* const layer : {&boxes_, &frames_, &lifelines_, &bars_, &front_}) {
            std::ranges::move(*layer, std::back_inserter(drawing.shapes));
        }
        drawing.labels = std::move(labels_);
        fit(drawing);
        return drawing;
    }

private:
    struct Column {
        DrawingSize size;       // of the header
        DrawingSize text;
        float x = 0.0F;         // of the lifeline
        float top = 0.0F;       // of the lifeline
        std::vector<float> bars;  // where the open activations start
        bool is_created = false;   // by a message
        bool waits = false;        // for that message
        bool is_destroyed = false;
    };
    struct Frame {
        std::size_t event = 0;
        float top = 0.0F;
        float left = 0.0F;
        float right = 0.0F;
        bool is_empty = true;
        std::vector<std::size_t> parts;  // "else" events
        std::vector<float> part_tops;
    };

    [[nodiscard]] Column& column(int index) { return columns_[static_cast<std::size_t>(index)]; }

    // --- widths ------------------------------------------------------------

    void measure_all()
    {
        for (const Participant& participant : diagram_.participants) {
            Column& column = columns_.emplace_back();
            column.text = measure_(participant.label, LabelStyle::strong, 200.0F);
            column.size = {column.text.width + 2.0F * header_padding_x, column.text.height + 2.0F * header_padding_y};
            switch (participant.kind) {
            case ParticipantKind::box: break;
            case ParticipantKind::database:
                column.size.height += 2.0F * cylinder_lid;
                break;
            default: column.size = {std::max(column.text.width, 32.0F), actor_size.height + 4.0F + column.text.height}; break;
            }
            header_height_ = std::max(header_height_, column.size.height);
        }
        texts_.reserve(diagram_.events.size());
        for (const SequenceEvent& event : diagram_.events) {
            const bool is_note = event.kind == Kind::note || event.kind == Kind::reference;
            texts_.push_back(event.text.empty() ? DrawingSize{}
                                                : measure_(event.text, is_small(event.kind) ? LabelStyle::minor : LabelStyle::normal,
                                                           is_note ? widest_note : widest_message));
        }
    }

    [[nodiscard]] static constexpr bool is_small(Kind kind) noexcept
    {
        return kind == Kind::begin_group || kind == Kind::next_part || kind == Kind::delay;
    }

    // Each column is as far to the right as the texts before it need.
    void place_columns()
    {
        struct Distance {
            std::size_t from;
            float length;
        };
        std::vector<std::vector<Distance>> needed(columns_.size());
        const auto need = [&](int from, int to, float length) {
            if (from >= 0 && from < to && to < static_cast<int>(columns_.size())) {
                needed[static_cast<std::size_t>(to)].push_back({static_cast<std::size_t>(from), length});
            }
        };
        for (std::size_t i = 0; i < diagram_.events.size(); ++i) {
            const SequenceEvent& event = diagram_.events[i];
            const float width = texts_[i].width;
            if (event.kind == Kind::message) {
                if (event.from == event.to) {
                    need(event.from, event.from + 1, std::max(width, loop_width) + bar_width + 2.0F * text_gap);
                } else if (event.from >= 0 && event.to >= 0) {
                    need(std::min(event.from, event.to), std::max(event.from, event.to), width + 2.0F * text_gap + bar_width);
                }
            } else if (event.kind == Kind::note || event.kind == Kind::reference) {
                const float full = width + 2.0F * note_padding;
                if (event.side == Side::left) {
                    need(event.from - 1, event.from, full + 2.0F * note_distance);
                } else if (event.side == Side::right) {
                    need(event.from, event.from + 1, full + 2.0F * note_distance);
                } else if (event.from == event.to) {
                    need(event.from - 1, event.from, full / 2.0F + note_distance);
                    need(event.from, event.from + 1, full / 2.0F + note_distance);
                } else {
                    need(event.from, event.to, full - 40.0F);
                }
            }
        }
        for (std::size_t i = 1; i < columns_.size(); ++i) {
            float x = columns_[i - 1].x + (columns_[i - 1].size.width + columns_[i].size.width) / 2.0F + participant_gap;
            for (const Distance& distance : needed[i]) {
                x = std::max(x, columns_[distance.from].x + distance.length);
            }
            columns_[i].x = std::ceil(x);
        }
    }

    // Participants without a message to them after "create" are at the top as the others.
    void place_created()
    {
        std::vector<bool> is_waiting(columns_.size());
        for (const SequenceEvent& event : diagram_.events) {
            if (event.kind == Kind::create) {
                is_waiting[static_cast<std::size_t>(event.from)] = true;
            } else if (event.kind == Kind::message && event.to >= 0 && event.from != event.to &&
                       is_waiting[static_cast<std::size_t>(event.to)]) {
                column(event.to).is_created = true;
            }
        }
    }

    // --- participants ------------------------------------------------------

    void add_header(std::size_t index, float top)
    {
        const Participant& participant = diagram_.participants[index];
        const Column& column = columns_[index];
        const DrawingBox box{column.x - column.size.width / 2.0F, top, column.x + column.size.width / 2.0F,
                             top + column.size.height};
        constexpr auto color = ThemeColor::link;
        float text_top = top + header_padding_y;
        switch (participant.kind) {
        case ParticipantKind::box: front_.push_back(rectangle(box, ThemeColor::code_background, color, 3.0F)); break;
        case ParticipantKind::database:
            add_cylinder(front_, box);
            text_top += 1.5F * cylinder_lid;
            break;
        case ParticipantKind::actor:
            add_actor(front_, {column.x, top});
            text_top = top + actor_size.height + 4.0F;
            break;
        case ParticipantKind::boundary:
        case ParticipantKind::control:
        case ParticipantKind::entity: {
            const DrawingBox circle{column.x - 14.0F, top + 12.0F, column.x + 14.0F, top + 40.0F};
            front_.push_back(ellipse(circle, ThemeColor::code_background, color));
            if (participant.kind == ParticipantKind::boundary) {
                front_.push_back(line({{circle.left - 8.0F, circle.top + 4.0F}, {circle.left - 8.0F, circle.bottom - 4.0F}}, color));
                front_.push_back(line({{circle.left - 8.0F, circle.center().y}, {circle.left, circle.center().y}}, color));
            } else if (participant.kind == ParticipantKind::control) {
                front_.push_back(line({{column.x + 5.0F, circle.top - 5.0F}, {column.x - 2.0F, circle.top},
                                       {column.x + 5.0F, circle.top + 5.0F}}, color));
            } else {
                front_.push_back(line({{circle.left, circle.bottom + 2.0F}, {circle.right, circle.bottom + 2.0F}}, color));
            }
            text_top = top + actor_size.height + 4.0F;
            break;
        }
        }
        labels_.push_back({.text = participant.label,
                           .box = {column.x - column.text.width / 2.0F, text_top, column.x + column.text.width / 2.0F,
                                   text_top + column.text.height},
                           .style = LabelStyle::strong});
    }

    void finish_lifelines()
    {
        const float end = y_;
        for (std::size_t i = 0; i < columns_.size(); ++i) {
            while (!columns_[i].bars.empty()) {
                end_bar(columns_[i], end - event_gap / 2.0F);
            }
            if (!columns_[i].is_destroyed) {
                add_lifeline(columns_[i], end);
                if (diagram_.repeats_participants) {
                    add_header(i, end);
                    y_ = std::max(y_, end + columns_[i].size.height);
                }
            }
        }
    }

    void add_lifeline(const Column& column, float bottom)
    {
        lifelines_.push_back(line({{column.x, column.top}, {column.x, std::max(bottom, column.top)}}, ThemeColor::muted, true));
    }

    void add_boxes(float top)
    {
        for (const ParticipantBox& box : diagram_.boxes) {
            const Column& first = column(box.first);
            const Column& last = column(box.last);
            const float left = first.x - first.size.width / 2.0F - 10.0F;
            const float right = last.x + last.size.width / 2.0F + 10.0F;
            boxes_.push_back(rectangle({left, top, right, y_ + 10.0F}, std::nullopt, ThemeColor::border, 4.0F));
            if (!box.label.empty()) {
                const DrawingSize size = measure_(box.label, LabelStyle::minor, right - left);
                const float x = (left + right - size.width) / 2.0F;
                labels_.push_back({.text = box.label, .box = {x, top + 6.0F, x + size.width, top + 6.0F + size.height},
                                   .style = LabelStyle::minor, .color = ThemeColor::muted});
            }
        }
    }

    // --- events ------------------------------------------------------------

    void add_event(std::size_t index)
    {
        const SequenceEvent& event = diagram_.events[index];
        switch (event.kind) {
        case Kind::message: add_message_in_row(index); break;
        case Kind::note: add_side_note(index); break;
        case Kind::reference: add_reference(index); break;
        case Kind::activate: column(event.from).bars.push_back(std::max(last_line_, column(event.from).top + 4.0F)); break;
        case Kind::deactivate:
            if (!column(event.from).bars.empty()) {
                end_bar(column(event.from), std::max(last_line_, column(event.from).bars.back() + 6.0F));
            }
            break;
        case Kind::create: column(event.from).waits = column(event.from).is_created; break;
        case Kind::destroy: destroy(column(event.from)); break;
        case Kind::begin_group: begin_group(index); break;
        case Kind::next_part:
            if (!groups_.empty()) {
                y_ += 4.0F;
                groups_.back().parts.push_back(index);
                groups_.back().part_tops.push_back(y_);
                y_ += texts_[index].height + event_gap;
            }
            break;
        case Kind::end_group: end_group(); break;
        case Kind::divider: add_divider(index); break;
        case Kind::delay: {
            const DrawingSize size = texts_[index];
            const float middle = (columns_.front().x + columns_.back().x) / 2.0F;
            add_label(index, middle - size.width / 2.0F, y_ + 6.0F, ThemeColor::muted, true, LabelStyle::minor);
            y_ += size.height + 12.0F + event_gap;
            break;
        }
        }
    }

    void add_label(std::size_t index, float left, float top, ThemeColor color, bool covers, LabelStyle style, bool centered = true)
    {
        const SequenceEvent& event = diagram_.events[index];
        if (!event.text.empty()) {
            const DrawingSize size = texts_[index];
            labels_.push_back({.text = event.text, .box = {left, top, left + size.width, top + size.height}, .style = style,
                               .color = color, .centered = centered, .covers = covers});
        }
    }

    // The number of open activations after the ones that belong to this message.
    [[nodiscard]] std::size_t bars_after(int participant, std::size_t message) const
    {
        std::size_t bars = columns_[static_cast<std::size_t>(participant)].bars.size();
        for (std::size_t i = message + 1; i < diagram_.events.size() && diagram_.events[i].kind == Kind::activate; ++i) {
            bars += diagram_.events[i].from == participant ? 1U : 0U;
        }
        return bars;
    }

    // Where a line meets the lifeline or its uppermost bar.
    [[nodiscard]] float edge_of(int participant, std::size_t bars, bool on_right) const noexcept
    {
        const float x = columns_[static_cast<std::size_t>(participant)].x;
        if (bars == 0) {
            return x;
        }
        const float outer = x + static_cast<float>(bars - 1) * bar_width / 2.0F;
        return on_right ? outer + bar_width / 2.0F : x - bar_width / 2.0F;
    }

    // The space between the lifelines that a message uses.
    [[nodiscard]] static std::pair<int, int> span_of(const SequenceEvent& event) noexcept
    {
        constexpr int far_right = static_cast<int>(DiagramLimits::participants);
        const auto place = [](int index) { return index == right_edge ? far_right : index; };
        const int from = place(event.from);
        const int to = place(event.to);
        return {std::min(from, to), from == to ? to + 1 : std::max(from, to)};
    }

    // Parallel messages have the same height if there is room.
    void add_message_in_row(std::size_t index)
    {
        const SequenceEvent& event = diagram_.events[index];
        const auto [low, high] = span_of(event);
        const bool has_room = std::ranges::all_of(row_, [&](const auto& used) { return high <= used.first || used.second <= low; });
        const float bottom = y_;
        if (event.is_parallel && !row_.empty() && has_room && row_end_ == bottom) {
            const float text_height = event.from == event.to ? 0.0F : texts_[index].height + 4.0F;
            y_ = std::max(row_top_, last_line_ - text_height);
        } else {
            row_.clear();
            row_top_ = y_;
        }
        row_.push_back({low, high});
        add_message(index);
        y_ = row_.size() > 1 ? std::max(y_, bottom) : y_;
        row_end_ = y_;
    }

    void add_message(std::size_t index)
    {
        const SequenceEvent& event = diagram_.events[index];
        const DrawingSize text = texts_[index];
        const bool is_dashed = event.line == LineStyle::dashed;
        if (event.from == event.to) {
            const std::size_t bars = columns_[static_cast<std::size_t>(event.from)].bars.size();
            const float left = edge_of(event.from, bars, true);
            const float end = edge_of(event.from, bars_after(event.from, index), true);
            add_label(index, left + 6.0F, y_, ThemeColor::text, true, LabelStyle::normal, false);
            y_ += text.height + 4.0F;
            const DrawingPoint tip{end, y_ + loop_height};
            if (event.line != LineStyle::hidden) {
                front_.push_back(line({{left, y_}, {left + loop_width, y_}, {left + loop_width, tip.y}, tip}, ThemeColor::text, is_dashed));
                add_head(front_, event.end, {left + loop_width, tip.y}, tip, ThemeColor::text);
            }
            extend(left - bar_width, left + std::max(text.width + 6.0F, loop_width));
            last_line_ = tip.y;
            y_ = tip.y + event_gap;
            return;
        }
        const bool to_right = event.from == left_edge || event.to == right_edge ||
                              (event.from >= 0 && event.to >= 0 && event.from < event.to);
        // From or to the outside means all the way, past the other participants.
        const float length = std::max(outside_length, text.width + 2.0F * text_gap);
        const auto outside = [&](int inside) {
            const float x = column(inside).x;
            const bool is_left = event.from == left_edge || event.to == left_edge;
            return is_left ? std::min(columns_.front().x - columns_.front().size.width / 2.0F - 10.0F, x - length)
                           : std::max(columns_.back().x + columns_.back().size.width / 2.0F + 10.0F, x + length);
        };
        float start = event.from >= 0 ? edge_of(event.from, columns_[static_cast<std::size_t>(event.from)].bars.size(), to_right)
                                      : outside(event.to);
        float end = 0.0F;
        Column* created = nullptr;
        if (event.to >= 0) {
            end = edge_of(event.to, bars_after(event.to, index), !to_right);
            if (column(event.to).waits) {
                created = &column(event.to);
                end = created->x + (to_right ? -created->size.width : created->size.width) / 2.0F;
            }
        } else {
            end = outside(event.from);
        }
        if (created != nullptr) {
            y_ += std::max(0.0F, created->size.height / 2.0F - text.height - 4.0F);
        }
        add_label(index, (start + end - text.width) / 2.0F, y_, ThemeColor::text, true, LabelStyle::normal);
        y_ += text.height + 4.0F;
        if (event.line != LineStyle::hidden) {
            front_.push_back(line({{start, y_}, {end, y_}}, ThemeColor::text, is_dashed));
            add_head(front_, event.end, {start, y_}, {end, y_}, ThemeColor::text);
            add_head(front_, event.start, {end, y_}, {start, y_}, ThemeColor::text);
        }
        extend(std::min(start, end) - 4.0F, std::max(start, end) + 4.0F);
        last_line_ = y_;
        if (created != nullptr) {
            created->waits = false;
            created->top = y_ + created->size.height / 2.0F;
            add_header(static_cast<std::size_t>(event.to), y_ - created->size.height / 2.0F);
            extend(created->x - created->size.width / 2.0F, created->x + created->size.width / 2.0F);
            y_ = created->top;
        }
        y_ += event_gap;
    }

    // Right of everything else, with thin lines from the events.
    void add_durations()
    {
        if (diagram_.durations.empty()) {
            return;
        }
        constexpr float lane_gap = 16.0F;
        constexpr float widest = 220.0F;
        float right = columns_.back().x + columns_.back().size.width / 2.0F;
        for (const std::vector<DrawingShape>* const layer : {&boxes_, &frames_, &bars_, &front_}) {
            for (const DrawingShape& shape : *layer) {
                right = std::max(right, shape.box.right);
                for (const DrawingPoint& point : shape.points) {
                    right = std::max(right, point.x);
                }
            }
        }
        for (const DrawingLabel& label : labels_) {
            right = std::max(right, label.box.right);
        }
        std::vector<std::size_t> waiting(diagram_.durations.size());
        std::iota(waiting.begin(), waiting.end(), std::size_t{0});
        std::ranges::stable_sort(waiting, {}, [this](std::size_t index) { return event_lines_[diagram_.durations[index].first]; });
        const float start = right;
        while (!waiting.empty()) {  // those of a lane do not touch each other
            const float x = right + lane_gap;
            float used = std::numeric_limits<float>::lowest();
            std::vector<std::size_t> later;
            for (const std::size_t index : waiting) {
                const SequenceDuration& duration = diagram_.durations[index];
                const float top = event_lines_[duration.first];
                const float bottom = std::max(event_lines_[duration.last], top + 1.0F);
                const DrawingSize text = duration.text.empty() ? DrawingSize{} : measure_(duration.text, LabelStyle::minor, widest);
                const float middle = (top + bottom) / 2.0F;
                const float text_top = middle - text.height / 2.0F;
                if (std::min(top, text_top) < used + 4.0F) {
                    later.push_back(index);
                    continue;
                }
                used = std::max(bottom, text_top + text.height);
                for (const float y : {top, bottom}) {
                    lifelines_.push_back(line({{start, y}, {x + 4.0F, y}}, ThemeColor::border));
                }
                front_.push_back(line({{x, top}, {x, bottom}}, ThemeColor::muted));
                if (bottom - top > 20.0F) {
                    add_head(front_, ArrowHead::filled, {x, bottom}, {x, top}, ThemeColor::muted);
                    add_head(front_, ArrowHead::filled, {x, top}, {x, bottom}, ThemeColor::muted);
                }
                if (!duration.text.empty()) {
                    labels_.push_back({.text = duration.text, .box = {x + 8.0F, text_top, x + 8.0F + text.width, text_top + text.height},
                                       .style = LabelStyle::minor, .color = ThemeColor::muted, .centered = false});
                }
                right = std::max(right, x + 8.0F + text.width);
            }
            waiting = std::move(later);
        }
    }

    void end_bar(Column& column, float bottom)
    {
        const float left = column.x - bar_width / 2.0F + static_cast<float>(column.bars.size() - 1) * bar_width / 2.0F;
        // Inner bars end first but are in front.
        bars_.insert(bars_.begin(), rectangle({left, column.bars.back(), left + bar_width, std::max(bottom, column.bars.back())},
                                              ThemeColor::table_header, ThemeColor::muted));
        column.bars.pop_back();
    }

    void destroy(Column& column)
    {
        if (column.is_destroyed) {
            return;
        }
        while (!column.bars.empty()) {
            end_bar(column, last_line_);
        }
        const float y = std::max(last_line_, column.top + 10.0F);
        for (const float side : {-7.0F, 7.0F}) {
            front_.push_back(line({{column.x - side, y - 7.0F}, {column.x + side, y + 7.0F}}, ThemeColor::caution));
        }
        add_lifeline(column, y);
        column.is_destroyed = true;
    }

    void add_side_note(std::size_t index)
    {
        const SequenceEvent& event = diagram_.events[index];
        const DrawingSize text = texts_[index];
        const float width = text.width + 2.0F * note_padding;
        const Column& first = column(event.from);
        const Column& last = column(event.to);
        const float half_bars = static_cast<float>(first.bars.size() + 1) * bar_width / 2.0F;
        float left = 0.0F;
        float right = 0.0F;
        if (event.side == Side::left) {
            right = first.x - note_distance;
            left = right - width;
        } else if (event.side == Side::right) {
            left = first.x + std::max(note_distance, half_bars + 4.0F);
            right = left + width;
        } else {
            const float middle = (first.x + last.x) / 2.0F;
            const float half = std::max(width, event.from == event.to ? 0.0F : last.x - first.x + 40.0F) / 2.0F;
            left = middle - half;
            right = middle + half;
        }
        const DrawingBox box{left, y_, right, y_ + text.height + 2.0F * note_padding};
        add_note(front_, box);
        add_label(index, (left + right - text.width) / 2.0F, box.top + note_padding, ThemeColor::text, false, LabelStyle::normal);
        extend(left, right);
        y_ = box.bottom + event_gap;
    }

    void add_reference(std::size_t index)
    {
        const SequenceEvent& event = diagram_.events[index];
        const DrawingSize text = texts_[index];
        const float middle = (column(event.from).x + column(event.to).x) / 2.0F;
        const float half = std::max(text.width + 2.0F * note_padding, column(event.to).x - column(event.from).x + 60.0F) / 2.0F;
        const float tag = 20.0F;
        const DrawingBox box{middle - half, y_, middle + half, y_ + tag + text.height + 2.0F * note_padding};
        front_.push_back(rectangle(box, ThemeColor::background, ThemeColor::muted));
        add_tag(front_, box, L"ref");
        add_label(index, middle - text.width / 2.0F, box.top + tag + note_padding / 2.0F, ThemeColor::text, false, LabelStyle::normal);
        extend(box.left, box.right);
        y_ = box.bottom + event_gap;
    }

    // The name in the corner of a frame. Returns its right edge.
    float add_tag(std::vector<DrawingShape>& shapes, const DrawingBox& box, const std::wstring& name)
    {
        const DrawingSize size = measure_(name, LabelStyle::minor, 200.0F);
        const float right = box.left + size.width + 18.0F;
        const float bottom = box.top + size.height + 4.0F;
        shapes.push_back(polygon({{box.left, box.top}, {right, box.top}, {right, bottom - 6.0F}, {right - 6.0F, bottom}, {box.left, bottom}},
                                 ThemeColor::table_header, ThemeColor::muted));
        labels_.push_back({.text = name, .box = {box.left + 7.0F, box.top + 2.0F, box.left + 7.0F + size.width, box.top + 2.0F + size.height},
                           .style = LabelStyle::minor, .color = ThemeColor::keyword});
        return right;
    }

    void add_divider(std::size_t index)
    {
        const DrawingSize text = texts_[index];
        const float left = columns_.front().x - columns_.front().size.width / 2.0F;
        const float right = columns_.back().x + columns_.back().size.width / 2.0F;
        const float height = text.height + 8.0F;
        const float middle = y_ + height / 2.0F;
        front_.push_back(line({{left, middle - 1.5F}, {right, middle - 1.5F}}, ThemeColor::muted));
        front_.push_back(line({{left, middle + 1.5F}, {right, middle + 1.5F}}, ThemeColor::muted));
        if (text.width > 0.0F) {
            const float x = (left + right) / 2.0F;
            front_.push_back(rectangle({x - text.width / 2.0F - 10.0F, y_, x + text.width / 2.0F + 10.0F, y_ + height},
                                       ThemeColor::table_header, ThemeColor::muted));
            add_label(index, x - text.width / 2.0F, y_ + 4.0F, ThemeColor::text, false, LabelStyle::normal);
        }
        y_ += height + event_gap;
    }

    // --- groups ------------------------------------------------------------

    // Everything that is drawn inside of a group makes it wider.
    void extend(float left, float right)
    {
        if (!groups_.empty()) {
            Frame& frame = groups_.back();
            frame.left = frame.is_empty ? left : std::min(frame.left, left);
            frame.right = frame.is_empty ? right : std::max(frame.right, right);
            frame.is_empty = false;
        }
    }

    void begin_group(std::size_t index)
    {
        y_ += 2.0F;
        groups_.push_back(Frame{.event = index, .top = y_});
        y_ += std::max(texts_[index].height, 16.0F) + event_gap + 4.0F;
    }

    void end_group()
    {
        Frame frame = std::move(groups_.back());
        groups_.pop_back();
        if (frame.is_empty) {
            frame.left = columns_.front().x;
            frame.right = columns_.back().x;
        }
        const SequenceEvent& event = diagram_.events[frame.event];
        DrawingBox box{frame.left - frame_padding, frame.top, frame.right + frame_padding, y_};
        const bool is_plain = event.keyword == L"rect";
        if (!is_plain) {
            const float tag = add_tag(front_, box, event.keyword);
            if (!event.text.empty()) {
                add_label(frame.event, tag + 8.0F, box.top + 2.0F, ThemeColor::muted, true, LabelStyle::minor, false);
                box.right = std::max(box.right, tag + texts_[frame.event].width + 16.0F);
            }
        }
        for (std::size_t i = 0; i < frame.parts.size(); ++i) {
            add_label(frame.parts[i], box.left + 8.0F, frame.part_tops[i] + 3.0F, ThemeColor::muted, true, LabelStyle::minor, false);
            box.right = std::max(box.right, box.left + texts_[frame.parts[i]].width + 16.0F);
        }
        for (const float top : frame.part_tops) {
            frames_.push_back(line({{box.left, top}, {box.right, top}}, ThemeColor::muted, true));
        }
        // Outer groups end later but are behind.
        frames_.insert(frames_.begin(), rectangle(box, is_plain ? std::optional{ThemeColor::code_background} : std::nullopt,
                                                  is_plain ? ThemeColor::border : ThemeColor::muted));
        extend(box.left, box.right);
        y_ += event_gap;
    }

    const SequenceDiagram& diagram_;
    const MeasureText& measure_;
    std::vector<Column> columns_;
    std::vector<DrawingSize> texts_;  // of the events
    std::vector<Frame> groups_;
    float header_height_ = 0.0F;
    float y_ = 0.0F;
    float last_line_ = 0.0F;  // of the last message
    std::vector<float> event_lines_;  // the same after each event
    std::vector<std::pair<int, int>> row_;  // spaces that the last message and its parallel ones use
    float row_top_ = 0.0F;
    float row_end_ = 0.0F;

    std::vector<DrawingShape> boxes_;
    std::vector<DrawingShape> frames_;
    std::vector<DrawingShape> lifelines_;
    std::vector<DrawingShape> bars_;
    std::vector<DrawingShape> front_;
    std::vector<DrawingLabel> labels_;
};

}  // namespace

Drawing lay_out(const SequenceDiagram& diagram, const MeasureText& measure)
{
    return SequenceLayout{diagram, measure}.run();
}

}  // namespace previewer::detail
