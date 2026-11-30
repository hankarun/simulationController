@echo off
:: Builds the Windows installer: build\windows-msvc\SimControl-<version>-setup.exe
::
:: Needs: Visual Studio 2022 (C++), CMake 3.25+, NSIS 3, Qt 5.15 or Qt 6 (msvc, 64-bit).
:: Qt is taken from QTDIR; pass a Qt kit folder as the first argument to override it:
::     scripts\build-installer.bat C:\Qt\5.15.2\msvc2019_64
:: The documentation web pages are built with mkdocs (through uv if installed) and included.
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

:: Documentation web pages (installer module "Documentation (web pages)"). Needs uv or mkdocs;
:: without them the installer is built without that module. Must run before the configure step.
echo.
echo === Documentation (web pages) ===
where uv >nul 2>nul && (
    uv run --no-project --with-requirements docs\requirements.txt mkdocs build --strict || goto :failed
    goto :docs_done
)
where mkdocs >nul 2>nul && (
    mkdocs build --strict || goto :failed
    goto :docs_done
)
echo uv / mkdocs not found: skipping. Install uv ^(https://docs.astral.sh/uv/^) to include the web pages.
:docs_done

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
