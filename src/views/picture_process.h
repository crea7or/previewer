#pragma once
// Runs the worker for pictures, previewer_svg.exe, for one file and enforces its limits.

#include "core/win.h"
#include "worker/picture_channel.h"

#include <chrono>
#include <cstddef>
#include <memory>
#include <optional>
#include <string_view>

namespace previewer {

struct PictureLimits {
    std::chrono::milliseconds time{5000};           // for each request
    std::size_t memory = std::size_t{768} << 20U;  // for the process
};

struct PictureFrame {
    int width = 0;   // pixels
    int height = 0;
    float scale = 1.0F;  // image units to pixels
    float x = 0.0F;      // where the image starts, in pixels
    float y = 0.0F;

    friend bool operator==(const PictureFrame&, const PictureFrame&) = default;
};

class PictureProcess {
public:
    enum class State { idle, working, failed };

    // Starts the worker, which begins to load the picture at once.
    explicit PictureProcess(std::string_view content, PictureLimits limits = {}, PictureKind kind = PictureKind::svg);
    ~PictureProcess() = default;
    PictureProcess(const PictureProcess&) = delete;
    PictureProcess& operator=(const PictureProcess&) = delete;
    PictureProcess(PictureProcess&&) = delete;
    PictureProcess& operator=(PictureProcess&&) = delete;

    // Waits for the current request. The worker is stopped when it has failed or run out of time.
    State wait(std::chrono::milliseconds timeout);
    [[nodiscard]] State state() const noexcept { return state_; }

    // Size of the image, once it is loaded.
    [[nodiscard]] std::optional<D2D1_SIZE_F> image_size() const noexcept { return image_size_; }

    // Only when idle. The pixels are ready when the state is idle again.
    void render(const PictureFrame& frame);

    // The last rendered frame: premultiplied BGRA without gaps between rows.
    [[nodiscard]] const void* pixels() const noexcept { return pixels_.get(); }

private:
    struct HandleCloser {
        void operator()(void* handle) const noexcept { ::CloseHandle(handle); }
    };
    using Handle = std::unique_ptr<void, HandleCloser>;
    struct ViewCloser {
        void operator()(void* view) const noexcept { ::UnmapViewOfFile(view); }
    };
    using MappedView = std::unique_ptr<void, ViewCloser>;

    void launch();
    void send(PictureRequest request);
    void fail() noexcept;

    PictureLimits limits_;
    State state_ = State::failed;
    std::chrono::steady_clock::time_point deadline_;
    std::optional<D2D1_SIZE_F> image_size_;

    Handle section_;
    MappedView memory_;
    PictureChannel* channel_ = nullptr;  // in memory_
    MappedView pixels_;
    std::size_t pixel_bytes_ = 0;
    Handle pixel_section_;
    Handle request_;
    Handle reply_;
    Handle process_;
    Handle job_;  // closing it ends the worker
};

}  // namespace previewer
