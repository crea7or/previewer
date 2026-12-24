#pragma once
// The COM object that gives folder windows small pictures. Windows runs it in a process of its own.

#include "core/win.h"
#include "shell/module_lifetime.h"

#include <propsys.h>
#include <thumbcache.h>
#include <wrl/implements.h>

namespace previewer {

class ThumbnailProvider final
    : public Microsoft::WRL::RuntimeClass<Microsoft::WRL::RuntimeClassFlags<Microsoft::WRL::ClassicCom>,
                                          IThumbnailProvider, IInitializeWithStream> {
public:
    // IInitializeWithStream
    IFACEMETHODIMP Initialize(IStream* stream, DWORD mode) noexcept override;

    // IThumbnailProvider
    IFACEMETHODIMP GetThumbnail(UINT side, HBITMAP* bitmap, WTS_ALPHATYPE* alpha) noexcept override;

private:
    ModuleReference module_;
    ComPtr<IStream> stream_;
};

}  // namespace previewer
