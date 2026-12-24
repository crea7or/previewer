#pragma once
// Windows, Direct2D and DirectWrite headers used across the project.

#include <windows.h>
#include <windowsx.h>
#include <unknwn.h>

#include <d2d1.h>
#include <d2d1helper.h>
#include <dwrite_3.h>
#include <wincodec.h>
#include <wrl/client.h>

namespace previewer {

using Microsoft::WRL::ComPtr;

}  // namespace previewer
