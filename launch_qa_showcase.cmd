@echo off
setlocal
set "ROOT=%~dp0"
if exist "%ROOT%build\determinism\apps\islwe_showcase\islwe_showcase.exe" (
    "%ROOT%build\determinism\apps\islwe_showcase\islwe_showcase.exe" %*
    exit /b %errorlevel%
)
if exist "%ROOT%build\release\apps\islwe_showcase\islwe_showcase.exe" (
    "%ROOT%build\release\apps\islwe_showcase\islwe_showcase.exe" %*
    exit /b %errorlevel%
)
if exist "%ROOT%build\dev\apps\islwe_showcase\islwe_showcase.exe" (
    "%ROOT%build\dev\apps\islwe_showcase\islwe_showcase.exe" %*
    exit /b %errorlevel%
)
echo [Procedural Dungeons] islwe_showcase.exe not built yet. Build with: cmake --preset determinism ^&^& cmake --build --preset determinism
exit /b 1
