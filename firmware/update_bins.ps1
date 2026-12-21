# Aggiorna i file .bin in firmware/ dall'ultima compilazione arduino-cli/Arduino IDE
$sketchesRoot = Join-Path $env:LOCALAPPDATA "arduino\sketches"
$latestBin = Get-ChildItem $sketchesRoot -Recurse -Filter "Pet.ino.bin" -ErrorAction SilentlyContinue |
             Sort-Object LastWriteTime -Descending | Select-Object -First 1

if (-not $latestBin) {
    Write-Error "Nessun Pet.ino.bin trovato in $sketchesRoot. Compila prima Pet.ino!"
    exit 1
}

$srcDir = $latestBin.DirectoryName
$dstDir = Split-Path -Parent $MyInvocation.MyCommand.Path
$boot0  = Get-ChildItem (Join-Path $env:LOCALAPPDATA "Arduino15\packages\esp32\hardware\esp32") -Recurse -Filter "boot_app0.bin" -ErrorAction SilentlyContinue |
          Sort-Object LastWriteTime -Descending | Select-Object -First 1

Copy-Item (Join-Path $srcDir "Pet.ino.bootloader.bin") (Join-Path $dstDir "Pet.ino.bootloader.bin") -Force
Copy-Item (Join-Path $srcDir "Pet.ino.partitions.bin") (Join-Path $dstDir "Pet.ino.partitions.bin") -Force
Copy-Item (Join-Path $srcDir "Pet.ino.bin")            (Join-Path $dstDir "Pet.ino.bin")            -Force
if ($boot0) {
    Copy-Item $boot0.FullName (Join-Path $dstDir "boot_app0.bin") -Force
}

Write-Host "Aggiornati i .bin in $dstDir da $srcDir ($($latestBin.LastWriteTime))!"
Get-ChildItem $dstDir -Filter "*.bin" | Select-Object Name, Length, LastWriteTime
