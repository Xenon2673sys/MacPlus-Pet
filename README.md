# MacPlus-Pet

Desktop pet interattivo stile **Macintosh Plus 1984** basato su **ESP32-C3 Super Mini**, con firmware universale unico per versione **Standard (`0,96"` SSD1306)** e **Big (`1,3"` SH1106)**, fisica 6-DOF, audio polifonico I2S, rete sociale 2x via ESP-NOW, integrazione Bluetooth iPhone & Android e Web Dashboard Classic Mac OS.

## Hardware Supportato
- **MCU**: ESP32-C3 Super Mini (`Geekble Mini ESP32-C3`, partizione `Huge APP (3MB No OTA / 1MB SPIFFS)`)
- **Display OLED 128×64 (`0x3C`, I2C HW `GPIO 8` SDA / `GPIO 9` SCL)**: supporto duale **SSD1306 0,96"** e **SH1106 1,3"** selezionabile live da Web Dashboard
- **Accelerometro & Giroscopio GY-521 / MPU-6050 (`0x68`, I2C SW isolato `GPIO 7` SDA / `GPIO 10` SCL)**: fusione 6-DOF a 100 Hz, inclinazione 2D, schianto inerziale (`MOOD_SLAM`), caduta di lato (`MOOD_FALLEN_SIDE`) e sollevamento a 3 fasi
- **Touch Capacitivo TTP223**: singolo su `GPIO 3` o doppio (`GPIO 3` SX + `GPIO 1` DX) per carezze direzionali SX→DX / DX→SX e 2 mani
- **Sensore Gesture / Prossimità / RGB APDS-9960 (`0x39`, opzionale, auto-rilevato su `GPIO 8/9`)**: gesture a mezz'aria UDLR, prossimità, reazioni colori RGB e sonno al buio
- **Audio I2S MAX98357A (`GPIO 4` BCLK, `GPIO 5` LRC, `GPIO 6` DIN)**: task FreeRTOS dedicato a 16 kHz, Master DSP Q15 (LPF + micro-eco + soft-clipper + equalizzatore live), 54 SFX, Jukebox Chiptune Polifonico 4 Voci (8 brani), Theremin 6-DOF e Tastiera Web

## Funzionalità Principali
- **63 Animazioni & Mini-Giochi** a ~60 FPS con Shuffle Bag, 8 Mini-Storie concatenate, Meteo OpenWeatherMap asincrono, Orologio, Pomodoro, Festività e Sveglia Classic Mac (`MOOD_ALARM`)
- **Rete Amici `MacNet` (ESP-NOW + Prossimità RSSI + Auto-Scan Canali 1–13)**:
  - **Battaglia Laser 2x** cross-screen con scudo energetico, contrattacco e KO
  - **Patata Bollente / Bomba 2x** cross-screen con miccia sfrigolante e **1 tap per lanciare subito**
  - **Ping-Pong 2x** e **Mosca** cross-screen
  - **Sfida Dadi 2x** e **Sfida Morra Cinese 2x**
  - **Scimmieggia / Copycat 3 round** e **Concerto Chiptune 8-Bit 2x** sincronizzato
  - Saluti, DJ Party 2x, Effetto Domino GY-521, Sbadiglio contagioso, Starnuto/Contagio e Gelosia
- **Bluetooth BLE Duale**: Apple ANCS + AMS Musica nativo per iPhone (zero app) + Android plug-and-play (Chronos, ANS, Nordic UART)
- **Web Dashboard Classic Mac OS** (`http://macplus.local` o IP locale) + pagina live `/debug`

## Programmazione 1-Click da Qualsiasi PC (Grande 1,3" & Piccolo 0,96")
Il firmware è **universale unico** per entrambi i modelli. Non serve installare Arduino IDE né librerie!

### Metodo 1 — Web Flasher da Browser (Windows / macOS / Linux)
1. Apri **[MacPlus-Pet Web Flasher](https://xenon2673sys.github.io/MacPlus-Pet/)** con **Google Chrome** o **Microsoft Edge** *(su GitHub: Settings → Pages → Source `Deploy from a branch` → Branch `main` / `/ (root)`)*.
2. Collega il MacPlus (Grande o Piccolo) via cavo **USB-C dati**, clicca **Programma MacPlus-Pet via USB** e scegli la porta seriale.
3. Lascia **deselezionata** l'opzione *Erase device* se stai aggiornando un MacPlus già configurato (mantiene WiFi, nome BT, XP e impostazioni); spuntala solo per una scheda nuova.

### Metodo 2 — Script Windows 1-Click (`flash_macplus.bat`)
Scarica il repository (Code → Download ZIP o `git clone`), estrailo e fai doppio click su **`flash_macplus.bat`**: rileva la porta COM, scarica automaticamente `esptool` portatile se non presente sul PC e programma il firmware in 10 secondi.

### Configurazione Grande vs Piccolo dopo il flash
- **Piccolo (`0,96"`)**: pronto subito di default (`SSD1306 0,96"`, Touch Singolo).
- **Grande (`1,3"` Big)**: apri la Web Dashboard (`http://macplus.local` o IP sullo schermo Orologio) → **Hardware & Sensori** → seleziona **`SH1106 1,3"`** e **`Doppio Touch Testa`** → **Salva Impostazioni** (il sensore APDS-9960 viene rilevato automaticamente).

## Compilazione da Sorgenti (`arduino-cli`)
```powershell
arduino-cli compile --fqbn esp32:esp32:Geekble_ESP32C3:PartitionScheme=huge_app . --upload -p COM10
```
*(Dopo una nuova compilazione, esegui `firmware/update_bins.ps1` per aggiornare i `.bin` pronti per GitHub.)*

## File nel Repository
- `index.html` — Web Flasher 1-Click Classic Mac OS (*ESP Web Tools*) per GitHub Pages
- `flash_macplus.bat` — Programmatore Windows 1-Click offline/portatile
- `firmware/` — Binari precompilati (`Pet.ino.bin`, bootloader, partizioni `Huge APP`, `boot_app0.bin`, `manifest.json`, `update_bins.ps1`)
- `Pet.ino`, `jukebox_holidays.h`, `matrix_audio.h/.cpp` — Sorgenti completi del firmware ESP32-C3
- `MacPlus-Pet_User_Manual.docx` — Manuale utente completo
- `MacPlus-Pet_Color_Cards.pdf` — Card colori stampabili per APDS-9960
- `MEMORY.md` — Documentazione tecnica di stato, pinout e parametri
- `AGENTS.md` & `.agents/skills/macplus-pet-firmware/SKILL.md` — Runbook operativo firmware
