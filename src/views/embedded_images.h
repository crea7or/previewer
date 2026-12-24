#pragma once
// Decodes the pictures inside a document, one after the other, each in a worker process of its own.

#include "core/win.h"
#include "views/markdown_document.h"
#include "views/picture_process.h"

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

namespace previewer {

struct DecodedImage {
    D2D1_SIZE_F size{};  // DIPs
    UINT32 width = 0;    // pixels; fewer than in the file if the document has too many
    UINT32 height = 0;
    std::vector<std::uint32_t> pixels;  // premultiplied BGRA

    [[nodiscard]] bool empty() const noexcept { return pixels.empty(); }
};

class EmbeddedImages {
public:
    // Starts with the first image at once.
    explicit EmbeddedImages(const std::vector<EmbeddedImage>& sources);

    // The number of images that are done, in the order of the document. The others are empty.
    [[nodiscard]] std::size_t done() const noexcept { return done_; }
    [[nodiscard]] bool is_busy() const noexcept { return done_ < images_.size(); }

    // Empty while it is not done, and if it cannot be shown.
    [[nodiscard]] const DecodedImage& operator[](std::size_t index) const { return images_.at(index); }

    // Goes on with the next image. Returns true if it is done, false if that takes longer.
    bool advance(std::chrono::milliseconds timeout);

private:
    void start();
    void finish();
    [[nodiscard]] bool request_pixels();
    [[nodiscard]] bool take_pixels();

    const std::vector<EmbeddedImage>* sources_;
    std::vector<DecodedImage> images_;
    std::size_t done_ = 0;
    std::uint64_t pixels_left_;
    std::chrono::steady_clock::duration time_used_{};

    std::unique_ptr<PictureProcess> process_;  // for the next image
    std::chrono::steady_clock::time_point started_;
    std::optional<PictureFrame> frame_;  // once the process draws
};

}  // namespace previewer
