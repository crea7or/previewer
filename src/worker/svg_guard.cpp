#include "worker/svg_guard.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

namespace previewer {
namespace {

constexpr std::size_t max_nesting = 256;          // lunasvg recurses once per level
constexpr std::size_t max_reference_depth = 64;
constexpr std::uint64_t max_expansion = 200'000;  // elements added by references

[[nodiscard]] constexpr bool is_space(char ch) noexcept
{
    return ch == ' ' || ch == '\t' || ch == '\n' || ch == '\r';
}

// The attributes in which lunasvg looks for "url(#...)".
[[nodiscard]] constexpr bool can_refer(std::string_view attribute) noexcept
{
    constexpr std::array<std::string_view, 8> names{"fill",         "stroke",     "clip-path",  "mask",
                                                    "marker-start", "marker-mid", "marker-end", "style"};
    return std::ranges::find(names, attribute) != names.end();
}

struct Element {
    std::size_t end = 0;  // descendants are the elements between this one and `end`
    std::optional<std::uint64_t> expanded;
    bool in_progress = false;
};

struct Reference {
    std::size_t element = 0;
    std::string_view target;
};

class SvgScanner {
public:
    explicit SvgScanner(std::string_view svg) noexcept : svg_{svg} {}

    [[nodiscard]] bool is_safe()
    {
        if (!read_elements()) {
            return false;
        }
        std::uint64_t added = 0;
        for (const Reference& reference : references_) {
            const auto size = expanded_size(reference.target, 0);
            if (!size || (added += *size) > max_expansion) {
                return false;
            }
        }
        return true;
    }

private:
    // Collects elements, identifiers and references. False if nested too deeply.
    [[nodiscard]] bool read_elements()
    {
        std::vector<std::size_t> open;
        while ((position_ = svg_.find('<', position_)) != std::string_view::npos) {
            if (skip_section("<!--", "-->") || skip_section("<![CDATA[", "]]>") || skip_section("<!", ">") ||
                skip_section("<?", ">")) {
                continue;
            }
            if (svg_.substr(position_).starts_with("</")) {
                skip_section("</", ">");
                if (!open.empty()) {
                    elements_[open.back()].end = elements_.size();
                    open.pop_back();
                }
                continue;
            }
            ++position_;
            open.push_back(elements_.size());
            elements_.push_back(Element{.end = elements_.size() + 1});
            const bool self_closing = read_tag();
            if (suspicious_ || open.size() > max_nesting) {
                return false;
            }
            if (self_closing) {
                open.pop_back();
            }
        }
        for (const std::size_t element : open) {
            elements_[element].end = elements_.size();
        }
        return true;
    }

    bool skip_section(std::string_view start, std::string_view end) noexcept
    {
        if (!svg_.substr(position_).starts_with(start)) {
            return false;
        }
        const auto close = svg_.find(end, position_ + start.size());
        position_ = close == std::string_view::npos ? svg_.size() : close + end.size();
        return true;
    }

    [[nodiscard]] std::string_view read_until(auto is_end) noexcept
    {
        const std::size_t start = position_;
        while (position_ < svg_.size() && !is_end(svg_[position_])) {
            ++position_;
        }
        return svg_.substr(start, position_ - start);
    }

    void skip_spaces() noexcept
    {
        static_cast<void>(read_until([](char ch) { return !is_space(ch); }));
    }

    // Reads a start tag. Returns true if it closes itself.
    [[nodiscard]] bool read_tag()
    {
        const auto name = read_until([](char ch) { return is_space(ch) || ch == '>' || ch == '/'; });
        // Gradients are cheap however often they are used.
        const bool is_gradient = name.ends_with("Gradient");
        while (position_ < svg_.size()) {
            skip_spaces();
            if (position_ >= svg_.size()) {
                break;
            }
            if (svg_[position_] == '>') {
                ++position_;
                return false;
            }
            if (svg_[position_] == '/') {
                ++position_;
                if (position_ < svg_.size() && svg_[position_] == '>') {
                    ++position_;
                    return true;
                }
                continue;
            }
            read_attribute(is_gradient);
        }
        return true;
    }

