#include "AppVersion.h"
#include "config/Config.h"
#include "core/Encoding.h"
#include "core/Logger.h"
#include "core/WinHandles.h"
#include "i18n/I18n.h"
#include "installer_pkg/ArchiveFormat.h"
#include "resource.h"

#include <imgui.h>
#include <imgui_impl_dx11.h>
#include <imgui_impl_win32.h>

#include <windows.h>
#include <compressapi.h>
#include <d3d11.h>
#include <dwmapi.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shobjidl.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam);

namespace fs = std::filesystem;

namespace {

constexpr int kWinW = 720;
constexpr int kWinH = 480;
constexpr const wchar_t* kUninstallRegKey = L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\ApexNativeMC";

ID3D11Device* g_device = nullptr;
ID3D11DeviceContext* g_context = nullptr;
IDXGISwapChain* g_swapChain = nullptr;
ID3D11RenderTargetView* g_rtv = nullptr;
HWND g_hwnd = nullptr;
HICON g_iconBig = nullptr;
HICON g_iconSmall = nullptr;

std::string ReadEnvUtf8(const wchar_t* name) {
    DWORD needed = GetEnvironmentVariableW(name, nullptr, 0);
    if (needed == 0) return {};
    std::wstring buf(needed, L'\0');
    DWORD len = GetEnvironmentVariableW(name, buf.data(), needed);
    if (len == 0) return {};
    buf.resize(len);
    return mcl::core::WideToUtf8(buf);
}

fs::path GetSelfExePath() {
    std::vector<wchar_t> buf(MAX_PATH, L'\0');
    for (;;) {
        const DWORD len = GetModuleFileNameW(nullptr, buf.data(), static_cast<DWORD>(buf.size()));
        if (len == 0) return {};
        if (len < buf.size() - 1) return fs::path(std::wstring(buf.data(), len));
        buf.resize(buf.size() * 2);
    }
}

void WriteStdout(const std::string& msg) {
    HANDLE hOut = GetStdHandle(STD_OUTPUT_HANDLE);
    if (hOut && hOut != INVALID_HANDLE_VALUE) {
        DWORD written = 0;
        WriteFile(hOut, msg.data(), static_cast<DWORD>(msg.size()), &written, nullptr);
    }
}

void CreateRenderTarget() {
    ID3D11Texture2D* back = nullptr;
    if (SUCCEEDED(g_swapChain->GetBuffer(0, IID_PPV_ARGS(&back))) && back) {
        g_device->CreateRenderTargetView(back, nullptr, &g_rtv);
        back->Release();
    }
}

void CleanupRenderTarget() {
    if (g_rtv) { g_rtv->Release(); g_rtv = nullptr; }
}

bool CreateDeviceD3D(HWND hWnd, HRESULT& outHr) {
    DXGI_SWAP_CHAIN_DESC sd{};
    sd.BufferCount = 2;
    sd.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    sd.BufferDesc.RefreshRate.Numerator = 60;
    sd.BufferDesc.RefreshRate.Denominator = 1;
    sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    sd.OutputWindow = hWnd;
    sd.SampleDesc.Count = 1;
    sd.Windowed = TRUE;
    sd.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;

    D3D_FEATURE_LEVEL fl{};
    const D3D_FEATURE_LEVEL fls[3] = {D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_1, D3D_FEATURE_LEVEL_10_0};
    HRESULT hr = D3D11CreateDeviceAndSwapChain(
        nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, fls, 3, D3D11_SDK_VERSION,
        &sd, &g_swapChain, &g_device, &fl, &g_context);
    if (FAILED(hr)) {
        mcl::core::log::Warn("Setup", "DX11 hardware failed, falling back to WARP (hr=" + std::to_string(hr) + ")");
        hr = D3D11CreateDeviceAndSwapChain(
            nullptr, D3D_DRIVER_TYPE_WARP, nullptr, 0, fls, 3, D3D11_SDK_VERSION,
            &sd, &g_swapChain, &g_device, &fl, &g_context);
    }
    outHr = hr;
    if (FAILED(hr)) return false;
    CreateRenderTarget();
    return true;
}

void EnableDpiAwarenessSafe() {
    using SetDpiCtxFn = BOOL(WINAPI*)(HANDLE);
    HMODULE user32 = GetModuleHandleW(L"user32.dll");
    if (user32) {
        auto fn = reinterpret_cast<SetDpiCtxFn>(GetProcAddress(user32, "SetProcessDpiAwarenessContext"));
        if (fn && fn(reinterpret_cast<HANDLE>(-4))) return;
    }
    SetProcessDPIAware();
}

fs::path GetWindowsFontsDir() {
    wchar_t winDir[MAX_PATH]{};
    const UINT len = GetWindowsDirectoryW(winDir, MAX_PATH);
    if (len > 0 && len < MAX_PATH) {
        return fs::path(winDir) / L"Fonts";
    }
    return fs::path(L"C:\\Windows\\Fonts");
}

void CleanupDeviceD3D() {
    CleanupRenderTarget();
    if (g_swapChain) { g_swapChain->Release(); g_swapChain = nullptr; }
    if (g_context) { g_context->Release(); g_context = nullptr; }
    if (g_device) { g_device->Release(); g_device = nullptr; }
}

LRESULT WINAPI WndProc(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    if (ImGui_ImplWin32_WndProcHandler(hWnd, msg, wParam, lParam)) return true;
    if (msg == WM_SIZE && g_device && wParam != SIZE_MINIMIZED) {
        CleanupRenderTarget();
        g_swapChain->ResizeBuffers(0, LOWORD(lParam), HIWORD(lParam), DXGI_FORMAT_UNKNOWN, 0);
        CreateRenderTarget();
        return 0;
    }
    if (msg == WM_SYSCOMMAND && (wParam & 0xfff0) == SC_KEYMENU) return 0;
    if (msg == WM_DESTROY) {
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(hWnd, msg, wParam, lParam);
}

void DrawIconCube(ImDrawList* dl, const ImVec2& center, float size, ImU32 color) {
    const float r = size * 0.44f;
    const float dx = r * 0.866f;
    const float dy = r * 0.50f;
    const ImVec2 top(center.x, center.y - r);
    const ImVec2 topR(center.x + dx, center.y - dy);
    const ImVec2 botR(center.x + dx, center.y + dy);
    const ImVec2 bot(center.x, center.y + r);
    const ImVec2 botL(center.x - dx, center.y + dy);
    const ImVec2 topL(center.x - dx, center.y - dy);
    dl->AddQuadFilled(top, topR, center, topL, (color & 0x00FFFFFFu) | 0x44000000u);
    dl->AddLine(top, topR, color, 2.0f);
    dl->AddLine(topR, botR, color, 2.0f);
    dl->AddLine(botR, bot, color, 2.0f);
    dl->AddLine(bot, botL, color, 2.0f);
    dl->AddLine(botL, topL, color, 2.0f);
    dl->AddLine(topL, top, color, 2.0f);
    dl->AddLine(center, topL, color, 1.8f);
    dl->AddLine(center, topR, color, 1.8f);
    dl->AddLine(center, bot, color, 1.8f);
}

void DrawGradientRect(ImDrawList* dl, const ImVec2& min, const ImVec2& max,
                      const ImVec4& colL, const ImVec4& colR, float rounding) {
    const ImU32 cL = ImGui::ColorConvertFloat4ToU32(colL);
    const ImU32 cR = ImGui::ColorConvertFloat4ToU32(colR);
    if (rounding <= 0.5f) {
        dl->AddRectFilledMultiColor(min, max, cL, cR, cR, cL);
        return;
    }
    dl->AddRectFilled(min, max, cL, rounding);
    const float w = max.x - min.x;
    constexpr int kSlices = 14;
    for (int i = 0; i < kSlices; ++i) {
        const float t0 = static_cast<float>(i) / static_cast<float>(kSlices);
        const float t1 = static_cast<float>(i + 1) / static_cast<float>(kSlices);
        const float tm = 0.5f * (t0 + t1);
        ImVec4 col(colL.x + (colR.x - colL.x) * tm,
                   colL.y + (colR.y - colL.y) * tm,
                   colL.z + (colR.z - colL.z) * tm,
                   colL.w + (colR.w - colL.w) * tm);
        ImDrawFlags fl = ImDrawFlags_RoundCornersNone;
        if (i == 0) fl = ImDrawFlags_RoundCornersLeft;
        else if (i == kSlices - 1) fl = ImDrawFlags_RoundCornersRight;
        dl->AddRectFilled(ImVec2(min.x + w * t0, min.y), ImVec2(min.x + w * t1 + 0.5f, max.y),
                          ImGui::ColorConvertFloat4ToU32(col), (i == 0 || i == kSlices - 1) ? rounding : 0.0f, fl);
    }
}

bool CreateShortcutLnk(const fs::path& targetExe,
                       const std::wstring& args,
                       const fs::path& workingDir,
                       const fs::path& shortcutPath,
                       const std::wstring& description,
                       const fs::path& iconPath = {}) {
    mcl::core::ScopedComInit com;
    std::error_code ec;
    fs::create_directories(shortcutPath.parent_path(), ec);

    IShellLinkW* psl = nullptr;
    if (FAILED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&psl))) || !psl) {
        return false;
    }
    psl->SetPath(targetExe.c_str());
    if (!args.empty()) psl->SetArguments(args.c_str());
    psl->SetWorkingDirectory(workingDir.c_str());
    psl->SetDescription(description.c_str());
    const fs::path effectiveIcon = (!iconPath.empty() && fs::is_regular_file(iconPath, ec)) ? iconPath : targetExe;
    psl->SetIconLocation(effectiveIcon.c_str(), 0);

    IPersistFile* ppf = nullptr;
    bool ok = false;
    if (SUCCEEDED(psl->QueryInterface(IID_PPV_ARGS(&ppf))) && ppf) {
        ok = SUCCEEDED(ppf->Save(shortcutPath.c_str(), TRUE));
        ppf->Release();
    }
    psl->Release();
    return ok;
}

