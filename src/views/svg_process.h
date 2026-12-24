#pragma once
// Runs the SVG worker, previewer_svg.exe, for one document and enforces its limits.

#include "core/win.h"
#include "svg/svg_channel.h"

#include <chrono>
#include <cstddef>
#include <memory>
#include <optional>
#include <string_view>

namespace previewer {

struct SvgLimits {
    std::chrono::milliseconds time{5000};           // for each request
    std::size_t memory = std::size_t{768} << 20U;  // for the process
};

struct SvgFrame {
    int width = 0;   // pixels
    int height = 0;
    float scale = 1.0F;  // image units to pixels
    float x = 0.0F;      // where the image starts, in pixels
    float y = 0.0F;
};

class SvgProcess {
public:
    enum class State { idle, working, failed };

    // Starts the worker, which begins to load the document at once.
    explicit SvgProcess(std::string_view svg, SvgLimits limits = {});
    ~SvgProcess() = default;
    SvgProcess(const SvgProcess&) = delete;
    SvgProcess& operator=(const SvgProcess&) = delete;
    SvgProcess(SvgProcess&&) = delete;
    SvgProcess& operator=(SvgProcess&&) = delete;

    // Waits for the current request. The worker is stopped when it has failed or run out of time.
    State wait(std::chrono::milliseconds timeout);
    [[nodiscard]] State state() const noexcept { return state_; }

    // Size of the image, once it is loaded.
    [[nodiscard]] std::optional<D2D1_SIZE_F> image_size() const noexcept { return image_size_; }

    // Only when idle. The pixels are ready when the state is idle again.
    void render(const SvgFrame& frame);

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
    void send(SvgRequest request);
    void fail() noexcept;

    SvgLimits limits_;
    State state_ = State::failed;
    std::chrono::steady_clock::time_point deadline_;
    std::optional<D2D1_SIZE_F> image_size_;

    Handle section_;
    MappedView memory_;
    SvgChannel* channel_ = nullptr;  // in memory_
    MappedView pixels_;
    std::size_t pixel_bytes_ = 0;
    Handle pixel_section_;
    Handle request_;
    Handle reply_;
    Handle process_;
    Handle job_;  // closing it ends the worker
};

}  // namespace previewer
