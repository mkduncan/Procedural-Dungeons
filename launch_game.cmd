@echo off
setlocal
set "ROOT=%~dp0"
if exist "%ROOT%build\determinism\apps\islwe_game\islwe_game.exe" (
    "%ROOT%build\determinism\apps\islwe_game\islwe_game.exe" --play %*
    exit /b %errorlevel%
)
if exist "%ROOT%build\release\apps\islwe_game\islwe_game.exe" (
    "%ROOT%build\release\apps\islwe_game\islwe_game.exe" --play %*
    exit /b %errorlevel%
)
if exist "%ROOT%build\dev\apps\islwe_game\islwe_game.exe" (
    "%ROOT%build\dev\apps\islwe_game\islwe_game.exe" --play %*
    exit /b %errorlevel%
)
echo [Procedural Dungeons] islwe_game.exe not built yet. Build with: cmake --preset determinism ^&^& cmake --build --preset determinism
exit /b 1