fs::path GetKnownFolder(REFKNOWNFOLDERID id) {
    PWSTR raw = nullptr;
    fs::path out;
    if (SUCCEEDED(SHGetKnownFolderPath(id, 0, nullptr, &raw)) && raw) {
        out = fs::path(raw);
        CoTaskMemFree(raw);
    }
    return out;
}

std::string BrowseForFolder(HWND owner, const std::string& title) {
    mcl::core::ScopedComInit com;
    IFileDialog* pfd = nullptr;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&pfd))) || !pfd) {
        return {};
    }
    DWORD opts = 0;
    pfd->GetOptions(&opts);
    pfd->SetOptions(opts | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST);
    const std::wstring wTitle = mcl::core::Utf8ToWide(title);
    pfd->SetTitle(wTitle.c_str());

    std::string result;
    if (SUCCEEDED(pfd->Show(owner))) {
        IShellItem* psi = nullptr;
        if (SUCCEEDED(pfd->GetResult(&psi)) && psi) {
            PWSTR path = nullptr;
            if (SUCCEEDED(psi->GetDisplayName(SIGDN_FILESYSPATH, &path)) && path) {
                result = mcl::core::WideToUtf8(path);
                CoTaskMemFree(path);
            }
            psi->Release();
        }
    }
    pfd->Release();
    return result;
}

