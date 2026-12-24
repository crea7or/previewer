#include "worker/image_decoder.h"

#define BCDEC_IMPLEMENTATION
#define BCDEC_STATIC
#define BCDEC_BC4BC5_PRECISE
#include <bcdec.h>

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstring>
#include <optional>
#include <string_view>

namespace previewer {
namespace {

constexpr std::uint32_t max_side = 65'536;
constexpr std::uint64_t max_pixels = 100'000'000;

struct Color {
    std::uint8_t r = 0;
    std::uint8_t g = 0;
    std::uint8_t b = 0;
    std::uint8_t a = 255;
};

[[nodiscard]] constexpr std::uint32_t pack(unsigned r, unsigned g, unsigned b, unsigned a) noexcept
{
    return (a << 24U) | (r << 16U) | (g << 8U) | b;
}

[[nodiscard]] constexpr std::uint32_t premultiplied(Color color) noexcept
{
    const auto scale = [a = unsigned{color.a}](unsigned value) { return (value * a + 127U) / 255U; };
    return pack(scale(color.r), scale(color.g), scale(color.b), color.a);
}

[[nodiscard]] std::uint8_t to_byte(float value) noexcept
{
    return value > 0.0F ? static_cast<std::uint8_t>(std::min(value, 1.0F) * 255.0F + 0.5F) : std::uint8_t{0};
}

// For images that store light, not brightness.
[[nodiscard]] std::uint8_t light_to_byte(float value) noexcept
{
    return value > 0.0F ? to_byte(std::pow(std::min(value, 1.0F), 1.0F / 2.2F)) : std::uint8_t{0};
}

[[nodiscard]] float half_to_float(std::uint16_t half) noexcept
{
    const std::uint32_t sign = (half & 0x8000U) << 16U;
    const std::uint32_t exponent = (half >> 10U) & 31U;
    const std::uint32_t mantissa = half & 1023U;
    if (exponent == 0) {
        const float small_value = static_cast<float>(mantissa) / 16'777'216.0F;  // 2^24
        return sign != 0 ? -small_value : small_value;
    }
    const std::uint32_t wide = exponent == 31 ? 255U : exponent + 112U;
    return std::bit_cast<float>(sign | (wide << 23U) | (mantissa << 13U));
}

// Reads numbers and never passes the end: afterwards ok() is false and all numbers are 0.
class Reader {
public:
    explicit Reader(std::span<const std::byte> bytes) noexcept : rest_{bytes} {}

    [[nodiscard]] bool ok() const noexcept { return ok_; }
    [[nodiscard]] std::span<const std::byte> rest() const noexcept { return rest_; }

