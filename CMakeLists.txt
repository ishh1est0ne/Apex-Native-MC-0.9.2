cmake_minimum_required(VERSION 3.24)
cmake_policy(SET CMP0091 NEW)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
project(ApexNativeMC LANGUAGES CXX RC)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

include(FetchContent)

FetchContent_Declare(
    imgui
    GIT_REPOSITORY https://github.com/ocornut/imgui.git
    GIT_TAG v1.91.9b
    GIT_SHALLOW TRUE
)

FetchContent_Declare(
    nlohmann_json
    GIT_REPOSITORY https://github.com/nlohmann/json.git
    GIT_TAG v3.11.3
    GIT_SHALLOW TRUE
)

set(JSON_BuildTests OFF CACHE INTERNAL "")
FetchContent_MakeAvailable(imgui nlohmann_json)

# Dear ImGui static library (Win32 + DirectX 11 backend)
add_library(imgui STATIC
    ${imgui_SOURCE_DIR}/imgui.cpp
    ${imgui_SOURCE_DIR}/imgui_draw.cpp
    ${imgui_SOURCE_DIR}/imgui_tables.cpp
    ${imgui_SOURCE_DIR}/imgui_widgets.cpp
    ${imgui_SOURCE_DIR}/backends/imgui_impl_win32.cpp
    ${imgui_SOURCE_DIR}/backends/imgui_impl_dx11.cpp
)
target_include_directories(imgui PUBLIC
    ${imgui_SOURCE_DIR}
    ${imgui_SOURCE_DIR}/backends
)
target_compile_definitions(imgui PUBLIC
    UNICODE
    _UNICODE
)
if(MSVC)
    target_compile_options(imgui PRIVATE /utf-8 /W3 /EHsc)
endif()

# Core launcher library (no DX11 / WinMain dependency — reusable by ApexPublisher and tests)
add_library(mclauncher_core STATIC
    src/core/Encoding.cpp
    src/core/Crypto.cpp
    src/core/Logger.cpp
    src/core/HttpClient.cpp
    src/net/PackShareServer.cpp
    src/core/TaskManager.cpp
    src/config/Config.cpp
    src/installer/MojangInstaller.cpp
    src/sync/SyncManager.cpp
    src/exporter/PackExporter.cpp
    src/importer/PackImporter.cpp
    src/updater/AutoUpdater.cpp
    src/stats/StatsTracker.cpp
    src/stats/CrashAnalyzer.cpp
    src/discord/DiscordRPC.cpp
    src/launcher/GameLauncher.cpp
)
target_include_directories(mclauncher_core PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/src
)
target_link_libraries(mclauncher_core PUBLIC
    nlohmann_json::nlohmann_json
    winhttp
    ws2_32
    iphlpapi
    bcrypt
    advapi32
    shell32
    ole32
)
target_compile_definitions(mclauncher_core PUBLIC
    WIN32_LEAN_AND_MEAN
    NOMINMAX
    UNICODE
    _UNICODE
    _CRT_SECURE_NO_WARNINGS
)
if(MSVC)
    target_compile_options(mclauncher_core PRIVATE /utf-8 /W4 /permissive- /EHsc)
endif()

# Ensure RC always recompiles when apex.ico changes
set_source_files_properties(resources/app.rc PROPERTIES
    OBJECT_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/resources/apex.ico"
)

# Native GUI executable: Apex Native MC (Win32 + DirectX 11 + Dear ImGui)
add_executable(ApexNativeMC WIN32
    src/main.cpp
    src/ui/Animation.cpp
    src/ui/Theme.cpp
    src/ui/TextureLoader.cpp
    src/ui/LauncherUI.cpp
    resources/app.rc
)
target_include_directories(ApexNativeMC PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/resources
)
target_link_libraries(ApexNativeMC PRIVATE
    mclauncher_core
    imgui
    d3d11
    dxgi
    d3dcompiler
    windowscodecs
    comdlg32
    dwmapi
)
if(MSVC)
    target_compile_options(ApexNativeMC PRIVATE /utf-8 /W4 /permissive- /EHsc)
    target_link_options(ApexNativeMC PRIVATE /SUBSYSTEM:WINDOWS /ENTRY:wWinMainCRTStartup)
endif()

# Copy assets/ (backgrounds + logo) next to ApexNativeMC.exe
add_custom_command(TARGET ApexNativeMC POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_directory
        "${CMAKE_CURRENT_SOURCE_DIR}/assets"
        "$<TARGET_FILE_DIR:ApexNativeMC>/assets"
    COMMENT "Copying Apex Native MC assets..."
)

# Standalone release manifest generator: ApexPublisher.exe (classic Win32 GUI)
add_executable(ApexPublisher WIN32
    src/publisher/PublisherMain.cpp
    resources/app.rc
)
target_include_directories(ApexPublisher PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/resources
)
target_link_libraries(ApexPublisher PRIVATE
    mclauncher_core
    comdlg32
    comctl32
)
if(MSVC)
    target_compile_options(ApexPublisher PRIVATE /utf-8 /W4 /permissive- /EHsc)
    target_link_options(ApexPublisher PRIVATE /SUBSYSTEM:WINDOWS /ENTRY:wWinMainCRTStartup)
endif()

# Installer packager CLI tool
add_executable(ApexPackager
    src/installer_pkg/PackagerMain.cpp
)
target_link_libraries(ApexPackager PRIVATE
    mclauncher_core
    cabinet
)
if(MSVC)
    target_compile_options(ApexPackager PRIVATE /utf-8 /W4 /permissive- /EHsc)
endif()

# Native Windows Setup & Uninstaller stub GUI
add_executable(ApexSetupStub WIN32
    src/installer_pkg/SetupMain.cpp
    resources/app.rc
)
target_include_directories(ApexSetupStub PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/resources
)
target_link_libraries(ApexSetupStub PRIVATE
    mclauncher_core
    imgui
    d3d11
    dxgi
    dwmapi
    cabinet
    comdlg32
    advapi32
    ole32
    shell32
)
if(MSVC)
    target_compile_options(ApexSetupStub PRIVATE /utf-8 /W4 /permissive- /EHsc)
    target_link_options(ApexSetupStub PRIVATE /SUBSYSTEM:WINDOWS /ENTRY:wWinMainCRTStartup)
endif()

# Build single-file installer: ApexNativeMC_Setup_0.9.5.exe
add_custom_target(ApexInstaller ALL
    COMMAND "$<TARGET_FILE:ApexPackager>"
        "$<TARGET_FILE:ApexSetupStub>"
        "$<TARGET_FILE:ApexNativeMC>"
        "${CMAKE_CURRENT_SOURCE_DIR}/assets"
        "${CMAKE_BINARY_DIR}/ApexNativeMC_Setup_0.9.5.exe"
    DEPENDS ApexPackager ApexSetupStub ApexNativeMC
    COMMENT "Packaging ApexNativeMC_Setup_0.9.5.exe..."
    VERBATIM
)

# Unit tests
enable_testing()
add_executable(launcher_tests
    tests/launcher_tests.cpp
)
target_link_libraries(launcher_tests PRIVATE
    mclauncher_core
)
if(MSVC)
    target_compile_options(launcher_tests PRIVATE /utf-8 /W4 /permissive- /EHsc)
endif()
add_test(NAME LauncherCoreTests COMMAND launcher_tests)
