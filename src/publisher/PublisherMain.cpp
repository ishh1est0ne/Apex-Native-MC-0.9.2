#include "core/Crypto.h"
#include "core/Encoding.h"
#include "updater/AutoUpdater.h"
#include "resource.h"

#include <windows.h>
#include <commdlg.h>

#include <filesystem>
#include <fstream>
#include <string>

namespace fs = std::filesystem;

namespace {

constexpr int IDC_EDIT_VERSION   = 101;
constexpr int IDC_EDIT_EXEPATH   = 102;
constexpr int IDC_BTN_BROWSE     = 103;
constexpr int IDC_EDIT_BASEURL   = 104;
constexpr int IDC_EDIT_CHANGELOG = 105;
constexpr int IDC_BTN_GENERATE   = 106;
constexpr int IDC_STATIC_STATUS  = 107;

HWND g_editVersion   = nullptr;
HWND g_editExePath   = nullptr;
HWND g_editBaseUrl   = nullptr;
HWND g_editChangelog = nullptr;
HWND g_staticStatus  = nullptr;

std::wstring GetControlText(HWND hwnd) {
    const int len = GetWindowTextLengthW(hwnd);
    if (len <= 0) return {};
    std::wstring buf(static_cast<size_t>(len) + 1, L'\0');
    GetWindowTextW(hwnd, buf.data(), len + 1);
    buf.resize(static_cast<size_t>(len));
    return buf;
}

void OnBrowseExe(HWND hwnd) {
    wchar_t fileBuf[MAX_PATH * 2]{};
    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = hwnd;
    ofn.lpstrFilter = L"Исполняемые файлы (*.exe)\0*.exe\0Все файлы (*.*)\0*.*\0";
    ofn.lpstrFile = fileBuf;
    ofn.nMaxFile = static_cast<DWORD>(std::size(fileBuf));
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST;
    ofn.lpstrTitle = L"Выберите новый ApexNativeMC.exe";
    if (GetOpenFileNameW(&ofn)) {
        SetWindowTextW(g_editExePath, fileBuf);
    }
}

void OnGenerate(HWND hwnd) {
    const std::string version = mcl::core::Trim(mcl::core::WideToUtf8(GetControlText(g_editVersion)));
    const std::wstring exePathW = mcl::core::Utf8ToWide(mcl::core::Trim(mcl::core::WideToUtf8(GetControlText(g_editExePath))));
    const std::string baseUrl = mcl::core::Trim(mcl::core::WideToUtf8(GetControlText(g_editBaseUrl)));
    const std::string changelog = mcl::core::WideToUtf8(GetControlText(g_editChangelog));

    if (version.empty() || exePathW.empty() || baseUrl.empty()) {
        MessageBoxW(hwnd,
                    L"Заполните поля «Версия», «Путь к ApexNativeMC.exe» и «Базовый URL».",
                    L"ApexPublisher",
                    MB_OK | MB_ICONWARNING);
        return;
    }

    const fs::path exePath(exePathW);
    std::error_code ec;
    if (!fs::is_regular_file(exePath, ec)) {
        MessageBoxW(hwnd, L"Указанный .exe файл не найден.", L"ApexPublisher", MB_OK | MB_ICONERROR);
        return;
    }

    SetWindowTextW(g_staticStatus, L"Вычисление SHA-256...");
    UpdateWindow(hwnd);

    const std::string sha256 = mcl::core::crypto::Sha256File(exePath);
    const uint64_t fileSize = fs::file_size(exePath, ec);
    if (sha256.empty() || ec) {
        SetWindowTextW(g_staticStatus, L"Ошибка чтения файла.");
        MessageBoxW(hwnd, L"Не удалось посчитать SHA-256 для выбранного файла.", L"ApexPublisher", MB_OK | MB_ICONERROR);
        return;
    }

    mcl::updater::UpdateManifest m;
    m.version = version;
    m.url = mcl::core::JoinUrl(baseUrl, mcl::core::PathToUtf8(exePath.filename()));
    m.sha256 = sha256;
    m.size = fileSize;
    m.changelog = changelog;
    m.releasedAt = mcl::core::FormatTimestampNow();

    const fs::path outPath = exePath.parent_path() / L"update_manifest.json";
    {
        std::ofstream out(outPath, std::ios::binary | std::ios::trunc);
        if (!out.is_open()) {
            SetWindowTextW(g_staticStatus, L"Ошибка записи update_manifest.json.");
            MessageBoxW(hwnd, L"Не удалось записать update_manifest.json рядом с .exe.", L"ApexPublisher", MB_OK | MB_ICONERROR);
            return;
        }
        const std::string jsonText = mcl::updater::BuildUpdateManifestJson(m);
        out.write(jsonText.data(), static_cast<std::streamsize>(jsonText.size()));
    }

    const std::wstring status = L"Готово: " + outPath.wstring();
    SetWindowTextW(g_staticStatus, status.c_str());

    const std::wstring msg =
        L"update_manifest.json успешно создан!\n\n"
        L"Файл: " + outPath.wstring() + L"\n"
        L"URL: " + mcl::core::Utf8ToWide(m.url) + L"\n"
        L"SHA-256: " + mcl::core::Utf8ToWide(m.sha256);
    MessageBoxW(hwnd, msg.c_str(), L"ApexPublisher — Готово", MB_OK | MB_ICONINFORMATION);
}

LRESULT CALLBACK PublisherWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
        case WM_CREATE: {
            const HFONT hFont = static_cast<HFONT>(GetStockObject(DEFAULT_GUI_FONT));
            auto setFont = [&](HWND ctrl) {
                SendMessageW(ctrl, WM_SETFONT, reinterpret_cast<WPARAM>(hFont), TRUE);
            };

            HWND lbl1 = CreateWindowW(L"STATIC", L"Версия (например, 1.0.1):",
                                      WS_VISIBLE | WS_CHILD, 16, 16, 460, 18, hwnd, nullptr, nullptr, nullptr);
            setFont(lbl1);
            g_editVersion = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"1.0.1",
                                            WS_VISIBLE | WS_CHILD | ES_AUTOHSCROLL, 16, 36, 180, 24,
                                            hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_EDIT_VERSION)), nullptr, nullptr);
            setFont(g_editVersion);

            HWND lbl2 = CreateWindowW(L"STATIC", L"Путь к новому ApexNativeMC.exe:",
                                      WS_VISIBLE | WS_CHILD, 16, 72, 460, 18, hwnd, nullptr, nullptr, nullptr);
            setFont(lbl2);
            g_editExePath = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"",
                                            WS_VISIBLE | WS_CHILD | ES_AUTOHSCROLL, 16, 92, 372, 24,
                                            hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_EDIT_EXEPATH)), nullptr, nullptr);
            setFont(g_editExePath);
            HWND btnBrowse = CreateWindowW(L"BUTTON", L"Обзор...",
                                           WS_VISIBLE | WS_CHILD | BS_PUSHBUTTON, 396, 91, 88, 26,
                                           hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_BTN_BROWSE)), nullptr, nullptr);
            setFont(btnBrowse);

            HWND lbl3 = CreateWindowW(L"STATIC", L"Базовый URL (например, http://100.64.0.10:8080/updates/):",
                                      WS_VISIBLE | WS_CHILD, 16, 128, 468, 18, hwnd, nullptr, nullptr, nullptr);
            setFont(lbl3);
            g_editBaseUrl = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"http://100.64.0.10:8080/updates/",
                                            WS_VISIBLE | WS_CHILD | ES_AUTOHSCROLL, 16, 148, 468, 24,
                                            hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_EDIT_BASEURL)), nullptr, nullptr);
            setFont(g_editBaseUrl);

            HWND lbl4 = CreateWindowW(L"STATIC", L"Список изменений (changelog):",
                                      WS_VISIBLE | WS_CHILD, 16, 184, 468, 18, hwnd, nullptr, nullptr, nullptr);
            setFont(lbl4);
            g_editChangelog = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"",
                                              WS_VISIBLE | WS_CHILD | ES_MULTILINE | ES_AUTOVSCROLL | WS_VSCROLL | ES_WANTRETURN,
                                              16, 204, 468, 110,
                                              hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_EDIT_CHANGELOG)), nullptr, nullptr);
            setFont(g_editChangelog);

            HWND btnGen = CreateWindowW(L"BUTTON", L"Сгенерировать update_manifest.json",
                                        WS_VISIBLE | WS_CHILD | BS_DEFPUSHBUTTON, 16, 326, 250, 32,
                                        hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_BTN_GENERATE)), nullptr, nullptr);
            setFont(btnGen);

            g_staticStatus = CreateWindowW(L"STATIC", L"Готов к работе.",
                                           WS_VISIBLE | WS_CHILD | SS_PATHELLIPSIS, 16, 368, 468, 20,
                                           hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_STATIC_STATUS)), nullptr, nullptr);
            setFont(g_staticStatus);
            return 0;
        }

        case WM_COMMAND:
            if (LOWORD(wParam) == IDC_BTN_BROWSE) {
                OnBrowseExe(hwnd);
                return 0;
            }
            if (LOWORD(wParam) == IDC_BTN_GENERATE) {
                OnGenerate(hwnd);
                return 0;
            }
            break;

        case WM_DESTROY:
            PostQuitMessage(0);
            return 0;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

} // namespace

int APIENTRY wWinMain(HINSTANCE hInstance, HINSTANCE, LPWSTR, int) {
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = PublisherWndProc;
    wc.hInstance = hInstance;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hIcon = LoadIconW(hInstance, MAKEINTRESOURCEW(IDI_APP_ICON));
    wc.hIconSm = LoadIconW(hInstance, MAKEINTRESOURCEW(IDI_APP_ICON));
    wc.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_BTNFACE + 1);
    wc.lpszClassName = L"ApexPublisherWndClass";
    RegisterClassExW(&wc);

    constexpr int W = 516;
    constexpr int H = 434;
    const int x = (GetSystemMetrics(SM_CXSCREEN) - W) / 2;
    const int y = (GetSystemMetrics(SM_CYSCREEN) - H) / 2;

    HWND hwnd = CreateWindowExW(
        0, wc.lpszClassName, L"ApexPublisher — Генератор обновлений",
        WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX,
        x, y, W, H, nullptr, nullptr, hInstance, nullptr);
    if (!hwnd) return 1;

    ShowWindow(hwnd, SW_SHOWDEFAULT);
    UpdateWindow(hwnd);

    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    return 0;
}
