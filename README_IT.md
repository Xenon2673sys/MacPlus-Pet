<div align="center">

# MacPlus-Pet

[🇬🇧 **English**](README.md) &nbsp;|&nbsp; 🇮🇹 **Italiano**

**Il desktop pet interattivo in stile Macintosh Plus 1984, stampabile in 3D e programmabile in 1 click dal browser!**

[![ESP32-C3](https://img.shields.io/badge/MCU-ESP32--C3%20Super%20Mini-000000?style=for-the-badge&logo=espressif&logoColor=white)](https://github.com/Xenon2673sys/MacPlus-Pet)
[![Web Flasher](https://img.shields.io/badge/Web%20Flasher-1--Click%20USB-0A84FF?style=for-the-badge&logo=googlechrome&logoColor=white)](https://xenon2673sys.github.io/MacPlus-Pet/)
[![3D Printable](https://img.shields.io/badge/Stampa%203D-STL%20%26%203MF%20Inclusi-FF6B00?style=for-the-badge&logo=blender&logoColor=white)](#-stampa-3d-macintoshplus)
[![Animations](https://img.shields.io/badge/OLED%2060%20FPS-70%2B%20Animazioni-22C55E?style=for-the-badge)](#-espressioni--animazioni-oled)
[![BLE](https://img.shields.io/badge/Bluetooth-iPhone%20ANCS%20%26%20Android-2563EB?style=for-the-badge&logo=bluetooth&logoColor=white)](#-bluetooth-iphone--android)
[![ESP-NOW](https://img.shields.io/badge/Multiplayer%202x-ESP--NOW%20MacNet-9333EA?style=for-the-badge)](#-rete-sociale-macnet-2x-esp-now)
[![License](https://img.shields.io/badge/Licenza-Solo%20Uso%20Non%20Commerciale-DC2626?style=for-the-badge)](#-licenza--copyright)

<br>

<img src="assets/hero_macplus_duo_v2.jpg" alt="MacPlus-Pet Piccolo 0,96 e Grande 1,3 Big stampati in 3D" width="100%">

<br>

### [🚀 Programma subito dal Browser (Web Flasher 1-Click)](https://xenon2673sys.github.io/MacPlus-Pet/) &nbsp;&bull;&nbsp; [📦 Ultima Release (`v1.1.0`)](https://github.com/Xenon2673sys/MacPlus-Pet/releases/latest) &nbsp;&bull;&nbsp; [🖨️ Scarica i File 3D (`MacintoshPlus/`)](MacintoshPlus/) &nbsp;&bull;&nbsp; [📖 Manuale Utente (.docx)](MacPlus-Pet_User_Manual.docx)

</div>

---

## Cos'è MacPlus-Pet?

**MacPlus-Pet** trasforma un **ESP32-C3 Super Mini** (da pochi euro) in un compagno da scrivania espressivo ispirato al mitico **Macintosh Plus del 1984**.
Un **unico firmware universale** funziona su entrambi i modelli — **Piccolo (`0,96"` SSD1306)** e **Grande Big (`1,3"` SH1106 + Doppio Touch + Sensore Ottico APDS-9960)** — e combina:

- **70+ animazioni a 60 FPS** con fisica 6-DOF reale (inclinazione, schianto contro il bordo, caduta di lato, sollevamento a 3 fasi e **Magic 8-Ball** autentica)
- **Audio I2S polifonico** con Master DSP, **Jukebox stagionale da 33 brani** (4 voci / **Orchestra Stereo 8 voci** tra 2 Mac!), **Clubbed to Death** PCM reale su Matrix, **Air-Theremin** e clip vocali **WAV personalizzate** con filtri *Chipmunk / Elio / Vader / Robot*
- **6 Mini-Giochi interattivi** (Touch + Giroscopio) & **15 giochi/interazioni 2x senza WiFi** tra due MacPlus tramite **ESP-NOW (`MacNet`)**
- **Bluetooth iPhone nativo** (notifiche SMS/WhatsApp ANCS, chiamate con rispondi/rifiuta, Now Playing Spotify/Apple Music AMS — *zero app*) e **Android plug-and-play** (*Chronos* / ANS / Nordic UART)
- **Scrivania Pro** con meteo & **previsioni pioggia 6 ore** (*Open-Meteo* gratuito, zero API Key!), **Orologio Mac OS**, **Pomodoro**, **Sveglia**, **Tamagotchi XP/Livelli** e **Web Dashboard Classic Mac OS**

---

## 🆚 MacPlus Piccolo (`0,96"`) vs MacPlus Grande Big (`1,3"`)

Entrambi montano lo **stesso identico firmware universale** su ESP32-C3 Super Mini, ma differiscono per **display, numero di sensori touch e presenza del sensore ottico RGB/Gesture (`APDS-9960`)**, con conseguenti differenze nelle interazioni software:

| Caratteristica | MacPlus Piccolo (`0,96"`) | MacPlus Grande Big (`1,3"`) |
| :--- | :--- | :--- |
| **Display OLED (`128×64`, 60+ FPS)** | `0,96"` **SSD1306** *(default di fabbrica)* | `1,3"` **SH1106** *(selezionabile da Web Dashboard)* |
| **Dimensioni scocca 3D** | `37,5 × 52,9 × 26,6 mm` (`Macplus.stl`) | `47,5 × 70,8 × 33,8 mm` (`MacPlusBig.stl`) |
| **Sensori Touch Capacitivi (TTP223)** | **1 solo sensore** (`GPIO 3`) | **2 sensori** (`GPIO 3` Sinistra + `GPIO 1` Destra) |
| **Sensore Ottico / Gesture / RGB** | **Non presente** *(zero overhead, disattivo in automatico)* | **APDS-9960 presente** *(auto-rilevato su `GPIO 8/9` dietro la fessura floppy)* |
| **Interazioni Touch & Coccole** | • **1 tap**: saluto, play/pausa musica, rifiuta chiamata, lancia bomba<br>• **2 tap**: cicla *Meteo → Orologio → Pomodoro*<br>• **Pressione lunga**: fusa 3 stadi (`PURR`), cura raffreddore, rispondi chiamata | • **1 tap differenziato SX vs DX**: sguardo, espressione e suono dedicati per lato<br>• **Carezze `SX→DX`, `DX→SX` e 2 mani**: animazione esclusiva **Coccole Big (`MOOD_CUDDLE` 3 livelli)** + fusa vellutate<br>• **2 tap SX**: Orologio / Pomodoro · **2 tap DX**: Meteo Pro (4 pagine scorribili via swipe)<br>• **Swipe `SX↔DX` su Orologio**: apre e scorre il carosello giochi direttamente dal Mac |
| **Controlli nei Mini-Giochi** | **Giroscopio GY-521 + 1 tap** *(salto in Arcade, sterzo a inclinazione in Space Mac / Breakout / Acchiappa; pressione lunga per uscire; lancio giochi da Web Dashboard)* | **Doppio Touch (`SX=A` / `DX=B`) + Giroscopio GY-521** *(in Arcade `SX=Salta` e `DX=Super-Dash`, sterzo sia touch che tilt; `SX+DX` per uscire; lancio diretto dal carosello su Orologio)* |
| **Colori RGB, Gesture & Simon 5 Colori** | **Non disponibili** *(manca il sensore RGB APDS-9960)* | **Completi**: riconoscimento **5 colori RGB** (*Rosso, Verde, Blu, Giallo, Viola*) con apprendimento su OLED, gioco **Simon 5 Colori**, telecomando gesture a mezz'aria **DX/SX** (musica, chiamate, sveglia, giochi, meteo) e **occhiali da sole su flash/torcia** |
| **Theremin** | **Theremin 6-DOF** tramite inclinazione fisica (`GY-521`) | **Air-Theremin senza contatto** avvicinando la mano (`1–16 cm` davanti al floppy) |
| **Sonno Notturno & Buio** | Fascia oraria notturna automatica via WiFi/NTP *(se accoppiato via **MacNet ESP-NOW** a un Big vicino, si addormenta e si sveglia al buio in sincronia con lui!)* | **Buio → Sonno automatico** via sensore luce APDS-9960 con soglia regolabile (`1..250`) da Dashboard + fascia oraria notturna |
| **Funzioni 100% Identiche su Entrambi** | ✅ **Fisica 6-DOF GY-521** (inclinazione, schianto, caduta di lato, sollevamento, **Magic 8-Ball**) · ✅ **Audio I2S MAX98357A** (Jukebox stagionale 33 brani, *Clubbed to Death*, clip WAV 5 filtri, Sveglia, Carillon) · ✅ **Bluetooth iPhone ANCS/AMS & Android Chronos** · ✅ **WiFi / Scrivania Pro / Open-Meteo 6h / Web Dashboard / Tamagotchi XP / 9 Festività** · ✅ **Tutti i 15 giochi & Orchestra Stereo 8 voci `MacNet` 2x** | ✅ **Tutte le stesse funzioni** del Piccolo + l'intera suite Doppio Touch & APDS-9960 |

---

## ⚡ Programmazione 1-Click (Senza Arduino IDE)

> **Firmware universale unico** per **MacPlus Piccolo (`0,96"`)** e **MacPlus Grande (`1,3"` Big)**: non devi installare nulla!

| Metodo | Piattaforme | Come fare |
| :--- | :--- | :--- |
| **[🌐 Web Flasher 1-Click](https://xenon2673sys.github.io/MacPlus-Pet/)** *(Consigliato)* | Windows, macOS, Linux *(Chrome / Edge)* | Apri la pagina, collega il MacPlus via **USB-C dati**, clicca **Programma MacPlus-Pet via USB** e scegli la porta seriale. |
| **[🪟 `flash_macplus.bat`](flash_macplus.bat)** *(Portatile offline)* | Windows 10 / 11 | Scarica il repository (`Code → Download ZIP`), estrailo e fai doppio click su `flash_macplus.bat`: rileva la COM e carica tutto in 10 s. |

> **Consiglio utile:** se stai **aggiornando** un MacPlus già configurato, lascia **deselezionata** l'opzione *Erase device* per conservare WiFi, nome Bluetooth, XP Tamagotchi, calibrazione colori APDS e clip WAV.

### Configurazione dopo il caricamento
- **MacPlus Piccolo (`0,96"`)**: pronto subito al primo avvio (`SSD1306 0,96"`, Touch Singolo).
- **MacPlus Grande (`1,3"` Big)**: connetti il WiFi (AP `MacPlus-Pet` → `192.168.4.1`), apri `http://macplus.local` → **Hardware & Sensori** → seleziona **`SH1106 1,3"`** e spunta **`Doppio Touch Testa`** → **Salva Impostazioni** *(il sensore APDS-9960 viene rilevato automaticamente)*.

---

## 🎨 Espressioni & Animazioni OLED

Oltre **70 animazioni fluide a ~60 FPS** con *Shuffle Bag*, motore emotivo (Umore / Energia / Raffreddore), **8 mini-storie recitate**, **Coccole esclusive Big a 3 livelli** con fusa vellutate, **9 festività automatiche** (Capodanno, Befana, Compleanno Mac 1984, San Valentino, Carnevale, Pasqua, Estate, Halloween, Natale) e reazioni ai **5 colori RGB** davanti alla fessura floppy!

<p align="center">
  <img src="assets/oled_expressions_gallery.png" alt="Galleria Espressioni e Animazioni OLED 128x64 MacPlus-Pet" width="100%">
</p>

---

## 🎮 Mini-Giochi, Multiplayer 2x & Widget Scrivania Pro

Dalla schermata **Orologio** (o dalla Web Dashboard) puoi scorrere il **carosello a 6 giochi** direttamente sui sensori touch o con gesture a mezz'aria: **Arcade A/B**, **Space Mac (Invaders)**, **Breakout Mac (Arkanoid)**, **Acchiappa Floppy!**, **Simon 5 Colori** e **Magic 8-Ball**.
In modalità **Scrivania Pro**, il MacPlus ti avvisa automaticamente con l'**ombrellino animato** se è prevista pioggia nelle prossime 6 ore!

<p align="center">
  <img src="assets/oled_games_widgets_gallery.png" alt="Galleria Mini-Giochi, Multiplayer 2x e Widget Scrivania Pro MacPlus-Pet" width="100%">
</p>

---

## 🖨️ Stampa 3D (`MacintoshPlus/`)

Tutti i file 3D pronti per la stampa del **MacPlus Piccolo (`0,96"`)**, del **MacPlus Grande (`1,3"` Big)** e della **Base Batterie LiPo** sono inclusi nella cartella **[`MacintoshPlus/`](MacintoshPlus/)**.

<p align="center">
  <img src="assets/case_3d_preview.png" alt="Render 3D reale in scala di Macplus.stl e MacPlusBig.stl con schermi OLED" width="100%">
</p>

### File 3D inclusi

| File | Versione | Descrizione | Dimensioni (L × H × P) |
| :--- | :--- | :--- | :--- |
| [`Macplus.stl`](MacintoshPlus/Macplus.stl) | **Piccolo `0,96"`** | Scocca frontale principale (OLED 0,96" SSD1306) | `37,5 × 52,9 × 26,6 mm` |
| [`CoperchioMacplus.stl`](MacintoshPlus/CoperchioMacplus.stl) | **Piccolo `0,96"`** | Coperchio posteriore a incastro | `37,5 × 50,3 × 9,0 mm` |
| [`Macplusmini.3mf`](MacintoshPlus/Macplusmini.3mf) | **Piccolo `0,96"`** | Progetto Bambu Studio completo (**Bambu Lab H2S**) | Progetto 3MF |
| [`MacPlusBig.stl`](MacintoshPlus/MacPlusBig.stl) | **Grande `1,3"` Big** | Scocca frontale maggiorata (OLED 1,3" SH1106 + APDS-9960) | `47,5 × 70,8 × 33,8 mm` |
| [`CoperchioMacplusBig.stl`](MacintoshPlus/CoperchioMacplusBig.stl) | **Grande `1,3"` Big** | Coperchio posteriore maggiorato | `47,5 × 68,6 × 11,4 mm` |
| [`MacplusBig.3mf`](MacintoshPlus/MacplusBig.3mf) | **Grande `1,3"` Big** | Progetto Bambu Studio completo (**Bambu Lab H2S**) | Progetto 3MF |
| [`Batterie.stl`](MacintoshPlus/Batterie.stl) | **Base Batteria** | Base porta-batteria LiPo & modulo ricarica | `53,7 × 21,2 × 45,2 mm` |
| [`CopBatterie.stl`](MacintoshPlus/CopBatterie.stl) | **Base Batteria** | Coperchio inferiore vano batteria | `53,7 × 20,0 × 4,4 mm` |

### Consigli di stampa FDM (Setup usato dall'autore)
- **Stampante & file `.3mf`**: stampato su **Bambu Lab H2S** — i file `.3mf` (`Macplusmini.3mf` e `MacplusBig.3mf`) sono stati generati direttamente per **Bambu Lab H2S** *(se usi un'altra stampante, carica gli `.stl` oppure cambia profilo stampante nello slicer)*.
- **Filamenti usati (tutti Bambu Lab)**:
  - **Scocca principale**: **Bambu Lab PLA Bianco** *(in alternativa anche PLA Beige/Crema per il classico effetto Apple 1984)*.
  - **Interfaccia Supporti (Support Interface)**: **Bambu Lab PETG** — poiché il PETG non si fonde col PLA, usato come interfaccia di supporto permette di staccare i supporti della finestra OLED e della fessura floppy in modo pulitissimo e senza segni!
- **Impostazioni generali**: ugello `0,4 mm`, altezza layer `0,16–0,20 mm`, riempimento `15–20%`, pareti `3`.
- **Note sensore APDS-9960 (Big)**: posizionare il modulo dietro la fessura floppy in modo che il LED IR non venga schermato; i file `.3mf` contengono già l'orientamento e i supporti collaudati.

---

## 🔌 Hardware & Schema Cablaggio

Un solo schema pulito su **ESP32-C3 Super Mini**, con bus I2C separato per il giroscopio (zero conflitti, zero freeze!). Le linee **continue** riguardano entrambi i modelli (Piccolo + Big), mentre i moduli con bordo **tratteggiato** (`Touch DX` e `APDS-9960`) sono opzionali per il **MacPlus Grande Big (`1,3"`)**:

<p align="center">
  <img src="assets/wiring_esp32c3.png" alt="Schema Elettrico e Piedinatura ESP32-C3 Super Mini per MacPlus-Pet Piccolo e Grande Big" width="100%">
</p>

| Componente | Modello | Pin ESP32-C3 | Note |
| :--- | :--- | :--- | :--- |
| **Microcontrollore** | ESP32-C3 Super Mini (`4 MB`) | USB-C `5V` | Scheda `Geekble Mini ESP32-C3`, partizione `Huge APP` |
| **Display OLED** | `0,96"` SSD1306 *(Piccolo)* o `1,3"` SH1106 *(Big)* | `GPIO 8` (SDA) · `GPIO 9` (SCL) | `0x3C`, `3,3V`, 60+ FPS con dirty-page diffing |
| **IMU 6-DOF** | GY-521 / MPU-6050 | `GPIO 7` (SDA) · `GPIO 10` (SCL) | `0x68`, bus I2C SW isolato a 100 Hz |
| **Amplificatore I2S** | MAX98357A + speaker `4Ω / 8Ω 3W` | `GPIO 4` (BCLK) · `GPIO 5` (LRC) · `GPIO 6` (DIN) | `5V` consigliati, fili speaker intrecciati |
| **Touch Capacitivo** | 1× o 2× TTP223 | `GPIO 3` (SX / Singolo) · `GPIO 1` (DX opz. Big) | `3,3V`, consigliato condensatore `100 nF` su VCC-GND |
| **Sensore Ottico** *(Opz. Big)* | APDS-9960 / GY-9960 | `GPIO 8` (SDA) · `GPIO 9` (SCL) | `0x39`, `3,3V` (auto-rilevato, chiudere `PS` su cloni viola) |

---

## ✨ Tutte le Funzionalità Principali

### 🤝 Rete Sociale `MacNet` 2x (ESP-NOW)
Metti due MacPlus vicini sulla scrivania (anche **senza WiFi** grazie all'auto-scan sui canali 1–13!) e si riconoscono automaticamente con soglia prossimità RSSI:
- **Tennis 2x Cross-Screen** al meglio dei 3 punti con **1-tap SMASH**
- **Battaglia Laser 2x** con scudo energetico, contrattacco e KO
- **Patata Bollente / Bomba 2x** (1 tap per lanciarla subito prima che esploda!)
- **Tiro alla Fune 2x**, **Sfida Dadi 2x**, **Morra Cinese 2x**, **Copycat (Scimmieggia)**, **Mosca Cross-Screen**
- **Concerto Orchestra Stereo `4+4 = 8 Voci` 2x**: il Mac Sinistro suona 4 strumenti melodici (*Lead, Glockenspiel, Arpeggio, Shaker*) e il Mac Destro i 4 strumenti d'accompagnamento (*Pad, Accordo 5ª, Sub-Basso, Batteria*) in perfetta sincronia!
- **Effetto Domino GY-521**, **DJ Party 2x**, **Sbadiglio/Starnuto contagioso**, **Gelosia**, **Sync Buio→Sonno & Festività**

### 🎵 Audio Studio I2S, Jukebox Stagionale & Clip WAV
- **Jukebox 4 Voci da 33 brani**: 6 classici sempre pronti (*Marcia Imperiale, Popcorn, Stranger Things, Indiana Jones, Super Mario, Tetris*) + **27 brani dedicati alle 9 festività** che cambiano automaticamente in base al periodo dell'anno!
- **Matrix + *Clubbed to Death***: pioggia full-screen accompagnata dalla clip PCM originale (`16 kHz`).
- **Clip WAV su Flash (`1 MB LittleFS`)**: carica dal browser qualsiasi audio/voce e riproducilo con **5 filtri in tempo reale** (*Normale, Chipmunk, Elio, Darth Vader, Robot*) oppure impostalo come **Sveglia personalizzata**.
- **Air-Theremin** senza contatto (APDS-9960) / **Theremin 6-DOF** (inclinazione) + **Mini Tastiera Web**.

### 📱 Bluetooth iPhone & Android
- **Nome univoco automatico** (`MacPet-XXXX` dal MAC) personalizzabile live da Dashboard + tasto **Dissocia BT** con indirizzo BLE Static Random deterministico (aggira la cache Bluetooth di iOS/Android).
- **iPhone nativo (ANCS + AMS)**: zero app — notifiche SMS & WhatsApp (filtro configurabile), contatti VIP con cuoricino, chiamate con **Rispondi/Rifiuta** dal touch o gesture a mezz'aria, **Now Playing** DJ Mode con Play/Pausa/Avanti e **Presenza Automatica** (*Auto-Away* & *Bentornato!*).
- **Android**: plug-and-play con **Chronos** (notifiche, chiamate, musica, ora offline), **ANS (`0x1811`)**, **Nordic UART** (*MacroDroid / Tasker*) e endpoint HTTP `/notify` & `/media`.

### 🐣 Tamagotchi, Sensori & Web Dashboard Classic Mac OS
- **Sistema Crescita & Livelli**: accumula XP con coccole, caffè/snack e giochi fino a festeggiare il **`LEVEL UP!`** con fanfara; schermata **`About Mac`** automatica al boot.
- **APDS-9960 Pro**: telecomando gesture **DX/SX**, ispezione & apprendimento guidato **5 Colori RGB** ([`MacPlus-Pet_Color_Cards.pdf`](MacPlus-Pet_Color_Cards.pdf) incluse!), **occhiali da sole su flash/torcia** e **Buio → Sonno** con soglia regolabile da Dashboard.
- **Web Dashboard Classic Mac OS** (`http://macplus.local`): controllo completo di animazioni, Tamagotchi, Jukebox, WAV, Sveglia, Meteo Pro, Bluetooth, Rete MacNet, calibrazione GY-521 e diagnostica live `/debug`.

---

## 🛠️ Compilazione da Sorgenti (`arduino-cli`)

Per chi vuole personalizzare il codice sorgente (`Pet.ino`, `jukebox_holidays.h`, `matrix_audio.h/.cpp`):

```powershell
arduino-cli compile --fqbn esp32:esp32:Geekble_ESP32C3:PartitionScheme=huge_app . --upload -p COM10
```

*(Dopo una nuova compilazione, esegui [`firmware/update_bins.ps1`](firmware/update_bins.ps1) per aggiornare i binari del Web Flasher e di `flash_macplus.bat`.)*

---

## 📂 Struttura del Repository

- [`index.html`](index.html) — Web Flasher 1-Click Classic Mac OS (*ESP Web Tools*) per GitHub Pages
- [`flash_macplus.bat`](flash_macplus.bat) — Programmatore Windows 1-Click portatile
- [`MacintoshPlus/`](MacintoshPlus/) — **File 3D `.stl` e `.3mf`** per Piccolo `0,96"`, Grande `1,3"` Big e Base Batterie
- [`firmware/`](firmware/) — Binari precompilati (`Huge APP`), `manifest.json` e `update_bins.ps1`
- [`assets/`](assets/) — Immagini showcase, gallerie OLED 128×64 e render 3D STL
- [`Pet.ino`](Pet.ino), [`jukebox_holidays.h`](jukebox_holidays.h), [`matrix_audio.h`](matrix_audio.h), [`matrix_audio.cpp`](matrix_audio.cpp) — Sorgenti completi ESP32-C3
- [`MacPlus-Pet_User_Manual.docx`](MacPlus-Pet_User_Manual.docx) — Manuale utente completo illustrato
- [`MacPlus-Pet_Color_Cards.pdf`](MacPlus-Pet_Color_Cards.pdf) — Card colori A4 stampabili per il sensore APDS-9960
- [`MEMORY.md`](MEMORY.md) — Documentazione tecnica dettagliata di stato, pinout e parametri
- [`LICENSE`](LICENSE) & [`MacintoshPlus/LICENSE-3D.md`](MacintoshPlus/LICENSE-3D.md) — Licenze Copyright & Uso Non Commerciale

---

## ⚖️ Licenza & Copyright

Copyright © 2026 **Xenon2673sys**.

- **Codice Sorgente & Firmware** (`Pet.ino`, `jukebox_holidays.h`, `index.html`, script, binari): rilasciati sotto **[PolyForm Noncommercial License 1.0.0](LICENSE)**.
- **Modelli 3D, Grafiche & Documentazione** (`MacintoshPlus/*.stl`, `*.3mf`, `assets/`, manuale, card colori): rilasciati sotto **[Creative Commons CC BY-NC-SA 4.0](MacintoshPlus/LICENSE-3D.md)**.

Puoi scaricare, programmare, stampare in 3D, costruire e personalizzare **MacPlus-Pet** liberamente per **uso personale, didattico e hobbistico non commerciale**, citando sempre **Xenon2673sys**. **È vietato qualsiasi uso commerciale** (vendita di MacPlus-Pet assemblati, vendita di stampe 3D o file STL/3MF, o distribuzione a fini di lucro) senza autorizzazione scritta dell'autore.
