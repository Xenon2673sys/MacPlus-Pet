@echo off
setlocal
title MacPlus-Pet Flasher 1-Click (Grande 1.3 e Piccolo 0.96)
echo ========================================================================
echo   MacPlus-Pet - Programmatore 1-Click per ESP32-C3 (Grande e Piccolo)
echo   Firmware Universale precompilato (Huge APP 3MB / 1MB LittleFS)
echo ========================================================================
echo.

powershell -NoProfile -ExecutionPolicy Bypass -Command ^
  "$ErrorActionPreference = 'Stop';" ^
  "$root = '%~dp0'.TrimEnd('\');" ^
  "$fwDir = Join-Path $root 'firmware';" ^
  "$bBoot = Join-Path $fwDir 'Pet.ino.bootloader.bin';" ^
  "$bPart = Join-Path $fwDir 'Pet.ino.partitions.bin';" ^
  "$bApp0 = Join-Path $fwDir 'boot_app0.bin';" ^
  "$bMain = Join-Path $fwDir 'Pet.ino.bin';" ^
  "foreach ($f in @($bBoot,$bPart,$bApp0,$bMain)) {" ^
  "  if (-not (Test-Path $f)) { Write-Host ('ERRORE: file mancante: ' + $f) -ForegroundColor Red; exit 1 }" ^
  "}" ^
  "" ^
  "# 1. Trova esptool.exe (locale .tools, Arduino15, PATH) o scaricalo da GitHub Releases" ^
  "$esptool = $null;" ^
  "$localTool = Join-Path $root '.tools\esptool.exe';" ^
  "if (Test-Path $localTool) { $esptool = $localTool }" ^
  "if (-not $esptool) {" ^
  "  $ardEsp = Get-ChildItem (Join-Path $env:LOCALAPPDATA 'Arduino15\packages\esp32\tools\esptool_py') -Recurse -Filter 'esptool.exe' -ErrorAction SilentlyContinue | Sort-Object LastWriteTime -Descending | Select-Object -First 1;" ^
  "  if ($ardEsp) { $esptool = $ardEsp.FullName }" ^
  "}" ^
  "if (-not $esptool) {" ^
  "  $cmd = Get-Command esptool.exe -ErrorAction SilentlyContinue;" ^
  "  if ($cmd) { $esptool = $cmd.Source }" ^
  "}" ^
  "if (-not $esptool) {" ^
  "  Write-Host 'esptool.exe non trovato sul PC: scarico la versione ufficiale portatile da GitHub...' -ForegroundColor Yellow;" ^
  "  $toolsDir = Join-Path $root '.tools';" ^
  "  New-Item -ItemType Directory -Force -Path $toolsDir | Out-Null;" ^
  "  [Net.ServicePointManager]::SecurityProtocol = [Net.SecurityProtocolType]::Tls12;" ^
  "  $rel = Invoke-RestMethod -Uri 'https://api.github.com/repos/espressif/esptool/releases/latest' -Headers @{ 'User-Agent' = 'MacPlus-Pet-Flasher' };" ^
  "  $asset = $rel.assets | Where-Object { $_.name -match 'win64\.zip$' } | Select-Object -First 1;" ^
  "  if (-not $asset) { $asset = $rel.assets | Where-Object { $_.name -match 'windows.*\.zip$' } | Select-Object -First 1 }" ^
  "  if (-not $asset) { Write-Host 'ERRORE: impossibile trovare pacchetto Windows di esptool su GitHub.' -ForegroundColor Red; exit 1 }" ^
  "  $zipPath = Join-Path $toolsDir 'esptool.zip';" ^
  "  Invoke-WebRequest -Uri $asset.browser_download_url -OutFile $zipPath;" ^
  "  Expand-Archive -Path $zipPath -DestinationPath $toolsDir -Force;" ^
  "  Remove-Item $zipPath -Force -ErrorAction SilentlyContinue;" ^
  "  $found = Get-ChildItem $toolsDir -Recurse -Filter 'esptool.exe' | Select-Object -First 1;" ^
  "  if (-not $found) { Write-Host 'ERRORE: esptool.exe non trovato nello zip.' -ForegroundColor Red; exit 1 }" ^
  "  Copy-Item $found.FullName $localTool -Force;" ^
  "  $esptool = $localTool;" ^
  "}" ^
  "Write-Host ('Tool pronto: ' + $esptool) -ForegroundColor Green;" ^
  "Write-Host '';" ^
  "" ^
  "# 2. Elenca le porte COM disponibili" ^
  "$ports = @([System.IO.Ports.SerialPort]::GetPortNames() | Sort-Object);" ^
  "if ($ports.Count -eq 0) {" ^
  "  Write-Host 'Nessuna porta COM rilevata! Collega il MacPlus con un cavo USB-C dati e riprova.' -ForegroundColor Red;" ^
  "  exit 1;" ^
  "}" ^
  "Write-Host 'Porte COM rilevate:' -ForegroundColor Cyan;" ^
  "$wmi = Get-CimInstance Win32_SerialPort -ErrorAction SilentlyContinue;" ^
  "foreach ($p in $ports) {" ^
  "  $desc = ($wmi | Where-Object { $_.DeviceID -eq $p } | Select-Object -ExpandProperty Description -First 1);" ^
  "  if ($desc) { Write-Host ('  - ' + $p + '  (' + $desc + ')') } else { Write-Host ('  - ' + $p) }" ^
  "}" ^
  "$defaultPort = $ports[0];" ^
  "Write-Host '';" ^
  "$chosen = Read-Host ('Inserisci la porta COM [Invio = ' + $defaultPort + ']') ;" ^
  "if ([string]::IsNullOrWhiteSpace($chosen)) { $chosen = $defaultPort }" ^
  "$chosen = $chosen.Trim().ToUpper();" ^
  "if ($chosen -match '^[0-9]+$') { $chosen = 'COM' + $chosen }" ^
  "" ^
  "# 3. Modalita aggiornamento vs installazione pulita" ^
  "Write-Host '';" ^
  "Write-Host 'Scegli modalita di programmazione:' -ForegroundColor Cyan;" ^
  "Write-Host '  [1] Aggiorna firmware (CONSIGLIATO: mantiene WiFi, nome BT, XP e impostazioni)';" ^
  "Write-Host '  [2] Installazione pulita (cancella tutta la Flash prima di programmare)';" ^
  "$mode = Read-Host 'Scelta [Invio = 1]';" ^
  "if ([string]::IsNullOrWhiteSpace($mode)) { $mode = '1' }" ^
  "Write-Host '';" ^
  "if ($mode.Trim() -eq '2') {" ^
  "  Write-Host ('Cancellazione completa Flash su ' + $chosen + '...') -ForegroundColor Yellow;" ^
  "  & $esptool --chip esp32c3 --port $chosen --baud 921600 erase-flash;" ^
  "  if ($LASTEXITCODE -ne 0) { & $esptool --chip esp32c3 --port $chosen --baud 921600 erase_flash }" ^
  "  if ($LASTEXITCODE -ne 0) { Write-Host 'ERRORE durante erase-flash!' -ForegroundColor Red; exit 1 }" ^
  "}" ^
  "Write-Host ('Caricamento MacPlus-Pet su ' + $chosen + ' in corso...') -ForegroundColor Cyan;" ^
  "& $esptool --chip esp32c3 --port $chosen --baud 921600 --before default-reset --after hard-reset write-flash -z --flash-mode dio --flash-freq 80m --flash-size 4MB 0x0 $bBoot 0x8000 $bPart 0xe000 $bApp0 0x10000 $bMain;" ^
  "if ($LASTEXITCODE -ne 0) {" ^
  "  # Fallback sintassi underscore per esptool v4" ^
  "  & $esptool --chip esp32c3 --port $chosen --baud 921600 --before default_reset --after hard_reset write_flash -z --flash_mode dio --flash_freq 80m --flash_size 4MB 0x0 $bBoot 0x8000 $bPart 0xe000 $bApp0 0x10000 $bMain;" ^
  "}" ^
  "if ($LASTEXITCODE -ne 0) { Write-Host 'ERRORE durante il caricamento! Chiudi eventuali Monitor Seriali o prova tenendo premuto BOOT.' -ForegroundColor Red; exit 1 }" ^
  "Write-Host '';" ^
  "Write-Host '========================================================================' -ForegroundColor Green;" ^
  "Write-Host '  CARICAMENTO COMPLETATO CON SUCCESSO!' -ForegroundColor Green;" ^
  "Write-Host '  Piccolo 0.96: gia pronto di default (SSD1306 + Touch Singolo)' -ForegroundColor Green;" ^
  "Write-Host '  Grande  1.3 : apri la Web Dashboard -> Hardware -> SH1106 1.3 + Doppio Touch' -ForegroundColor Green;" ^
  "Write-Host '========================================================================' -ForegroundColor Green;"

echo.
pause
