# Build automation for T27 and ScintillaWinUiPort.
#
# Requires a Visual Studio 2026 (VS18) Developer shell (msbuild on PATH);
# `release` will also require MSIS 3.x once packaging is wired up.

set windows-shell := ["cmd.exe", "/c"]

solution := "t27.slnx"

# Native architecture -> MSBuild platform (for the dev workflow).
_arch := env_var_or_default("PROCESSOR_ARCHITECTURE", "AMD64")
platform := if _arch == "ARM64" { "ARM64" } else { "x64" }

# Default: show available recipes.
default:
    @just --list

# Restore NuGet packages for the solution.
restore: _require-devshell
    msbuild {{solution}} /t:Restore /nologo /v:minimal

# Build configuration (default: Debug) for target platform (default: native).
build configuration="Debug" target_platform=platform:
    @just _msbuild {{configuration}} {{target_platform}} Build

# Rebuild configuration (default: Debug) for target platform (default: native).
rebuild configuration="Debug" target_platform=platform:
    @just _msbuild {{configuration}} {{target_platform}} Rebuild

# Build Release for both x64 and ARM64.
build-release:
    @just _msbuild Release x64 Build
    @just _msbuild Release ARM64 Build

# Build and launch T27.
run configuration="Debug" target_platform=platform: (build configuration target_platform)
    start "" "bin\{{target_platform}}\{{configuration}}\T27.exe"

# Build and launch T27 with high-resolution performance/event logging to temp\t27_perf.log.
run-log configuration="Release" target_platform=platform: (build configuration target_platform)
    start "" "bin\{{target_platform}}\{{configuration}}\T27.exe" --log temp\t27_perf.log

# Build and run the automated GUI self-test (including 100 MB async ILoader benchmark).
selftest configuration="Release" target_platform=platform: (build configuration target_platform)
    if exist temp\selftest.log del /f /q temp\selftest.log
    start /wait "" "bin\{{target_platform}}\{{configuration}}\T27.exe" --selftest --selftest-log "temp\selftest.log"
    if not exist temp\selftest.log (echo ERROR: selftest did not produce temp\selftest.log & exit /b 1)
    type "temp\selftest.log"
    findstr /C:"SELFTEST RESULT: PASS" temp\selftest.log >nul || exit /b 1

# Stage Release x64 + ARM64 payloads and build MSIS 3.x installers + bundle.
release version="0.1.0": build-release
    if exist dist\stage rmdir /s /q dist\stage
    robocopy bin\x64\Release dist\stage\x64 /E /XF *.pdb *.lib *.exp *.ilk *.iobj *.ipdb *.winmd /NFL /NDL /NJH /NJS >nul & if errorlevel 8 exit /b 1
    robocopy bin\ARM64\Release dist\stage\arm64 /E /XF *.pdb *.lib *.exp *.ilk *.iobj *.ipdb *.winmd /NFL /NDL /NJH /NJS >nul & if errorlevel 8 exit /b 1
    C:\NGBT\MSIS\msis-3.x\bootstrap\msis-x64.exe /TEMPLATEFOLDER:C:\NGBT\MSIS\msis-3.x\templates /SET:PRODUCT_VERSION={{version}} /SET:PLATFORM=x64 /BUILD /STANDALONE setup\t27.msis
    C:\NGBT\MSIS\msis-3.x\bootstrap\msis-x64.exe /TEMPLATEFOLDER:C:\NGBT\MSIS\msis-3.x\templates /SET:PRODUCT_VERSION={{version}} /SET:PLATFORM=arm64 /BUILD /STANDALONE setup\t27.msis
    C:\NGBT\MSIS\msis-3.x\bootstrap\msis-x64.exe /TEMPLATEFOLDER:C:\NGBT\MSIS\msis-3.x\templates /SET:PRODUCT_VERSION={{version}} /BUILD setup\t27-bundle.msis

# Clean generated build output.
clean:
    if exist bin rmdir /s /q bin
    if exist temp rmdir /s /q temp
    if exist dist rmdir /s /q dist

# --- internal machinery (hidden from `just --list`) -------------------------

# Fail early with a clear message when not run from a VS 2026 Developer shell.
[private]
_require-devshell:
    @if not "%VisualStudioVersion%"=="18.0" (echo. & echo ERROR: This needs a Visual Studio 2026 Developer shell. & echo Open "Developer Command Prompt for VS 2026" or "Developer PowerShell for VS 2026", then retry. & echo Expected VisualStudioVersion=18.0 but found "%VisualStudioVersion%". & exit /b 1)

# Run MSBuild for one configuration/platform.
[private]
_msbuild configuration platform target="Build": _require-devshell
    msbuild {{solution}} /t:{{target}} /p:Configuration={{configuration}} /p:Platform={{platform}} /m /nologo /v:minimal
