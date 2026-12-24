#pragma once

#include "core/win.h"

#include <objidl.h>
#include <wrl/implements.h>

#include <algorithm>
#include <cstddef>
#include <functional>
#include <string>
#include <string_view>
#include <utility>

namespace previewer::tests {

// Fails or gives little at a time, as streams of other programs may do.
class DifficultStream final
    : public Microsoft::WRL::RuntimeClass<Microsoft::WRL::RuntimeClassFlags<Microsoft::WRL::ClassicCom>, IStream> {
public:
    DifficultStream(std::string content, bool can_seek) : content_{std::move(content)}, can_seek_{can_seek} {}

    // Runs once, inside the call with this number: Stat and Read are counted together.
    void on_call(int number, std::function<void()> action)
    {
        calls_left_ = number;
        action_ = std::move(action);
    }

    IFACEMETHODIMP Read(void* target, ULONG size, ULONG* received) noexcept override
    {
        count_call();
        const auto part = std::string_view{content_}.substr(std::min(position_, content_.size()), std::min<std::size_t>(size, 1000));
        std::ranges::copy(part, static_cast<char*>(target));
        position_ += part.size();
        bytes_read_ += part.size();
        *received = static_cast<ULONG>(part.size());
        return S_OK;
    }
    IFACEMETHODIMP Seek(LARGE_INTEGER offset, DWORD, ULARGE_INTEGER*) noexcept override
    {
        position_ = can_seek_ ? static_cast<std::size_t>(offset.QuadPart) : position_;
        return can_seek_ ? S_OK : E_NOTIMPL;
    }
    IFACEMETHODIMP Stat(STATSTG* stat, DWORD) noexcept override
    {
        count_call();
        *stat = STATSTG{};
        stat->cbSize.QuadPart = 5;  // wrong
        return S_OK;
    }
    IFACEMETHODIMP Write(const void*, ULONG, ULONG*) noexcept override { return E_NOTIMPL; }
    IFACEMETHODIMP SetSize(ULARGE_INTEGER) noexcept override { return E_NOTIMPL; }
    IFACEMETHODIMP CopyTo(IStream*, ULARGE_INTEGER, ULARGE_INTEGER*, ULARGE_INTEGER*) noexcept override { return E_NOTIMPL; }
    IFACEMETHODIMP Commit(DWORD) noexcept override { return E_NOTIMPL; }
    IFACEMETHODIMP Revert() noexcept override { return E_NOTIMPL; }
    IFACEMETHODIMP LockRegion(ULARGE_INTEGER, ULARGE_INTEGER, DWORD) noexcept override { return E_NOTIMPL; }
    IFACEMETHODIMP UnlockRegion(ULARGE_INTEGER, ULARGE_INTEGER, DWORD) noexcept override { return E_NOTIMPL; }
    IFACEMETHODIMP Clone(IStream**) noexcept override { return E_NOTIMPL; }

    [[nodiscard]] std::size_t bytes_read() const noexcept { return bytes_read_; }

private:
    void count_call() noexcept
    {
        if (calls_left_ > 0 && --calls_left_ == 0) {
            action_();
        }
    }

    std::string content_;
    std::size_t position_ = 0;
    std::size_t bytes_read_ = 0;
    bool can_seek_;
    int calls_left_ = 0;
    std::function<void()> action_;
};

}  // namespace previewer::tests