bool ExtractEmbeddedPayload(const fs::path& selfExe,
                            const fs::path& destDir,
                            uint64_t* outPayloadOffset,
                            size_t* outFileCount,
                            uint64_t* outTotalBytes,
                            std::function<void(float, const std::string&)> progressCb,
                            std::string& outError) {
    std::ifstream in(selfExe, std::ios::binary | std::ios::ate);
    if (!in.is_open()) {
        outError = mcl::i18n::Tr("Не удалось открыть файл установщика.", "Failed to open installer file.");
        return false;
    }
    const std::streamoff totalFileSize = in.tellg();
    if (totalFileSize < static_cast<std::streamoff>(sizeof(mcl::pkg::PayloadFooter))) {
        outError = mcl::i18n::Tr("Архив установщика повреждён (слишком маленький размер).", "Installer archive is corrupted (file too small).");
        return false;
    }

    in.seekg(totalFileSize - static_cast<std::streamoff>(sizeof(mcl::pkg::PayloadFooter)));
    mcl::pkg::PayloadFooter footer{};
    in.read(reinterpret_cast<char*>(&footer), sizeof(footer));
    if (!in || std::memcmp(footer.magic, mcl::pkg::kFooterMagic, sizeof(footer.magic)) != 0) {
        outError = mcl::i18n::Tr("Не найдены данные пакета внутри установщика.", "Installer payload data not found.");
        return false;
    }
    if (footer.payloadOffset + footer.compressedSize + sizeof(footer) != static_cast<uint64_t>(totalFileSize)) {
        outError = mcl::i18n::Tr("Контрольная структура архива установщика повреждена.", "Installer archive footer checksum mismatch.");
        return false;
    }

    if (outPayloadOffset) *outPayloadOffset = footer.payloadOffset;

    std::vector<uint8_t> compressed(static_cast<size_t>(footer.compressedSize));
    in.seekg(static_cast<std::streamoff>(footer.payloadOffset));
    in.read(reinterpret_cast<char*>(compressed.data()), static_cast<std::streamsize>(compressed.size()));
    if (!in) {
        outError = mcl::i18n::Tr("Ошибка чтения сжатых данных из установщика.", "Failed to read compressed installer payload.");
        return false;
    }

    DECOMPRESSOR_HANDLE decomp = nullptr;
    if (!CreateDecompressor(COMPRESS_ALGORITHM_MSZIP, nullptr, &decomp) || !decomp) {
        outError = std::string(mcl::i18n::Tr("Ошибка инициализации распаковщика Windows (", "Failed to initialize Windows decompressor (")) + std::to_string(GetLastError()) + ").";
        return false;
    }

    std::vector<uint8_t> raw(static_cast<size_t>(footer.rawSize));
    SIZE_T rawRead = 0;
    if (!Decompress(decomp, compressed.data(), compressed.size(), raw.data(), raw.size(), &rawRead) ||
        rawRead != raw.size()) {
        const DWORD err = GetLastError();
        CloseDecompressor(decomp);
        outError = std::string(mcl::i18n::Tr("Ошибка распаковки архива (", "Failed to decompress archive (")) + std::to_string(err) + ").";
        return false;
    }
    CloseDecompressor(decomp);

    size_t cursor = 0;
    auto readPod = [&](auto& dst) -> bool {
        if (cursor + sizeof(dst) > raw.size()) return false;
        std::memcpy(&dst, raw.data() + cursor, sizeof(dst));
        cursor += sizeof(dst);
        return true;
    };

    if (raw.size() < sizeof(mcl::pkg::kArchiveMagic) ||
        std::memcmp(raw.data(), mcl::pkg::kArchiveMagic, sizeof(mcl::pkg::kArchiveMagic)) != 0) {
        outError = mcl::i18n::Tr("Неверный формат внутреннего архива.", "Invalid internal archive format.");
        return false;
    }
    cursor = sizeof(mcl::pkg::kArchiveMagic);

    uint32_t fileCount = 0;
    if (!readPod(fileCount) || fileCount == 0) {
        outError = mcl::i18n::Tr("Архив установщика пуст.", "Installer archive is empty.");
        return false;
    }

    std::error_code ec;
    fs::create_directories(destDir, ec);

    size_t extracted = 0;
    uint64_t totalBytes = 0;

    for (uint32_t i = 0; i < fileCount; ++i) {
        uint32_t pathLen = 0;
        if (!readPod(pathLen) || pathLen == 0 || cursor + pathLen > raw.size()) {
            outError = mcl::i18n::Tr("Повреждена запись пути в архиве.", "Corrupted path entry in archive.");
            return false;
        }
        const std::string relPath(reinterpret_cast<const char*>(raw.data() + cursor), pathLen);
        cursor += pathLen;

        if (!mcl::core::IsSafeRelativePath(relPath)) {
            outError = std::string(mcl::i18n::Tr("Обнаружен небезопасный путь в архиве: ", "Unsafe path in archive: ")) + relPath;
            return false;
        }

        uint64_t dataLen = 0;
        if (!readPod(dataLen) || cursor + dataLen > raw.size()) {
            outError = std::string(mcl::i18n::Tr("Повреждено содержимое файла в архиве: ", "Corrupted file data in archive: ")) + relPath;
            return false;
        }

        if (progressCb) {
            const float pr = static_cast<float>(i) / static_cast<float>(fileCount);
            progressCb(pr, std::string(mcl::i18n::Tr("Распаковка: ", "Extracting: ")) + relPath);
        }

        const fs::path dst = destDir / mcl::core::Utf8ToPath(relPath);
        if (dst.has_parent_path()) {
            fs::create_directories(dst.parent_path(), ec);
        }
        std::ofstream out(dst, std::ios::binary | std::ios::trunc);
        if (!out.is_open()) {
            outError = std::string(mcl::i18n::Tr("Не удалось записать файл: ", "Failed to write file: ")) + relPath + mcl::i18n::Tr(" (возможно, программа запущена).", " (is the app running?).");
            return false;
        }
        if (dataLen > 0) {
            out.write(reinterpret_cast<const char*>(raw.data() + cursor), static_cast<std::streamsize>(dataLen));
        }
        out.flush();
        if (!out) {
            outError = std::string(mcl::i18n::Tr("Ошибка записи на диск: ", "Disk write error: ")) + relPath;
            return false;
        }
        cursor += static_cast<size_t>(dataLen);
        ++extracted;
        totalBytes += dataLen;
    }

    if (outFileCount) *outFileCount = extracted;
    if (outTotalBytes) *outTotalBytes = totalBytes;
    if (progressCb) progressCb(1.0f, mcl::i18n::Tr("Файлы успешно установлены", "Files installed successfully"));
    return true;
}

bool WriteCompactUninstaller(const fs::path& selfExe, uint64_t payloadOffset, const fs::path& destUninstallExe) {
    std::ifstream in(selfExe, std::ios::binary);
    if (!in.is_open()) return false;
    std::ofstream out(destUninstallExe, std::ios::binary | std::ios::trunc);
    if (!out.is_open()) return false;

    std::vector<char> buf(64 * 1024);
    uint64_t remaining = payloadOffset;
    while (remaining > 0) {
        const size_t chunk = static_cast<size_t>(std::min<uint64_t>(remaining, buf.size()));
        in.read(buf.data(), static_cast<std::streamsize>(chunk));
        const std::streamsize got = in.gcount();
        if (got <= 0) return false;
        out.write(buf.data(), got);
        if (!out) return false;
        remaining -= static_cast<uint64_t>(got);
    }
    out.flush();
    return static_cast<bool>(out);
}

void WriteRegString(HKEY hKey, const wchar_t* name, const std::wstring& value) {
    RegSetValueExW(hKey, name, 0, REG_SZ,
                   reinterpret_cast<const BYTE*>(value.c_str()),
                   static_cast<DWORD>((value.size() + 1) * sizeof(wchar_t)));
}

void WriteRegDword(HKEY hKey, const wchar_t* name, DWORD value) {
    RegSetValueExW(hKey, name, 0, REG_DWORD,
                   reinterpret_cast<const BYTE*>(&value),
                   sizeof(value));
}

void RegisterUninstaller(const fs::path& installDir, uint64_t totalBytes) {
    HKEY hKey = nullptr;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, kUninstallRegKey, 0, nullptr, 0, KEY_WRITE, nullptr, &hKey, nullptr) != ERROR_SUCCESS) {
        return;
    }
    const fs::path appExe = installDir / L"ApexNativeMC.exe";
    const fs::path uninstExe = installDir / L"Uninstall.exe";
    const fs::path icoPath = installDir / L"assets" / L"apex.ico";
    std::error_code ec;
    const fs::path displayIcon = fs::is_regular_file(icoPath, ec) ? icoPath : appExe;
    const std::wstring uninstCmd = L"\"" + uninstExe.wstring() + L"\" --uninstall";
    const std::wstring verW = mcl::core::Utf8ToWide(mcl::app::kAppVersion);

    WriteRegString(hKey, L"DisplayName", L"Apex Native MC");
    WriteRegString(hKey, L"DisplayVersion", verW);
    WriteRegString(hKey, L"Publisher", L"Apex Native MC");
    WriteRegString(hKey, L"DisplayIcon", displayIcon.wstring());
    WriteRegString(hKey, L"InstallLocation", installDir.wstring());
    WriteRegString(hKey, L"UninstallString", uninstCmd);
    WriteRegDword(hKey, L"EstimatedSize", static_cast<DWORD>(totalBytes / 1024ULL));
    WriteRegDword(hKey, L"NoModify", 1);
    WriteRegDword(hKey, L"NoRepair", 1);
    RegCloseKey(hKey);
}

