---
name: macplus-pet-firmware
description: >-
  Runbook operativo per modificare, compilare, caricare e verificare il firmware
  MacPlus-Pet (Pet.ino) su ESP32-C3 Super Mini. Usare sempre prima di qualsiasi
  modifica al codice, compilazione, upload su COM10 o debug del dispositivo.
---

# MacPlus-Pet Firmware Workflow

Segui sempre questi passaggi nell'ordine indicato quando lavori su `Pet.ino`.

## 1. Preparazione Obbligatoria
1. Leggi `MEMORY.md` nella root del progetto per verificare lo stato corrente di pinout, gesture, Web Dashboard, parametri `Preferences` e dimensioni Flash/RAM.
2. Verifica i paletti in `AGENTS.md`: l'utente ha autorizzato di **compilare e caricare `Pet.ino` su `COM10` direttamente senza chiedere conferma** dopo le modifiche richieste; chiedi conferma solo per azioni distruttive o non richieste.

## 2. Vincoli Hardware & Codice (`Pet.ino`)
- **Bus I2C separati**:
  - OLED SSD1306 (`0x3C`, 128×64): I2C hardware su `GPIO 8` (SDA) / `GPIO 9` (SCL).
  - GY-521 / MPU-6050 (`0x68`): bus I2C software isolato su `GPIO 7` (SDA) / `GPIO 10` (SCL). Non spostare il GY-521 su `Wire`.
- **Altre periferiche**: Touch TTP223 su `GPIO 3`; Audio I2S MAX98357A su `GPIO 4` (BCLK), `GPIO 5` (LRC), `GPIO 6` (DIN).
- **Preprocessore Arduino `.ino`**: dichiara sempre prototipi espliciti dopo la definizione per funzioni che accettano `enum` (`enum Mood`, `enum SoundEffect`) o `struct` (`struct WeatherSnapshot`) come parametri.
- **Port 80 / WiFiManager**: avvia sempre `localServer` (`WebServer` porta 80) e `MDNS` **dopo** la chiusura di `wm.autoConnect()` / `wm.startConfigPortal()` per evitare conflitti di porta.
- **Fluidità 60 FPS**: non inserire chiamate HTTP o `getLocalTime()` bloccanti dentro `loop()`; usa il task FreeRTOS (`startAsyncWeatherFetch`) e `getFastLocalTime()`.
- **OLED sicuro**: mantieni `display.invertDisplay(false)` in `applyMoodTargets()` e gestisci sempre `oledIsOff` tramite `setOledPower()`.

## 3. Compilazione e Upload (`arduino-cli`)
Prima di caricare, ricorda all'utente di chiudere il Monitor Seriale di Arduino IDE se aperto su `COM10`.

Comando verificato (PowerShell):
```powershell
& "C:\Program Files\Arduino IDE\resources\app\lib\backend\resources\arduino-cli.exe" `
  compile --fqbn esp32:esp32:Geekble_ESP32C3:PartitionScheme=huge_app `
  "c:\Users\coiro\Documents\Arduino\Pet" --upload -p COM10
```

- **Partizione obbligatoria**: `PartitionScheme=huge_app` (3,14 MB APP — quella di default da 1,25 MB non basta).
- **Verifica esito**: controlla `% Flash`, `% RAM`, `Hash of data verified` e `Hard resetting via RTS pin`.

## 4. Chiusura Obbligatoria (Paletto Memoria)
Dopo ogni modifica importante o upload riuscito, **aggiorna sempre `MEMORY.md`** riportando:
- le novità funzionali / bugfix applicati;
- eventuali cambi a gesture, Web Dashboard o chiavi `Preferences`;
- i nuovi valori di Flash e RAM dell'ultimo upload verificato.