    void read_attribute(bool is_gradient)
    {
        const auto name = read_until([](char ch) { return is_space(ch) || ch == '=' || ch == '>' || ch == '/'; });
        skip_spaces();
        if (position_ >= svg_.size() || svg_[position_] != '=') {
            position_ += name.empty() && position_ < svg_.size() ? 1U : 0U;
            return;
        }
        ++position_;
        skip_spaces();
        if (position_ >= svg_.size() || (svg_[position_] != '"' && svg_[position_] != '\'')) {
            return;
        }
        const char quote = svg_[position_++];
        const auto value = read_until([quote](char ch) { return ch == quote; });
        position_ = std::min(position_ + 1, svg_.size());

        const std::size_t element = elements_.size() - 1;
        if (name == "id") {
            suspicious_ = suspicious_ || value.find("&#") != std::string_view::npos;
            if (!is_gradient) {
                identifiers_[value].push_back(element);
            }
        } else if (name == "href" || name == "xlink:href") {
            const auto start = value.find_first_not_of(" \t\r\n");
            if (start != std::string_view::npos && !value.substr(start).starts_with("data:")) {
                add_reference(element, value.substr(start), "");
            }
        } else if (can_refer(name)) {
            for (auto rest = value; rest.find("url(") != std::string_view::npos;) {
                rest.remove_prefix(rest.find("url(") + 4);
                rest.remove_prefix(std::min(rest.find_first_not_of(" \t\r\n'\""), rest.size()));
                add_reference(element, rest, " \t\r\n'\")");
            }
        }
    }

    void add_reference(std::size_t element, std::string_view target, std::string_view terminators)
    {
        target = target.substr(0, target.find_first_of(terminators));
        // An escaped name would not match the identifier it means.
        suspicious_ = suspicious_ || target.find("&#") != std::string_view::npos;
        if (target.starts_with('#')) {
            references_.push_back(Reference{element, target.substr(1)});
        }
    }

    // Elements drawn for one use of `target`; nothing if endless or too many.
    [[nodiscard]] std::optional<std::uint64_t> expanded_size(std::string_view target, std::size_t depth)
    {
        const auto found = identifiers_.find(target);
        if (found == identifiers_.end()) {
            return 0;
        }
        if (depth > max_reference_depth) {
            return std::nullopt;
        }
        std::uint64_t largest = 0;
        for (const std::size_t index : found->second) {
            const auto size = expanded_size(index, depth);
            if (!size) {
                return std::nullopt;
            }
            largest = std::max(largest, *size);
        }
        return largest;
    }

    [[nodiscard]] std::optional<std::uint64_t> expanded_size(std::size_t index, std::size_t depth)
    {
        Element& element = elements_[index];
        if (element.expanded) {
            return element.expanded;
        }
        if (element.in_progress) {
            return std::nullopt;  // refers to itself
        }
        element.in_progress = true;
        std::uint64_t size = element.end - index;
        const auto first = std::ranges::lower_bound(references_, index, {}, &Reference::element);
        for (auto reference = first; reference != references_.end() && reference->element < element.end; ++reference) {
            const auto more = expanded_size(reference->target, depth + 1);
            if (!more || (size += *more) > max_expansion) {
                return std::nullopt;
            }
        }
        element.in_progress = false;
        element.expanded = size;
        return size;
    }

    std::string_view svg_;
    std::size_t position_ = 0;
    std::vector<Element> elements_;
    std::vector<Reference> references_;  // in document order
    std::unordered_map<std::string_view, std::vector<std::size_t>> identifiers_;
    bool suspicious_ = false;
};

}  // namespace

bool is_svg_safe_to_render(std::string_view svg)
{
    return SvgScanner{svg}.is_safe();
}

}  // namespace previewer