void RemoveShortcuts() {
    std::error_code ec;
    const fs::path desktop = GetKnownFolder(FOLDERID_Desktop);
    if (!desktop.empty()) fs::remove(desktop / L"Apex Native MC.lnk", ec);
    const fs::path programs = GetKnownFolder(FOLDERID_Programs);
    if (!programs.empty()) {
        fs::remove(programs / L"Apex Native MC.lnk", ec);
        fs::remove_all(programs / L"Apex Native MC", ec);
    }
}

} // namespace

int APIENTRY wWinMain(HINSTANCE hInstance, HINSTANCE, LPWSTR, int) {
    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    bool uninstallMode = false;
    std::wstring testExtractDir;
    if (argv) {
        for (int i = 1; i < argc; ++i) {
            if (wcscmp(argv[i], L"--uninstall") == 0) {
                uninstallMode = true;
            } else if (wcscmp(argv[i], L"--test-extract") == 0 && i + 1 < argc) {
                testExtractDir = argv[++i];
            }
        }
        LocalFree(argv);
    }

    const fs::path selfExe = GetSelfExePath();

    // Headless verification mode (no registry, no shortcuts, no GUI)
    if (!testExtractDir.empty()) {
        uint64_t offset = 0, totalBytes = 0;
        size_t fileCount = 0;
        std::string err;
        const bool ok = ExtractEmbeddedPayload(selfExe, fs::path(testExtractDir),
                                               &offset, &fileCount, &totalBytes, {}, err);
        if (!ok) {
            WriteStdout("[FAIL] " + err + "\n");
            return 1;
        }
        WriteStdout("[OK] Extracted " + std::to_string(fileCount) + " files (" +
                    std::to_string(totalBytes) + " bytes) to " +
                    mcl::core::WideToUtf8(testExtractDir) + "\n");
        return 0;
    }

    const HRESULT comHr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    const std::string tempEnv = ReadEnvUtf8(L"TEMP");
    const fs::path setupLogPath = (tempEnv.empty() ? fs::temp_directory_path() : mcl::core::Utf8ToPath(tempEnv)) / L"apex_setup.log";
    mcl::core::log::Init(setupLogPath, 3);
    mcl::core::log::Info("Setup", std::string("Apex Native MC Setup ") + mcl::app::kAppVersionDisplay + " starting");

    EnableDpiAwarenessSafe();

    g_iconBig = static_cast<HICON>(LoadImageW(hInstance, MAKEINTRESOURCEW(IDI_APP_ICON), IMAGE_ICON, 256, 256, LR_DEFAULTCOLOR));
    if (!g_iconBig) g_iconBig = static_cast<HICON>(LoadImageW(hInstance, MAKEINTRESOURCEW(IDI_APP_ICON), IMAGE_ICON, 48, 48, LR_DEFAULTCOLOR));
    g_iconSmall = static_cast<HICON>(LoadImageW(hInstance, MAKEINTRESOURCEW(IDI_APP_ICON), IMAGE_ICON, 32, 32, LR_DEFAULTCOLOR));

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.style = CS_CLASSDC;
    wc.lpfnWndProc = WndProc;
    wc.hInstance = hInstance;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hIcon = g_iconBig ? g_iconBig : LoadIconW(hInstance, MAKEINTRESOURCEW(IDI_APP_ICON));
    wc.hIconSm = g_iconSmall ? g_iconSmall : wc.hIcon;
    wc.lpszClassName = L"ApexSetupWndClass";
    RegisterClassExW(&wc);

    const DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX;
    RECT wr{0, 0, kWinW, kWinH};
    AdjustWindowRect(&wr, style, FALSE);
    const int winOuterW = wr.right - wr.left;
    const int winOuterH = wr.bottom - wr.top;
    const int sx = (GetSystemMetrics(SM_CXSCREEN) - winOuterW) / 2;
    const int sy = (GetSystemMetrics(SM_CYSCREEN) - winOuterH) / 2;

    // Detect initial language from existing launcher_config.json or HKCU preference
    {
        std::string initLang;
        std::vector<fs::path> probePaths;
        probePaths.push_back(selfExe.parent_path() / L"launcher_config.json");
        const std::string localAppProbe = ReadEnvUtf8(L"LOCALAPPDATA");
        if (!localAppProbe.empty()) {
            probePaths.push_back(mcl::core::Utf8ToPath(localAppProbe) / L"ApexNativeMC" / L"launcher_config.json");
        }
        const std::string appDataProbe = ReadEnvUtf8(L"APPDATA");
        if (!appDataProbe.empty()) {
            probePaths.push_back(mcl::core::Utf8ToPath(appDataProbe) / L"ApexNativeMC" / L"launcher_config.json");
        }
        std::error_code langEc;
        for (const auto& candidate : probePaths) {
            if (fs::is_regular_file(candidate, langEc)) {
                initLang = mcl::config::LoadConfig(candidate).language;
                break;
            }
        }
        if (initLang.empty()) {
            initLang = mcl::config::ReadPreferredLanguage();
        }
        mcl::i18n::SetLangCode(initLang);
    }

    auto makeTitle = [&]() -> const wchar_t* {
        if (uninstallMode) {
            return mcl::i18n::IsEn() ? L"Uninstall Apex Native MC" : L"Удаление Apex Native MC";
        }
        return mcl::i18n::IsEn() ? L"Apex Native MC Setup" : L"Установка Apex Native MC";
    };
    const wchar_t* title = makeTitle();

    g_hwnd = CreateWindowExW(0, wc.lpszClassName, title, style,
                             sx, sy, winOuterW, winOuterH, nullptr, nullptr, hInstance, nullptr);
    if (!g_hwnd) return 1;
    auto updateWindowTitle = [&]() {
        if (g_hwnd) SetWindowTextW(g_hwnd, makeTitle());
    };
    bool userChangedLangInSetup = false;
    if (g_iconBig)   SendMessageW(g_hwnd, WM_SETICON, ICON_BIG, reinterpret_cast<LPARAM>(g_iconBig));
    if (g_iconSmall) SendMessageW(g_hwnd, WM_SETICON, ICON_SMALL, reinterpret_cast<LPARAM>(g_iconSmall));

    const BOOL darkTitle = TRUE;
    DwmSetWindowAttribute(g_hwnd, 20, &darkTitle, sizeof(darkTitle));

    HRESULT dxHr = S_OK;
    if (!CreateDeviceD3D(g_hwnd, dxHr)) {
        mcl::core::log::Error("Setup", "Failed to create DX11 device (hr=" + std::to_string(dxHr) + ")");
        mcl::core::log::Shutdown();
        MessageBoxW(nullptr, L"Failed to initialize DirectX 11.\nSee %TEMP%\\apex_setup.log for details.", L"Apex Native MC Setup", MB_OK | MB_ICONERROR);
        CleanupDeviceD3D();
        DestroyWindow(g_hwnd);
        if (SUCCEEDED(comHr)) CoUninitialize();
        return 1;
    }

    ShowWindow(g_hwnd, SW_SHOWDEFAULT);
    UpdateWindow(g_hwnd);

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;

    ImFontGlyphRangesBuilder builder;
    builder.AddRanges(io.Fonts->GetGlyphRangesCyrillic());
    static const ImWchar kExtra[] = {0x2010, 0x2027, 0x2190, 0x2195, 0x2713, 0x2718, 0};
    builder.AddRanges(kExtra);
    ImVector<ImWchar> ranges;
    builder.BuildRanges(&ranges);

    const fs::path fontsDir = GetWindowsFontsDir();
    auto loadFont = [&](const wchar_t* filename, float sz) -> ImFont* {
        const fs::path full = fontsDir / filename;
        std::error_code ec;
        if (!fs::is_regular_file(full, ec)) return nullptr;
        const std::string utf8 = mcl::core::PathToUtf8(full);
        ImFontConfig cfg;
        cfg.OversampleH = 3;
        cfg.OversampleV = 2;
        cfg.PixelSnapH = true;
        return io.Fonts->AddFontFromFileTTF(utf8.c_str(), sz, &cfg, ranges.Data);
    };
    ImFont* fontSmall = loadFont(L"segoeui.ttf", 13.0f);
    if (!fontSmall) fontSmall = loadFont(L"arial.ttf", 13.0f);
    if (!fontSmall) fontSmall = loadFont(L"tahoma.ttf", 13.0f);
    ImFont* fontReg   = loadFont(L"segoeui.ttf", 15.5f);
    if (!fontReg) fontReg = loadFont(L"arial.ttf", 15.5f);
    if (!fontReg) fontReg = loadFont(L"tahoma.ttf", 15.5f);
    ImFont* fontBold  = loadFont(L"segoeuib.ttf", 16.5f);
    if (!fontBold) fontBold = loadFont(L"arialbd.ttf", 16.5f);
    ImFont* fontTitle = loadFont(L"segoeuib.ttf", 24.0f);
    if (!fontTitle) fontTitle = loadFont(L"arialbd.ttf", 24.0f);
    if (!fontReg) fontReg = io.Fonts->AddFontDefault();
    if (!fontSmall) fontSmall = fontReg;
    if (!fontBold) fontBold = fontReg;
    if (!fontTitle) fontTitle = fontBold;
    io.FontDefault = fontReg;

    // Obsidian Dark styling
    ImGuiStyle& s = ImGui::GetStyle();
    s.WindowRounding = 0.0f;
    s.ChildRounding = 10.0f;
    s.FrameRounding = 8.0f;
    s.WindowPadding = ImVec2(24, 20);
    s.FramePadding = ImVec2(12, 5.5f);
    s.ButtonTextAlign = ImVec2(0.5f, 0.5f);
    s.ItemSpacing = ImVec2(10, 10);
    s.Colors[ImGuiCol_WindowBg]      = ImVec4(0.055f, 0.060f, 0.088f, 1.0f);
    s.Colors[ImGuiCol_Text]          = ImVec4(0.95f, 0.96f, 0.99f, 1.0f);
    s.Colors[ImGuiCol_TextDisabled]  = ImVec4(0.55f, 0.59f, 0.70f, 1.0f);
    s.Colors[ImGuiCol_FrameBg]       = ImVec4(0.11f, 0.12f, 0.17f, 1.0f);
    s.Colors[ImGuiCol_FrameBgHovered]= ImVec4(0.15f, 0.17f, 0.24f, 1.0f);
    s.Colors[ImGuiCol_Button]        = ImVec4(0.14f, 0.15f, 0.22f, 1.0f);
    s.Colors[ImGuiCol_ButtonHovered] = ImVec4(0.20f, 0.22f, 0.31f, 1.0f);
    s.Colors[ImGuiCol_CheckMark]     = ImVec4(0.42f, 0.36f, 0.91f, 1.0f);
    s.Colors[ImGuiCol_Border]        = ImVec4(0.20f, 0.22f, 0.31f, 1.0f);

    const ImVec4 accentL(0.424f, 0.361f, 0.906f, 1.0f); // #6C5CE7
    const ImVec4 accentR(0.290f, 0.565f, 0.886f, 1.0f); // #4A90E2
    const ImVec4 mutedCol(0.64f, 0.68f, 0.79f, 1.0f);
    const ImVec4 okCol(0.20f, 0.82f, 0.48f, 1.0f);
    const ImVec4 errCol(0.93f, 0.31f, 0.36f, 1.0f);

    ImGui_ImplWin32_Init(g_hwnd);
    ImGui_ImplDX11_Init(g_device, g_context);

    // State
    enum class Stage { Welcome, Working, Done, Error };
    Stage stage = Stage::Welcome;
    float stageAnim = 0.0f;
    float workElapsed = 0.0f;
    float displayProgress = 0.0f;

    char installDirBuf[512]{};
    {
        std::string localApp = ReadEnvUtf8(L"LOCALAPPDATA");
        fs::path defDir = localApp.empty() ? fs::path("C:\\ApexNativeMC")
                                           : (mcl::core::Utf8ToPath(localApp) / "ApexNativeMC");
        if (uninstallMode) {
            defDir = selfExe.parent_path();
        }
        std::snprintf(installDirBuf, sizeof(installDirBuf), "%s", mcl::core::PathToUtf8(defDir).c_str());
    }
    bool optDesktop = true;
    bool optStartMenu = true;
    bool optLaunchAfter = true;
    bool optDeleteUserData = false;

    std::atomic<float> progress{0.0f};
    std::atomic<bool> workerDone{false};
    std::atomic<bool> workerOk{false};
    std::mutex statusMutex;
    std::string statusText;
    std::string errorText;
    std::jthread worker;

    auto easeOutCubic = [](float t) {
        const float u = 1.0f - std::clamp(t, 0.0f, 1.0f);
        return 1.0f - u * u * u;
    };

    bool done = false;
    while (!done) {
        MSG msg;
        while (PeekMessageW(&msg, nullptr, 0U, 0U, PM_REMOVE)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
            if (msg.message == WM_QUIT) done = true;
        }
        if (done) break;

        ImGui_ImplDX11_NewFrame();
        ImGui_ImplWin32_NewFrame();
        ImGui::NewFrame();

        const float dt = std::clamp(io.DeltaTime, 0.0f, 0.05f);
        stageAnim = std::min(1.0f, stageAnim + dt / 0.30f);
        const float stageEased = easeOutCubic(stageAnim);
        const float slideY = (1.0f - stageEased) * 14.0f;

        if (stage == Stage::Working) {
            workElapsed += dt;
            const float target = workerDone.load(std::memory_order_acquire)
                ? 1.0f
                : std::clamp(progress.load(std::memory_order_acquire), 0.08f, 0.96f);
            displayProgress += (target - displayProgress) * std::min(1.0f, dt * 7.5f);
            if (workerDone.load(std::memory_order_acquire) && workElapsed >= 0.78f && displayProgress >= 0.985f) {
                if (worker.joinable()) worker.join();
                displayProgress = 1.0f;
                stage = workerOk.load(std::memory_order_acquire) ? Stage::Done : Stage::Error;
                stageAnim = 0.0f;
            }
        }

        const ImVec2 disp = io.DisplaySize;
        ImGui::SetNextWindowPos(ImVec2(0, 0));
        ImGui::SetNextWindowSize(disp);
        ImGui::Begin("##SetupRoot", nullptr,
                     ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                     ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoSavedSettings);

        ImDrawList* dl = ImGui::GetWindowDrawList();
        const ImVec2 logoMin(34, 28);
        const ImVec2 logoMax(86, 80);
        DrawGradientRect(dl, logoMin, logoMax, accentL, accentR, 14.0f);
        DrawIconCube(dl, ImVec2(60, 54), 30.0f, IM_COL32_WHITE);

        dl->AddText(fontTitle, fontTitle->FontSize, ImVec2(104, 28),
                    IM_COL32(242, 245, 255, 255),
                    uninstallMode ? mcl::i18n::Tr("Удаление Apex Native MC", "Uninstall Apex Native MC") : "Apex Native MC");
        const std::string subTitle = uninstallMode
            ? mcl::i18n::Tr("Удаление лаунчера с этого компьютера", "Remove launcher from this PC")
            : (std::string(mcl::i18n::Tr("Установщик • версия ", "Installer • version ")) + mcl::app::kAppVersionDisplay);
        dl->AddText(fontSmall, fontSmall->FontSize, ImVec2(104, 60),
                    ImGui::ColorConvertFloat4ToU32(mutedCol), subTitle.c_str());

        // Top-right RU | EN language switcher pills
        {
            const bool isEn = mcl::i18n::IsEn();
            ImGui::SetCursorPos(ImVec2(disp.x - 134.0f, 38.0f));
            if (!isEn) ImGui::PushStyleColor(ImGuiCol_Button, accentL);
            if (ImGui::Button("RU##st_ru", ImVec2(46, 28))) {
                mcl::i18n::SetLang(mcl::i18n::Lang::Ru);
                mcl::config::WritePreferredLanguage("ru");
                userChangedLangInSetup = true;
                updateWindowTitle();
            }
            if (!isEn) ImGui::PopStyleColor();
            ImGui::SameLine(0, 6);
            if (isEn) ImGui::PushStyleColor(ImGuiCol_Button, accentL);
            if (ImGui::Button("EN##st_en", ImVec2(46, 28))) {
                mcl::i18n::SetLang(mcl::i18n::Lang::En);
                mcl::config::WritePreferredLanguage("en");
                userChangedLangInSetup = true;
                updateWindowTitle();
            }
            if (isEn) ImGui::PopStyleColor();
        }

        dl->AddLine(ImVec2(28, 98), ImVec2(disp.x - 28, 98), IM_COL32(52, 57, 79, 255), 1.0f);

        ImGui::PushStyleVar(ImGuiStyleVar_Alpha, stageEased);
        ImGui::SetCursorPos(ImVec2(34, 118 + slideY));
        if (!uninstallMode) {
            if (stage == Stage::Welcome) {
                ImGui::TextUnformatted(mcl::i18n::Tr("Папка установки:", "Install folder:"));
                ImGui::SetCursorPosX(34);
                ImGui::SetNextItemWidth(disp.x - 186.0f);
                ImGui::InputText("##inst_dir", installDirBuf, sizeof(installDirBuf));
                ImGui::SameLine(0, 10);
                if (ImGui::Button(mcl::i18n::Tr("Обзор...", "Browse..."), ImVec2(108, 30))) {
                    const std::string chosen = BrowseForFolder(g_hwnd, mcl::i18n::Tr("Выберите папку для установки Apex Native MC", "Select install folder for Apex Native MC"));
                    if (!chosen.empty()) {
                        fs::path p = mcl::core::Utf8ToPath(chosen);
                        if (mcl::core::ToLowerAscii(mcl::core::PathToUtf8(p.filename())) != "apexnativemc") {
                            p /= "ApexNativeMC";
                        }
                        std::snprintf(installDirBuf, sizeof(installDirBuf), "%s", mcl::core::PathToUtf8(p).c_str());
                    }
                }

                ImGui::Spacing();
                ImGui::SetCursorPosX(34);
                ImGui::PushFont(fontSmall);
                ImGui::PushTextWrapPos(disp.x - 38.0f);
                ImGui::TextColored(mutedCol, "%s", mcl::i18n::Tr(
                    "Сборки и кэш Minecraft хранятся в собственной папке лаунчера, отдельно от .minecraft. "
                    "Ваши существующие миры и моды в других лаунчерах не затрагиваются.",
                    "Modpacks and Minecraft cache stay in the launcher's own isolated folder, separate from .minecraft. "
                    "Your existing worlds and mods in other launchers are never touched."));
                ImGui::PopTextWrapPos();
                ImGui::PopFont();

                ImGui::Spacing();
                ImGui::Spacing();
                ImGui::SetCursorPosX(34);
                ImGui::Checkbox(mcl::i18n::Tr("Создать ярлык на рабочем столе", "Create Desktop shortcut"), &optDesktop);
                ImGui::SetCursorPosX(34);
                ImGui::Checkbox(mcl::i18n::Tr("Добавить ярлык в меню «Пуск»", "Create Start Menu shortcut"), &optStartMenu);
                ImGui::SetCursorPosX(34);
                ImGui::Checkbox(mcl::i18n::Tr("Запустить Apex Native MC после установки", "Launch Apex Native MC after install"), &optLaunchAfter);
            } else if (stage == Stage::Working) {
                std::string st;
                { std::lock_guard lock(statusMutex); st = statusText; }
                ImGui::PushFont(fontBold);
                ImGui::TextUnformatted(mcl::i18n::Tr("Установка файлов...", "Installing files..."));
                ImGui::PopFont();
                ImGui::SetCursorPosX(34);
                ImGui::TextColored(mutedCol, "%s", st.c_str());
                const ImVec2 bMin(34, 210 + slideY);
                const ImVec2 bMax(disp.x - 34, 224 + slideY);
                dl->AddRectFilled(bMin, bMax, IM_COL32(28, 31, 44, 255), 7.0f);
                const float fw = (bMax.x - bMin.x) * std::clamp(displayProgress, 0.0f, 1.0f);
                if (fw > 4.0f) {
                    const ImVec2 fMax(bMin.x + fw, bMax.y);
                    DrawGradientRect(dl, bMin, fMax, accentL, accentR, 7.0f);
                    // Smooth animated shimmer highlight
                    const float phase = std::fmod(static_cast<float>(ImGui::GetTime()) * 0.8f, 1.0f);
                    const float bandW = std::min(120.0f, fw * 0.45f);
                    const float cx = bMin.x + (fw + bandW) * phase - bandW * 0.5f;
                    dl->PushClipRect(bMin, fMax, true);
                    dl->AddRectFilledMultiColor(ImVec2(cx - bandW * 0.5f, bMin.y), ImVec2(cx, bMax.y),
                                                IM_COL32(255, 255, 255, 0), IM_COL32(255, 255, 255, 64),
                                                IM_COL32(255, 255, 255, 64), IM_COL32(255, 255, 255, 0));
                    dl->AddRectFilledMultiColor(ImVec2(cx, bMin.y), ImVec2(cx + bandW * 0.5f, bMax.y),
                                                IM_COL32(255, 255, 255, 64), IM_COL32(255, 255, 255, 0),
                                                IM_COL32(255, 255, 255, 0), IM_COL32(255, 255, 255, 64));
                    dl->PopClipRect();
                }
                char pctBuf[16];
                std::snprintf(pctBuf, sizeof(pctBuf), "%d%%", static_cast<int>(displayProgress * 100.0f + 0.5f));
                dl->AddText(fontSmall, fontSmall->FontSize, ImVec2(disp.x - 66, bMin.y - 22),
                            ImGui::ColorConvertFloat4ToU32(accentR), pctBuf);
            } else if (stage == Stage::Done) {
                // Animated green circular checkmark reveal!
                const ImVec2 cc(disp.x * 0.5f, 178.0f + slideY * 0.5f);
                const float r = 30.0f;
                const ImU32 gCol = ImGui::ColorConvertFloat4ToU32(ImVec4(okCol.x, okCol.y, okCol.z, stageEased));
                dl->AddCircleFilled(cc, r, IM_COL32(51, 209, 122, static_cast<int>(36 * stageEased)), 40);
                dl->PathClear();
                dl->PathArcTo(cc, r, -1.5708f, -1.5708f + 6.2832f * stageEased, 40);
                dl->PathStroke(gCol, ImDrawFlags_None, 3.0f);
                if (stageEased > 0.35f) {
                    const float ck = std::clamp((stageEased - 0.35f) / 0.65f, 0.0f, 1.0f);
                    const ImVec2 p0(cc.x - 12.0f, cc.y + 1.0f);
                    const ImVec2 p1(cc.x - 3.0f,  cc.y + 10.0f);
                    const ImVec2 p2(cc.x + 13.0f, cc.y - 9.0f);
                    const float k1 = std::min(1.0f, ck * 2.0f);
                    dl->AddLine(p0, ImVec2(p0.x + (p1.x - p0.x) * k1, p0.y + (p1.y - p0.y) * k1), gCol, 3.5f);
                    if (ck > 0.5f) {
                        const float k2 = (ck - 0.5f) * 2.0f;
                        dl->AddLine(p1, ImVec2(p1.x + (p2.x - p1.x) * k2, p1.y + (p2.y - p1.y) * k2), gCol, 3.5f);
                    }
                }

                ImGui::SetCursorPos(ImVec2(34, 224 + slideY));
                ImGui::PushFont(fontBold);
                ImGui::TextColored(okCol, "%s", mcl::i18n::Tr("Apex Native MC успешно установлен!", "Apex Native MC is installed!"));
                ImGui::PopFont();
                ImGui::Spacing();
                ImGui::SetCursorPosX(34);
                ImGui::TextColored(mutedCol, "%s %s", mcl::i18n::Tr("Папка установки:", "Install folder:"), installDirBuf);
                ImGui::Spacing();
                ImGui::SetCursorPosX(34);
                ImGui::Checkbox(mcl::i18n::Tr("Запустить Apex Native MC при закрытии", "Launch Apex Native MC on close"), &optLaunchAfter);
            } else {
                std::string er;
                { std::lock_guard lock(statusMutex); er = errorText; }
                ImGui::PushFont(fontBold);
                ImGui::TextColored(errCol, "%s", mcl::i18n::Tr("Не удалось завершить установку", "Installation failed"));
                ImGui::PopFont();
                ImGui::Spacing();
                ImGui::SetCursorPosX(34);
                ImGui::PushTextWrapPos(disp.x - 38.0f);
                ImGui::TextUnformatted(er.c_str());
                ImGui::PopTextWrapPos();
            }
        } else {
            if (stage == Stage::Welcome) {
                ImGui::PushTextWrapPos(disp.x - 38.0f);
                ImGui::TextUnformatted(mcl::i18n::Tr(
                    "Будут удалены файлы приложения, ярлыки и запись в списке программ Windows.",
                    "This removes application files, shortcuts, and the Windows uninstall entry."));
                ImGui::PopTextWrapPos();
                ImGui::Spacing();
                ImGui::SetCursorPosX(34);
                ImGui::TextColored(mutedCol, "%s %s", mcl::i18n::Tr("Папка:", "Folder:"), installDirBuf);
                ImGui::Spacing();
                ImGui::Spacing();
                ImGui::SetCursorPosX(34);
                ImGui::Checkbox(mcl::i18n::Tr("Также удалить сборки, миры и настройки", "Also delete modpacks, worlds, and settings"), &optDeleteUserData);
            } else if (stage == Stage::Working) {
                ImGui::TextUnformatted(mcl::i18n::Tr("Удаление файлов...", "Removing files..."));
            } else {
                ImGui::PushFont(fontBold);
                ImGui::TextColored(okCol, "%s", mcl::i18n::Tr("Apex Native MC удалён.", "Apex Native MC has been uninstalled."));
                ImGui::PopFont();
                ImGui::SetCursorPosX(34);
                ImGui::TextColored(mutedCol, "%s", mcl::i18n::Tr("Нажмите «Готово», чтобы закрыть окно.", "Click Done to close this window."));
            }
        }
        ImGui::PopStyleVar(); // stageEased alpha

        // Footer buttons
        const float footY = disp.y - 72.0f;
        dl->AddLine(ImVec2(28, footY - 14), ImVec2(disp.x - 28, footY - 14), IM_COL32(52, 57, 79, 255), 1.0f);

        if (stage == Stage::Welcome) {
            ImGui::SetCursorPos(ImVec2(disp.x - 308.0f, footY));
            if (ImGui::Button(mcl::i18n::Tr("Отмена", "Cancel"), ImVec2(114, 38))) PostMessageW(g_hwnd, WM_CLOSE, 0, 0);
            ImGui::SameLine(0, 12);
            const ImVec2 btnMin = ImGui::GetCursorScreenPos();
            const ImVec2 btnMax(btnMin.x + 150.0f, btnMin.y + 38.0f);
            if (ImGui::InvisibleButton("##primary_act", ImVec2(150.0f, 38.0f))) {
                stage = Stage::Working;
                stageAnim = 0.0f;
                workElapsed = 0.0f;
                displayProgress = 0.0f;
                workerDone.store(false);
                workerOk.store(false);
                progress.store(0.0f);
                const fs::path targetDir = mcl::core::Utf8ToPath(mcl::core::Trim(installDirBuf));

                if (!uninstallMode) {
                    const std::string chosenLang = mcl::i18n::GetLangCode();
                    worker = std::jthread([&, targetDir, selfExe, optDesktop, optStartMenu, userChangedLangInSetup, chosenLang]() {
                        uint64_t offset = 0, totalBytes = 0;
                        size_t count = 0;
                        std::string err;
                        const bool ok = ExtractEmbeddedPayload(
                            selfExe, targetDir, &offset, &count, &totalBytes,
                            [&](float pr, const std::string& txt) {
                                progress.store(pr, std::memory_order_release);
                                std::lock_guard lock(statusMutex);
                                statusText = txt;
                            }, err);
                        if (ok) {
                            mcl::config::WritePreferredLanguage(chosenLang);
                            if (userChangedLangInSetup) {
                                std::error_code cfgEc;
                                const fs::path existingCfg = targetDir / L"launcher_config.json";
                                if (fs::is_regular_file(existingCfg, cfgEc)) {
                                    auto cfg = mcl::config::LoadConfig(existingCfg);
                                    cfg.language = chosenLang;
                                    mcl::config::SaveConfig(existingCfg, cfg);
                                }
                            }
                            const fs::path uninstExe = targetDir / L"Uninstall.exe";
                            WriteCompactUninstaller(selfExe, offset, uninstExe);
                            const fs::path appExe = targetDir / L"ApexNativeMC.exe";
                            const fs::path icoPath = targetDir / L"assets" / L"apex.ico";
                            if (optDesktop) {
                                const fs::path desktop = GetKnownFolder(FOLDERID_Desktop);
                                if (!desktop.empty()) {
                                    CreateShortcutLnk(appExe, L"", targetDir, desktop / L"Apex Native MC.lnk", L"Apex Native MC", icoPath);
                                }
                            }
                            if (optStartMenu) {
                                const fs::path programs = GetKnownFolder(FOLDERID_Programs);
                                if (!programs.empty()) {
                                    std::error_code smEc;
                                    // Remove legacy subfolder that held the annoying Uninstall shortcut
                                    fs::remove_all(programs / L"Apex Native MC", smEc);
                                    CreateShortcutLnk(appExe, L"", targetDir, programs / L"Apex Native MC.lnk", L"Apex Native MC", icoPath);
                                }
                            }
                            RegisterUninstaller(targetDir, totalBytes);
                            SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);
                            mcl::core::log::Info("Setup", "Installed " + std::to_string(count) + " files to " + mcl::core::PathToUtf8(targetDir));
                            mcl::core::log::Flush();
                            std::error_code logEc;
                            fs::create_directories(targetDir / L"logs", logEc);
                            fs::copy_file(setupLogPath, targetDir / L"logs" / L"apex_setup.log", fs::copy_options::overwrite_existing, logEc);
                        } else {
                            mcl::core::log::Error("Setup", "Install failed: " + err);
                            std::lock_guard lock(statusMutex);
                            errorText = err;
                        }
                        workerOk.store(ok, std::memory_order_release);
                        workerDone.store(true, std::memory_order_release);
                    });
                } else {
                    worker = std::jthread([&, targetDir, optDeleteUserData]() {
                        std::error_code ec;
                        RemoveShortcuts();
                        RegDeleteKeyW(HKEY_CURRENT_USER, kUninstallRegKey);
                        SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);
                        fs::remove(targetDir / L"ApexNativeMC.exe", ec);
                        fs::remove_all(targetDir / L"assets", ec);
                        if (optDeleteUserData) {
                            RegDeleteKeyW(HKEY_CURRENT_USER, L"Software\\ApexNativeMC");
                            fs::remove_all(targetDir / L"instances", ec);
                            fs::remove_all(targetDir / L"shared", ec);
                            fs::remove(targetDir / L"launcher_config.json", ec);
                            const std::string appData = ReadEnvUtf8(L"APPDATA");
                            if (!appData.empty()) {
                                fs::remove_all(mcl::core::Utf8ToPath(appData) / "ApexNativeMC", ec);
                            }
                        }
                        workerOk.store(true, std::memory_order_release);
                        workerDone.store(true, std::memory_order_release);
                    });
                }
            }
            DrawGradientRect(dl, btnMin, btnMax,
                             uninstallMode ? errCol : accentL,
                             uninstallMode ? errCol : accentR, 8.0f);
            const char* lbl = uninstallMode
                ? mcl::i18n::Tr("Удалить", "Uninstall")
                : mcl::i18n::Tr("Установить", "Install");
            const ImVec2 lsz = fontBold->CalcTextSizeA(fontBold->FontSize, 150, 0, lbl);
            dl->AddText(fontBold, fontBold->FontSize,
                        ImVec2(std::round(btnMin.x + (150.0f - lsz.x) * 0.5f), std::round(btnMin.y + (38.0f - lsz.y) * 0.5f)),
                        IM_COL32_WHITE, lbl);
        } else if (stage == Stage::Done || stage == Stage::Error) {
            ImGui::SetCursorPos(ImVec2(disp.x - 168.0f, footY));
            if (ImGui::Button(mcl::i18n::Tr("Готово", "Done"), ImVec2(134, 38))) {
                if (!uninstallMode && stage == Stage::Done && optLaunchAfter) {
                    const fs::path appExe = mcl::core::Utf8ToPath(mcl::core::Trim(installDirBuf)) / L"ApexNativeMC.exe";
                    ShellExecuteW(nullptr, L"open", appExe.c_str(), nullptr, appExe.parent_path().c_str(), SW_SHOWNORMAL);
                }
                if (uninstallMode && stage == Stage::Done) {
                    const fs::path selfDir = selfExe.parent_path();
                    const std::wstring cmd = L"/c ping 127.0.0.1 -n 2 >nul & del /f /q \"" + selfExe.wstring() +
                                             L"\" & rmdir \"" + selfDir.wstring() + L"\"";
                    ShellExecuteW(nullptr, L"open", L"cmd.exe", cmd.c_str(), nullptr, SW_HIDE);
                }
                PostMessageW(g_hwnd, WM_CLOSE, 0, 0);
            }
        }

        ImGui::End();
        ImGui::Render();
        const float cc[4] = {0.055f, 0.060f, 0.088f, 1.0f};
        g_context->OMSetRenderTargets(1, &g_rtv, nullptr);
        g_context->ClearRenderTargetView(g_rtv, cc);
        ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
        g_swapChain->Present(1, 0);
    }

    if (worker.joinable()) worker.join();
    ImGui_ImplDX11_Shutdown();
    ImGui_ImplWin32_Shutdown();
    ImGui::DestroyContext();
    CleanupDeviceD3D();
    DestroyWindow(g_hwnd);
    if (g_iconBig) DestroyIcon(g_iconBig);
    if (g_iconSmall) DestroyIcon(g_iconSmall);
    UnregisterClassW(wc.lpszClassName, hInstance);
    mcl::core::log::Shutdown();
    if (SUCCEEDED(comHr)) CoUninitialize();
    return 0;
}
