<#
.SYNOPSIS
    Stage, package, checksum, and optionally smoke-test a Windows x64 release zip.
.DESCRIPTION
    Matches the release artifact layout used by .github/workflows/release.yml and,
    when -SmokeTest is supplied, unpacks the zip into a temporary directory and runs:
      (a) No-argument bin\islwe_game.exe with Vulkan validation enabled (verifies window,
          first_frame, clean CloseMainWindow exit, 0 validation errors, no smoke stdout).
      (b) play_game.cmd --frames 120 --screenshot (verifies exact_frames=120 and non-black BMP).
      (c) Forced invalid Vulkan ICD (verifies non-zero exit and failure startup.log).
#>
[CmdletBinding()]
param(
    [Parameter(Mandatory = $true)]
    [string]$BuildDir,

    [Parameter(Mandatory = $true)]
    [string]$Tag,

    [Parameter(Mandatory = $true)]
    [string]$OutDir,

    [switch]$SmokeTest,

    [int]$Frames = 120,

    [int]$MaxWindowMs = 2000,

    [switch]$SkipValidationOnNoArgs
)

$ErrorActionPreference = "Stop"

$RepoRoot = (Resolve-Path (Join-Path $PSScriptRoot "..")).Path
$CMakePath = Join-Path $RepoRoot "CMakeLists.txt"
$cmakeText = Get-Content -Raw $CMakePath
$m = [regex]::Match($cmakeText, 'project\(ISLWE\s+VERSION\s+(\d+\.\d+\.\d+)')
if (-not $m.Success) {
    throw "ERROR: could not parse project version from CMakeLists.txt"
}
$projVer = $m.Groups[1].Value

$BuildRoot = (Resolve-Path $BuildDir).Path
New-Item -ItemType Directory -Force -Path $OutDir | Out-Null
$OutRoot = (Resolve-Path $OutDir).Path

$TempRoot = Join-Path ([System.IO.Path]::GetTempPath()) ("islwe-winpkg-" + [System.Guid]::NewGuid().ToString("N"))
$Stage = Join-Path $TempRoot "Procedural-Dungeons-$Tag-win64"
New-Item -ItemType Directory -Force -Path (Join-Path $Stage "bin"), (Join-Path $Stage "docs") | Out-Null

function Invoke-PythonVerifier {
    param([string[]]$ArgsList)
    $py = Get-Command python -ErrorAction SilentlyContinue
    if (-not $py) { $py = Get-Command python3 -ErrorAction SilentlyContinue }
    if (-not $py) { throw "Python interpreter not found on PATH" }
    & $py.Source (Join-Path $RepoRoot "scripts\verify_packaged_launch.py") @ArgsList
    if ($LASTEXITCODE -ne 0) {
        throw "verify_packaged_launch.py failed with exit code $LASTEXITCODE (args: $($ArgsList -join ' '))"
    }
}

function With-EnvVars {
    param(
        [hashtable]$Vars,
        [scriptblock]$Action
    )
    $saved = @{}
    foreach ($k in $Vars.Keys) {
        $saved[$k] = [System.Environment]::GetEnvironmentVariable($k, "Process")
        [System.Environment]::SetEnvironmentVariable($k, $Vars[$k], "Process")
    }
    try {
        & $Action
    } finally {
        foreach ($k in $Vars.Keys) {
            [System.Environment]::SetEnvironmentVariable($k, $saved[$k], "Process")
        }
    }
}

