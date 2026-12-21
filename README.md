<div align="center">

# MacPlus-Pet

🇬🇧 **English** &nbsp;|&nbsp; [🇮🇹 **Italiano**](README_IT.md)

**An interactive 1984 Macintosh Plus desktop pet — 3D-printable, powered by ESP32-C3, and flashable in 1 click from your browser!**

[![ESP32-C3](https://img.shields.io/badge/MCU-ESP32--C3%20Super%20Mini-000000?style=for-the-badge&logo=espressif&logoColor=white)](https://github.com/Xenon2673sys/MacPlus-Pet)
[![Web Flasher](https://img.shields.io/badge/Web%20Flasher-1--Click%20USB-0A84FF?style=for-the-badge&logo=googlechrome&logoColor=white)](https://xenon2673sys.github.io/MacPlus-Pet/)
[![3D Printable](https://img.shields.io/badge/3D%20Printable-STL%20%26%203MF%20Included-FF6B00?style=for-the-badge&logo=blender&logoColor=white)](#-3d-printing-macintoshplus)
[![Animations](https://img.shields.io/badge/OLED%2060%20FPS-70%2B%20Animations-22C55E?style=for-the-badge)](#-oled-expressions--animations)
[![BLE](https://img.shields.io/badge/Bluetooth-iPhone%20ANCS%20%26%20Android-2563EB?style=for-the-badge&logo=bluetooth&logoColor=white)](#-bluetooth-iphone--android)
[![ESP-NOW](https://img.shields.io/badge/2x%20Multiplayer-ESP--NOW%20MacNet-9333EA?style=for-the-badge)](#-macnet-2x-social-network-esp-now)
[![License](https://img.shields.io/badge/License-PolyForm%20Noncommercial%201.0-DC2626?style=for-the-badge)](#-license--copyright)

<br>

<img src="assets/hero_macplus_duo_v2.jpg" alt="3D-Printed MacPlus-Pet Small 0.96 and Big 1.3 Desktop Pets" width="100%">

<br>

### [🚀 1-Click Browser Web Flasher](https://xenon2673sys.github.io/MacPlus-Pet/) &nbsp;&bull;&nbsp; [📦 Latest Release (`v1.0.0`)](https://github.com/Xenon2673sys/MacPlus-Pet/releases/latest) &nbsp;&bull;&nbsp; [🖨️ 3D Print Files (`MacintoshPlus/`)](MacintoshPlus/) &nbsp;&bull;&nbsp; [📖 User Manual (IT .docx)](MacPlus-Pet_User_Manual.docx)

</div>

---

## What is MacPlus-Pet?

**MacPlus-Pet** turns an affordable **ESP32-C3 Super Mini** into a charming, expressive desk companion inspired by the iconic **1984 Macintosh Plus**.
A **single universal firmware** powers both hardware variants — **Small (`0.96"` SSD1306)** and **Big (`1.3"` SH1106 + Dual Touch + APDS-9960 Optical Sensor)** — packing:

- **70+ animations at 60+ FPS** with real 6-DOF physics (2D eye tilt, inertial screen slam, side-fall reaction, 3-stage angry pickup, and an authentic **Magic 8-Ball**)
- **Polyphonic I2S Audio** with Master DSP, a **33-song Seasonal Chiptune Jukebox** (4 voices solo / **8-Voice Stereo Orchestra** across 2 Macs!), real PCM *Clubbed to Death* clip on Matrix, **Air-Theremin**, and custom **WAV voice clips** with real-time *Chipmunk / Helium / Darth Vader / Robot* filters
- **6 Interactive Mini-Games** (Touch + Gyro) & **15 WiFi-free 2x Multiplayer Games/Interactions** between two MacPlus units via **ESP-NOW (`MacNet`)**
- **Native iPhone Bluetooth** (Apple ANCS SMS/WhatsApp notifications, incoming calls with answer/reject, Spotify/Apple Music AMS *Now Playing* — *zero companion app required!*) and **plug-and-play Android** (*Chronos* / ANS / Nordic UART)
- **Desk Pro Mode** with free **6-hour rain forecast alerts** (*Open-Meteo*, no API key!), Classic Mac OS Clock, Pomodoro timer, Alarm, Tamagotchi XP/Levels, and a **Classic Mac OS Web Dashboard** *(UI currently in Italian)*

---

## 🆚 MacPlus Small (`0.96"`) vs MacPlus Big (`1.3"`)

Both models run the **exact same universal firmware** on an ESP32-C3 Super Mini, but differ in **screen size, number of touch sensors, and presence of the optical RGB/Gesture sensor (`APDS-9960`)**, which unlocks additional software interactions on the Big version:

| Feature | MacPlus Small (`0.96"`) | MacPlus Big (`1.3"`) |
| :--- | :--- | :--- |
| **OLED Display (`128×64`, 60+ FPS)** | `0.96"` **SSD1306** *(factory default)* | `1.3"` **SH1106** *(selectable live from Web Dashboard)* |
| **3D-Printed Enclosure Size** | `37.5 × 52.9 × 26.6 mm` (`Macplus.stl`) | `47.5 × 70.8 × 33.8 mm` (`MacPlusBig.stl`) |
| **Capacitive Touch Sensors (TTP223)** | **Single sensor** (`GPIO 3`) | **Dual sensors** (`GPIO 3` Left + `GPIO 1` Right) |
| **Optical RGB / Gesture / Light Sensor** | **Not installed** *(auto-disabled, zero overhead)* | **APDS-9960 installed** *(auto-detected on `GPIO 8/9` behind floppy slot)* |
| **Touch & Petting Interactions** | • **1 tap**: greet, play/pause music, reject call, throw bomb<br>• **2 taps**: cycles *Weather → Clock → Pomodoro*<br>• **Long press**: 3-stage purr, cure cold, answer call | • **Distinct L vs R single tap**: directional gaze, expression & sound per side<br>• **`L→R`, `R→L` strokes & 2-hand petting**: exclusive **Big Cuddles (`MOOD_CUDDLE` 3 levels)** + soft purr audio<br>• **2x Left tap**: Clock / Pomodoro · **2x Right tap**: 4-page Pro Weather (swipeable)<br>• **`L↔R` swipe on Clock**: opens & scrolls the built-in Game Carousel |
| **Mini-Game Controls** | **GY-521 Gyroscope + 1 tap** *(tap to jump in Arcade, tilt to steer in Space Mac / Breakout / Catch; long press to exit; launch games from Web Dashboard)* | **Dual Touch (`L=A` / `R=B`) + GY-521 Gyroscope** *(Arcade `L=Jump` & `R=Super-Dash`, touch or tilt steering; hold `L+R` to exit; launch directly from the Clock carousel)* |
| **RGB Colors, Gestures & Simon** | **Unavailable** *(no APDS-9960 sensor)* | **Full suite**: **5 RGB Color recognition** (*Red, Green, Blue, Yellow, Purple*) with on-OLED calibration, **5-Color Simon Says**, mid-air **Left/Right gestures** (music, calls, alarm, games, weather) & **sunglasses on bright flash/torch** |
| **Theremin** | **6-DOF Tilt Theremin** (`GY-521`) | **Contactless Air-Theremin** (wave hand `1–16 cm` in front of floppy slot) |
| **Night & Dark Sleep** | Scheduled night hours via WiFi/NTP *(automatically syncs dark-sleep & wake if paired via **MacNet ESP-NOW** with a nearby Big!)* | **Auto Dark → Sleep** via APDS-9960 ambient light sensor with adjustable threshold (`1..250`) + scheduled night hours |
| **100% Shared Core Features** | ✅ **6-DOF GY-521 Physics** (tilt, slam, side-fall, pickup, **Magic 8-Ball**) · ✅ **I2S Audio (`MAX98357A`)** (33-song seasonal Jukebox, *Clubbed to Death*, custom WAV clips w/ 5 voice filters, Alarm, Hourly Chime) · ✅ **iPhone ANCS/AMS & Android BLE** · ✅ **WiFi / Desk Pro / Free Open-Meteo 6h / Web Dashboard / Tamagotchi XP / 9 Holidays** · ✅ **All 15 `MacNet` 2x Games & 8-Voice Stereo Orchestra** | ✅ **Every feature of the Small model** + the complete Dual Touch & APDS-9960 suite |

---

## ⚡ 1-Click Flashing (No Arduino IDE Needed)

> **One universal firmware binary** works for both **Small (`0.96"`)** and **Big (`1.3"`)**!

| Method | Supported OS | How to Flash |
| :--- | :--- | :--- |
| **[🌐 1-Click Web Flasher](https://xenon2673sys.github.io/MacPlus-Pet/)** *(Recommended)* | Windows, macOS, Linux *(Chrome / Edge)* | Open the page, plug in your MacPlus via a **USB-C data cable**, click **Flash MacPlus-Pet via USB**, and select the serial port. |
| **[🪟 `flash_macplus.bat`](flash_macplus.bat)** *(Portable Offline)* | Windows 10 / 11 | Download [`MacPlus-Pet_v1.0.0_Windows_Flasher.zip`](https://github.com/Xenon2673sys/MacPlus-Pet/releases/latest), unzip, and double-click `flash_macplus.bat` (auto-detects COM port and fetches `esptool` if needed). |

> **Updating an existing unit?** Leave *Erase device* **unchecked** to keep your WiFi credentials, custom Bluetooth name, Tamagotchi XP, APDS color calibration, and saved WAV clips intact.

### Quick Post-Flash Setup
- **MacPlus Small (`0.96"`)**: ready out of the box (`SSD1306 0.96"`, Single Touch).
- **MacPlus Big (`1.3"`)**: connect WiFi (AP `MacPlus-Pet` → `192.168.4.1`), open `http://macplus.local` → **Hardware & Sensori** → choose **`SH1106 1,3"`** and enable **`Doppio Touch Testa`** → **Salva Impostazioni** *(the APDS-9960 sensor is detected automatically)*.

---

## 🎨 OLED Expressions & Animations

Over **70 smooth animations at ~60 FPS** with a Fisher-Yates *Shuffle Bag*, emotional state engine (Happiness / Energy / Virtual Cold), **8 multi-scene stories**, **3-level Big Cuddles** with soft purring, **9 automatic seasonal holidays** (New Year, Epiphany, 1984 Mac Birthday, Valentine's Day, Carnival, Easter, Summer, Halloween, Christmas), and **5 RGB color reactions** at the floppy slot!

<p align="center">
  <img src="assets/oled_expressions_gallery_en.png" alt="MacPlus-Pet 128x64 OLED Expressions and Animations Gallery" width="100%">
</p>

---

## 🎮 Mini-Games, 2x Multiplayer & Desk Pro Widgets

Scroll through the **6-game launcher** directly from the Clock screen (or launch from the Web Dashboard): **Arcade A/B**, **Space Mac (Invaders)**, **Breakout Mac (Arkanoid)**, **Catch the Floppy!**, **5-Color Simon**, and **Magic 8-Ball**.
In **Desk Pro** mode, your MacPlus periodically shows an animated **umbrella rain alert** whenever rain is forecast within the next 6 hours!

<p align="center">
  <img src="assets/oled_games_widgets_gallery_en.png" alt="MacPlus-Pet Mini-Games, 2x Multiplayer and Desk Pro Widgets Gallery" width="100%">
</p>

---

## 🖨️ 3D Printing (`MacintoshPlus/`)

All ready-to-print `.stl` and `.3mf` files for **MacPlus Small (`0.96"`)**, **MacPlus Big (`1.3"`)**, and the **LiPo Battery Base** are included in **[`MacintoshPlus/`](MacintoshPlus/)** (also bundled as a single ZIP in [Releases](https://github.com/Xenon2673sys/MacPlus-Pet/releases/latest)).

<p align="center">
  <img src="assets/case_3d_preview_en.png" alt="True-to-scale 3D CAD render of Macplus.stl and MacPlusBig.stl with glowing OLED screens" width="100%">
</p>

### Included 3D Files

| File | Variant | Description | Dimensions (W × H × D) |
| :--- | :--- | :--- | :--- |
| [`Macplus.stl`](MacintoshPlus/Macplus.stl) | **Small `0.96"`** | Main front shell (0.96" SSD1306 OLED) | `37.5 × 52.9 × 26.6 mm` |
| [`CoperchioMacplus.stl`](MacintoshPlus/CoperchioMacplus.stl) | **Small `0.96"`** | Snap-fit rear cover | `37.5 × 50.3 × 9.0 mm` |
| [`Macplusmini.3mf`](MacintoshPlus/Macplusmini.3mf) | **Small `0.96"`** | Complete Bambu Studio 3MF project (**Bambu Lab H2S**) | 3MF Project |
| [`MacPlusBig.stl`](MacintoshPlus/MacPlusBig.stl) | **Big `1.3"`** | Enlarged front shell (1.3" SH1106 + APDS-9960) | `47.5 × 70.8 × 33.8 mm` |
| [`CoperchioMacplusBig.stl`](MacintoshPlus/CoperchioMacplusBig.stl) | **Big `1.3"`** | Enlarged rear cover | `47.5 × 68.6 × 11.4 mm` |
| [`MacplusBig.3mf`](MacintoshPlus/MacplusBig.3mf) | **Big `1.3"`** | Complete Bambu Studio 3MF project (**Bambu Lab H2S**) | 3MF Project |
| [`Batterie.stl`](MacintoshPlus/Batterie.stl) | **Battery Base** | LiPo battery & charging module base | `53.7 × 21.2 × 45.2 mm` |
| [`CopBatterie.stl`](MacintoshPlus/CopBatterie.stl) | **Battery Base** | Bottom battery compartment lid | `53.7 × 20.0 × 4.4 mm` |

### FDM Printing Tips (Author's Setup)
- **Printer & `.3mf` Projects**: printed on a **Bambu Lab H2S** — both `.3mf` files (`Macplusmini.3mf` and `MacplusBig.3mf`) were generated directly for the **Bambu Lab H2S** (if you use a different printer, import the `.stl` files or switch printer profile in your slicer).
- **Filaments Used (All Bambu Lab)**:
  - **Main Shell**: **Bambu Lab PLA White** *(warm beige/cream PLA also looks great for a vintage 1984 look)*.
  - **Support Interface**: **Bambu Lab PETG** — because PETG does not bond strongly to PLA, using it as the support interface layer gives super clean, effortless support removal around the recessed OLED bezel and floppy slot!
- **General Settings**: `0.4 mm` nozzle, `0.16–0.20 mm` layer height, `15–20%` infill, `3` walls.
- **APDS-9960 Placement (Big)**: mount directly behind the floppy slot cutout with an unobstructed view for the IR LED; the `.3mf` files already contain the tested print orientation and support setup.

---

## 🔌 Hardware & Wiring Diagram

Clean single-board layout on **ESP32-C3 Super Mini**, with a **dedicated isolated software I2C bus** for the MPU-6050 (zero display freezes, zero bus lockups!). **Solid wires** apply to both models (Small + Big), while **dashed boxes** (`Touch #2 Right` and `APDS-9960`) are optional for the **Big (`1.3"`)** build:

<p align="center">
  <img src="assets/wiring_esp32c3_en.png" alt="ESP32-C3 Super Mini Pinout and Complete Wiring Diagram for MacPlus-Pet Small and Big" width="100%">
</p>

| Component | Module | ESP32-C3 Pins | Notes |
| :--- | :--- | :--- | :--- |
| **Microcontroller** | ESP32-C3 Super Mini (`4 MB`) | USB-C `5V` | Board `Geekble Mini ESP32-C3`, partition `Huge APP` |
| **OLED Display** | `0.96"` SSD1306 *(Small)* or `1.3"` SH1106 *(Big)* | `GPIO 8` (SDA) · `GPIO 9` (SCL) | `0x3C`, `3.3V`, 60+ FPS with dirty-page diffing |
| **6-DOF IMU** | GY-521 / MPU-6050 | `GPIO 7` (SDA) · `GPIO 10` (SCL) | `0x68`, isolated SW I2C bus @ 100 Hz |
| **I2S Amplifier** | MAX98357A + `4Ω / 8Ω 3W` speaker | `GPIO 4` (BCLK) · `GPIO 5` (LRC) · `GPIO 6` (DIN) | `5V` recommended, twist speaker wires |
| **Capacitive Touch** | 1× or 2× TTP223 | `GPIO 3` (Left / Single) · `GPIO 1` (Right, Big opt.) | `3.3V`, `100 nF` ceramic cap across VCC-GND recommended |
| **Optical Sensor** *(Big opt.)* | APDS-9960 / GY-9960 | `GPIO 8` (SDA) · `GPIO 9` (SCL) | `0x39`, `3.3V` (auto-detected; bridge `PS` on purple clones) |

---

## ✨ Highlighted Features

### 🤝 `MacNet` 2x Social Network (ESP-NOW)
Place two MacPlus pets side-by-side (even **without WiFi** thanks to automatic channel 1–13 scanning!) and they pair automatically using RSSI proximity:
- **2x Cross-Screen Tennis** (first to 3 points + **1-tap SMASH**)
- **2x Laser Duel** with energy shields, counter-shots & KO
- **2x Hot Potato / 1984 Bomb** (1 tap to toss it back before detonation!)
- **2x Tug of War**, **Dice Duel**, **Rock-Paper-Scissors**, **Copycat**, **Cross-Screen Fly**
- **2x `4+4 = 8-Voice` Stereo Orchestra Concert**: Left Mac plays 4 melodic voices (*Lead, Glockenspiel, Arpeggiator, Shaker*) while Right Mac plays 4 accompaniment voices (*Pad, 5th Chord, Sub-Bass, Drums*) in tight sync!
- **GY-521 Domino Slam**, **2x DJ Party**, **Contagious Yawn & Sneeze**, **Jealousy**, **Synced Dark-Sleep & Holidays**

### 🎵 I2S Audio Studio, Seasonal Jukebox & Custom WAV Clips
- **33-Song 4-Voice Jukebox**: 6 all-time classics (*Imperial March, Popcorn, Stranger Things, Indiana Jones, Super Mario, Tetris*) + **27 holiday tracks** across all 9 holidays that appear automatically in season!
- **Matrix + *Clubbed to Death***: full-screen Matrix rain with real `16 kHz` PCM audio clip.
- **1 MB Flash WAV Clips (`LittleFS`)**: upload any sound/voice from your browser and play it with **5 real-time voice filters** (*Normal, Chipmunk, Helium, Darth Vader, Robot*) or assign it as a **custom Alarm**.
- **Contactless Air-Theremin** (Big) / **6-DOF Tilt Theremin** (Small) + **Web Mini-Keyboard**.

### 📱 Bluetooth iPhone & Android
- **Unique MAC-based name** (`MacPet-XXXX`), customizable live from the Dashboard + **Unpair BT** button using a deterministic BLE Static Random Address (bypasses iOS/Android Bluetooth name caching).
- **Native iPhone (ANCS + AMS)**: zero app — SMS & WhatsApp notifications (configurable filter), VIP heart contacts, call **Answer/Reject** from touch or gestures, *Now Playing* DJ Mode controls, and **Auto-Presence** (*Auto-Away* & *Welcome Back!*).
- **Android**: plug-and-play with **Chronos** (notifications, calls, music, offline time sync), **ANS (`0x1811`)**, **Nordic UART** (*MacroDroid / Tasker*), and local HTTP `/notify` & `/media` endpoints.

---

## 🛠️ Building from Source (`arduino-cli`)

To compile and flash directly from source (`Pet.ino`, `jukebox_holidays.h`, `matrix_audio.h/.cpp`):

```powershell
arduino-cli compile --fqbn esp32:esp32:Geekble_ESP32C3:PartitionScheme=huge_app . --upload -p COM10
```

*(After compiling, run [`firmware/update_bins.ps1`](firmware/update_bins.ps1) to refresh the prebuilt binaries for the Web Flasher and `flash_macplus.bat`.)*

---

## 📂 Repository Map

- [`index.html`](index.html) — Bilingual (`EN/IT`) Classic Mac OS 1-Click Web Flasher (*ESP Web Tools*) for GitHub Pages
- [`flash_macplus.bat`](flash_macplus.bat) — Portable 1-Click Windows flasher script
- [`MacintoshPlus/`](MacintoshPlus/) — **3D-printable `.stl` & `.3mf` files** for Small `0.96"`, Big `1.3"`, and Battery Base
- [`firmware/`](firmware/) — Prebuilt `Huge APP` binaries, `manifest.json`, and `update_bins.ps1`
- [`assets/`](assets/) — Showcase photography, OLED galleries, 3D renders, and ESP32-C3 wiring diagrams (`EN` & `IT`)
- [`Pet.ino`](Pet.ino), [`jukebox_holidays.h`](jukebox_holidays.h), [`matrix_audio.h`](matrix_audio.h), [`matrix_audio.cpp`](matrix_audio.cpp) — Full ESP32-C3 firmware source code
- [`README_IT.md`](README_IT.md) — Documentazione completa in Italiano
- [`MacPlus-Pet_User_Manual.docx`](MacPlus-Pet_User_Manual.docx) — Full Illustrated User Manual (Italian)
- [`MacPlus-Pet_Color_Cards.pdf`](MacPlus-Pet_Color_Cards.pdf) — Printable A4 Color Cards for APDS-9960 calibration
- [`MEMORY.md`](MEMORY.md) — Technical state log, pinout & NVS parameter reference
- [`LICENSE`](LICENSE) & [`MacintoshPlus/LICENSE-3D.md`](MacintoshPlus/LICENSE-3D.md) — Copyright & Noncommercial Licenses

---

## ⚖️ License & Copyright

Copyright © 2026 **Xenon2673sys**.

- **Source Code & Firmware** (`Pet.ino`, `jukebox_holidays.h`, `index.html`, scripts, prebuilt binaries): licensed under the **[PolyForm Noncommercial License 1.0.0](LICENSE)**.
- **3D Models, Graphics & Documentation** (`MacintoshPlus/*.stl`, `*.3mf`, `assets/`, manual, color cards): licensed under **[Creative Commons CC BY-NC-SA 4.0](MacintoshPlus/LICENSE-3D.md)**.

You are free to download, flash, 3D print, build, and modify **MacPlus-Pet** for **personal, educational, and non-commercial hobbyist use** with attribution to **Xenon2673sys**. **Any commercial use** (selling pre-assembled devices, selling 3D prints, or commercial redistribution) is strictly prohibited without prior written permission.
