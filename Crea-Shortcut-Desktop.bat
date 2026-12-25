@echo off
setlocal
cd /d "%~dp0"

if not exist "%~dp0Waffle-Musik.exe" (
    echo [ERRORE] Waffle-Musik.exe non trovato in questa cartella.
    echo Mettilo accanto a questo script e riprova.
    pause
    exit /b 1
)

rem La cartella passa a PowerShell tramite variabile d'ambiente, cosi' i percorsi
rem con apostrofi (es. C:\Users\D'Angelo) non rompono il comando.
set "WAFFLE_DIR=%~dp0"

powershell -NoProfile -ExecutionPolicy Bypass -Command ^
  "$dir = $env:WAFFLE_DIR;" ^
  "$exe = Join-Path $dir 'Waffle-Musik.exe';" ^
  "$lnkPath = Join-Path ([Environment]::GetFolderPath('Desktop')) 'Waffle-Musik.lnk';" ^
  "$s = (New-Object -ComObject WScript.Shell).CreateShortcut($lnkPath);" ^
  "$s.TargetPath = $exe;" ^
  "$s.WorkingDirectory = $dir;" ^
  "$s.Description = 'Avvia Apple Music con il workaround anti-sfarfallio di Waffle-Musik';" ^
  "$s.IconLocation = $exe + ',0';" ^
  "$s.Save();" ^
  "Write-Host '[OK] Collegamento creato sul Desktop:' $lnkPath -ForegroundColor Green"

pause