try {
    $exes = @(
        "apps\islwe_game\islwe_game.exe",
        "apps\islwe_showcase\islwe_showcase.exe",
        "apps\islwe_editor\islwe_editor.exe",
        "apps\islwe_headless\islwe_headless.exe",
        "apps\islwe_worldtool\islwe_worldtool.exe",
        "apps\islwe_mediagen\islwe_mediagen.exe",
        "apps\islwe_assetc\islwe_assetc.exe",
        "apps\islwe_bench\islwe_bench.exe"
    )
    foreach ($rel in $exes) {
        $exePath = Join-Path $BuildRoot $rel
        if (-not (Test-Path $exePath)) {
            throw "ERROR: missing executable $exePath"
        }
        $vout = & $exePath --version
        if ($LASTEXITCODE -ne 0) {
            throw "ERROR: $exePath --version exited with $LASTEXITCODE"
        }
        Write-Host $vout
        if ($vout -notmatch [regex]::Escape($projVer)) {
            throw "ERROR: $exePath reported '$vout', expected version $projVer"
        }
        Copy-Item $exePath -Destination (Join-Path $Stage "bin\")
    }

    foreach ($f in @("README.md", "LICENSE", "CHANGELOG.md")) {
        $src = Join-Path $RepoRoot $f
        if (Test-Path $src) { Copy-Item $src -Destination (Join-Path $Stage $f) }
    }
    $notices = Join-Path $RepoRoot "third_party\THIRD_PARTY_NOTICES.md"
    if (Test-Path $notices) { Copy-Item $notices -Destination (Join-Path $Stage "THIRD_PARTY_NOTICES.md") }
    $manifest = Join-Path $BuildRoot "build_manifest.json"
    if (Test-Path $manifest) { Copy-Item $manifest -Destination (Join-Path $Stage "build_manifest.json") }
    foreach ($d in @("ARCHITECTURE.md", "CONTROLS.md", "STATUS.md", "REPLAY_FORMAT.md")) {
        $src = Join-Path $RepoRoot (Join-Path "docs" $d)
        if (Test-Path $src) { Copy-Item $src -Destination (Join-Path $Stage (Join-Path "docs" $d)) }
    }

    Set-Content -Encoding Ascii -NoNewline -Path (Join-Path $Stage "play_game.cmd") -Value "@echo off`r`n`"%~dp0bin\islwe_game.exe`" --play %*`r`n"
    Set-Content -Encoding Ascii -NoNewline -Path (Join-Path $Stage "open_showcase.cmd") -Value "@echo off`r`n`"%~dp0bin\islwe_showcase.exe`" %*`r`n"
    Set-Content -Encoding Ascii -NoNewline -Path (Join-Path $Stage "open_editor.cmd") -Value "@echo off`r`n`"%~dp0bin\islwe_editor.exe`" --ui %*`r`n"

    $zipName = "Procedural-Dungeons-$Tag-win64.zip"
    $zipPath = Join-Path $OutRoot $zipName
    Compress-Archive -Path (Join-Path $Stage "*") -DestinationPath $zipPath -Force
    $hash = (Get-FileHash -Algorithm SHA256 -Path $zipPath).Hash.ToLowerInvariant()
    $sumLine = "$hash  $zipName"
    $sumPath = Join-Path $OutRoot "SHA256SUMS-win64.txt"
    Set-Content -Encoding Ascii -Path $sumPath -Value $sumLine
    Write-Host $sumLine

    if ($SmokeTest) {
        Write-Host "=== Smoke-testing unpacked Windows release zip ==="
        $Unpack = Join-Path $TempRoot "unpacked"
        $LogsDir = Join-Path $TempRoot "smoke-logs"
        New-Item -ItemType Directory -Force -Path $Unpack, $LogsDir | Out-Null
        Expand-Archive -Path $zipPath -DestinationPath $Unpack -Force

        $gameExe = Join-Path $Unpack "bin\islwe_game.exe"
        $playCmd = Join-Path $Unpack "play_game.cmd"

        # (a) Launch of bin\islwe_game.exe with a seed only, so that it plays at once (uses default %LOCALAPPDATA%\ProceduralDungeons\startup.log)
        Write-Host "--- (a) Unpacked islwe_game.exe --seed 42 launch test ---"
        $noArgLocalAppData = Join-Path $TempRoot "localappdata-noargs"
        $noArgLog = Join-Path $noArgLocalAppData "ProceduralDungeons\startup.log"
        $noArgOut = Join-Path $LogsDir "noargs_stdout.log"
        $noArgErr = Join-Path $LogsDir "noargs_stderr.log"
        $valFlag = if ($SkipValidationOnNoArgs) { "0" } else { "1" }
        $reqVal = if ($SkipValidationOnNoArgs) { "0" } else { "1" }
        $noArgRc = With-EnvVars @{
            "ISLWE_VK_VALIDATION"         = $valFlag
            "ISLWE_REQUIRE_VK_VALIDATION" = $reqVal
            "ISLWE_NO_MESSAGEBOX"         = "1"
            "ISLWE_STARTUP_LOG"           = $null
            "LOCALAPPDATA"                = $noArgLocalAppData
        } {
            $proc = Start-Process -FilePath $gameExe -ArgumentList "--seed 42" -WorkingDirectory $Unpack `
                -RedirectStandardOutput $noArgOut -RedirectStandardError $noArgErr -PassThru
            $null = $proc.Handle
            $deadline = (Get-Date).AddSeconds(90)
            $sawFirstFrame = $false
            while ((Get-Date) -lt $deadline) {
                if (Test-Path $noArgLog) {
                    $logTxt = Get-Content -Raw $noArgLog -ErrorAction SilentlyContinue
                    if ($logTxt -and $logTxt -match "phase=first_frame\s+status=ok") {
                        $sawFirstFrame = $true
                        break
                    }
                }
                if ($proc.HasExited) {
                    break
                }
                Start-Sleep -Milliseconds 250
            }
            if (-not $sawFirstFrame) {
                if (-not $proc.HasExited) { Stop-Process -Id $proc.Id -Force -ErrorAction SilentlyContinue }
                if (Test-Path $noArgLog) { Write-Host (Get-Content -Raw $noArgLog) }
                if (Test-Path $noArgErr) { Write-Host (Get-Content -Raw $noArgErr) }
                throw "No-arg islwe_game.exe did not reach phase=first_frame status=ok (exited=$($proc.HasExited))"
            }
            Start-Sleep -Milliseconds 300
            $proc.Refresh()
            $closed = $proc.CloseMainWindow()
            if (-not $closed) {
                Stop-Process -Id $proc.Id -Force -ErrorAction SilentlyContinue
                throw "CloseMainWindow() returned false on no-arg islwe_game.exe (window missing?)"
            }
            if (-not $proc.WaitForExit(20000)) {
                Stop-Process -Id $proc.Id -Force -ErrorAction SilentlyContinue
                throw "No-arg islwe_game.exe did not exit within 20s after CloseMainWindow()"
            }
            $proc.WaitForExit()
            $proc.Refresh()
            if ($null -eq $proc.ExitCode) {
                throw "Could not read ExitCode from no-arg islwe_game.exe"
            }
            return [int]$proc.ExitCode
        }
        Write-Host (Get-Content -Raw $noArgLog)
        if (Test-Path $noArgErr) {
            $errContent = Get-Content -Raw $noArgErr
            if ($errContent) { Write-Host $errContent }
        }
        if ($noArgRc -ne 0) {
            throw "No-arg islwe_game.exe exited with code $noArgRc (expected 0)"
        }
        $noArgVerify = @(
            "--check-log", $noArgLog,
            "--stdout-log", $noArgOut,
            "--stderr-log", $noArgErr,
            "--expect-backend", "win32",
            "--expect-tier", "low",
            "--expect-exit-code", "0",
            "--min-frames", "1",
            "--forbid-smoke-stdout"
        )
        if (-not $SkipValidationOnNoArgs) {
            $noArgVerify += "--require-validation-layer"
            $noArgVerify += "--forbid-validation-errors"
        }
        if ($MaxWindowMs -gt 0) {
            $noArgVerify += @("--max-window-ms", "$MaxWindowMs")
        }
        Invoke-PythonVerifier -ArgsList $noArgVerify

        # (b) play_game.cmd --frames <N> --screenshot
        Write-Host "--- (b) Unpacked play_game.cmd --frames $Frames --screenshot ---"
        $playLog = Join-Path $LogsDir "play_startup.log"
        $playOut = Join-Path $LogsDir "play_stdout.log"
        $playErr = Join-Path $LogsDir "play_stderr.log"
        $playBmp = Join-Path $LogsDir "play_frame.bmp"
        $playRc = With-EnvVars @{
            "ISLWE_VK_VALIDATION" = "0"
            "ISLWE_NO_MESSAGEBOX" = "1"
            "ISLWE_STARTUP_LOG"   = $playLog
            "LOCALAPPDATA"        = (Join-Path $TempRoot "localappdata-play")
        } {
            $argLine = "/c `"`"$playCmd`" --frames $Frames --screenshot `"$playBmp`"`""
            $proc = Start-Process -FilePath "cmd.exe" -ArgumentList $argLine -WorkingDirectory $Unpack `
                -RedirectStandardOutput $playOut -RedirectStandardError $playErr -Wait -PassThru
            return [int]$proc.ExitCode
        }
        Write-Host (Get-Content -Raw $playLog)
        if (Test-Path $playErr) {
            $errContent = Get-Content -Raw $playErr
            if ($errContent) { Write-Host $errContent }
        }
        if ($playRc -ne 0) {
            throw "play_game.cmd exited with code $playRc (expected 0)"
        }
        Invoke-PythonVerifier -ArgsList @(
            "--check-log", $playLog,
            "--stdout-log", $playOut,
            "--stderr-log", $playErr,
            "--check-bmp", $playBmp,
            "--expect-backend", "win32",
            "--expect-tier", "low",
            "--expect-exit-code", "0",
            "--exact-frames", "$Frames"
        )

        # (c) Forced invalid Vulkan ICD failure test
        # Elevated Windows processes ignore VK_DRIVER_FILES/VK_ICD_FILENAMES via loader_secure_getenv(),
        # so when elevated also temporarily disable HKLM:\SOFTWARE\Khronos\Vulkan\Drivers entries and restore in finally.
        Write-Host "--- (c) Forced Vulkan failure startup.log check ---"
        $badIcd = Join-Path $LogsDir "nonexistent_icd.json"
        $failLog = Join-Path $LogsDir "fail_startup.log"
        $failOut = Join-Path $LogsDir "fail_stdout.log"
        $failErr = Join-Path $LogsDir "fail_stderr.log"
        $isAdmin = ([Security.Principal.WindowsPrincipal][Security.Principal.WindowsIdentity]::GetCurrent()).IsInRole(
            [Security.Principal.WindowsBuiltInRole]::Administrator
        )
        $driversKey = "HKLM:\SOFTWARE\Khronos\Vulkan\Drivers"
        $disabledBackups = @()
        if ($isAdmin -and (Test-Path $driversKey)) {
            $props = Get-ItemProperty -Path $driversKey
            foreach ($p in $props.PSObject.Properties) {
                if ($p.Name -like "PS*") { continue }
                if ($p.Value -eq 0) {
                    $disabledBackups += $p.Name
                    Set-ItemProperty -Path $driversKey -Name $p.Name -Value 1 -Type DWord
                }
            }
            Write-Host "Elevated runner: temporarily disabled $($disabledBackups.Count) HKLM Vulkan driver entry/entries"
        }
        try {
            $failRc = With-EnvVars @{
                "VK_DRIVER_FILES"     = $badIcd
                "VK_ICD_FILENAMES"    = $badIcd
                "ISLWE_VK_VALIDATION" = "0"
                "ISLWE_NO_MESSAGEBOX" = "1"
                "ISLWE_STARTUP_LOG"   = $failLog
                "LOCALAPPDATA"        = (Join-Path $TempRoot "localappdata-fail")
            } {
                $proc = Start-Process -FilePath $gameExe -WorkingDirectory $Unpack `
                    -RedirectStandardOutput $failOut -RedirectStandardError $failErr -Wait -PassThru
                return [int]$proc.ExitCode
            }
        } finally {
            foreach ($name in $disabledBackups) {
                Set-ItemProperty -Path $driversKey -Name $name -Value 0 -Type DWord
            }
            if ($disabledBackups.Count -gt 0) {
                Write-Host "Restored $($disabledBackups.Count) HKLM Vulkan driver entry/entries"
            }
        }
        Write-Host (Get-Content -Raw $failLog)
        if (Test-Path $failErr) {
            $errContent = Get-Content -Raw $failErr
            if ($errContent) { Write-Host $errContent }
        }
        if ($failRc -eq 0) {
            throw "Expected non-zero exit code when Vulkan ICD is forced invalid, got 0"
        }
        Invoke-PythonVerifier -ArgsList @(
            "--check-failure-log", $failLog,
            "--stderr-log", $failErr,
            "--expect-error-phase", "vulkan_instance",
            "--expect-error-message", "No Vulkan driver was found"
        )

        # (d) Packaged Win32 SendInput camera look & 100 ms gap re-seed verification
        Write-Host "--- (d) Packaged SendInput camera verification ---"
        $sendInputLog = Join-Path $LogsDir "sendinput_startup.log"
        $py = Get-Command python -ErrorAction SilentlyContinue
        if (-not $py) { $py = Get-Command python3 -ErrorAction SilentlyContinue }
        if (-not $py) { throw "Python interpreter not found on PATH" }
        $sendInputScript = Join-Path $RepoRoot "scripts\verify_win32_sendinput_camera.py"
        & $py.Source $sendInputScript --self-test
        if ($LASTEXITCODE -ne 0) {
            throw "verify_win32_sendinput_camera.py --self-test failed with exit code $LASTEXITCODE"
        }
        & $py.Source $sendInputScript `
            --exe $gameExe `
            --workdir $Unpack `
            --startup-log $sendInputLog `
            --out-dir $LogsDir
        if ($LASTEXITCODE -ne 0) {
            throw "verify_win32_sendinput_camera.py failed with exit code $LASTEXITCODE"
        }

        # (e) Explicit --tier high override check on unpacked binary
        Write-Host "--- (e) Unpacked islwe_game.exe --frames 2 --tier high override ---"
        $tierHighLog = Join-Path $LogsDir "tier_high_startup.log"
        $tierHighOut = Join-Path $LogsDir "tier_high_stdout.log"
        $tierHighErr = Join-Path $LogsDir "tier_high_stderr.log"
        $tierHighRc = With-EnvVars @{
            "ISLWE_VK_VALIDATION" = "0"
            "ISLWE_NO_MESSAGEBOX" = "1"
            "ISLWE_STARTUP_LOG"   = $tierHighLog
            "LOCALAPPDATA"        = (Join-Path $TempRoot "localappdata-tierhigh")
        } {
            $proc = Start-Process -FilePath $gameExe -ArgumentList @("--frames", "2", "--tier", "high") `
                -WorkingDirectory $Unpack -RedirectStandardOutput $tierHighOut -RedirectStandardError $tierHighErr `
                -Wait -PassThru
            return [int]$proc.ExitCode
        }
        Write-Host (Get-Content -Raw $tierHighLog)
        if ($tierHighRc -ne 0) {
            throw "islwe_game.exe --frames 2 --tier high exited with code $tierHighRc (expected 0)"
        }
        Invoke-PythonVerifier -ArgsList @(
            "--check-log", $tierHighLog,
            "--stdout-log", $tierHighOut,
            "--stderr-log", $tierHighErr,
            "--expect-backend", "win32",
            "--expect-tier", "high",
            "--expect-exit-code", "0",
            "--exact-frames", "2"
        )

        # (f) Launch with system Visual C++ runtime made unreachable via invalid non-PE decoys in bin\
        Write-Host "--- (f) Unpacked launch with Visual C++ runtime unreachable ---"
        $NoVcUnpack = Join-Path $TempRoot "unpacked-no-vcrt"
        Copy-Item -Recurse -Force $Unpack $NoVcUnpack
        $vcrtDecoys = @(
            "vcruntime140.dll",
            "vcruntime140_1.dll",
            "msvcp140.dll",
            "msvcp140_1.dll",
            "msvcp140_2.dll",
            "msvcp140_atomic_wait.dll",
            "msvcp140_codecvt_ids.dll",
            "concrt140.dll"
        )
        foreach ($dllName in $vcrtDecoys) {
            [System.IO.File]::WriteAllText(
                (Join-Path (Join-Path $NoVcUnpack "bin") $dllName),
                "ISLWE_UNREACHABLE_VCRT_DECOY_NOT_A_PE_IMAGE",
                (New-Object System.Text.UTF8Encoding($false))
            )
        }
        $noVcGameExe = Join-Path $NoVcUnpack "bin\islwe_game.exe"
        $noVcHeadlessExe = Join-Path $NoVcUnpack "bin\islwe_headless.exe"
        $noVcLog = Join-Path $LogsDir "no_vcrt_startup.log"
        $noVcOut = Join-Path $LogsDir "no_vcrt_stdout.log"
        $noVcErr = Join-Path $LogsDir "no_vcrt_stderr.log"
        $noVcRc = With-EnvVars @{
            "ISLWE_VK_VALIDATION" = "0"
            "ISLWE_NO_MESSAGEBOX" = "1"
            "ISLWE_STARTUP_LOG"   = $noVcLog
            "LOCALAPPDATA"        = (Join-Path $TempRoot "localappdata-novcrt")
        } {
            $proc = Start-Process -FilePath $noVcGameExe -ArgumentList @("--frames", "2") `
                -WorkingDirectory $NoVcUnpack -RedirectStandardOutput $noVcOut -RedirectStandardError $noVcErr `
                -Wait -PassThru
            return [int]$proc.ExitCode
        }
        if (Test-Path $noVcLog) { Write-Host (Get-Content -Raw $noVcLog) }
        if ($noVcRc -ne 0) {
            throw "islwe_game.exe --frames 2 failed with VC++ runtime decoys (exit=$noVcRc)"
        }
        Invoke-PythonVerifier -ArgsList @(
            "--check-log", $noVcLog,
            "--stdout-log", $noVcOut,
            "--stderr-log", $noVcErr,
            "--expect-backend", "win32",
            "--expect-tier", "low",
            "--expect-exit-code", "0",
            "--exact-frames", "2"
        )
        $noVcHeadlessOut = Join-Path $LogsDir "no_vcrt_headless_stdout.log"
        $noVcHeadlessErr = Join-Path $LogsDir "no_vcrt_headless_stderr.log"
        $noVcHeadlessProc = Start-Process -FilePath $noVcHeadlessExe -ArgumentList @("--version") `
            -WorkingDirectory $NoVcUnpack -RedirectStandardOutput $noVcHeadlessOut `
            -RedirectStandardError $noVcHeadlessErr -Wait -PassThru
        if ([int]$noVcHeadlessProc.ExitCode -ne 0) {
            throw "islwe_headless.exe --version failed with VC++ runtime decoys (exit=$($noVcHeadlessProc.ExitCode))"
        }

        # (g) Forced fast-start loopback QA playtest on unpacked Windows binary
        Write-Host "--- (g) Unpacked islwe_game.exe forced fast-start loopback playtest ---"
        $winPlaytestLog = Join-Path $LogsDir "fast_start_playtest_startup.log"
        $winPlaytestDir = Join-Path $LogsDir "fast_start_playtest"
        $winPlaytestScript = Join-Path $RepoRoot "scripts\verify_linux_loopback_playtest.py"
        & $py.Source $winPlaytestScript --self-test
        if ($LASTEXITCODE -ne 0) {
            throw "verify_linux_loopback_playtest.py --self-test failed with exit code $LASTEXITCODE"
        }
        & $py.Source $winPlaytestScript `
            --exe $gameExe `
            --workdir $Unpack `
            --startup-log $winPlaytestLog `
            --out-dir $winPlaytestDir `
            --frames 60 `
            --seed 42 `
            --force-fast-start
        if ($LASTEXITCODE -ne 0) {
            throw "verify_linux_loopback_playtest.py --force-fast-start failed with exit code $LASTEXITCODE"
        }

        # (h) Normal-exit quit-save + single Continue recovery check on unpacked Windows binary
        Write-Host "--- (h) Unpacked islwe_game.exe normal-exit quit-save + single Continue check ---"
        $winQuitSaveDir = Join-Path $LogsDir "quit_save"
        $winQuitSaveScript = Join-Path $RepoRoot "scripts\verify_packaged_quit_save.py"
        & $py.Source $winQuitSaveScript --self-test
        if ($LASTEXITCODE -ne 0) {
            throw "verify_packaged_quit_save.py --self-test failed with exit code $LASTEXITCODE"
        }
        & $py.Source $winQuitSaveScript `
            --exe $gameExe `
            --workdir $Unpack `
            --out-dir $winQuitSaveDir `
            --seed 42 `
            --force-fast-start
        if ($LASTEXITCODE -ne 0) {
            throw "verify_packaged_quit_save.py --force-fast-start failed with exit code $LASTEXITCODE"
        }

        # (i) Separate expeditions + crash recovery check on unpacked Windows binary
        Write-Host "--- (i) Unpacked islwe_game.exe separate expeditions + crash recovery check ---"
        $winExpeditionsScript = Join-Path $RepoRoot "scripts\verify_packaged_expeditions.py"
        & $py.Source $winExpeditionsScript `
            --exe $gameExe `
            --workdir $Unpack `
            --out-dir (Join-Path $LogsDir "expeditions") `
            --seed 42 `
            --force-fast-start
        if ($LASTEXITCODE -ne 0) {
            throw "verify_packaged_expeditions.py failed with exit code $LASTEXITCODE"
        }

        # (i2) The main menu on unpacked Windows binary
        Write-Host "--- (i2) Unpacked islwe_game.exe main menu: a world of its own for each expedition ---"
        $winMainMenuScript = Join-Path $RepoRoot "scripts\verify_packaged_main_menu.py"
        & $py.Source $winMainMenuScript `
            --exe $gameExe `
            --workdir $Unpack `
            --out-dir (Join-Path $LogsDir "main_menu") `
            --force-fast-start
        if ($LASTEXITCODE -ne 0) {
            throw "verify_packaged_main_menu.py failed with exit code $LASTEXITCODE"
        }

        # (j) Render scale and graphics device survive a restart on unpacked Windows binary
        Write-Host "--- (j) Unpacked islwe_game.exe graphics settings check ---"
        $winGraphicsScript = Join-Path $RepoRoot "scripts\verify_packaged_graphics_settings.py"
        & $py.Source $winGraphicsScript `
            --exe $gameExe `
            --workdir $Unpack `
            --out-dir (Join-Path $LogsDir "graphics_settings") `
            --seed 42 `
            --force-fast-start
        if ($LASTEXITCODE -ne 0) {
            throw "verify_packaged_graphics_settings.py failed with exit code $LASTEXITCODE"
        }

        # (k) First steps guide and frame time display on unpacked Windows binary
        Write-Host "--- (k) Unpacked islwe_game.exe first steps guide + frame time display check ---"
        $winFirstStepsScript = Join-Path $RepoRoot "scripts\verify_packaged_first_steps.py"
        & $py.Source $winFirstStepsScript `
            --exe $gameExe `
            --workdir $Unpack `
            --out-dir (Join-Path $LogsDir "first_steps") `
            --seed 42 `
            --force-fast-start
        if ($LASTEXITCODE -ne 0) {
            throw "verify_packaged_first_steps.py failed with exit code $LASTEXITCODE"
        }

        # (l) Start screen, start options and world files on unpacked Windows binary
        Write-Host "--- (l) Unpacked islwe_game.exe start screen, start options and world file check ---"
        $winStartOptionsScript = Join-Path $RepoRoot "scripts\verify_packaged_start_options.py"
        & $py.Source $winStartOptionsScript `
            --exe $gameExe `
            --workdir $Unpack `
            --out-dir (Join-Path $LogsDir "start_options") `
            --seed 42 `
            --force-fast-start
        if ($LASTEXITCODE -ne 0) {
            throw "verify_packaged_start_options.py failed with exit code $LASTEXITCODE"
        }

        # (m) A wounded creature is still wounded after saving, quitting and loading
        Write-Host "--- (m) Unpacked islwe_game.exe wounded creature after saving and loading ---"
        $winWoundsScript = Join-Path $RepoRoot "scripts\verify_packaged_wounds_stay.py"
        & $py.Source $winWoundsScript `
            --exe $gameExe `
            --workdir $Unpack `
            --out-dir (Join-Path $LogsDir "wounds_stay") `
            --seed 42 `
            --force-fast-start
        if ($LASTEXITCODE -ne 0) {
            throw "verify_packaged_wounds_stay.py failed with exit code $LASTEXITCODE"
        }

        Write-Host "OK: Windows release zip passed no-arg, play_game.cmd --frames $Frames, forced Vulkan failure, SendInput camera, --tier high override, unreachable-VC++-runtime, fast-start loopback playtest, quit-save, separate-expedition, main-menu, graphics-settings, first-steps, start-options, and wounded-creature smoke tests."
    }
} finally {
    if (Test-Path $TempRoot) {
        Remove-Item -Recurse -Force $TempRoot -ErrorAction SilentlyContinue
    }
}
