@echo off
:: Builds the Windows installer: build\windows-msvc\SimControl-<version>-setup.exe
::
:: Needs: Visual Studio 2022 (C++), CMake 3.25+, NSIS 3, Qt 5.15 or Qt 6 (msvc, 64-bit).
:: Qt is taken from QTDIR; pass a Qt kit folder as the first argument to override it:
::     scripts\build-installer.bat C:\Qt\5.15.2\msvc2019_64
:: The PDF manual is included if build\simcontrol-docs.pdf exists (scripts\docs-pdf.sh).
setlocal
cd /d "%~dp0.."

if not "%~1"=="" set "QTDIR=%~1"
if "%QTDIR%"=="" (
    echo ERROR: QTDIR is not set. Run: scripts\build-installer.bat C:\Qt\5.15.2\msvc2019_64
    exit /b 1
)
if not exist "%QTDIR%\bin\windeployqt.exe" (
    echo ERROR: "%QTDIR%" is not a Qt kit ^(no bin\windeployqt.exe^)
    exit /b 1
)
where cmake >nul 2>nul || (
    echo ERROR: cmake not found in PATH
    exit /b 1
)
echo Using Qt: %QTDIR%

echo.
echo === Configure ===
cmake --preset windows-msvc -DCMAKE_PREFIX_PATH="%QTDIR%" || goto :failed

echo.
echo === Build + package ===
cmake --build --preset windows-installer || goto :failed

echo.
echo Done:
dir /b build\windows-msvc\SimControl-*-setup.exe
exit /b 0

:failed
echo.
echo BUILD FAILED
exit /b 1