    std::span<const std::byte> take(std::uint64_t count) noexcept
    {
        if (count > rest_.size()) {
            ok_ = false;
            rest_ = {};
            return {};
        }
        const auto taken = rest_.first(static_cast<std::size_t>(count));
        rest_ = rest_.subspan(static_cast<std::size_t>(count));
        return taken;
    }
    [[nodiscard]] unsigned u8() noexcept
    {
        const auto byte = take(1);
        return byte.empty() ? 0U : std::to_integer<unsigned>(byte[0]);
    }
    [[nodiscard]] unsigned u16_le() noexcept
    {
        const unsigned low = u8();
        return low | (u8() << 8U);
    }
    [[nodiscard]] std::uint32_t u32_le() noexcept
    {
        const std::uint32_t low = u16_le();
        return low | (std::uint32_t{u16_le()} << 16U);
    }
    [[nodiscard]] unsigned u16_be() noexcept
    {
        const unsigned high = u8();
        return (high << 8U) | u8();
    }
    [[nodiscard]] std::uint32_t u32_be() noexcept
    {
        const std::uint32_t high = u16_be();
        return (high << 16U) | u16_be();
    }
    [[nodiscard]] std::uint64_t u64_be() noexcept
    {
        const std::uint64_t high = u32_be();
        return (high << 32U) | u32_be();
    }

private:
    std::span<const std::byte> rest_;
    bool ok_ = true;
};

[[nodiscard]] bool starts_with(std::span<const std::byte> bytes, std::string_view text) noexcept
{
    return bytes.size() >= text.size() && std::memcmp(bytes.data(), text.data(), text.size()) == 0;
}

// An image of this size with transparent pixels, or an empty one if the size is unusable.
// `available` is the most pixels the data can hold: damaged files must not cost much memory.
[[nodiscard]] RasterImage make_image(std::uint32_t width, std::uint32_t height, std::uint64_t available)
{
    RasterImage image;
    if (width > 0 && height > 0 && width <= max_side && height <= max_side &&
        std::uint64_t{width} * height <= std::min(max_pixels, available)) {
        image.width = static_cast<int>(width);
        image.height = static_cast<int>(height);
        image.pixels.resize(std::size_t{width} * height);
    }
    return image;
}

// --- QOI -------------------------------------------------------------------

[[nodiscard]] RasterImage decode_qoi(std::span<const std::byte> bytes)
{
    Reader reader{bytes};
    reader.take(4);
    const std::uint32_t width = reader.u32_be();
    const std::uint32_t height = reader.u32_be();
    reader.take(2);  // number of channels and colour space
    RasterImage image = make_image(width, height, std::uint64_t{62} * reader.rest().size());
    std::array<Color, 64> seen{};
    seen.fill(Color{0, 0, 0, 0});
    Color color;
    unsigned run = 0;
    for (std::uint32_t& pixel : image.pixels) {
        if (run > 0) {
            --run;
        } else {
            const unsigned tag = reader.u8();
            const unsigned value = tag & 63U;
            if (!reader.ok()) {
                return {};
            }
            if (tag >= 254) {
                color.r = static_cast<std::uint8_t>(reader.u8());
                color.g = static_cast<std::uint8_t>(reader.u8());
                color.b = static_cast<std::uint8_t>(reader.u8());
                color.a = tag == 255 ? static_cast<std::uint8_t>(reader.u8()) : color.a;
            } else if (tag >= 192) {
                run = value;
            } else if (tag >= 128) {
                const unsigned more = reader.u8();
                const unsigned green = value - 32U;
                color.r = static_cast<std::uint8_t>(color.r + green + (more >> 4U) - 8U);
                color.g = static_cast<std::uint8_t>(color.g + green);
                color.b = static_cast<std::uint8_t>(color.b + green + (more & 15U) - 8U);
            } else if (tag >= 64) {
                color.r = static_cast<std::uint8_t>(color.r + (value >> 4U) - 2U);
                color.g = static_cast<std::uint8_t>(color.g + ((value >> 2U) & 3U) - 2U);
                color.b = static_cast<std::uint8_t>(color.b + (value & 3U) - 2U);
            } else {
                color = seen[value];
            }
            if (!reader.ok()) {
                return {};
            }
            seen[(color.r * 3U + color.g * 5U + color.b * 7U + color.a * 11U) % 64U] = color;
        }
        pixel = premultiplied(color);
    }
    return image;
}

// --- TGA -------------------------------------------------------------------

class TgaDecoder {
public:
    explicit TgaDecoder(std::span<const std::byte> bytes) noexcept : reader_{bytes} {}

    [[nodiscard]] RasterImage run()
    {
        const unsigned id_length = reader_.u8();
        const unsigned map_type = reader_.u8();
        const unsigned type = reader_.u8();
        const unsigned map_start = reader_.u16_le();
        const unsigned map_length = reader_.u16_le();
        const unsigned map_bits = reader_.u8();
        reader_.take(4);  // position on the screen
        const unsigned width = reader_.u16_le();
        const unsigned height = reader_.u16_le();
        bits_ = reader_.u8();
        const unsigned descriptor = reader_.u8();
        reader_.take(id_length);

        // The format has no signature, so be strict.
        kind_ = type & 7U;
        const bool compressed = (type & 8U) != 0;
        const bool is_mapped = kind_ == 1 && bits_ == 8 && map_type == 1;
        const bool is_color = kind_ == 2 && (bits_ == 15 || bits_ == 16 || bits_ == 24 || bits_ == 32);
        const bool is_gray = kind_ == 3 && (bits_ == 8 || bits_ == 16);
        if ((type & ~11U) != 0 || map_type > 1 || (!is_mapped && !is_color && !is_gray)) {
            return {};
        }
        if (map_type == 1 && !read_map(map_start, map_length, map_bits)) {
            return {};
        }
        const std::size_t left = reader_.rest().size();
        RasterImage image = make_image(width, height, compressed ? std::uint64_t{128} * left : left);
        std::vector<Color> pixels(image.pixels.size());
        if (image.empty() || !(compressed ? read_packets(pixels) : read_pixels(pixels))) {
            return {};
        }
        // Many programs leave the fourth channel empty.
        const bool has_alpha = (descriptor & 15U) != 0 &&
                               std::ranges::any_of(pixels, [](const Color& color) { return color.a != 0; });
        const bool from_right = (descriptor & 16U) != 0;
        const bool from_top = (descriptor & 32U) != 0;
        for (std::size_t y = 0; y < height; ++y) {
            std::uint32_t* const row = image.pixels.data() + (from_top ? y : height - 1U - y) * width;
            for (std::size_t x = 0; x < width; ++x) {
                Color color = pixels[y * width + x];
                color.a = has_alpha ? color.a : std::uint8_t{255};
                row[from_right ? width - 1U - x : x] = premultiplied(color);
            }
        }
        return image;
    }

private:
    [[nodiscard]] static Color from_15_bits(unsigned value) noexcept
    {
        const auto widen = [](unsigned part) { return static_cast<std::uint8_t>((part & 31U) * 255U / 31U); };
        return Color{widen(value >> 10U), widen(value >> 5U), widen(value),
                     static_cast<std::uint8_t>((value & 0x8000U) != 0 ? 255 : 0)};
    }

