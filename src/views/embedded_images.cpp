#include "views/embedded_images.h"

#include "core/error.h"

#include <wincrypt.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <string>
#include <string_view>

namespace previewer {
namespace {

constexpr std::uint64_t max_pixels = std::uint64_t{64} << 20U;  // of all images together: 256 MB
constexpr float max_side = 8192.0F;                             // every Direct2D device supports it
constexpr std::chrono::seconds max_time{20};                    // of all workers together

[[nodiscard]] std::string from_base64(const std::wstring& text)
{
    DWORD size = 0;
    const auto length = static_cast<DWORD>(text.size());
    if (::CryptStringToBinaryW(text.c_str(), length, CRYPT_STRING_BASE64, nullptr, &size, nullptr, nullptr) == FALSE) {
        return {};
    }
    std::string bytes(size, '\0');
    if (::CryptStringToBinaryW(text.c_str(), length, CRYPT_STRING_BASE64, reinterpret_cast<BYTE*>(bytes.data()), &size,
                               nullptr, nullptr) == FALSE) {
        return {};
    }
    bytes.resize(size);
    return bytes;
}

}  // namespace

EmbeddedImages::EmbeddedImages(const std::vector<EmbeddedImage>& sources)
    : sources_{&sources}, images_(sources.size()), pixels_left_{max_pixels}
{
    if (is_busy()) {
        start();
    }
}

bool EmbeddedImages::advance(std::chrono::milliseconds timeout)
{
    if (!is_busy()) {
        return false;
    }
    const auto stop = std::chrono::steady_clock::now() + timeout;
    while (process_) {
        const auto left = std::chrono::ceil<std::chrono::milliseconds>(stop - std::chrono::steady_clock::now());
        const auto state = process_->wait(std::max(left, std::chrono::milliseconds{0}));
        if (state == PictureProcess::State::working) {
            return false;
        }
        if (state == PictureProcess::State::failed || (frame_ ? take_pixels() : !request_pixels())) {
            break;
        }
    }
    finish();
    return true;
}

// Without a process afterwards, the image cannot be shown.
void EmbeddedImages::start()
{
    started_ = std::chrono::steady_clock::now();
    static_cast<void>(guarded([this] {
        if (const std::string bytes = from_base64((*sources_)[done_].base64); !bytes.empty()) {
            process_ = std::make_unique<PictureProcess>(bytes, PictureLimits{}, PictureKind::web_image);
        }
    }));
}

void EmbeddedImages::finish()
{
    process_.reset();
    frame_.reset();
    time_used_ += std::chrono::steady_clock::now() - started_;
    ++done_;
    if (time_used_ > max_time) {
        done_ = images_.size();
    }
    if (is_busy()) {
        start();
    }
}

// Asks for all pixels of the image, or for a smaller version if it would use more than half of what is left.
bool EmbeddedImages::request_pixels()
{
    const D2D1_SIZE_F size = process_->image_size().value();
    const float pixels = size.width * size.height;
    const float share = static_cast<float>(pixels_left_ / 2);
    const float scale = std::min({1.0F, std::sqrt(share / pixels), max_side / size.width, max_side / size.height});
    const auto scaled = [scale](float length) { return std::max(1, static_cast<int>(length * scale + 0.5F)); };
    frame_ = PictureFrame{.width = scaled(size.width), .height = scaled(size.height), .scale = scale};
    return SUCCEEDED(guarded([this] { process_->render(*frame_); }));
}

bool EmbeddedImages::take_pixels()
{
    DecodedImage& image = images_[done_];
    image.width = static_cast<UINT32>(frame_->width);
    image.height = static_cast<UINT32>(frame_->height);
    image.size = process_->image_size().value();
    image.pixels.resize(std::size_t{image.width} * image.height);
    std::memcpy(image.pixels.data(), process_->pixels(), image.pixels.size() * sizeof(std::uint32_t));
    pixels_left_ -= std::min<std::uint64_t>(pixels_left_, image.pixels.size());
    return true;
}

}  // namespace previewer
