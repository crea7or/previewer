#include "views/image.h"

#include "core/error.h"

#include <wincrypt.h>

#include <vector>

namespace previewer {

DecodedImage decode_base64_image(const std::wstring& base64)
{
    constexpr UINT max_side = 8192;  // every Direct2D device supports this size

    DWORD size = 0;
    const auto length = static_cast<DWORD>(base64.size());
    if (::CryptStringToBinaryW(base64.c_str(), length, CRYPT_STRING_BASE64, nullptr, &size, nullptr, nullptr) ==
            FALSE ||
        size == 0) {
        return {};
    }
    std::vector<BYTE> bytes(size);
    if (::CryptStringToBinaryW(base64.c_str(), length, CRYPT_STRING_BASE64, bytes.data(), &size, nullptr, nullptr) ==
        FALSE) {
        return {};
    }

    DecodedImage image;
    const HRESULT result = guarded([&] {
        ComPtr<IWICImagingFactory> factory;
        check(::CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory)));
        ComPtr<IWICStream> stream;
        check(factory->CreateStream(&stream));
        check(stream->InitializeFromMemory(bytes.data(), size));
        ComPtr<IWICBitmapDecoder> decoder;
        check(factory->CreateDecoderFromStream(stream.Get(), nullptr, WICDecodeMetadataCacheOnDemand, &decoder));
        ComPtr<IWICBitmapFrameDecode> frame;
        check(decoder->GetFrame(0, &frame));

        UINT width = 0;
        UINT height = 0;
        check(frame->GetSize(&width, &height));
        if (width == 0 || height == 0 || width > max_side || height > max_side) {
            throw HResultError{E_INVALIDARG};
        }
        double dpi_x = 96.0;
        double dpi_y = 96.0;
        check(frame->GetResolution(&dpi_x, &dpi_y));

        ComPtr<IWICFormatConverter> converter;
        check(factory->CreateFormatConverter(&converter));
        check(converter->Initialize(frame.Get(), GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone, nullptr, 0.0,
                                    WICBitmapPaletteTypeCustom));
        // Decode now: `bytes` does not outlive this function.
        ComPtr<IWICBitmap> bitmap;
        check(factory->CreateBitmapFromSource(converter.Get(), WICBitmapCacheOnLoad, &bitmap));

        image.width = static_cast<float>(width * (dpi_x > 0.0 ? 96.0 / dpi_x : 1.0));
        image.height = static_cast<float>(height * (dpi_y > 0.0 ? 96.0 / dpi_y : 1.0));
        image.pixels = bitmap;
    });
    return SUCCEEDED(result) ? image : DecodedImage{};
}

}  // namespace previewer