    [[nodiscard]] Color read_color(unsigned bits) noexcept
    {
        if (bits <= 16) {
            return from_15_bits(reader_.u16_le());
        }
        Color color;
        color.b = static_cast<std::uint8_t>(reader_.u8());
        color.g = static_cast<std::uint8_t>(reader_.u8());
        color.r = static_cast<std::uint8_t>(reader_.u8());
        color.a = bits == 32 ? static_cast<std::uint8_t>(reader_.u8()) : std::uint8_t{255};
        return color;
    }

    [[nodiscard]] Color read_pixel() noexcept
    {
        if (kind_ == 2) {
            return read_color(bits_);
        }
        const auto value = static_cast<std::uint8_t>(reader_.u8());
        if (kind_ == 1) {
            return value < map_.size() ? map_[value] : Color{};
        }
        return Color{value, value, value, bits_ == 16 ? static_cast<std::uint8_t>(reader_.u8()) : std::uint8_t{255}};
    }

    [[nodiscard]] bool read_map(unsigned start, unsigned length, unsigned bits)
    {
        if (bits != 15 && bits != 16 && bits != 24 && bits != 32) {
            return false;
        }
        map_.resize(std::min<std::size_t>(start, 256));
        for (unsigned i = 0; i < length; ++i) {
            map_.push_back(read_color(bits));
        }
        return reader_.ok();
    }

    [[nodiscard]] bool read_pixels(std::vector<Color>& pixels) noexcept
    {
        if (reader_.rest().size() < pixels.size() * ((bits_ + 7U) / 8U)) {
            return false;
        }
        std::ranges::generate(pixels, [this] { return read_pixel(); });
        return true;
    }

    [[nodiscard]] bool read_packets(std::vector<Color>& pixels) noexcept
    {
        for (std::size_t i = 0; i < pixels.size();) {
            const unsigned packet = reader_.u8();
            const std::size_t count = std::min<std::size_t>((packet & 127U) + 1U, pixels.size() - i);
            const auto target = std::span{pixels}.subspan(i, count);
            if ((packet & 128U) != 0) {
                std::ranges::fill(target, read_pixel());
            } else {
                std::ranges::generate(target, [this] { return read_pixel(); });
            }
            if (!reader_.ok()) {
                return false;
            }
            i += count;
        }
        return true;
    }

    Reader reader_;
    unsigned kind_ = 0;
    unsigned bits_ = 0;
    std::vector<Color> map_;
};

// --- PSD -------------------------------------------------------------------

// Shows the finished picture that Photoshop stores next to the layers.
class PsdDecoder {
public:
    explicit PsdDecoder(std::span<const std::byte> bytes) noexcept : reader_{bytes} {}

