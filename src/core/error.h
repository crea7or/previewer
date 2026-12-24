#pragma once
// Exceptions are used inside the DLL and turned into HRESULTs at the COM boundary.

#include "core/win.h"

#include <exception>
#include <new>
#include <utility>

namespace previewer {

class HResultError final : public std::exception {
public:
    explicit HResultError(HRESULT code) noexcept : code_{code} {}
    [[nodiscard]] HRESULT code() const noexcept { return code_; }
    [[nodiscard]] const char* what() const noexcept override { return "HRESULT failure"; }

private:
    HRESULT code_;
};

inline void check(HRESULT hr)
{
    if (FAILED(hr)) {
        throw HResultError{hr};
    }
}

[[noreturn]] inline void throw_last_error()
{
    const DWORD error = ::GetLastError();
    throw HResultError{error == ERROR_SUCCESS ? E_FAIL : HRESULT_FROM_WIN32(error)};
}

// Runs `action` and reports any exception as an HRESULT.
template <typename Action>
[[nodiscard]] HRESULT guarded(Action&& action) noexcept
{
    try {
        std::forward<Action>(action)();
        return S_OK;
    } catch (const HResultError& error) {
        return error.code();
    } catch (const std::bad_alloc&) {
        return E_OUTOFMEMORY;
    } catch (...) {
        return E_FAIL;
    }
}

}  // namespace previewer
