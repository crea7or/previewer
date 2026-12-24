#include "shell/preview_handler.h"

#include "core/error.h"
#include "core/stream_source.h"
#include "formats/format.h"
#include "views/views.h"

#include <optional>
#include <utility>

namespace previewer {

// --- IInitializeWithStream -------------------------------------------------

IFACEMETHODIMP PreviewHandler::Initialize(IStream* stream, DWORD) noexcept
{
    // Only keep the stream. Reading it here would delay the host for nothing.
    if (stream == nullptr) {
        return E_INVALIDARG;
    }
    if (stream_) {
        return HRESULT_FROM_WIN32(ERROR_ALREADY_INITIALIZED);
    }
    stream_ = stream;
    return S_OK;
}

// --- IPreviewHandler -------------------------------------------------------

IFACEMETHODIMP PreviewHandler::SetWindow(HWND parent, const RECT* bounds) noexcept
{
    if (parent == nullptr || bounds == nullptr) {
        return E_INVALIDARG;
    }
    return guarded([&] {
        parent_ = parent;
        bounds_ = *bounds;
        if (window_) {
            window_->set_parent(parent_, bounds_);
        }
    });
}

IFACEMETHODIMP PreviewHandler::SetRect(const RECT* bounds) noexcept
{
    if (bounds == nullptr) {
        return E_INVALIDARG;
    }
    return guarded([&] {
        bounds_ = *bounds;
        if (window_) {
            window_->set_bounds(bounds_);
        }
    });
}

void PreviewHandler::show_document()
{
    // Explorer can close the preview, or open another file, while it answers our calls to the stream.
    const ComPtr<IStream> stream = stream_;
    const unsigned opening = ++opening_;
    FileType type = class_->fallback;
    if (const auto named = find_file_type(stream_name(*stream.Get())); named && &class_for(*named->format) == class_) {
        type = *named;
    }
    // Read now, so that nothing below calls Explorer: from there on the preview cannot be closed.
    std::optional<OpenedFile> file;
    static_cast<void>(guarded([&] {
        StreamSource source{*stream.Get(), [this, opening] { return opening != opening_; }};
        file = open_file(type, source);
    }));
    if (opening != opening_) {
        return;
    }

    const auto graphics = Graphics::shared();
    const bool needs_fonts = !file || file->format->needs_fonts;
    auto load = [graphics, file = std::move(file)] {
        Preview preview;
        static_cast<void>(guarded([&] {
            if (file) {
                preview = file->make_preview(graphics);
            }
        }));
        if (!preview.view) {
            preview.view = make_message_view(L"This file could not be read.", graphics);
        }
        return preview;
    };
    window_.reset();
    window_ = std::make_unique<PreviewWindow>(parent_, bounds_, graphics, make_theme(background_), Settings::of_user());
    if (needs_fonts && !graphics->fonts_ready()) {
        window_->show_later(std::move(load));
    } else {
        window_->show(load());
    }
    Graphics::preload_fonts();  // also after a picture, for its source or the next file
}

IFACEMETHODIMP PreviewHandler::DoPreview() noexcept
{
    if (!stream_ || parent_ == nullptr) {
        return E_UNEXPECTED;
    }
    return guarded([&] { show_document(); });
}

IFACEMETHODIMP PreviewHandler::Unload() noexcept
{
    ++opening_;
    window_.reset();
    stream_.Reset();
    return S_OK;
}

IFACEMETHODIMP PreviewHandler::SetFocus() noexcept
{
    if (!window_) {
        return S_FALSE;
    }
    window_->focus();
    return S_OK;
}

IFACEMETHODIMP PreviewHandler::QueryFocus(HWND* window) noexcept
{
    if (window == nullptr) {
        return E_INVALIDARG;
    }
    *window = ::GetFocus();
    return *window != nullptr ? S_OK : HRESULT_FROM_WIN32(ERROR_NOT_FOUND);
}

IFACEMETHODIMP PreviewHandler::TranslateAccelerator(MSG* message) noexcept
{
    if (message == nullptr) {
        return E_INVALIDARG;
    }
    if (window_) {
        bool handled = false;
        const HRESULT result =
            guarded([&] { handled = window_->translate(*message); });
        if (FAILED(result) || handled) {
            return result;
        }
    }
    return frame_ ? frame_->TranslateAccelerator(message) : S_FALSE;
}

// --- IPreviewHandlerVisuals ------------------------------------------------

IFACEMETHODIMP PreviewHandler::SetBackgroundColor(COLORREF color) noexcept
{
    return guarded([&] {
        background_ = color;
        if (window_) {
            window_->set_theme(make_theme(background_));
        }
    });
}

IFACEMETHODIMP PreviewHandler::SetFont(const LOGFONTW*) noexcept
{
    return S_OK;  // documents bring their own fonts
}

IFACEMETHODIMP PreviewHandler::SetTextColor(COLORREF) noexcept
{
    return S_OK;  // follows from the background, see make_theme
}

// --- IObjectWithSite -------------------------------------------------------

IFACEMETHODIMP PreviewHandler::SetSite(IUnknown* site) noexcept
{
    site_ = site;
    frame_.Reset();
    if (site_) {
        static_cast<void>(site_.As(&frame_));  // not every host has a frame
    }
    return S_OK;
}

IFACEMETHODIMP PreviewHandler::GetSite(REFIID id, void** site) noexcept
{
    if (site == nullptr) {
        return E_POINTER;
    }
    *site = nullptr;
    return site_ ? site_->QueryInterface(id, site) : E_FAIL;
}

// --- IOleWindow ------------------------------------------------------------

IFACEMETHODIMP PreviewHandler::GetWindow(HWND* window) noexcept
{
    if (window == nullptr) {
        return E_INVALIDARG;
    }
    *window = window_ ? window_->handle() : nullptr;
    return *window != nullptr ? S_OK : E_FAIL;
}

IFACEMETHODIMP PreviewHandler::ContextSensitiveHelp(BOOL) noexcept
{
    return E_NOTIMPL;
}

}  // namespace previewer