    [[nodiscard]] RasterImage run()
    {
        reader_.take(4);
        const unsigned version = reader_.u16_be();
        reader_.take(6);
        channels_ = reader_.u16_be();
        const std::uint32_t height = reader_.u32_be();
        const std::uint32_t width = reader_.u32_be();
        depth_ = reader_.u16_be();
        mode_ = static_cast<Mode>(reader_.u16_be());
        is_large_ = version == 2;
        if ((version != 1 && version != 2) || (depth_ != 1 && depth_ != 8 && depth_ != 16) || !find_channels()) {
            return {};
        }
        const auto palette = reader_.take(reader_.u32_be());
        if (mode_ == Mode::indexed && palette.size() < 768) {
            return {};
        }
        palette_ = palette;
        reader_.take(reader_.u32_be());  // image resources
        read_layer_section();
        // Two packed bytes make 128 values, of one bit in bitmaps.
        RasterImage image = make_image(width, height, std::uint64_t{512} * reader_.rest().size());
        if (!reader_.ok() || image.empty()) {
            return {};
        }
        std::vector<std::vector<std::uint8_t>> planes(needed_);
        if (!read_planes(planes, width, height)) {
            return {};
        }
        for (std::size_t i = 0; i < image.pixels.size(); ++i) {
            image.pixels[i] = pixel_at(planes, i);
        }
        return image;
    }

private:
    enum class Mode : unsigned { bitmap = 0, gray = 1, indexed = 2, rgb = 3, cmyk = 4, duotone = 8 };

    [[nodiscard]] bool find_channels() noexcept
    {
        switch (mode_) {
        case Mode::bitmap: needed_ = 1; return depth_ == 1 && channels_ == 1;
        case Mode::indexed: needed_ = 1; return depth_ == 8 && channels_ >= 1;
        case Mode::gray:
        case Mode::duotone: needed_ = 1; break;
        case Mode::rgb: needed_ = 3; break;
        case Mode::cmyk: needed_ = 4; break;
        default: return false;
        }
        return depth_ != 1 && channels_ >= needed_ && channels_ <= 56;
    }

    [[nodiscard]] std::uint64_t read_length() noexcept { return is_large_ ? reader_.u64_be() : reader_.u32_be(); }

    // A negative number of layers says that the channel after the colours is the transparency.
    void read_layer_section() noexcept
    {
        Reader layers{reader_.take(read_length())};
        layers.take(is_large_ ? 8 : 4);
        const auto count = static_cast<std::int16_t>(layers.u16_be());
        if (layers.ok() && count < 0 && channels_ > needed_ && mode_ != Mode::cmyk) {
            has_alpha_ = true;
            ++needed_;
        }
    }

    [[nodiscard]] bool read_planes(std::vector<std::vector<std::uint8_t>>& planes, std::uint32_t width,
                                   std::uint32_t height)
    {
        const unsigned compression = reader_.u16_be();
        const std::size_t row_bytes = (std::size_t{width} * depth_ + 7U) / 8U;
        if (compression > 1) {
            return false;
        }
        const std::size_t length_bytes = is_large_ ? 4 : 2;
        Reader lengths{compression == 1 ? reader_.take(std::uint64_t{height} * channels_ * length_bytes)
                                        : std::span<const std::byte>{}};
        std::vector<std::uint8_t> row(row_bytes);
        for (auto& plane : planes) {
            plane.reserve(std::size_t{width} * height);
            for (std::uint32_t y = 0; y < height; ++y) {
                if (compression == 1) {
                    unpack(reader_.take(is_large_ ? lengths.u32_be() : lengths.u16_be()), row);
                } else if (const auto source = reader_.take(row_bytes); !source.empty()) {
                    std::memcpy(row.data(), source.data(), row_bytes);
                }
                if (!reader_.ok() || !lengths.ok()) {
                    return false;
                }
                append_row(plane, row, width);
            }
        }
        return true;
    }

    // PackBits. Rows that are too short or too long do no harm.
    static void unpack(std::span<const std::byte> source, std::vector<std::uint8_t>& row) noexcept
    {
        Reader reader{source};
        std::size_t used = 0;
        while (used < row.size() && !reader.rest().empty()) {
            const unsigned control = reader.u8();
            if (control == 128) {
                continue;
            }
            const bool repeats = control > 128;
            const std::size_t count = std::min<std::size_t>(repeats ? 257U - control : control + 1U, row.size() - used);
            const auto value = static_cast<std::uint8_t>(repeats ? reader.u8() : 0U);
            for (std::size_t i = 0; i < count; ++i) {
                row[used++] = repeats ? value : static_cast<std::uint8_t>(reader.u8());
            }
        }
        std::fill(row.begin() + static_cast<std::ptrdiff_t>(used), row.end(), std::uint8_t{0});
    }

