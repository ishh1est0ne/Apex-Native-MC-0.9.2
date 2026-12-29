#pragma once

#include <d3d11.h>
#include <imgui.h>

#include <filesystem>

namespace mcl::ui {

class Texture {
public:
    Texture() noexcept = default;
    ~Texture() noexcept { Release(); }

    Texture(const Texture&) = delete;
    Texture& operator=(const Texture&) = delete;

    Texture(Texture&& other) noexcept
        : srv_(other.srv_), width_(other.width_), height_(other.height_) {
        other.srv_ = nullptr;
        other.width_ = 0;
        other.height_ = 0;
    }

    Texture& operator=(Texture&& other) noexcept {
        if (this != &other) {
            Release();
            srv_ = other.srv_;
            width_ = other.width_;
            height_ = other.height_;
            other.srv_ = nullptr;
            other.width_ = 0;
            other.height_ = 0;
        }
        return *this;
    }

    bool IsValid() const noexcept { return srv_ != nullptr && width_ > 0 && height_ > 0; }
    ID3D11ShaderResourceView* GetSRV() const noexcept { return srv_; }
    ImTextureID GetImGuiID() const noexcept { return reinterpret_cast<ImTextureID>(srv_); }
    int Width() const noexcept { return width_; }
    int Height() const noexcept { return height_; }

    void Reset(ID3D11ShaderResourceView* srv, int w, int h) noexcept {
        Release();
        srv_ = srv;
        width_ = w;
        height_ = h;
    }

    void Release() noexcept {
        if (srv_) {
            srv_->Release();
            srv_ = nullptr;
        }
        width_ = 0;
        height_ = 0;
    }

private:
    ID3D11ShaderResourceView* srv_ = nullptr;
    int width_ = 0;
    int height_ = 0;
};

// Loads PNG/JPG using native Windows Imaging Component (also probes .png / .jpg alternatives)
Texture LoadTextureFromFile(ID3D11Device* device, const std::filesystem::path& path);

// Draws texture preserving aspect ratio (CSS background-size: cover)
void DrawCoverImage(ImDrawList* dl,
                    const Texture& tex,
                    const ImVec2& min,
                    const ImVec2& max,
                    float alpha = 1.0f,
                    float rounding = 0.0f);

} // namespace mcl::ui
