#include "ui/TextureLoader.h"
#include "core/WinHandles.h"

#include <wincodec.h>

#include <algorithm>
#include <vector>

namespace mcl::ui {

namespace fs = std::filesystem;

namespace {

template <typename T>
class ComPtr {
public:
    ComPtr() noexcept = default;
    ~ComPtr() noexcept { Reset(); }
    ComPtr(const ComPtr&) = delete;
    ComPtr& operator=(const ComPtr&) = delete;
    T* get() const noexcept { return ptr_; }
    T** put() noexcept { Reset(); return &ptr_; }
    T* operator->() const noexcept { return ptr_; }
    explicit operator bool() const noexcept { return ptr_ != nullptr; }
    void Reset() noexcept {
        if (ptr_) {
            ptr_->Release();
            ptr_ = nullptr;
        }
    }
private:
    T* ptr_ = nullptr;
};

fs::path ResolveImagePath(const fs::path& requested) {
    std::error_code ec;
    if (fs::is_regular_file(requested, ec)) {
        return requested;
    }
    // Allow seamless drop-in replacement with .png or .jpg without code edits
    fs::path pngAlt = requested;
    pngAlt.replace_extension(L".png");
    if (fs::is_regular_file(pngAlt, ec)) return pngAlt;

    fs::path jpgAlt = requested;
    jpgAlt.replace_extension(L".jpg");
    if (fs::is_regular_file(jpgAlt, ec)) return jpgAlt;

    return {};
}

} // namespace

Texture LoadTextureFromFile(ID3D11Device* device, const fs::path& requestedPath) {
    Texture tex;
    if (!device) return tex;

    const fs::path path = ResolveImagePath(requestedPath);
    if (path.empty()) return tex;

    core::ScopedComInit com;
    ComPtr<IWICImagingFactory> factory;
    HRESULT hr = CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                                  IID_PPV_ARGS(factory.put()));
    if (FAILED(hr) || !factory) return tex;

    ComPtr<IWICBitmapDecoder> decoder;
    hr = factory->CreateDecoderFromFilename(path.c_str(), nullptr, GENERIC_READ,
                                            WICDecodeMetadataCacheOnLoad, decoder.put());
    if (FAILED(hr) || !decoder) return tex;

    ComPtr<IWICBitmapFrameDecode> frame;
    hr = decoder->GetFrame(0, frame.put());
    if (FAILED(hr) || !frame) return tex;

    ComPtr<IWICFormatConverter> converter;
    hr = factory->CreateFormatConverter(converter.put());
    if (FAILED(hr) || !converter) return tex;

    hr = converter->Initialize(frame.get(), GUID_WICPixelFormat32bppRGBA,
                               WICBitmapDitherTypeNone, nullptr, 0.0, WICBitmapPaletteTypeCustom);
    if (FAILED(hr)) return tex;

    UINT w = 0, h = 0;
    if (FAILED(converter->GetSize(&w, &h)) || w == 0 || h == 0) return tex;

    const UINT stride = w * 4;
    std::vector<BYTE> pixels(static_cast<size_t>(stride) * h);
    if (FAILED(converter->CopyPixels(nullptr, stride, static_cast<UINT>(pixels.size()), pixels.data()))) {
        return tex;
    }

    D3D11_TEXTURE2D_DESC desc{};
    desc.Width = w;
    desc.Height = h;
    desc.MipLevels = 1;
    desc.ArraySize = 1;
    desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    desc.SampleDesc.Count = 1;
    desc.Usage = D3D11_USAGE_DEFAULT;
    desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;

    D3D11_SUBRESOURCE_DATA initData{};
    initData.pSysMem = pixels.data();
    initData.SysMemPitch = stride;

    ComPtr<ID3D11Texture2D> tex2d;
    if (FAILED(device->CreateTexture2D(&desc, &initData, tex2d.put())) || !tex2d) {
        return tex;
    }

    D3D11_SHADER_RESOURCE_VIEW_DESC srvDesc{};
    srvDesc.Format = desc.Format;
    srvDesc.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
    srvDesc.Texture2D.MipLevels = 1;

    ID3D11ShaderResourceView* srv = nullptr;
    if (FAILED(device->CreateShaderResourceView(tex2d.get(), &srvDesc, &srv)) || !srv) {
        return tex;
    }

    tex.Reset(srv, static_cast<int>(w), static_cast<int>(h));
    return tex;
}

void DrawCoverImage(ImDrawList* dl,
                    const Texture& tex,
                    const ImVec2& min,
                    const ImVec2& max,
                    float alpha,
                    float rounding) {
    if (!tex.IsValid() || alpha <= 0.005f) return;
    const float dstW = max.x - min.x;
    const float dstH = max.y - min.y;
    if (dstW <= 1.0f || dstH <= 1.0f) return;

    const float srcAspect = static_cast<float>(tex.Width()) / static_cast<float>(tex.Height());
    const float dstAspect = dstW / dstH;

    ImVec2 uv0(0.0f, 0.0f);
    ImVec2 uv1(1.0f, 1.0f);
    if (dstAspect > srcAspect) {
        const float visibleH = srcAspect / dstAspect;
        const float pad = (1.0f - visibleH) * 0.5f;
        uv0.y = pad;
        uv1.y = 1.0f - pad;
    } else {
        const float visibleW = dstAspect / srcAspect;
        const float pad = (1.0f - visibleW) * 0.5f;
        uv0.x = pad;
        uv1.x = 1.0f - pad;
    }

    const ImU32 tint = ImGui::ColorConvertFloat4ToU32(ImVec4(1.0f, 1.0f, 1.0f, std::clamp(alpha, 0.0f, 1.0f)));
    if (rounding > 0.5f) {
        dl->AddImageRounded(tex.GetImGuiID(), min, max, uv0, uv1, tint, rounding);
    } else {
        dl->AddImage(tex.GetImGuiID(), min, max, uv0, uv1, tint);
    }
}

} // namespace mcl::ui