    // Keeps the upper 8 bits of each value.
    void append_row(std::vector<std::uint8_t>& plane, const std::vector<std::uint8_t>& row, std::uint32_t width) const
    {
        for (std::size_t x = 0; x < width; ++x) {
            switch (depth_) {
            case 1: plane.push_back((row[x / 8U] >> (7U - x % 8U) & 1U) != 0 ? std::uint8_t{0} : std::uint8_t{255}); break;
            case 16: plane.push_back(row[x * 2U]); break;
            default: plane.push_back(row[x]); break;
            }
        }
    }

    [[nodiscard]] std::uint32_t pixel_at(const std::vector<std::vector<std::uint8_t>>& planes, std::size_t i) const
    {
        const unsigned first = planes[0][i];
        const unsigned alpha = has_alpha_ ? planes.back()[i] : 255U;
        // The colours are mixed with white where the picture is transparent. Take the white out.
        const auto part = [alpha](unsigned value) {
            const unsigned white = 255U - alpha;
            return value > white ? value - white : 0U;
        };
        switch (mode_) {
        case Mode::rgb: return pack(part(first), part(planes[1][i]), part(planes[2][i]), alpha);
        case Mode::cmyk: {
            const unsigned black = planes[3][i];  // all stored inverted
            return pack(first * black / 255U, planes[1][i] * black / 255U, planes[2][i] * black / 255U, 255U);
        }
        case Mode::indexed: {
            const auto entry = [&](std::size_t channel) {
                return std::to_integer<unsigned>(palette_[channel * 256U + first]);
            };
            return pack(entry(0), entry(1), entry(2), 255U);
        }
        default: return pack(part(first), part(first), part(first), alpha);
        }
    }

    Reader reader_;
    bool is_large_ = false;  // PSB
    unsigned channels_ = 0;
    unsigned depth_ = 0;
    Mode mode_ = Mode::rgb;
    unsigned needed_ = 0;  // channels to read
    bool has_alpha_ = false;
    std::span<const std::byte> palette_;
};

// --- DDS -------------------------------------------------------------------

[[nodiscard]] constexpr std::uint32_t four_cc(const char (&text)[5]) noexcept
{
    return static_cast<std::uint32_t>(static_cast<unsigned char>(text[0])) |
           static_cast<std::uint32_t>(static_cast<unsigned char>(text[1])) << 8U |
           static_cast<std::uint32_t>(static_cast<unsigned char>(text[2])) << 16U |
           static_cast<std::uint32_t>(static_cast<unsigned char>(text[3])) << 24U;
}

// Shows the largest level of the first texture in the file.
class DdsDecoder {
public:
    explicit DdsDecoder(std::span<const std::byte> bytes) noexcept : reader_{bytes} {}

    [[nodiscard]] RasterImage run()
    {
        reader_.take(8);  // signature, header size
        const std::uint32_t header_flags = reader_.u32_le();
        const std::uint32_t height = reader_.u32_le();
        const std::uint32_t width = reader_.u32_le();
        const std::uint32_t pitch = reader_.u32_le();
        constexpr std::uint32_t pitch_flag = 8;
        pitch_ = (header_flags & pitch_flag) != 0 ? pitch : 0;
        reader_.take(56);
        const std::uint32_t flags = reader_.u32_le();
        const std::uint32_t code = reader_.u32_le();
        Masks masks;
        masks.bits = reader_.u32_le();
        for (std::uint32_t& mask : masks.masks) {
            mask = reader_.u32_le();
        }
        reader_.take(20);

        constexpr std::uint32_t alpha_flag = 1;
        constexpr std::uint32_t alpha_only_flag = 2;
        constexpr std::uint32_t code_flag = 4;
        constexpr std::uint32_t luminance_flag = 0x20000;
        if ((flags & code_flag) != 0) {
            const auto format = code == four_cc("DX10") ? format_from_header() : format_from_code(code);
            return format ? decode(*format, width, height) : RasterImage{};
        }
        if ((flags & (alpha_flag | alpha_only_flag)) == 0) {
            masks.masks[3] = 0;
        }
        if ((flags & luminance_flag) != 0) {
            masks.masks[1] = masks.masks[2] = masks.masks[0];
        }
        return decode_masks(masks, width, height);
    }

private:
    enum class Alpha { straight, premultiplied, opaque };
    enum class Block { bc1, bc2, bc3, bc4, bc4_signed, bc5, bc5_signed, bc6, bc6_signed, bc7, half4, float4, unorm4 };
    struct Masks {
        std::uint32_t bits = 0;
        std::array<std::uint32_t, 4> masks{};  // red, green, blue, alpha
    };
    struct Format {
        std::optional<Block> block;
        Masks masks;  // if there is no block
    };
    using Tile = std::array<Color, 16>;

