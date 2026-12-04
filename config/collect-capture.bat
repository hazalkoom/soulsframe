@echo off
setlocal enabledelayedexpansion

cd /d "%~dp0"

echo ======================================================================
echo SoulsFrame -- Manual Test Capture Collector
echo ======================================================================
echo.
set "SCENE="
set /p "SCENE=Enter short scene label (e.g. firelink, highwall, farron, boss) [scene]: "
if "%SCENE%"=="" set "SCENE=scene"
set "SCENE=%SCENE: =_%"

for /f "usebackq delims=" %%T in (`powershell -NoProfile -Command "Get-Date -Format 'yyyyMMdd_HHmmss'" 2^>nul`) do set "STAMP=%%T"
if "%STAMP%"=="" set "STAMP=manual"

set "OUT_DIR=%~dp0captures\%SCENE%_%STAMP%"
mkdir "%OUT_DIR%" 2>nul

echo.
echo Collecting files into:
echo   %OUT_DIR%
echo.

set /a COPIED=0
for %%F in (soulsframe.log soulsframe_lab.jsonl soulsframe.toml) do (
    if exist "%~dp0%%F" (
        copy /Y "%~dp0%%F" "%OUT_DIR%\" >nul
        echo   [OK] %%F
        set /a COPIED+=1
    ) else (
        echo   [--] %%F (not found)
    )
)

for %%P in ("%~dp0*.png" "%~dp0*.jpg") do (
    if exist "%%~fP" (
        copy /Y "%%~fP" "%OUT_DIR%\" >nul
        echo   [OK] %%~nxP
        set /a COPIED+=1
    )
)

echo Collecting hardware / OS info...
powershell -NoProfile -Command ^
  "$os = Get-CimInstance Win32_OperatingSystem; $cpu = Get-CimInstance Win32_Processor | Select-Object -First 1; $gpu = Get-CimInstance Win32_VideoController; $ramGb = [math]::Round($os.TotalVisibleMemorySize / 1MB, 2); \"OS: $($os.Caption) ($($os.Version))\"; \"CPU: $($cpu.Name) ($($cpu.NumberOfCores)C/$($cpu.NumberOfLogicalProcessors)T)\"; \"RAM: $ramGb GB\"; foreach ($g in $gpu) { \"GPU: $($g.Name) (Driver $($g.DriverVersion))\" }" ^
  > "%OUT_DIR%\sysinfo.txt" 2>nul

if not exist "%OUT_DIR%\sysinfo.txt" (
    systeminfo > "%OUT_DIR%\sysinfo.txt" 2>nul
) else (
    for %%A in ("%OUT_DIR%\sysinfo.txt") do if %%~zA EQU 0 (
        systeminfo > "%OUT_DIR%\sysinfo.txt" 2>nul
    )
)

if exist "%OUT_DIR%\sysinfo.txt" (
    echo   [OK] sysinfo.txt
)

echo.
echo Done! Copied %COPIED% game/log/picture file(s) + sysinfo.txt to:
echo   %OUT_DIR%
echo.
pause
