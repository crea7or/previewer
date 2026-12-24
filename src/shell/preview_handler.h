#pragma once
// The COM object Explorer talks to. Everything visible is done by PreviewWindow.

#include "core/preview_window.h"
#include "shell/class_ids.h"
#include "shell/module_lifetime.h"

#include <shobjidl.h>
#include <wrl/implements.h>

#include <memory>
#include <optional>

namespace previewer {

class PreviewHandler final
    : public Microsoft::WRL::RuntimeClass<Microsoft::WRL::RuntimeClassFlags<Microsoft::WRL::ClassicCom>,
                                          IPreviewHandler, IPreviewHandlerVisuals, IInitializeWithStream,
                                          IObjectWithSite, IOleWindow> {
public:
    explicit PreviewHandler(const HandlerClass& handler_class) noexcept : class_{&handler_class} {}

    // IInitializeWithStream
    IFACEMETHODIMP Initialize(IStream* stream, DWORD mode) noexcept override;

    // IPreviewHandler
    IFACEMETHODIMP SetWindow(HWND parent, const RECT* bounds) noexcept override;
    IFACEMETHODIMP SetRect(const RECT* bounds) noexcept override;
    IFACEMETHODIMP DoPreview() noexcept override;
    IFACEMETHODIMP Unload() noexcept override;
    IFACEMETHODIMP SetFocus() noexcept override;
    IFACEMETHODIMP QueryFocus(HWND* window) noexcept override;
    IFACEMETHODIMP TranslateAccelerator(MSG* message) noexcept override;

    // IPreviewHandlerVisuals
    IFACEMETHODIMP SetBackgroundColor(COLORREF color) noexcept override;
    IFACEMETHODIMP SetFont(const LOGFONTW* font) noexcept override;
    IFACEMETHODIMP SetTextColor(COLORREF color) noexcept override;

    // IObjectWithSite
    IFACEMETHODIMP SetSite(IUnknown* site) noexcept override;
    IFACEMETHODIMP GetSite(REFIID id, void** site) noexcept override;

    // IOleWindow
    IFACEMETHODIMP GetWindow(HWND* window) noexcept override;
    IFACEMETHODIMP ContextSensitiveHelp(BOOL enter) noexcept override;

private:
    void show_document();

    ModuleReference module_;
    const HandlerClass* class_;
    HWND parent_ = nullptr;
    RECT bounds_{};
    std::optional<COLORREF> background_;
    ComPtr<IStream> stream_;
    ComPtr<IUnknown> site_;
    ComPtr<IPreviewHandlerFrame> frame_;
    std::unique_ptr<PreviewWindow> window_;
    unsigned opening_ = 0;  // changes when a file that is being opened is not wanted any more
};

}  // namespace previewer