    [[nodiscard]] std::uint32_t to_pixel(Color color) const noexcept
    {
        switch (alpha_) {
        case Alpha::premultiplied:
            return pack(std::min(color.r, color.a), std::min(color.g, color.a), std::min(color.b, color.a), color.a);
        case Alpha::opaque: return pack(color.r, color.g, color.b, 255U);
        default: return premultiplied(color);
        }
    }

    [[nodiscard]] std::optional<Format> format_from_code(std::uint32_t code) noexcept
    {
        if (code == four_cc("DXT2") || code == four_cc("DXT4")) {
            alpha_ = Alpha::premultiplied;
        }
        switch (code) {
        case four_cc("DXT1"): return Format{Block::bc1, {}};
        case four_cc("DXT2"):
        case four_cc("DXT3"): return Format{Block::bc2, {}};
        case four_cc("DXT4"):
        case four_cc("DXT5"): return Format{Block::bc3, {}};
        case four_cc("ATI1"):
        case four_cc("BC4U"): return Format{Block::bc4, {}};
        case four_cc("BC4S"): return Format{Block::bc4_signed, {}};
        case four_cc("ATI2"):
        case four_cc("BC5U"): return Format{Block::bc5, {}};
        case four_cc("BC5S"): return Format{Block::bc5_signed, {}};
        case 36: return Format{Block::unorm4, {}};  // numbers of Direct3D 9 formats
        case 113: return Format{Block::half4, {}};
        case 116: return Format{Block::float4, {}};
        default: return std::nullopt;
        }
    }

    [[nodiscard]] std::optional<Format> format_from_header() noexcept
    {
        const std::uint32_t format = reader_.u32_le();  // DXGI_FORMAT
        reader_.take(12);
        const std::uint32_t alpha_mode = reader_.u32_le() & 7U;
        alpha_ = alpha_mode == 2 ? Alpha::premultiplied : alpha_mode == 3 ? Alpha::opaque : Alpha::straight;
        const auto uses = [](std::uint32_t bits, std::uint32_t r, std::uint32_t g, std::uint32_t b, std::uint32_t a) {
            return Format{std::nullopt, Masks{bits, {r, g, b, a}}};
        };
        switch (format) {
        case 2: return Format{Block::float4, {}};
        case 10: return Format{Block::half4, {}};
        case 11: return Format{Block::unorm4, {}};
        case 24: return uses(32, 0x3FF, 0xFFC00, 0x3FF00000, 0xC0000000);
        case 27:
        case 28:
        case 29: return uses(32, 0xFF, 0xFF00, 0xFF0000, 0xFF000000);
        case 49: return uses(16, 0xFF, 0xFF00, 0, 0);
        case 61: return uses(8, 0xFF, 0xFF, 0xFF, 0);
        case 65: return uses(8, 0, 0, 0, 0xFF);
        case 70:
        case 71:
        case 72: return Format{Block::bc1, {}};
        case 73:
        case 74:
        case 75: return Format{Block::bc2, {}};
        case 76:
        case 77:
        case 78: return Format{Block::bc3, {}};
        case 79:
        case 80: return Format{Block::bc4, {}};
        case 81: return Format{Block::bc4_signed, {}};
        case 82:
        case 83: return Format{Block::bc5, {}};
        case 84: return Format{Block::bc5_signed, {}};
        case 85: return uses(16, 0xF800, 0x7E0, 0x1F, 0);
        case 86: return uses(16, 0x7C00, 0x3E0, 0x1F, 0x8000);
        case 87:
        case 90:
        case 91: return uses(32, 0xFF0000, 0xFF00, 0xFF, 0xFF000000);
        case 88:
        case 92:
        case 93: return uses(32, 0xFF0000, 0xFF00, 0xFF, 0);
        case 94:
        case 95: return Format{Block::bc6, {}};
        case 96: return Format{Block::bc6_signed, {}};
        case 97:
        case 98:
        case 99: return Format{Block::bc7, {}};
        case 115: return uses(16, 0xF00, 0xF0, 0xF, 0xF000);
        default: return std::nullopt;
        }
    }

