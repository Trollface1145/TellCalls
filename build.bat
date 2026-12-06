@echo off
setlocal
cd /d "%~dp0"

set "CMAKE_CMD=cmake"
where cmake >nul 2>nul
if errorlevel 1 (
    set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
    if exist "%VSWHERE%" (
        for /f "usebackq tokens=*" %%i in (`"%VSWHERE%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VS_PATH=%%i"
    )
    if defined VS_PATH set "CMAKE_CMD=%VS_PATH%\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe"
)

if "%1"=="clean" if exist build rmdir /s /q build
if not exist build mkdir build

"%CMAKE_CMD%" -S "%~dp0" -B "%~dp0build" -G "Visual Studio 17 2022" -A x64
if errorlevel 1 exit /b 1

"%CMAKE_CMD%" --build "%~dp0build" --config Release
if errorlevel 1 exit /b 1

choice /C YN /M "Start TellUs server and client?"
if errorlevel 2 goto end
start "TellUs Server" cmd /k ""%~dp0build\Release\server.exe""
timeout /t 1 >nul
start "" "%~dp0build\Release\client.exe"

:end
pause >nul
