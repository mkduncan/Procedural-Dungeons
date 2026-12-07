@echo off
setlocal
set "ROOT=%~dp0"
if exist "%ROOT%build\determinism\apps\editor\islwe_editor.exe" (
    "%ROOT%build\determinism\apps\editor\islwe_editor.exe" --ui %*
    exit /b %errorlevel%
)
if exist "%ROOT%build\release\apps\editor\islwe_editor.exe" (
    "%ROOT%build\release\apps\editor\islwe_editor.exe" --ui %*
    exit /b %errorlevel%
)
if exist "%ROOT%build\dev\apps\editor\islwe_editor.exe" (
    "%ROOT%build\dev\apps\editor\islwe_editor.exe" --ui %*
    exit /b %errorlevel%
)
echo [Procedural Dungeons] islwe_editor.exe not built yet. Build with: cmake --preset determinism ^&^& cmake --build --preset determinism
exit /b 1