    [[nodiscard]] RasterImage decode(const Format& format, std::uint32_t width, std::uint32_t height)
    {
        if (!format.block) {
            return decode_masks(format.masks, width, height);
        }
        switch (*format.block) {
        case Block::half4:
        case Block::float4:
        case Block::unorm4: return decode_wide(*format.block, width, height);
        default: return decode_blocks(*format.block, width, height);
        }
    }

    // Bytes from one row to the next. Many programs write nonsense in the header, so only padding is accepted.
    [[nodiscard]] std::size_t row_pitch(std::size_t row_bytes, std::size_t height) const noexcept
    {
        constexpr std::size_t most_padding = 255;
        const bool is_padded = pitch_ > row_bytes && pitch_ - row_bytes <= most_padding &&
                               reader_.rest().size() >= pitch_ * (height - 1) + row_bytes;
        return is_padded ? pitch_ : row_bytes;
    }

    // Each channel is some of the bits of a pixel.
    [[nodiscard]] RasterImage decode_masks(const Masks& format, std::uint32_t width, std::uint32_t height)
    {
        if (format.bits != 8 && format.bits != 16 && format.bits != 24 && format.bits != 32) {
            return {};
        }
        const std::size_t bytes = format.bits / 8U;
        RasterImage image = make_image(width, height, reader_.rest().size() / bytes);
        if (image.empty()) {
            return {};
        }
        const std::size_t row_bytes = std::size_t{width} * bytes;
        const std::size_t pitch = row_pitch(row_bytes, height);
        const auto data = reader_.take(pitch * (height - 1) + row_bytes);
        if (data.empty()) {
            return {};
        }
        const auto part = [](std::uint32_t value, std::uint32_t mask, std::uint8_t missing) {
            if (mask == 0) {
                return missing;
            }
            const auto shift = static_cast<unsigned>(std::countr_zero(mask));
            const std::uint64_t largest = mask >> shift;
            return static_cast<std::uint8_t>(((value & mask) >> shift) * std::uint64_t{255} / largest);
        };
        for (std::size_t i = 0; i < image.pixels.size(); ++i) {
            std::uint32_t value = 0;
            std::memcpy(&value, data.data() + i / width * pitch + i % width * bytes, bytes);
            image.pixels[i] = to_pixel(Color{part(value, format.masks[0], 0), part(value, format.masks[1], 0),
                                             part(value, format.masks[2], 0), part(value, format.masks[3], 255)});
        }
        return image;
    }

    // Four numbers of 16 or 32 bits per pixel.
    [[nodiscard]] RasterImage decode_wide(Block kind, std::uint32_t width, std::uint32_t height)
    {
        const std::size_t bytes = kind == Block::float4 ? 4 : 2;
        RasterImage image = make_image(width, height, reader_.rest().size() / (bytes * 4U));
        const auto data = reader_.take(image.pixels.size() * bytes * 4U);
        if (image.empty() || data.empty()) {
            return {};
        }
        for (std::size_t i = 0; i < image.pixels.size(); ++i) {
            std::array<float, 4> parts{};
            for (std::size_t channel = 0; channel < parts.size(); ++channel) {
                const std::byte* const source = data.data() + (i * 4U + channel) * bytes;
                if (kind == Block::float4) {
                    std::memcpy(&parts[channel], source, sizeof(float));
                    continue;
                }
                std::uint16_t value = 0;
                std::memcpy(&value, source, sizeof(value));
                parts[channel] = kind == Block::half4 ? half_to_float(value) : static_cast<float>(value) / 65535.0F;
            }
            const auto convert = kind == Block::unorm4 ? &to_byte : &light_to_byte;
            image.pixels[i] =
                to_pixel(Color{convert(parts[0]), convert(parts[1]), convert(parts[2]), to_byte(parts[3])});
        }
        return image;
    }

