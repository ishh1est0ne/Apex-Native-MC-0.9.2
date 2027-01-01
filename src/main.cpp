#include "AppVersion.h"
#include "config/Config.h"
#include "core/Encoding.h"
#include "core/Logger.h"
#include "i18n/I18n.h"
#include "ui/LauncherUI.h"
#include "resource.h"

#include <imgui.h>
#include <imgui_impl_dx11.h>
#include <imgui_impl_win32.h>

#include <windows.h>
#include <d3d11.h>
#include <dwmapi.h>
#include <dxgi.h>
#include <objbase.h>
#include <shellapi.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <exception>
#include <filesystem>
#include <string>

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam);

namespace {

constexpr UINT WM_TRAYICON = WM_APP + 42;
constexpr UINT ID_TRAY_OPEN = 1001;
constexpr UINT ID_TRAY_EXIT = 1002;

ID3D11Device* g_pd3dDevice = nullptr;
ID3D11DeviceContext* g_pd3dDeviceContext = nullptr;
IDXGISwapChain* g_pSwapChain = nullptr;
ID3D11RenderTargetView* g_mainRenderTargetView = nullptr;
NOTIFYICONDATAW g_nid{};
bool g_trayAdded = false;
HWND g_hwnd = nullptr;
HICON g_appIconBig = nullptr;
HICON g_appIconSmall = nullptr;

enum class WinAnim {
    None,
    HidingToTray,
    RestoringFromTray
};

WinAnim g_winAnim = WinAnim::None;
float g_winAnimT = 0.0f;
RECT g_savedRect{};
bool g_hasSavedRect = false;
std::chrono::steady_clock::time_point g_lastAnimTick;

void CreateRenderTarget() {
    ID3D11Texture2D* pBackBuffer = nullptr;
    if (SUCCEEDED(g_pSwapChain->GetBuffer(0, IID_PPV_ARGS(&pBackBuffer))) && pBackBuffer) {
        g_pd3dDevice->CreateRenderTargetView(pBackBuffer, nullptr, &g_mainRenderTargetView);
        pBackBuffer->Release();
    }
}

void CleanupRenderTarget() {
    if (g_mainRenderTargetView) {
        g_mainRenderTargetView->Release();
        g_mainRenderTargetView = nullptr;
    }
}

bool CreateDeviceD3D(HWND hWnd, std::string& outGpuDesc, bool& outUsedWarp, HRESULT& outLastHr) {
    DXGI_SWAP_CHAIN_DESC sd{};
    sd.BufferCount = 2;
    sd.BufferDesc.Width = 0;
    sd.BufferDesc.Height = 0;
    sd.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    sd.BufferDesc.RefreshRate.Numerator = 60;
    sd.BufferDesc.RefreshRate.Denominator = 1;
    sd.Flags = DXGI_SWAP_CHAIN_FLAG_ALLOW_MODE_SWITCH;
    sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    sd.OutputWindow = hWnd;
    sd.SampleDesc.Count = 1;
    sd.SampleDesc.Quality = 0;
    sd.Windowed = TRUE;
    sd.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;

    D3D_FEATURE_LEVEL featureLevel{};
    const D3D_FEATURE_LEVEL featureLevels[5] = {
        D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0,
        D3D_FEATURE_LEVEL_10_1, D3D_FEATURE_LEVEL_10_0, D3D_FEATURE_LEVEL_9_3
    };
    outUsedWarp = false;
    HRESULT res = D3D11CreateDeviceAndSwapChain(
        nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0,
        featureLevels, 5, D3D11_SDK_VERSION, &sd,
        &g_pSwapChain, &g_pd3dDevice, &featureLevel, &g_pd3dDeviceContext);
    if (res == E_INVALIDARG) {
        // Older Windows 7/8/10 runtime without FL 11_1 support
        res = D3D11CreateDeviceAndSwapChain(
            nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0,
            featureLevels + 1, 4, D3D11_SDK_VERSION, &sd,
            &g_pSwapChain, &g_pd3dDevice, &featureLevel, &g_pd3dDeviceContext);
    }
    if (FAILED(res)) {
        mcl::core::log::Warn("DX11", "Hardware device failed, falling back to WARP software renderer (hr=" + std::to_string(res) + ")");
        outUsedWarp = true;
        res = D3D11CreateDeviceAndSwapChain(
            nullptr, D3D_DRIVER_TYPE_WARP, nullptr, 0,
            featureLevels + 1, 4, D3D11_SDK_VERSION, &sd,
            &g_pSwapChain, &g_pd3dDevice, &featureLevel, &g_pd3dDeviceContext);
    }
    outLastHr = res;
    if (FAILED(res)) return false;

    IDXGIDevice* dxgiDev = nullptr;
    if (SUCCEEDED(g_pd3dDevice->QueryInterface(IID_PPV_ARGS(&dxgiDev))) && dxgiDev) {
        IDXGIAdapter* adapter = nullptr;
        if (SUCCEEDED(dxgiDev->GetAdapter(&adapter)) && adapter) {
            DXGI_ADAPTER_DESC desc{};
            if (SUCCEEDED(adapter->GetDesc(&desc))) {
                outGpuDesc = mcl::core::WideToUtf8(desc.Description);
            }
            adapter->Release();
        }
        dxgiDev->Release();
    }

    CreateRenderTarget();
    return true;
}

void EnableDpiAwarenessSafe() {
    using SetDpiCtxFn = BOOL(WINAPI*)(HANDLE);
    HMODULE user32 = GetModuleHandleW(L"user32.dll");
    if (user32) {
        auto fn = reinterpret_cast<SetDpiCtxFn>(GetProcAddress(user32, "SetProcessDpiAwarenessContext"));
        if (fn && fn(reinterpret_cast<HANDLE>(-4) /* DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2 */)) {
            return;
        }
    }
    SetProcessDPIAware();
}

void CleanupDeviceD3D() {
    CleanupRenderTarget();
    if (g_pSwapChain) { g_pSwapChain->Release(); g_pSwapChain = nullptr; }
    if (g_pd3dDeviceContext) { g_pd3dDeviceContext->Release(); g_pd3dDeviceContext = nullptr; }
    if (g_pd3dDevice) { g_pd3dDevice->Release(); g_pd3dDevice = nullptr; }
}

void AddTrayIcon(HWND hwnd) {
    if (g_trayAdded) return;
    g_nid = {};
    g_nid.cbSize = sizeof(g_nid);
    g_nid.hWnd = hwnd;
    g_nid.uID = 1;
    g_nid.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
    g_nid.uCallbackMessage = WM_TRAYICON;
    g_nid.hIcon = g_appIconSmall ? g_appIconSmall : LoadIconW(nullptr, IDI_APPLICATION);
    wcscpy_s(g_nid.szTip, L"Apex Native MC");
    g_trayAdded = Shell_NotifyIconW(NIM_ADD, &g_nid) != FALSE;
}

void RemoveTrayIcon() {
    if (g_trayAdded) {
        Shell_NotifyIconW(NIM_DELETE, &g_nid);
        g_trayAdded = false;
    }
}

void UpdateTrayTooltip(const wchar_t* text) {
    if (!g_trayAdded) return;
    g_nid.uFlags = NIF_TIP;
    wcscpy_s(g_nid.szTip, text);
    Shell_NotifyIconW(NIM_MODIFY, &g_nid);
}

void BeginHideToTrayAnimation() {
    if (!g_hwnd || !IsWindowVisible(g_hwnd) || g_winAnim == WinAnim::HidingToTray) return;
    if (GetWindowRect(g_hwnd, &g_savedRect)) {
        g_hasSavedRect = true;
    }
    const LONG_PTR ex = GetWindowLongPtrW(g_hwnd, GWL_EXSTYLE);
    if ((ex & WS_EX_LAYERED) == 0) {
        SetWindowLongPtrW(g_hwnd, GWL_EXSTYLE, ex | WS_EX_LAYERED);
    }
    SetLayeredWindowAttributes(g_hwnd, 0, 255, LWA_ALPHA);
    g_winAnim = WinAnim::HidingToTray;
    g_winAnimT = 0.0f;
    g_lastAnimTick = std::chrono::steady_clock::now();
}

void BeginRestoreFromTrayAnimation() {
    if (!g_hwnd) return;
    if (IsWindowVisible(g_hwnd) && !IsIconic(g_hwnd) && g_winAnim == WinAnim::None) {
        ShowWindow(g_hwnd, SW_RESTORE);
        SetForegroundWindow(g_hwnd);
        UpdateTrayTooltip(L"Apex Native MC");
        return;
    }
    if (g_winAnim == WinAnim::RestoringFromTray) return;

    const LONG_PTR ex = GetWindowLongPtrW(g_hwnd, GWL_EXSTYLE);
    if ((ex & WS_EX_LAYERED) == 0) {
        SetWindowLongPtrW(g_hwnd, GWL_EXSTYLE, ex | WS_EX_LAYERED);
    }
    SetLayeredWindowAttributes(g_hwnd, 0, 0, LWA_ALPHA);
    if (g_hasSavedRect) {
        SetWindowPos(g_hwnd, nullptr, g_savedRect.left, g_savedRect.top + 26, 0, 0,
                     SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
    }
    ShowWindow(g_hwnd, SW_SHOW);
    if (IsIconic(g_hwnd)) {
        ShowWindow(g_hwnd, SW_RESTORE);
    }
    SetForegroundWindow(g_hwnd);
    UpdateTrayTooltip(L"Apex Native MC");

    g_winAnim = WinAnim::RestoringFromTray;
    g_winAnimT = 0.0f;
    g_lastAnimTick = std::chrono::steady_clock::now();
}

void StepWindowAnimation() {
    if (g_winAnim == WinAnim::None || !g_hwnd) return;
    const auto now = std::chrono::steady_clock::now();
    const float dt = std::clamp(
        std::chrono::duration<float>(now - g_lastAnimTick).count(), 0.0f, 0.05f);
    g_lastAnimTick = now;

    if (g_winAnim == WinAnim::HidingToTray) {
        g_winAnimT = std::min(1.0f, g_winAnimT + dt / 0.32f);
        const float inv = 1.0f - g_winAnimT;
        const float eased = 1.0f - inv * inv * inv;
        const BYTE alpha = static_cast<BYTE>(std::clamp(255.0f * (1.0f - eased), 0.0f, 255.0f));
        SetLayeredWindowAttributes(g_hwnd, 0, alpha, LWA_ALPHA);
        if (g_hasSavedRect) {
            const int dy = static_cast<int>(eased * 34.0f);
            SetWindowPos(g_hwnd, nullptr, g_savedRect.left, g_savedRect.top + dy, 0, 0,
                         SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
        }
        if (g_winAnimT >= 1.0f) {
            ShowWindow(g_hwnd, SW_HIDE);
            if (g_hasSavedRect) {
                SetWindowPos(g_hwnd, nullptr, g_savedRect.left, g_savedRect.top, 0, 0,
                             SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
            }
            SetLayeredWindowAttributes(g_hwnd, 0, 255, LWA_ALPHA);
            const LONG_PTR ex = GetWindowLongPtrW(g_hwnd, GWL_EXSTYLE);
            SetWindowLongPtrW(g_hwnd, GWL_EXSTYLE, ex & ~WS_EX_LAYERED);
            UpdateTrayTooltip(mcl::i18n::IsEn() ? L"Apex Native MC — Game running" : L"Apex Native MC — Игра запущена");
            g_winAnim = WinAnim::None;
        }
    } else if (g_winAnim == WinAnim::RestoringFromTray) {
        g_winAnimT = std::min(1.0f, g_winAnimT + dt / 0.26f);
        const float inv = 1.0f - g_winAnimT;
        const float eased = 1.0f - inv * inv * inv;
        const BYTE alpha = static_cast<BYTE>(std::clamp(255.0f * eased, 0.0f, 255.0f));
        SetLayeredWindowAttributes(g_hwnd, 0, alpha, LWA_ALPHA);
        if (g_hasSavedRect) {
            const int dy = static_cast<int>((1.0f - eased) * 26.0f);
            SetWindowPos(g_hwnd, nullptr, g_savedRect.left, g_savedRect.top + dy, 0, 0,
                         SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
        }
        if (g_winAnimT >= 1.0f) {
            SetLayeredWindowAttributes(g_hwnd, 0, 255, LWA_ALPHA);
            const LONG_PTR ex = GetWindowLongPtrW(g_hwnd, GWL_EXSTYLE);
            SetWindowLongPtrW(g_hwnd, GWL_EXSTYLE, ex & ~WS_EX_LAYERED);
            if (g_hasSavedRect) {
                SetWindowPos(g_hwnd, nullptr, g_savedRect.left, g_savedRect.top, 0, 0,
                             SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
            }
            g_winAnim = WinAnim::None;
        }
    }
}

void RestoreWindowFromTray() {
    BeginRestoreFromTrayAnimation();
}

LRESULT WINAPI WndProc(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    if (ImGui_ImplWin32_WndProcHandler(hWnd, msg, wParam, lParam)) {
        return true;
    }

    switch (msg) {
        case WM_SIZE:
            if (g_pd3dDevice != nullptr && wParam != SIZE_MINIMIZED) {
                const UINT newW = LOWORD(lParam);
                const UINT newH = HIWORD(lParam);
                if (newW > 0 && newH > 0) {
                    CleanupRenderTarget();
                    g_pSwapChain->ResizeBuffers(0, newW, newH, DXGI_FORMAT_UNKNOWN, 0);
                    CreateRenderTarget();
                }
            }
            return 0;

        case WM_SYSCOMMAND:
            if ((wParam & 0xfff0) == SC_KEYMENU) return 0;
            break;

        case WM_TRAYICON:
            if (lParam == WM_LBUTTONDBLCLK || lParam == WM_LBUTTONUP) {
                RestoreWindowFromTray();
            } else if (lParam == WM_RBUTTONUP) {
                POINT pt{};
                GetCursorPos(&pt);
                HMENU menu = CreatePopupMenu();
                AppendMenuW(menu, MF_STRING, ID_TRAY_OPEN, mcl::i18n::IsEn() ? L"Open Apex Native MC" : L"Открыть Apex Native MC");
                AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
                AppendMenuW(menu, MF_STRING, ID_TRAY_EXIT, mcl::i18n::IsEn() ? L"Exit" : L"Выход");
                SetForegroundWindow(hWnd);
                const UINT cmd = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_NONOTIFY, pt.x, pt.y, 0, hWnd, nullptr);
                DestroyMenu(menu);
                if (cmd == ID_TRAY_OPEN) {
                    RestoreWindowFromTray();
                } else if (cmd == ID_TRAY_EXIT) {
                    PostMessageW(hWnd, WM_CLOSE, 0, 0);
                }
            }
            return 0;

        case WM_DESTROY:
            RemoveTrayIcon();
            PostQuitMessage(0);
            return 0;
    }
    return DefWindowProcW(hWnd, msg, wParam, lParam);
}

LONG WINAPI ApexCrashFilter(EXCEPTION_POINTERS* ep) {
    wchar_t exePath[MAX_PATH]{};
    std::filesystem::path crashLog;
    const DWORD len = GetModuleFileNameW(nullptr, exePath, MAX_PATH);
    if (len > 0 && len < MAX_PATH) {
        crashLog = std::filesystem::path(exePath).parent_path() / L"launcher_crash.log";
    }
    mcl::core::log::WriteCrashReport(ep, crashLog);
    return EXCEPTION_CONTINUE_SEARCH;
}

void ApexTerminateHandler() {
    wchar_t exePath[MAX_PATH]{};
    std::filesystem::path crashLog;
    const DWORD len = GetModuleFileNameW(nullptr, exePath, MAX_PATH);
    if (len > 0 && len < MAX_PATH) {
        crashLog = std::filesystem::path(exePath).parent_path() / L"launcher_crash.log";
    }
    mcl::core::log::WriteCrashReport(nullptr, crashLog);
    std::abort();
}

} // namespace

int APIENTRY wWinMain(HINSTANCE hInstance, HINSTANCE, LPWSTR, int) {
    const HRESULT comHr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    const std::filesystem::path rootDir = mcl::config::GetDefaultRootDir();
    mcl::core::log::Init(rootDir / "logs" / "apex_launcher.log", 5);
    std::set_terminate(ApexTerminateHandler);
    SetUnhandledExceptionFilter(ApexCrashFilter);
    EnableDpiAwarenessSafe();

    g_appIconBig = static_cast<HICON>(LoadImageW(
        hInstance, MAKEINTRESOURCEW(IDI_APP_ICON), IMAGE_ICON, 256, 256, LR_DEFAULTCOLOR));
    if (!g_appIconBig) {
        g_appIconBig = static_cast<HICON>(LoadImageW(
            hInstance, MAKEINTRESOURCEW(IDI_APP_ICON), IMAGE_ICON, 48, 48, LR_DEFAULTCOLOR));
    }
    g_appIconSmall = static_cast<HICON>(LoadImageW(
        hInstance, MAKEINTRESOURCEW(IDI_APP_ICON), IMAGE_ICON, 32, 32, LR_DEFAULTCOLOR));

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.style = CS_CLASSDC;
    wc.lpfnWndProc = WndProc;
    wc.hInstance = hInstance;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hIcon = g_appIconBig ? g_appIconBig : LoadIconW(hInstance, MAKEINTRESOURCEW(IDI_APP_ICON));
    wc.hIconSm = g_appIconSmall ? g_appIconSmall : wc.hIcon;
    wc.lpszClassName = L"ApexNativeMCWndClass";
    RegisterClassExW(&wc);

    constexpr int kInitW = 1220;
    constexpr int kInitH = 740;
    const int sx = (GetSystemMetrics(SM_CXSCREEN) - kInitW) / 2;
    const int sy = (GetSystemMetrics(SM_CYSCREEN) - kInitH) / 2;

    g_hwnd = CreateWindowExW(
        0,
        wc.lpszClassName,
        L"Apex Native MC",
        WS_OVERLAPPEDWINDOW,
        sx, sy, kInitW, kInitH,
        nullptr, nullptr, wc.hInstance, nullptr);

    if (!g_hwnd) {
        UnregisterClassW(wc.lpszClassName, wc.hInstance);
        return 1;
    }

    if (g_appIconBig)   SendMessageW(g_hwnd, WM_SETICON, ICON_BIG,   reinterpret_cast<LPARAM>(g_appIconBig));
    if (g_appIconSmall) SendMessageW(g_hwnd, WM_SETICON, ICON_SMALL, reinterpret_cast<LPARAM>(g_appIconSmall));

    const BOOL darkMode = TRUE;
    DwmSetWindowAttribute(g_hwnd, 20 /* DWMWA_USE_IMMERSIVE_DARK_MODE */, &darkMode, sizeof(darkMode));

    std::string gpuDesc;
    bool usedWarp = false;
    HRESULT dxHr = S_OK;
    if (!CreateDeviceD3D(g_hwnd, gpuDesc, usedWarp, dxHr)) {
        mcl::core::log::Error("DX11", "Fatal: failed to create D3D11 device (hr=" + std::to_string(dxHr) + ")");
        mcl::core::log::Shutdown();
        MessageBoxW(nullptr,
                    L"Failed to initialize DirectX 11 (hardware and WARP).\nCheck logs\\apex_launcher.log for details.",
                    L"Apex Native MC", MB_OK | MB_ICONERROR);
        CleanupDeviceD3D();
        DestroyWindow(g_hwnd);
        UnregisterClassW(wc.lpszClassName, wc.hInstance);
        if (SUCCEEDED(comHr)) CoUninitialize();
        return 1;
    }

    mcl::core::log::LogSystemBanner(mcl::app::kAppVersionDisplay, gpuDesc, usedWarp, rootDir);

    AddTrayIcon(g_hwnd);
    ShowWindow(g_hwnd, SW_SHOWDEFAULT);
    UpdateWindow(g_hwnd);

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;

    ImGui_ImplWin32_Init(g_hwnd);
    ImGui_ImplDX11_Init(g_pd3dDevice, g_pd3dDeviceContext);

    mcl::ui::WindowCallbacks callbacks;
    callbacks.hwnd = g_hwnd;
    callbacks.d3dDevice = g_pd3dDevice;
    callbacks.minimizeToTray = []() {
        BeginHideToTrayAnimation();
    };
    callbacks.restoreFromTray = []() {
        BeginRestoreFromTrayAnimation();
    };
    callbacks.requestExit = []() {
        if (g_hwnd) PostMessageW(g_hwnd, WM_CLOSE, 0, 0);
    };
    callbacks.setDarkTitleBar = [](bool dark) {
        if (g_hwnd) {
            const BOOL val = dark ? TRUE : FALSE;
            DwmSetWindowAttribute(g_hwnd, 20, &val, sizeof(val));
        }
    };

    mcl::ui::LauncherUI ui(callbacks);
    ui.Initialize();

    bool done = false;
    while (!done) {
        MSG msg;
        while (PeekMessageW(&msg, nullptr, 0U, 0U, PM_REMOVE)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
            if (msg.message == WM_QUIT) {
                done = true;
            }
        }
        if (done) break;

        StepWindowAnimation();

        if (g_winAnim == WinAnim::None && (!IsWindowVisible(g_hwnd) || IsIconic(g_hwnd))) {
            ui.TickBackground();
            Sleep(80);
            continue;
        }

        ImGui_ImplDX11_NewFrame();
        ImGui_ImplWin32_NewFrame();
        ImGui::NewFrame();

        ui.Render();

        ImGui::Render();
        if (!g_mainRenderTargetView) {
            CreateRenderTarget();
        }
        if (g_mainRenderTargetView) {
            const float clearColor[4] = {0.06f, 0.06f, 0.08f, 1.0f};
            g_pd3dDeviceContext->OMSetRenderTargets(1, &g_mainRenderTargetView, nullptr);
            g_pd3dDeviceContext->ClearRenderTargetView(g_mainRenderTargetView, clearColor);
            ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
            g_pSwapChain->Present(1, 0);
        }
    }

    ui.Shutdown();
    ImGui_ImplDX11_Shutdown();
    ImGui_ImplWin32_Shutdown();
    ImGui::DestroyContext();

    RemoveTrayIcon();
    CleanupDeviceD3D();
    DestroyWindow(g_hwnd);
    if (g_appIconBig) DestroyIcon(g_appIconBig);
    if (g_appIconSmall) DestroyIcon(g_appIconSmall);
    UnregisterClassW(wc.lpszClassName, wc.hInstance);
    mcl::core::log::Info("Boot", "Clean shutdown complete");
    mcl::core::log::Shutdown();
    if (SUCCEEDED(comHr)) CoUninitialize();
    return 0;
}
