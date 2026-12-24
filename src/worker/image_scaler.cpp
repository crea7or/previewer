#include "worker/image_scaler.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <utility>

namespace previewer {
namespace {

constexpr float pixel_art_scale = 2.0F;  // from here on pixels are shown as squares

[[nodiscard]] std::uint32_t average(std::uint32_t a, std::uint32_t b, std::uint32_t c, std::uint32_t d) noexcept
{
    constexpr std::uint32_t mask = 0x00FF00FF;
    constexpr std::uint32_t half = 0x00020002;
    const std::uint32_t low = (((a & mask) + (b & mask) + (c & mask) + (d & mask) + half) >> 2U) & mask;
    const std::uint32_t high = ((((a >> 8U) & mask) + ((b >> 8U) & mask) + ((c >> 8U) & mask) + ((d >> 8U) & mask) + half) >> 2U) & mask;
    return low | (high << 8U);
}

[[nodiscard]] RasterImage half_size(const RasterImage& image)
{
    RasterImage half{.width = std::max(1, (image.width + 1) / 2), .height = std::max(1, (image.height + 1) / 2)};
    half.pixels.resize(static_cast<std::size_t>(half.width) * static_cast<std::size_t>(half.height));
    for (int y = 0; y < half.height; ++y) {
        const std::uint32_t* const top = image.pixels.data() + static_cast<std::size_t>(2 * y) * static_cast<std::size_t>(image.width);
        const std::uint32_t* const bottom = 2 * y + 1 < image.height ? top + image.width : top;
        std::uint32_t* const row = half.pixels.data() + static_cast<std::size_t>(y) * static_cast<std::size_t>(half.width);
        for (int x = 0; x < half.width; ++x) {
            const int left = 2 * x;
            const int right = std::min(left + 1, image.width - 1);
            row[x] = average(top[left], top[right], bottom[left], bottom[right]);
        }
    }
    return half;
}

// The two nearest pixels on one axis, and how much the second one counts, of 256.
struct Neighbours {
    int first = 0;
    int second = 0;
    std::uint32_t weight = 0;
};

[[nodiscard]] Neighbours neighbours(double position, int size, bool smooth) noexcept
{
    if (!smooth) {
        const int nearest = std::clamp(static_cast<int>(std::floor(position)), 0, size - 1);
        return {nearest, nearest, 0};
    }
    const double shifted = std::clamp(position - 0.5, 0.0, static_cast<double>(size - 1));
    const int first = static_cast<int>(shifted);
    return {first, std::min(first + 1, size - 1), static_cast<std::uint32_t>((shifted - first) * 256.0)};
}

[[nodiscard]] std::uint32_t mix(std::uint32_t a, std::uint32_t b, std::uint32_t weight) noexcept
{
    constexpr std::uint32_t mask = 0x00FF00FF;
    const std::uint32_t low = (((a & mask) * (256U - weight) + (b & mask) * weight) >> 8U) & mask;
    const std::uint32_t high = (((a >> 8U) & mask) * (256U - weight) + ((b >> 8U) & mask) * weight) & ~mask;
    return low | high;
}

}  // namespace

ImageScaler::ImageScaler(RasterImage image)
{
    levels_.push_back(std::move(image));
    while (levels_.back().width > 64 || levels_.back().height > 64) {
        levels_.push_back(half_size(levels_.back()));
    }
}

void ImageScaler::draw(std::span<std::uint32_t> target, int width, int height, float scale, float x, float y) const
{
    if (!(scale > 0.0F) || !std::isfinite(scale) || !std::isfinite(x) || !std::isfinite(y)) {
        return;
    }
    // The smallest version that is not smaller than the drawing.
    std::size_t index = 0;
    while (index + 1 < levels_.size() && scale * static_cast<float>(std::size_t{2} << index) <= 1.0F) {
        ++index;
    }
    const RasterImage& level = levels_[index];
    double drawn_width = static_cast<double>(this->width()) * static_cast<double>(scale);
    double drawn_height = static_cast<double>(this->height()) * static_cast<double>(scale);
    // Something thinner than a pixel would fall between two: give it the one it is in.
    const auto widen = [](float& start, double& length) {
        if (length < 1.0) {
            start = static_cast<float>(std::floor(static_cast<double>(start) + length / 2.0));
            length = 1.0;
        }
    };
    widen(x, drawn_width);
    widen(y, drawn_height);
    const auto first_pixel = [](float start, int limit) {
        return static_cast<int>(std::clamp(std::floor(static_cast<double>(start) + 0.5), 0.0, static_cast<double>(limit)));
    };
    const auto last_pixel = [](float start, double length, int limit) {
        return static_cast<int>(
            std::clamp(std::floor(static_cast<double>(start) + length + 0.5), 0.0, static_cast<double>(limit)));
    };
    const int left = first_pixel(x, width);
    const int right = last_pixel(x, drawn_width, width);
    const int top = first_pixel(y, height);
    const int bottom = last_pixel(y, drawn_height, height);
    const bool smooth = scale < pixel_art_scale;
    const bool is_smaller = scale < 1.0F;

    // Two samples per axis when shrinking, so that no pixel of the level is left out.
    const int samples = is_smaller ? 2 : 1;
    const auto sample_axis = [&](int from, int to, float start, double length, int size) {
        std::vector<Neighbours> positions;
        positions.reserve(static_cast<std::size_t>(std::max(0, to - from) * samples));
        for (int i = from; i < to; ++i) {
            for (int sample = 0; sample < samples; ++sample) {
                const double offset = samples == 1 ? 0.5 : 0.25 + 0.5 * sample;
                positions.push_back(neighbours((i + offset - static_cast<double>(start)) * size / length, size, smooth));
            }
        }
        return positions;
    };
    const auto columns = sample_axis(left, right, x, drawn_width, level.width);
    const auto rows = sample_axis(top, bottom, y, drawn_height, level.height);
    const auto sample_at = [&level](const Neighbours& column, const Neighbours& row) {
        const auto pixel_row = [&level](int index_of_row) {
            return level.pixels.data() + static_cast<std::size_t>(index_of_row) * static_cast<std::size_t>(level.width);
        };
        const std::uint32_t* const upper = pixel_row(row.first);
        const std::uint32_t* const lower = pixel_row(row.second);
        return mix(mix(upper[column.first], upper[column.second], column.weight),
                   mix(lower[column.first], lower[column.second], column.weight), row.weight);
    };
    for (int py = top; py < bottom; ++py) {
        std::uint32_t* const out = target.data() + static_cast<std::size_t>(py) * static_cast<std::size_t>(width);
        const auto row = static_cast<std::size_t>(py - top) * static_cast<std::size_t>(samples);
        for (int px = left; px < right; ++px) {
            const auto column = static_cast<std::size_t>(px - left) * static_cast<std::size_t>(samples);
            out[px] = samples == 1 ? sample_at(columns[column], rows[row])
                                   : average(sample_at(columns[column], rows[row]), sample_at(columns[column + 1], rows[row]),
                                             sample_at(columns[column], rows[row + 1]),
                                             sample_at(columns[column + 1], rows[row + 1]));
        }
    }
}

}  // namespace previewer