    [[nodiscard]] RasterImage decode_blocks(Block kind, std::uint32_t width, std::uint32_t height)
    {
        const bool is_small = kind == Block::bc1 || kind == Block::bc4 || kind == Block::bc4_signed;
        const std::size_t block_bytes = is_small ? 8 : 16;
        RasterImage image = make_image(width, height, reader_.rest().size() / block_bytes * 16U);
        if (image.empty()) {
            return {};
        }
        const std::size_t columns = (std::size_t{width} + 3U) / 4U;
        const std::size_t rows = (std::size_t{height} + 3U) / 4U;
        const auto data = reader_.take(columns * rows * block_bytes);
        if (data.empty()) {
            return {};
        }
        for (std::size_t row = 0; row < rows; ++row) {
            for (std::size_t column = 0; column < columns; ++column) {
                const Tile tile = decode_block(kind, data.subspan((row * columns + column) * block_bytes, block_bytes));
                // The last tiles can reach over the edges.
                for (std::size_t y = 0; y < std::min<std::size_t>(4, height - row * 4U); ++y) {
                    for (std::size_t x = 0; x < std::min<std::size_t>(4, width - column * 4U); ++x) {
                        image.pixels[(row * 4U + y) * width + column * 4U + x] = to_pixel(tile[y * 4U + x]);
                    }
                }
            }
        }
        return image;
    }

    [[nodiscard]] static Tile decode_block(Block kind, std::span<const std::byte> block) noexcept
    {
        constexpr int pitch = 4 * sizeof(Color);
        Tile tile{};
        switch (kind) {
        case Block::bc1: ::bcdec_bc1(block.data(), tile.data(), pitch); break;
        case Block::bc2: ::bcdec_bc2(block.data(), tile.data(), pitch); break;
        case Block::bc3: ::bcdec_bc3(block.data(), tile.data(), pitch); break;
        case Block::bc7: ::bcdec_bc7(block.data(), tile.data(), pitch); break;
        case Block::bc4:
        case Block::bc4_signed: {
            std::array<float, 16> values{};
            const bool is_signed = kind == Block::bc4_signed;
            ::bcdec_bc4_float(block.data(), values.data(), 4, is_signed ? 1 : 0);
            for (std::size_t i = 0; i < tile.size(); ++i) {
                const std::uint8_t gray = to_byte(is_signed ? values[i] * 0.5F + 0.5F : values[i]);
                tile[i] = Color{gray, gray, gray, 255};
            }
            break;
        }
        case Block::bc5:
        case Block::bc5_signed: {
            std::array<float, 32> values{};
            const bool is_signed = kind == Block::bc5_signed;
            ::bcdec_bc5_float(block.data(), values.data(), 8, is_signed ? 1 : 0);
            for (std::size_t i = 0; i < tile.size(); ++i) {
                tile[i] = normal_color(values[i * 2U], values[i * 2U + 1U], is_signed);
            }
            break;
        }
        case Block::bc6:
        case Block::bc6_signed: {
            std::array<float, 48> values{};
            ::bcdec_bc6h_float(block.data(), values.data(), 12, kind == Block::bc6_signed ? 1 : 0);
            for (std::size_t i = 0; i < tile.size(); ++i) {
                tile[i] = Color{light_to_byte(values[i * 3U]), light_to_byte(values[i * 3U + 1U]),
                                light_to_byte(values[i * 3U + 2U]), 255};
            }
            break;
        }
        default: break;
        }
        return tile;
    }

    // Two channels hold the direction of a surface; the third follows from them.
    [[nodiscard]] static Color normal_color(float red, float green, bool is_signed) noexcept
    {
        const float x = is_signed ? red : red * 2.0F - 1.0F;
        const float y = is_signed ? green : green * 2.0F - 1.0F;
        const float z = std::sqrt(std::max(0.0F, 1.0F - x * x - y * y));
        return Color{to_byte(x * 0.5F + 0.5F), to_byte(y * 0.5F + 0.5F), to_byte(z * 0.5F + 0.5F), 255};
    }

    Reader reader_;
    std::size_t pitch_ = 0;  // as the header says; 0 if it does not
    Alpha alpha_ = Alpha::straight;
};

}  // namespace

RasterImage decode_image(std::span<const std::byte> bytes)
{
    if (starts_with(bytes, "qoif")) {
        return decode_qoi(bytes);
    }
    if (starts_with(bytes, "8BPS")) {
        return PsdDecoder{bytes}.run();
    }
    if (starts_with(bytes, "DDS ")) {
        return DdsDecoder{bytes}.run();
    }
    return TgaDecoder{bytes}.run();
}

}  // namespace previewer
