@echo off
setlocal enabledelayedexpansion

set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
set "VSINSTALL="

if exist "%VSWHERE%" (
    for /f "usebackq tokens=*" %%i in (`"%VSWHERE%" -latest -property installationPath`) do (
        set "VSINSTALL=%%i"
    )
)

if "%VSINSTALL%"=="" (
    if exist "C:\Program Files\Microsoft Visual Studio\18\Community\VC\Auxiliary\Build\vcvars64.bat" (
        set "VSINSTALL=C:\Program Files\Microsoft Visual Studio\18\Community"
    )
)

if "%VSINSTALL%"=="" (
    echo [ERROR] Visual Studio C++ build tools not found.
    exit /b 1
)

call "%VSINSTALL%\VC\Auxiliary\Build\vcvars64.bat" >nul
if errorlevel 1 (
    echo [ERROR] Failed to initialize MSVC environment.
    exit /b 1
)
set "VSLANG=1033"

set "BUILD_TYPE=%~1"
if "%BUILD_TYPE%"=="" set "BUILD_TYPE=Release"

echo [INFO] Configuring CMake (%BUILD_TYPE%)...
cmake -S "%~dp0." -B "%~dp0build" -G Ninja -DCMAKE_BUILD_TYPE=%BUILD_TYPE%
if errorlevel 1 exit /b 1

echo [INFO] Building ApexNativeMC, ApexPublisher, ApexInstaller, and launcher_tests...
cmake --build "%~dp0build" --clean-first --parallel
if errorlevel 1 exit /b 1

echo [INFO] Build succeeded:
echo   - %~dp0build\ApexNativeMC.exe
echo   - %~dp0build\ApexPublisher.exe
echo   - %~dp0build\ApexNativeMC_Setup_0.9.5.exe
echo   - %~dp0build\launcher_tests.exe
endlocal
