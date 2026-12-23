/*
 * MacPlus-Pet — ESP32-C3 Desktop Pet Firmware (Small 0.96" & Big 1.3")
 * Copyright (c) 2026 Xenon2673sys (https://github.com/Xenon2673sys/MacPlus-Pet)
 * Licensed under the PolyForm Noncommercial License 1.0.0 (see LICENSE).
 * Personal / non-commercial use allowed with attribution; commercial use prohibited.
 */

#include <Wire.h>
#include <WiFi.h>
#include <WiFiManager.h>
#include <WebServer.h>
#include <ESPmDNS.h>
#include <esp_now.h>
#include <esp_wifi.h>
#include <HTTPClient.h>
#include <ArduinoJson.h>
#include <Preferences.h>
#include <LittleFS.h>
#include "jukebox_holidays.h"
#include "matrix_audio.h"
#include <time.h>

#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>
#include <ESP_I2S.h>
#include <math.h>
#include <BLEDevice.h>
#include <BLEServer.h>
#include <BLEClient.h>
#include <BLEUtils.h>
#include <BLESecurity.h>
#if defined(CONFIG_NIMBLE_ENABLED)
#include <host/ble_hs.h>
#include <host/ble_gap.h>
#include <host/ble_gatt.h>
#include <host/ble_store.h>
#include <services/gap/ble_svc_gap.h>
#endif

// --- Configurazione Pin ESP32-C3 Super Mini ---
// Canale I2C 1 (Hardware): Display OLED (0x3C: SSD1306 0.96" o SH1106 1.3") + APDS-9960 opzionale (0x39, auto-rilevato!)
#define OLED_SDA 8
#define OLED_SCL 9
#define APDS_ADDR 0x39

// Canale I2C 2 (Software isolato): Dedicato ESCLUSIVAMENTE al GY-521
#define MPU_SDA 7
#define MPU_SCL 10
#define MPU_ADDR 0x68

#define TOUCH_PIN  3  // Touch TTP223 principale (o Sinistra in modalità Doppio Touch)
#define TOUCH2_PIN 1  // Touch TTP223 #2 opzionale (Destra in modalità Doppio Touch, INPUT_PULLDOWN anti-flottante!)

// Pin Audio I2S (MAX98357A)
#define I2S_BCLK 4
#define I2S_LRC  5
#define I2S_DIN  6
#define SAMPLE_RATE 16000

// --- Display OLED Duale 128x64 (SSD1306 0.96" & SH1106 1.3" nello stesso firmware!) ---
#define SCREEN_WIDTH 128
#define SCREEN_HEIGHT 64
#define OLED_RESET -1
Adafruit_SSD1306 display(SCREEN_WIDTH, SCREEN_HEIGHT, &Wire, OLED_RESET, 400000UL, 400000UL);
int oledType = 0; // 0 = SSD1306 (0.96", default), 1 = SH1106 (1.3", offset +2 px) — salvato su Preferences ("oled_type")
void flushOledDisplay();
void applyOledDriverConfig();

// --- Doppio Touch Testa (Direzione Carezza SX <-> DX + Coccole a 2 mani) ---
bool dualTouchEnabled = false; // Salvato su Preferences ("dual_touch") - default false per pet standard
bool lastTouch2State = false;
unsigned long touch1LastRiseMs = 0;
unsigned long touch2LastRiseMs = 0;
unsigned long lastDualSwipeMs = 0;
int8_t dualSwipeDir = 0;       // +1 = SX->DX, -1 = DX->SX
uint8_t cuddleLevel = 1;       // 1..3 intensità coccole progressive sul Big!
unsigned long lastCuddleMs = 0;
unsigned long touchApdsQuietUntil = 0; // Silenzia APDS frontale per 900 ms dopo tocco/carezza sulla testa!

// --- Sensore Frontale APDS-9960 (Gesture UDLR + Prossimità + Luce Ambiente + RGB, 0x39 su I2C HW) ---
bool apdsConnected = false;
bool apdsEnabled = true;       // Salvato su Preferences ("apds_en")
bool apdsDarkSleep = true;    // Salvato su Preferences ("apds_dark2") - se diventa buio si mette a dormire!
int apdsDarkThreshold = 22;   // Soglia luce ambiente (1..250, default 22) per Modalità Sonno/Sveglia APDS ("apds_dth")
int apdsRot = 1;               // Rotazione montaggio APDS: 0=0°, 1=90° orario (default Big), 2=180°, 3=270° ("apds_rot")
uint8_t apdsProx = 0;
uint8_t apdsBaseProx = 25;     // Baseline riflesso PLA auto-calibrata a riposo
uint8_t apdsThereminBase = 30; // Baseline catturata all'ingresso in Air-Theremin (con boost 300%)
unsigned long apdsThereminHandMs = 0;
uint16_t apdsClear = 0, apdsR = 0, apdsG = 0, apdsB = 0;
uint16_t apdsPrevClear = 0;
char apdsLastGesture[14] = "-";
uint16_t apdsGestureCount = 0;
unsigned long apdsLastPollMs = 0;
unsigned long apdsLastActionMs = 0;
unsigned long apdsDarkSinceMs = 0;
bool apdsSleepingByDark = false;
uint8_t apdsPrevProx = 0;
bool apdsThereminMode = false; // Quando in MOOD_THEREMIN disattiva GEN per leggere PROX continuo a 62 Hz!

// Apprendimento Colori RGB (cromaticità normalizzata r+g+b=1000, indipendente da distanza/luce!)
// 0=Rosso, 1=Verde, 2=Blu, 3=Giallo, 4=Viola, 5=Mano/Neutro
struct ColorProto {
  int16_t r;
  int16_t g;
  int16_t b;
  bool custom;
};
static const int16_t DEFAULT_COL_PROTO[6][3] = {
  {590, 210, 200}, // 0: Rosso
  {250, 500, 250}, // 1: Verde
  {220, 280, 500}, // 2: Blu
  {460, 410, 130}, // 3: Giallo
  {430, 210, 360}, // 4: Viola
  {435, 315, 250}  // 5: Mano / Neutro
};
ColorProto apdsColors[6];
bool apdsResetInspectReq = false;
unsigned long apdsMotionLockUntil = 0;
unsigned long apdsGainSettleUntil = 0; // Ignora letture FLASH/amb finché l'ALS non finisce un ciclo pulito dopo il ritorno 16x->4x!
void loadApdsColors();
void learnApdsColor(int slot);
void drawMacWindowFrame(const char *title);
void resetApdsColors();
bool initApds9960();
void updateApds9960(unsigned long now);

// --- Stato Accelerometro GY-521 (Calibrazione ritardata + anti-movimento + fisica 2D) ---
bool mpuConnected = false;
bool mpuCalibrated = false;
unsigned long mpuCalibAllowTime = 0;
float baseAx = 0.0f, baseAy = 0.0f, baseAz = 9.81f;
float baseGx = 0.0f, baseGy = 0.0f, baseGz = 0.0f;
float calibSumX = 0.0f, calibSumY = 0.0f, calibSumZ = 0.0f;
float calibSumGx = 0.0f, calibSumGy = 0.0f, calibSumGz = 0.0f;
float calibPrevX = 0.0f, calibPrevY = 0.0f, calibPrevZ = 0.0f;
bool calibHasPrev = false;
int calibCount = 0;
const unsigned long MPU_BOOT_CALIB_DELAY_MS = 5000UL; // 5 secondi prima di iniziare a cercare la stabilità
const int MPU_CALIB_SAMPLES = 64;                     // ~0.64s immobile (a 100 Hz) prima di confermare lo zero
void requestMpuRecalibration(unsigned long delayMs);

// --- Fisica Lancio & Schianto Occhi sulla Cornice (MOOD_SLAM — Fusione 6-DOF Accel + Gyro) ---
bool gyInvertX = false;
bool gyInvertY = false;
int gySensitivity = 2; // 1=Bassa (4.4), 2=Normale/Media (3.5), 3=Alta (2.6)
int gyAxisX = 0;       // 0=Auto (Z se |baseAz|<6.5), 1=Forza X, 2=Forza Z
float gravX = 0.0f, gravY = 0.0f, gravZ = 9.81f; // Vettore gravità 3D fuso col giroscopio!
unsigned long prevMpuSampleUs = 0;
bool isTiltedNow = false;
bool wasTilted = false;
float dbgAx = 0.0f, dbgAy = 0.0f, dbgAz = 0.0f;
float dbgDynX = 0.0f, dbgDynY = 0.0f, dbgDynZ = 0.0f;
float dbgPeakX = 0.0f, dbgPeakY = 0.0f, dbgPeakZ = 0.0f;
float dbgGyroMag = 0.0f;
float gyroEnv = 0.0f;
unsigned long lastTiltGyroTime = 0;
float recentDynPeak = 0.0f;
unsigned long recentDynPeakTime = 0;
int8_t slamDir = 1;    // 1=DESTRA, 2=SINISTRA, 3=ALTO, 4=BASSO
float slamPower = 1.0f;
float lastSlamPeak = 0.0f;
bool slamBonkPlayed = false;
bool slamHardCrack = false;
unsigned long lastSlamTriggerTime = 0;
uint8_t testSlamCycle = 0;
bool isPickedUp = false;
bool pickupChillMode = false;
unsigned long pickedUpStartTime = 0;
unsigned long pickupCooldownUntil = 0;
unsigned long liftImpulseTime = 0;
unsigned long setDownImpulseTime = 0;
uint16_t handHoldSamples = 0;
uint16_t deskRestSamples = 0;
uint16_t chillDeskSamples = 0;
bool isFallenSide = false;
int8_t fallenSideDir = 1; // +1 = caduto a DESTRA, -1 = caduto a SINISTRA
uint16_t sideFallSamples = 0;
uint16_t sideUprightSamples = 0;
unsigned long lastFallenCryTime = 0;
unsigned long lastPickupRantTime = 0;
uint8_t pickupRantStep = 0;
uint8_t pickupStage = 0; // 0=Sorpreso, 1=Si altera, 2=Furibondo
void triggerEyeSlam(int8_t dir, float peakAccel);
void enterPickedUpRage(unsigned long now);

// --- Audio I2S ---
I2SClass i2s;

// --- WiFi, Web Dashboard Locale, Meteo (OpenWeatherMap) & Impostazioni ---
Preferences preferences;
WiFiManager wm;
WebServer localServer(80);
bool webServerRunning = false;
WiFiManagerParameter custom_api_key("api_key", "OpenWeather API Key (opz., vuoto=Open-Meteo Gratis)", "", 60);
WiFiManagerParameter custom_city("city", "Citta (es. Roma, Milano)", "Roma", 40);
WiFiManagerParameter custom_volume("volume", "Volume Audio (0-100)", "100", 4);
WiFiManagerParameter custom_night("night_mode", "Modalita Notte (1=Si, 0=No)", "1", 2);

char savedCity[40] = "Roma";
char savedHostname[24] = "macplus"; // mDNS personalizzabile (es. macplus, macplus2)
String savedApiKey = "";
int savedVolume = 100;         // 0 = Muto, 100 = Massimo
int talkLevel = 2;             // 0=Silenzioso, 1=Introverso (90s), 2=Loquace (30s), 3=Chiacchierone (15s), 4=Logorroico (7s)
unsigned long lastChatterVoiceTime = 0;
unsigned long lastTiltVoiceTime = 0;
unsigned long getTalkIntervalMs();
bool nightModeEnabled = true;
int nightStartMin = 23 * 60;   // Default 23:00 (minuti da mezzanotte)
int nightEndMin   = 7 * 60 + 30; // Default 07:30 (minuti da mezzanotte)
bool nightOledOff = true;      // Spegne fisicamente l'OLED durante la notte
bool oledIsOff = false;
bool manualSleepOff = false;   // Spegnimento manuale OLED dalla pagina web
bool wokeFromTouch = false;    // Evita che il tocco di risveglio scateni un doppio tap al rilascio
void setOledPower(bool on);
void setupLocalWebServer();

// --- Rete Amici MacNet (ESP-NOW + Prossimità RSSI + Cross-Screen) ---
enum MacNetMsgType : uint8_t {
  MN_HEARTBEAT   = 1,
  MN_HELLO       = 2,
  MN_CHIRP_REPLY = 3,
  MN_BALL_PASS   = 4,
  MN_FLY_PASS    = 5,
  MN_SLAM_WAVE   = 6,
  MN_PARTY       = 7,
  MN_YAWN        = 8,
  MN_SNEEZE      = 9,
  MN_PETTING     = 10,
  MN_RPS_START   = 11,
  MN_RPS_REPLY   = 12,
  MN_DICE_START  = 13,
  MN_DICE_REPLY  = 14,
  MN_LASER_FIRE  = 15,
  MN_LASER_HIT   = 16,
  MN_BOMB_PASS   = 17,
  MN_BOMB_BOOM   = 18,
  MN_COPYCAT      = 19,
  MN_JUKEBOX_SYNC = 20,
  MN_TUG_START    = 21,
  MN_TUG_PULL     = 22,
  MN_TUG_END      = 23,
  MN_DARK_SYNC    = 24,
  MN_HOLIDAY_SYNC = 25,
  MN_PONG_POINT   = 26,
  MN_SOCIAL_INT   = 27
};

struct __attribute__((packed)) MacNetPacket {
  uint16_t magic;      // 0x4D50 ("MP")
  uint8_t  version;    // 1
  uint8_t  msgType;
  uint16_t senderId;
  uint16_t targetId;   // 0 = broadcast
  int8_t   senderPos;  // 0=Auto, 1=Sinistra, 2=Destra
  uint8_t  senderMood;
  uint8_t  senderSick;
  int16_t  arg1;
  int16_t  arg2;
  uint32_t seq;
};

struct MacNetRxItem {
  MacNetPacket pkt;
  int8_t rssi;
};

#define MACNET_RX_QUEUE_SIZE 8
MacNetRxItem macNetRxQueue[MACNET_RX_QUEUE_SIZE];
volatile uint8_t macNetRxHead = 0;
volatile uint8_t macNetRxTail = 0;

bool macNetReady = false;
bool socialEnabled = true;
bool socialProximityOnly = false; // false = ovunque in casa, true = solo se RSSI >= socialRssiMin
int socialRssiMin = -55;          // dBm (~40 cm)
int socialGameIntervalSec = 65;   // Intervallo giochi spontanei tra MacPlus (0=Solo manuale, 15..3600s, salvato in "soc_int")
int myDeskPos = 0;                // 0=Auto, 1=Sinistra, 2=Destra
uint16_t myNodeId = 0;
float myVoicePitch = 1.0f;        // Pitch vocale univoco dal MAC (0.85..1.18)
uint32_t macNetSeq = 0;

bool peerOnline = false;
uint16_t peerNodeId = 0;
int8_t peerDeskPos = 0;
float peerRssiSmooth = -90.0f;
int8_t peerLastRssi = -90;
unsigned long peerLastSeen = 0;
unsigned long lastHeartbeatSent = 0;
unsigned long lastSocialChatter = 0;
bool greetedCurrentPeer = false;

// Azioni social schedulate senza bloccare loop()
uint8_t pendingSocialAction = 0; // 1=reply_chirp, 2=yawn, 3=slam_domino, 4=rps_outcome
unsigned long pendingSocialTime = 0;
int16_t pendingSocialArg1 = 0;
int16_t pendingSocialArg2 = 0;

// Stato Ping-Pong & Mosca cross-screen + Giochi 2x MacNet + anti-loop
bool ballIsHere = true;
unsigned long ballAwaySince = 0;
unsigned long pongMatchStartMs = 0;
unsigned long pongCooldownUntil = 0;
const unsigned long PONG_2X_MAX_MS = 28000UL;
uint8_t pongMyScore = 0;
uint8_t pongPeerScore = 0;
uint8_t pongRally = 0;
float pongPadY = 38.0f;
unsigned long pongPointBannerUntil = 0;
bool pongLastPointMine = false;
bool pongSmashQueued = false;
unsigned long tugNextAiPullMs = 0;
void startPong2xMatch(unsigned long now);
void finishPongMatch(unsigned long now, bool iWon, bool isTie);
bool flyPassedAway = false;
bool rpsBattleActive = false;
int8_t rpsPeerChoice = -1;
bool rpsOutcomeScheduled = false;
bool diceBattleActive = false;
int8_t dicePeerValue = -1;
bool diceOutcomeScheduled = false;
uint8_t laserRole = 0;         // 0=idle, 1=carica&sparo, 2=scudo&contrattacco, 3=colpito KO, 4=attesa risposta
uint8_t laserVolley = 0;
bool laserPacketSent = false;
bool laserImpactDone = false;
bool bombIsHere = false;
bool bombExploded = false;
int16_t bombFuseMs = 0;
unsigned long bombLastTickMs = 0;
unsigned long bombAutoTossAt = 0;
unsigned long bombLastBeepMs = 0;
bool bombTossingAnim = false;
unsigned long bombTossAnimStart = 0;
unsigned long bombWaitingSince = 0;
uint8_t copycatRound = 0;
uint8_t copycatTargetMood = 0;
unsigned long lastPartySyncTime = 0;
unsigned long lastYawnSyncTime = 0;
unsigned long lastSlamSyncTime = 0;
unsigned long lastHolidaySyncTime = 0;

// Stato Tiro alla Fune 2x MacNet (#10)
int16_t tugPos = 0;             // -100 (vince Sinistra) .. +100 (vince Destra)
unsigned long tugStartMs = 0;
bool tugFinished = false;
bool tugWon = false;

// --- Tamagotchi / Statistiche & About This Macintosh (#5) ---
uint32_t petXp = 0;             // Salvato su Preferences ("pet_xp") -> Livello = 1 + petXp/100
uint32_t petTotalPets = 0;      // Salvato su Preferences ("pet_pets")
uint16_t petDaysAlive = 1;      // Salvato su Preferences ("pet_days")
int16_t  petLastYday = -1;      // Salvato su Preferences ("pet_yday")
uint16_t arcadeHighScore = 0;   // Salvato su Preferences ("hi_arc")
uint16_t simonHighScore = 0;    // Salvato su Preferences ("hi_sim")
uint16_t spaceHighScore = 0;    // Salvato su Preferences ("hi_spc")
uint16_t breakoutHighScore = 0; // Salvato su Preferences ("hi_brk")
uint16_t catchHighScore = 0;    // Salvato su Preferences ("hi_cat")
uint8_t  petStatsDirtyCnt = 0;
bool     petStatsNeedSave = false;
bool     levelUpPending = false;
uint32_t levelUpNewLv = 1;
bool     bootAboutPending = false;
unsigned long bootAboutShowAtMs = 0;

// --- Magic 8-Ball Autentica 20 risposte (#6) + Carosello Giochi su Orologio ---
uint8_t eightBallIdx = 0;
unsigned long lastEightBallMs = 0;
int8_t clockLauncherIdx = -1;   // -1=Orologio, 0=Arcade, 1=Space Mac, 2=Breakout, 3=Acchiappa, 4=Simon, 5=Magic 8-Ball

// --- Controllo fluido condiviso per Mini-Giochi (Dual Touch SX/DX + Tilt GY-521 opzionale) ---
int8_t gameTouchSteer = 0;      // -1=SX premuto, +1=DX premuto, 0=neutro
float  gameTiltRoll = 0.0f;     // Inclinazione Roll normalizzata -1.0..+1.0 (0 se fermo in piano)

// --- Mini-Gioco SPACE MAC (Space Invaders Classic Mac!) ---
float spcShipX = 64.0f;
float spcBulX = 0.0f, spcBulY = -10.0f;
float spcEnBulX = 0.0f, spcEnBulY = 80.0f;
bool  spcAliens[10];
float spcAlienX = 14.0f, spcAlienY = 18.0f, spcAlienVx = 0.55f;
uint16_t spcScore = 0;
uint8_t spcWave = 1, spcLives = 3;
bool spcGameOver = false;
unsigned long spcGameOverMs = 0, spcLastShotMs = 0, spcHitFlashUntil = 0;

// --- Mini-Gioco BREAKOUT MAC (Arkanoid Mattoncini!) ---
float brkPadX = 64.0f;
float brkBallX = 64.0f, brkBallY = 48.0f, brkBallVx = 1.6f, brkBallVy = -1.75f;
uint8_t brkBricks[3] = {0xFF, 0xFF, 0xFF};
uint16_t brkScore = 0;
uint8_t brkLives = 3, brkLevel = 1;
bool brkGameOver = false;
unsigned long brkGameOverMs = 0;

// --- Mini-Gioco ACCHIAPPA FLOPPY (Floppy & Cuori vs Bombe 1984!) ---
float catX = 64.0f;
float catItemX[3], catItemY[3], catItemVy[3];
uint8_t catItemType[3];         // 0=Floppy (+1), 1=Cuore (+3), 2=Bomba (-1 vita!)
uint16_t catScore = 0;
uint8_t catLives = 3;
bool catGameOver = false;
unsigned long catGameOverMs = 0, catHitFlashUntil = 0;

// --- Mini-Gioco Arcade "Flappy/Dino Mac" con tasti A/B (#7) ---
float arcMacY = 46.0f;
float arcMacVy = 0.0f;
uint8_t arcJumpsLeft = 2;
unsigned long arcDashUntil = 0;
float arcObsX[2] = {130.0f, 205.0f};
uint8_t arcObsType[2] = {0, 1}; // 0=Floppy terra, 1=Bomba terra, 2=Nuvola aria
bool arcObsScored[2] = {false, false};
uint16_t arcScore = 0;
bool arcGameOver = false;
unsigned long arcGameOverMs = 0;
float arcSpeed = 1.75f;

// --- Simon Says 5 Colori APDS-9960 (ESCLUSO Mano!) (#8) ---
uint8_t simonSeq[12];
uint8_t simonLen = 0;
uint8_t simonStep = 0;
uint8_t simonPhase = 0;         // 0=mostra sequenza, 1=aspetta card colore, 2=aspetta allontanamento card, 3=ok round, 4=game over
unsigned long simonPhaseMs = 0;
int8_t simonExpectedCol = -1;
int8_t simonGotCol = -1;

// --- Salvaschermo Classic Mac Flying Toasters / Starfield 3D (#9) ---
uint8_t saverVariant = 0;
float toastX[4], toastY[4];
float starX[20], starY[20], starZ[20];

void addPetXp(uint16_t pts, bool isPetAction = false);
void losePetXp(uint16_t pts);
uint32_t getPetLevelInfo(uint32_t xp, uint32_t &outXpInLv, uint32_t &outXpNeed);
void savePetStatsNow();
void startArcadeGame();
void startSimonGame();
void startSpaceGame();
void startBreakoutGame();
void startCatchGame();
void startTugOfWarAsInitiator();
void handleTugPullLocal(unsigned long now);

void setupMacNet();
void macNetSend(uint8_t msgType, uint16_t targetId, int16_t arg1, int16_t arg2);
void handleMacNetPacket(const struct MacNetPacket &pkt, int8_t rssi, unsigned long now);
void updateMacNet(unsigned long now);
bool isSocialPeerReady();
int8_t getEffectiveSide();
void startRpsBattleAsInitiator();
void startDiceBattleAsInitiator();
void startLaserDuelAsInitiator();
void startHotPotatoAsInitiator();
void tossHotPotatoToPeer(unsigned long now);
void startCopycatAsInitiator();
void startJukeboxSync2x(int8_t trackId);

bool weatherValid = false;
String weatherDesc = "ATTESA DATI";
int weatherCode = 800;
float weatherTemp = 0.0f;
int weatherHum = 0;
time_t sunriseTime = 0;
time_t sunsetTime = 0;
unsigned long lastWeatherFetch = 0;
unsigned long lastWeatherCameoTime = 0;
unsigned long nextWeatherAttempt = 0;
bool wasWifiConnected = false;
bool wifiHasSavedCreds = false;
String savedWifiSsid = "";
String savedWifiPass = "";
unsigned long nextWifiReconnectMs = 0;
unsigned long wifiReconnectingUntil = 0;
uint8_t wifiRetryCount = 0;
bool ntpConfigured = false;
uint8_t weatherVariant = 0;
uint8_t weatherSource = 0;     // 0=nessuna, 1=OpenWeatherMap, 2=Open-Meteo (Gratis)
String geoCacheCity = "";
float geoCacheLat = 41.8919f;
float geoCacheLon = 12.5113f;
bool geoCacheValid = false;

// --- Modalità "Scrivania Pro" (Previsioni prossime 6 ore Open-Meteo gratis + Avviso Ombrellino!) ---
bool deskProEnabled = true;    // Salvato su Preferences ("desk_pro")
unsigned long lastDeskProCameoTime = 0;
unsigned long lastRainAlertSoundTime = 0;
const unsigned long DESK_PRO_CAMEO_INTERVAL = 75UL * 1000UL;
bool hourlyValid = false;
int8_t hourlyHour[6] = {0, 0, 0, 0, 0, 0};     // +1h..+6h ora locale (0..23)
int8_t hourlyTemp[6] = {0, 0, 0, 0, 0, 0};     // °C arrotondati
int16_t hourlyCode[6] = {800, 800, 800, 800, 800, 800};
uint8_t hourlyProb[6] = {0, 0, 0, 0, 0, 0};    // Probabilità pioggia 0..100%
int8_t rainInHours = 0;        // 0=asciutto 6h, 1..6=pioggia/neve/temporale tra N ore
uint8_t rainAlertProb = 0;
int16_t rainAlertCode = 800;
// Dati Meteo Pro aggiuntivi da Open-Meteo gratis (Percepita, Vento, Pressione, UV, Min/Max, Prossimi 3 Giorni)
float weatherFeelsLike = 0.0f;
float weatherWindKmh = 0.0f;
int16_t weatherPressure = 1013;
float weatherUvMax = 0.0f;
int8_t todayTempMin = 0, todayTempMax = 0;
bool dailyValid = false;
uint8_t dailyWday[3] = {0, 1, 2};
int16_t dailyCode[3] = {800, 800, 800};
int8_t dailyMin[3] = {0, 0, 0}, dailyMax[3] = {0, 0, 0};
uint8_t dailyProb[3] = {0, 0, 0};
int8_t weatherPageIdx = 0;     // 0=Attuale, 1=Previsioni 6h, 2=Dettagli (Vento/UV/Alba), 3=Prossimi 3 Giorni

// Struttura per fetch meteo asincrono (FreeRTOS non bloccante)
struct WeatherSnapshot {
  bool valid;
  int code;
  float temp;
  int hum;
  time_t sunrise;
  time_t sunset;
  uint8_t source;
  char desc[24];
  bool hourlyValid;
  int8_t hourlyHour[6];
  int8_t hourlyTemp[6];
  int16_t hourlyCode[6];
  uint8_t hourlyProb[6];
  int8_t rainInHours;
  uint8_t rainAlertProb;
  int16_t rainAlertCode;
  float feelsLike;
  float windKmh;
  int16_t pressure;
  float uvMax;
  int8_t todayMin;
  int8_t todayMax;
  bool dailyValid;
  uint8_t dailyWday[3];
  int16_t dailyCode[3];
  int8_t dailyMin[3];
  int8_t dailyMax[3];
  uint8_t dailyProb[3];
};
void fetchWeatherSync(struct WeatherSnapshot &out);
volatile bool weatherFetchInProgress = false;
volatile bool hasPendingWeather = false;
WeatherSnapshot pendingWeather = {
  false, 800, 0.0f, 0, 0, 0, 0, "ATTESA DATI",
  false, {0,0,0,0,0,0}, {0,0,0,0,0,0}, {800,800,800,800,800,800}, {0,0,0,0,0,0}, 0, 0, 800,
  0.0f, 0.0f, 1013, 0.0f, 0, 0,
  false, {0,1,2}, {800,800,800}, {0,0,0}, {0,0,0}, {0,0,0}
};

const unsigned long WEATHER_INTERVAL = 10UL * 60UL * 1000UL;   // Aggiornamento API ogni 10 minuti
const unsigned long WEATHER_RETRY_INTERVAL = 20UL * 1000UL;    // Retry rapido ogni 20s se WiFi connesso ma meteo ancora in attesa
const unsigned long WEATHER_CAMEO_INTERVAL = 90UL * 1000UL;    // Reazione meteo del Pet ogni 90 secondi (lascia spazio a tutte le gag)

// --- Pomodoro Timer (25 min lavoro / 5 min pausa) ---
bool pomodoroActive = false;
bool pomodoroBreak = false;
unsigned long pomodoroEndTime = 0;
unsigned long lastPomodoroCameo = 0;
const unsigned long POMODORO_WORK_MS  = 25UL * 60UL * 1000UL;
const unsigned long POMODORO_BREAK_MS = 5UL * 60UL * 1000UL;

// --- Easter Egg Festività (Calendario NTP automatico + calcolo Pasqua/Carnevale!) ---
unsigned long lastHolidayCameoTime = 0;
int holidayCameoMins = 5;   // Salvato su Preferences ("hol_min"): 0=Spento, 1..180 min (default: ogni 5 minuti!)
uint8_t holidayVariant = 0; // Codifica: scene (0..4) + jingle (0..2)*5 (Natale); %2 per altre festività
bool holidaySyncedVariantPending = false; // True quando holidayVariant arriva sincronizzato via MN_HOLIDAY_SYNC
uint8_t holidayJingleBag[3] = {0, 1, 2};
uint8_t holidayJinglePos = 3;
uint8_t holidayLastJingle = 255;
uint8_t holidaySceneBag[5] = {0, 1, 2, 3, 4};
uint8_t holidayScenePos = 5;
uint8_t holidayLastScene = 255;
uint8_t holidayLastAlt2 = 255;
uint8_t forcedHoliday = 0;  // 0 = automatico da calendario NTP, 1..9 = anteprima manuale da Dashboard

// --- Motore Emotivo & Personalità stile EMO ---
int petHappiness = 75;        // 0..100 (sale con carezze/giochi, scende se scosso o ignorato)
int petEnergy = 85;           // 0..100 (sale dormendo, scende da sveglio)
bool petIsSick = false;       // Raffreddore virtuale con freddo/pioggia (si cura con carezza lunga o Web)
unsigned long lastEmotionTick = 0;
uint8_t rpsChoice = 0;        // 0=Sasso, 1=Carta, 2=Forbice
uint8_t diceValue = 1;        // 1..6

// --- Elenco Completo Animazioni (53 stati) ---
enum Mood {
  MOOD_IDLE,
  MOOD_LOOK,
  MOOD_HAPPY,
  MOOD_WINK,
  MOOD_SURPRISED,
  MOOD_SLEEPY,
  MOOD_ASLEEP,
  // Gag umoristiche
  MOOD_SUSPICIOUS,
  MOOD_EYEROLL,
  MOOD_LOVE,
  MOOD_DIZZY,
  MOOD_SHIVER,
  MOOD_FLY,
  MOOD_SNEEZE,
  MOOD_DERP,
  MOOD_MATRIX,
  MOOD_CYCLOPS,
  MOOD_PINGPONG,
  MOOD_COOL,
  MOOD_STARSTRUCK,
  MOOD_CAFFEINE,
  MOOD_YAWN,
  MOOD_GLITCH,
  // Cinema
  MOOD_STARWARS,
  MOOD_VADER,
  MOOD_INDY,
  MOOD_BOULDER,
  MOOD_JAWS,
  // Effetti CRT, Vetro Rotto & Stranger Things
  MOOD_CRACKED,
  MOOD_CRT_OFF,
  MOOD_STRANGER,
  MOOD_ELEVEN,
  // Esclusive Macintosh Plus + App Meteo + Orologio + Pomodoro + Festività + Pet Interattivo
  MOOD_HAPPY_MAC,
  MOOD_SAD_MAC,
  MOOD_BOMB,
  MOOD_WEATHER,
  MOOD_WEATHER_REACT,
  MOOD_CLOCK,
  MOOD_POMODORO,
  MOOD_HOLIDAY,
  MOOD_PURR,
  MOOD_OVERJOYED,
  MOOD_LASER_EYES,
  // Personalità, Attività & Mini-Giochi stile EMO
  MOOD_MUSIC,
  MOOD_GAMING,
  MOOD_MAGIC,
  MOOD_EAT,
  MOOD_ANGRY,
  MOOD_SHY,
  MOOD_BORED,
  MOOD_SICK,
  MOOD_RPS,
  MOOD_DICE,
  MOOD_SLAM,
  MOOD_NOTIFY,
  MOOD_PICKED_UP,
  MOOD_KNOCK,
  MOOD_BTTF,
  MOOD_FALLEN_SIDE,
  MOOD_THEREMIN,
  MOOD_ALARM,
  MOOD_LASER_DUEL,
  MOOD_HOT_POTATO,
  MOOD_ABOUT_MAC,
  MOOD_EIGHTBALL,
  MOOD_ARCADE_GAME,
  MOOD_SIMON,
  MOOD_SCREENSAVER,
  MOOD_TUG_OF_WAR,
  MOOD_LEVEL_UP,
  MOOD_DESK_PRO,
  MOOD_SPACE_MAC,
  MOOD_BREAKOUT,
  MOOD_CATCH_GAME,
  MOOD_CUDDLE
};

static inline bool isAnyInteractiveGameMood(enum Mood m) {
  return (m == MOOD_ARCADE_GAME || m == MOOD_SIMON || m == MOOD_TUG_OF_WAR ||
          m == MOOD_SPACE_MAC || m == MOOD_BREAKOUT || m == MOOD_CATCH_GAME);
}

// --- Effetti Audio ---
enum SoundEffect {
  SND_NONE,
  SND_MAC_CHIME,
  SND_SAD_MAC,
  SND_HAPPY_TRILL,
  SND_DIZZY,
  SND_GLASS_CRACK,
  SND_LASER_SABER,
  SND_BOMB_EXPLODE,
  SND_CRT_OFF,
  SND_GLITCH,
  SND_PURR,
  SND_SURPRISE,
  SND_SNEEZE,
  SND_YAWN,
  SND_VADER_BREATH,
  SND_JAWS,
  SND_PING,
  SND_PONG,
  SND_SHIVER,
  SND_POMODORO_DONE,
  SND_EMO_BEAT,
  SND_ARCADE,
  SND_MAGIC,
  SND_ANGRY,
  SND_SHY,
  SND_DICE_ROLL,
  SND_BONK,
  // Voce espressiva stile EMO/R2-D2 + suoni dedicati per tutte le animazioni
  SND_CHATTER_HAPPY,
  SND_CHATTER_CURIOUS,
  SND_GIGGLE,
  SND_SIGH,
  SND_HMM,
  SND_BUZZ,
  SND_BOING,
  SND_MATRIX,
  SND_SCAN,
  SND_HYPER,
  SND_WHIP,
  SND_RUMBLE,
  SND_STRANGER,
  SND_MUNCH,
  // 8 voci parlate aggiuntive stile Wall-E / EMO / R2-D2 / Vector
  SND_VOICE_GREET,
  SND_VOICE_SING,
  SND_VOICE_BABBLE,
  SND_VOICE_EXCITED,
  SND_VOICE_AFFECTION,
  SND_VOICE_THINK,
  SND_VOICE_WHISTLE,
  SND_VOICE_GRUMBLE,
  // Notifiche Bluetooth BLE (iPhone ANCS + Android ANS/NUS) & Nuove Animazioni
  SND_NOTIFY_PING,
  SND_NOTIFY_RING,
  SND_KNOCK,
  SND_BTTF,
  SND_HOURLY_CHIME,
  SND_SYNTH_NOTE,
  SND_XMAS_JINGLE,
  SND_XMAS_BELLS,
  SND_XMAS_DECK,
  SND_HOL_NEWYEAR,
  SND_HOL_BEFANA,
  SND_HOL_BDAY,
  SND_HOL_VALENTINE,
  SND_HOL_CARNIVAL,
  SND_HOL_EASTER,
  SND_HOL_SUMMER,
  SND_HOL_HALLOWEEN,
  SND_LEVEL_UP,
  SND_CUDDLE_PURR,
  SND_CUDDLE_COO
};

// --- Stato Bluetooth BLE iPhone (Apple ANCS + AMS Musica + Presenza) & Display Notifiche ---
enum BleNotifyIcon : uint8_t {
  NICON_BELL  = 0,
  NICON_MSG   = 1,
  NICON_CALL  = 2,
  NICON_MAIL  = 3,
  NICON_CAL   = 4,
  NICON_HOME  = 5,
  NICON_ALARM = 6,
  NICON_VIP   = 7
};

struct BleNotifyItem {
  uint8_t icon;
  uint32_t uid;
  uint8_t flags;
  uint8_t catId;
  char title[28];
  char msg[68];
  unsigned long durMs;
};

bool bleEnabled = true;                // Salvato su Preferences ("ble_en")
bool blePresenceAuto = true;           // Salvato su Preferences ("ble_pres") - risparmio OLED se lontano >3 min
bool bleOnlySmsWa = true;              // Salvato su Preferences ("ble_sms_wa") - mostra notifiche SOLO SMS & WhatsApp!
char bleCustomName[21] = "";           // Salvato su Preferences ("ble_name") - vuoto = auto univoco MacPet-XXXX dal MAC!
char bleVipContacts[64] = "";          // Salvato su Preferences ("ble_vip") - nomi separati da virgola
bool oledAutoAway = false;             // OLED spento automaticamente per assenza iPhone
bool bleEverConnected = false;
unsigned long bleDisconnectedAt = 0;

volatile bool bleStackActive = false;
volatile bool bleIphoneConnected = false;
volatile bool bleAncsReady = false;
volatile bool bleAmsReady = false;
volatile bool bleAndroidMode = false;
volatile bool bleChronosMode = false;
volatile bool bleChronosSendInfo = false;
volatile uint32_t bleAncsRxCount = 0;
volatile bool bleDismissCurrentNotify = false;
volatile bool bleWakeFromReconnect = false;
unsigned long bleLastWelcomeTime = 0;
char bleAndroidCmd[24] = "";
volatile bool bleAndroidCmdPending = false;
void sendAndroidBleTx(const char *msg);

// Apple Media Service (AMS - Spotify, Apple Music, YouTube, Podcast)
volatile bool amsPlaying = false;
volatile bool amsTrackUpdated = false;
unsigned long lastAmsDjCameoTime = 0;
char amsTitle[48] = "";
char amsArtist[40] = "";
char amsNowPlayingDisp[96] = "";
volatile uint8_t amsPendingCmd = 0xFF; // 0x02=Play/Pause, 0x03=Next, 0x04=Prev

// Azioni ANCS verso iPhone (0=Positive/Rispondi, 1=Negative/Rifiuta o Cancella)
volatile uint32_t ancsPendingActUid = 0;
volatile uint8_t ancsPendingActId = 0xFF;

// Badge notifiche non lette sincronizzato con iPhone
#define ANCS_UNREAD_MAX 16
uint32_t ancsUnreadUids[ANCS_UNREAD_MAX];
volatile uint8_t ancsUnreadCount = 0;

uint8_t notifyIcon = NICON_BELL;
uint32_t notifyAncsUid = 0;
uint8_t notifyAncsFlags = 0;
uint8_t notifyAncsCat = 0;
bool notifyHoldHandled = false;
char notifyTitle[28] = "IPHONE";
char notifyMsg[68] = "";
unsigned long notifyDurMs = 8000UL;

void setupBleAncs();
String getEffectiveBleName();
void applyBleAdvertisingData(const String &bleName, bool updateGapName = true);
void unpairBleDevice();
void processPendingBleNotify(unsigned long now);
void triggerBleNotify(uint8_t icon, const char *title, const char *msg, unsigned long durMs, uint32_t uid = 0, uint8_t flags = 0, uint8_t catId = 0);
void sendAncsNotificationAction(uint32_t uid, uint8_t actionId);
void sendAmsRemoteCommand(uint8_t cmdId);
void ancsUnreadRemove(uint32_t uid);
bool isVipSender(const String &sender);
String sanitizeOledText(const String &in, int maxLen);

// --- Motore Personalità: Ritmo Calmo + Gag Sonore + 8 Mini-Storie Logorroiche ---
struct StoryStep {
  uint8_t mood;         // cast a enum Mood
  uint8_t voiceSnd;     // cast a enum SoundEffect (SND_NONE = usa suono naturale del mood)
  uint16_t voiceDurMs;
  uint16_t moodDurMs;   // 0 = usa durata naturale del mood
};

StoryStep activeStory[3];
uint8_t storyLen = 0;
uint8_t storyIdx = 0;
uint8_t lastStoryPicked = 255;
bool allowAutoSoundWindow = false;
bool storyStepVoicePending = false;
uint8_t pendingStoryVoiceSnd = 0;
uint16_t pendingStoryVoiceDur = 0;
uint16_t pendingStoryMoodDur = 0;
unsigned long lastGagTime = 0;
unsigned long nextStoryTime = 0;

void startRandomMiniStory(unsigned long now);
void startMorningWakeStory(unsigned long now);
bool isPreBedtime();

void triggerSound(enum SoundEffect snd, uint16_t durationMs);
void triggerRandomChatter();
void forceMood(enum Mood m);
void applyMoodTargets(enum Mood m);
const char* getMoodLabel(enum Mood m);
void startAsyncWeatherFetch();
bool getFastLocalTime(struct tm &timeinfo);
bool isNightHours();
uint8_t getActiveHoliday();
const char* getHolidayName(uint8_t hol);
uint8_t pickNextHolidayVariant(uint8_t hol);

Mood currentMood = MOOD_HAPPY_MAC;
Mood nextMood = MOOD_IDLE;

unsigned long stateStartTime = 0;
unsigned long stateDuration = 4500;
unsigned long lastBlinkTime = 0;
unsigned long nextBlinkInterval = 2800;
unsigned long lastIdleShiftTime = 0;
unsigned long nextIdleShiftInterval = 1200;
unsigned long lastFrameTime = 0;
unsigned long lastMpuReadTime = 0;
unsigned long lastInteractionTime = 0;
unsigned long lastKnockTime = 0;

int calmMovesSinceGag = 0;
int requiredCalmMoves = 2;

// --- Personalità e Memoria Touch TTP223 (Multi-tap + 3 livelli progressivi + anti-blocco) ---
bool lastTouchState = false;
bool touchWaitRelease = false;
unsigned long touchCooldownUntil = 0;
const unsigned long MAX_TOUCH_HOLD_MS = 5500UL;
unsigned long touchDownTime = 0;
unsigned long lastTapReleaseTime = 0;
uint8_t pendingTapCount = 0;
uint8_t pendingTapSide = 0;   // 1 = Sinistra (TOUCH_PIN), 2 = Destra (TOUCH2_PIN)
uint8_t activeTouchSide = 0;  // 0 = nessuno, 1 = SX, 2 = DX, 3 = entrambi
bool swipeConsumedTouch = false;
uint8_t holdStage = 0;
int petStreak = 0;
unsigned long lastPetTime = 0;

// Gestione palpebre e interpolazione occhi
float lidClose = 0.0f, targetLidClose = 0.0f;
bool isBlinking = false;
bool isTransitioning = false;

float lookX = 0.0f, lookY = 0.0f;
float targetX = 0.0f, targetY = 0.0f;
float eyeW = 36.0f, targetEyeW = 36.0f;
float eyeH = 42.0f, targetEyeH = 42.0f;

// Variabili per le gag e particelle meteo
float flyX = 64.0f, flyY = 32.0f, flyAngle = 0.0f;
float ballX = 64.0f, ballY = 32.0f, ballVX = 3.4f, ballVY = 1.8f;
float frameDtScale = 1.0f; // Scala fisica indipendente dagli FPS (velocità identica su 0.96" SSD1306 e 1.3" SH1106!)
float glassesY = -25.0f;
uint8_t matrixCols[16];
float sporeX[10], sporeY[10];
float weatherDropX[12], weatherDropY[12];

// =========================================================================
// DRIVER I2C SOFTWARE ISOLATO PER GY-521 (GPIO 7 = SDA, GPIO 10 = SCL)
// =========================================================================
inline void swSdaHigh() { pinMode(MPU_SDA, INPUT_PULLUP); }
inline void swSdaLow()  { pinMode(MPU_SDA, OUTPUT); digitalWrite(MPU_SDA, LOW); }
inline void swSclHigh() { pinMode(MPU_SCL, INPUT_PULLUP); }
inline void swSclLow()  { pinMode(MPU_SCL, OUTPUT); digitalWrite(MPU_SCL, LOW); }

void swI2CInit() {
  swSdaHigh();
  swSclHigh();
  delayMicroseconds(10);
}

void swI2CStart() {
  swSdaHigh(); swSclHigh(); delayMicroseconds(5);
  swSdaLow();  delayMicroseconds(5);
  swSclLow();  delayMicroseconds(5);
}

void swI2CStop() {
  swSdaLow();  delayMicroseconds(5);
  swSclHigh(); delayMicroseconds(5);
  swSdaHigh(); delayMicroseconds(5);
}

bool swI2CWriteByte(uint8_t data) {
  for (uint8_t i = 0; i < 8; i++) {
    if (data & 0x80) swSdaHigh(); else swSdaLow();
    delayMicroseconds(4);
    swSclHigh(); delayMicroseconds(5);
    swSclLow();  delayMicroseconds(4);
    data <<= 1;
  }
  swSdaHigh();
  delayMicroseconds(4);
  swSclHigh(); delayMicroseconds(5);
  bool ack = (digitalRead(MPU_SDA) == LOW);
  swSclLow();  delayMicroseconds(4);
  return ack;
}

uint8_t swI2CReadByte(bool sendAck) {
  uint8_t data = 0;
  swSdaHigh();
  for (uint8_t i = 0; i < 8; i++) {
    data <<= 1;
    swSclHigh(); delayMicroseconds(5);
    if (digitalRead(MPU_SDA)) data |= 1;
    swSclLow();  delayMicroseconds(4);
  }
  if (sendAck) swSdaLow(); else swSdaHigh();
  delayMicroseconds(4);
  swSclHigh(); delayMicroseconds(5);
  swSclLow();  delayMicroseconds(4);
  swSdaHigh();
  return data;
}

bool mpuWriteReg(uint8_t reg, uint8_t val) {
  swI2CStart();
  if (!swI2CWriteByte((MPU_ADDR << 1) | 0)) { swI2CStop(); return false; }
  swI2CWriteByte(reg);
  swI2CWriteByte(val);
  swI2CStop();
  return true;
}

bool mpuReadAccelGyro(float &ax, float &ay, float &az, float &gx, float &gy, float &gz) {
  swI2CStart();
  if (!swI2CWriteByte((MPU_ADDR << 1) | 0)) { swI2CStop(); return false; }
  swI2CWriteByte(0x3B);
  swI2CStart();
  if (!swI2CWriteByte((MPU_ADDR << 1) | 1)) { swI2CStop(); return false; }

  int16_t rawAx = (swI2CReadByte(true) << 8) | swI2CReadByte(true);
  int16_t rawAy = (swI2CReadByte(true) << 8) | swI2CReadByte(true);
  int16_t rawAz = (swI2CReadByte(true) << 8) | swI2CReadByte(true);
  // 2 byte temperatura (saltati)
  swI2CReadByte(true);
  swI2CReadByte(true);
  int16_t rawGx = (swI2CReadByte(true) << 8) | swI2CReadByte(true);
  int16_t rawGy = (swI2CReadByte(true) << 8) | swI2CReadByte(true);
  int16_t rawGz = (swI2CReadByte(true) << 8) | swI2CReadByte(false);
  swI2CStop();

  ax = (rawAx / 8192.0f) * 9.81f;
  ay = (rawAy / 8192.0f) * 9.81f;
  az = (rawAz / 8192.0f) * 9.81f;
  gx = rawGx / 65.5f; // °/s (±500 °/s)
  gy = rawGy / 65.5f;
  gz = rawGz / 65.5f;
  return true;
}

bool initMPUIsolated() {
  swI2CInit();
  swI2CStart();
  if (!swI2CWriteByte((MPU_ADDR << 1) | 0)) { swI2CStop(); return false; }
  swI2CWriteByte(0x75);
  swI2CStart();
  if (!swI2CWriteByte((MPU_ADDR << 1) | 1)) { swI2CStop(); return false; }
  uint8_t who = swI2CReadByte(false);
  swI2CStop();

  if (who != 0x68 && who != 0x70 && who != 0x72) return false;

  mpuWriteReg(0x6B, 0x00);
  delay(20);
  mpuWriteReg(0x1C, 0x08); // Accel ±4g (8192 LSB/g)
  mpuWriteReg(0x1B, 0x08); // Gyro ±500 °/s (65.5 LSB/(°/s))
  mpuWriteReg(0x1A, 0x03); // DLPF ~44 Hz (bassa latenza per 100 Hz)
  return true;
}

// =========================================================================
// MOTORE AUDIO SINTETICO I2S (MAX98357A) CON DSP INTERO 32-BIT,
// JUKEBOX 4 VOCI, THEREMIN 6-DOF & PIANO WEB
// =========================================================================
enum AudioMode : uint8_t {
  AMODE_SFX      = 0,
  AMODE_JUKEBOX  = 1,
  AMODE_THEREMIN = 2,
  AMODE_WAV      = 3
};

// --- Audio WAV Personalizzato su Flash 1 MB (LittleFS) + Effetto Voce Chipmunk / Elio / Robot ---
bool littleFsReady = false;
volatile bool wavPlaying = false;
volatile bool wavStopReq = false;
volatile bool wavStartReq = false;
volatile bool wavLoopMode = false;
volatile uint16_t wavPitchQ8 = 389;      // Q8 pitch (256=1.00x Norm, 389=1.52x Chipm, 486=1.90x Elio, 179=0.70x Vader)
volatile uint8_t wavFxMode = 1;          // 0=Normale, 1=Chipmunk, 2=Super Elio, 3=Darth Vader, 4=Robot Ring-Mod
int savedWavFx = 1;                      // Salvato su Preferences ("wav_fx"), usato anche dalla Sveglia WAV
char wavPendingPath[40] = "";
char wavDisplayTitle[22] = "";
String alarmWavFile = "";                // Salvato su Preferences ("alarm_wav")
void stopWavAndWait();
static inline int wavFxPitchPct(uint8_t fx) {
  switch (fx) {
    case 0: return 100; // Normale 1.00x
    case 1: return 152; // Chipmunk / Alvin 1.52x
    case 2: return 190; // Super Elio 1.90x
    case 3: return 70;  // Darth Vader 0.70x + casco eco
    case 4: return 100; // Robot / Dalek 1.00x + Ring-Mod 55 Hz
    default: return 100;
  }
}
static inline const char* wavFxShortLabel(uint8_t fx) {
  switch (fx) {
    case 0: return "NORM";
    case 1: return "CHIPM";
    case 2: return "ELIO";
    case 3: return "VADER";
    case 4: return "ROBOT";
    default: return "NORM";
  }
}
bool startWavClip(const String &fileName, int fxMode, bool isAlarm = false);

volatile enum AudioMode activeAudioMode = AMODE_SFX;
volatile enum SoundEffect activeSound = SND_NONE;
volatile enum SoundEffect pendingSoundType = SND_NONE;
volatile uint16_t pendingSoundDurMs = 0;
volatile bool hasPendingSound = false;
volatile bool audioReady = false;
volatile bool cachedNightAudio = false;
volatile uint8_t audioVizLevel = 0;     // Ampiezza live 0..100 per equalizzatore & Theremin
volatile uint8_t audioVizBands[7] = {0, 0, 0, 0, 0, 0, 0};
volatile float synthNoteHz = 523.25f;   // Frequenza nota singola per Mini Tastiera Web
TaskHandle_t audioTaskHandle = NULL;
portMUX_TYPE audioStudioMux = portMUX_INITIALIZER_UNLOCKED;

// --- Impostazioni Carillon Orario & Sveglia Classic Mac ---
bool hourlyChimeEnabled = true;         // Salvato su Preferences ("chime_en")
int lastChimeHour = -1;

bool alarmEnabled = false;              // Salvato su Preferences ("alarm_en")
int alarmTimeMin = 7 * 60 + 30;         // Salvato su Preferences ("alarm_min") - default 07:30
int alarmSoundMode = 0;                 // 0=Sveglia Mac, 1=Popcorn 8B, 2=Marcia Imp., 3=Super Mario, 4=Tetris 8B, 5=Carillon Dolce
bool alarmRepeatDaily = true;           // Salvato su Preferences ("alarm_rep")
bool alarmRinging = false;
bool alarmSnoozeActive = false;
unsigned long alarmSnoozeEndMs = 0;
unsigned long alarmStartMs = 0;
unsigned long alarmLastSoundMs = 0;
int lastAlarmDay = -1;
const unsigned long ALARM_SNOOZE_MS = 5UL * 60UL * 1000UL; // 5 minuti di snooze
const unsigned long ALARM_MAX_RING_MS = 3UL * 60UL * 1000UL; // Failsafe 3 min

void triggerAlarmRing(bool isTest = false);
void snoozeAlarm();
void stopAlarm();

// --- Jukebox Chiptune Polifonico 4 Voci (8 Voci 4+4 in Concerto 2x Stereo!) ---
struct JukeboxTrack {
  const char *title;
  uint16_t bpm;
  uint8_t steps;
  uint8_t loops;
  uint8_t holidayId;   // 0=Classico sempre visibile, 1..9=Festivita dedicata!
  const uint8_t *lead; // MIDI 48..96, 0=pausa, 255=tieni nota
  const uint8_t *harm;
  const uint8_t *bass;
  const uint8_t *drum; // 0=none, 1=Kick, 2=Snare, 3=HiHat, 4=Kick+Hat
};

// LUT MIDI 48 (C3) .. 96 (C7) per zero powf() nel loop audio
static const float MIDI_HZ_TABLE[49] = {
  130.81f, 138.59f, 146.83f, 155.56f, 164.81f, 174.61f, 185.00f, 196.00f, 207.65f, 220.00f, 233.08f, 246.94f,
  261.63f, 277.18f, 293.66f, 311.13f, 329.63f, 349.23f, 369.99f, 392.00f, 415.30f, 440.00f, 466.16f, 493.88f,
  523.25f, 554.37f, 587.33f, 622.25f, 659.25f, 698.46f, 739.99f, 783.99f, 830.61f, 880.00f, 932.33f, 987.77f,
  1046.50f,1108.73f,1174.66f,1244.51f,1318.51f,1396.91f,1479.98f,1567.98f,1661.22f,1760.00f,1864.66f,1975.53f,
  2093.00f
};

static inline float midiToHzFast(uint8_t note) {
  if (note < 48 || note > 96) return 0.0f;
  return MIDI_HZ_TABLE[note - 48];
}

// 0. Marcia Imperiale (Star Wars — John Williams, Sol minore, 4/4, 64 step da 1/16, ritmo puntato 3:1 esatto!)
static const uint8_t JB0_L[64] = {
  67,255,255,0, 67,255,255,0, 67,255,255,0, 63,255,255,70,
  67,255,255,0, 63,255,255,70, 67,255,255,255, 255,255,0,0,
  74,255,255,0, 74,255,255,0, 74,255,255,0, 75,255,255,70,
  66,255,255,0, 63,255,255,70, 67,255,255,255, 255,255,0,0
};
static const uint8_t JB0_H[64] = {
  62,255,0,0, 62,255,0,0, 62,255,0,0, 58,255,0,62,
  62,255,0,0, 58,255,0,62, 62,255,255,255, 255,0,0,0,
  67,255,0,0, 67,255,0,0, 67,255,0,0, 67,255,0,62,
  62,255,0,0, 58,255,0,62, 62,255,255,255, 255,0,0,0
};
static const uint8_t JB0_B[64] = {
  55,255,0,0, 55,255,0,0, 55,255,0,0, 51,255,0,58,
  55,255,0,0, 51,255,0,58, 55,255,0,0, 50,255,0,0,
  55,255,0,0, 55,255,0,0, 55,255,0,0, 51,255,0,58,
  54,255,0,0, 51,255,0,58, 55,255,0,0, 50,255,0,0
};
static const uint8_t JB0_D[64] = {
  1,0,3,0, 2,0,3,0, 1,0,3,0, 2,0,0,3,
  1,0,3,0, 2,0,0,3, 1,0,2,0, 2,3,2,0,
  1,0,3,0, 2,0,3,0, 1,0,3,0, 2,0,0,3,
  1,0,3,0, 2,0,0,3, 1,0,1,0, 2,0,2,0
};

// 1. Popcorn 8-Bit (Hot Butter 1972 — Fa minore originale, 142 BPM, 64 sedicesimi con staccato Moog & sincopi esatte!)
static const uint8_t JB1_L[64] = {
  77,0,75,0, 77,0,72,0, 68,0,72,0, 65,0,0,0,
  77,0,75,0, 77,0,72,0, 68,0,72,0, 65,0,0,0,
  77,0,79,0, 80,0,77,80, 0,77,80,0, 79,0,75,79,
  0,75,79,0, 77,0,75,0, 72,0,75,0, 77,0,0,0
};
static const uint8_t JB1_H[64] = {
  0,0,0,0, 0,0,68,0, 65,0,68,0, 60,0,0,0,
  0,0,0,0, 0,0,68,0, 65,0,68,0, 60,0,0,0,
  72,0,75,0, 75,0,0,75, 0,0,75,0, 75,0,0,75,
  0,0,75,0, 72,0,70,0, 68,0,70,0, 72,0,0,0
};
static const uint8_t JB1_B[64] = {
  53,0,0,0, 60,0,0,0, 53,0,0,0, 60,0,53,0,
  53,0,0,0, 60,0,0,0, 53,0,0,0, 60,0,53,0,
  56,0,0,0, 63,0,0,0, 56,0,63,0, 51,0,0,0,
  58,0,51,0, 53,0,0,0, 51,0,58,0, 53,0,60,0
};
static const uint8_t JB1_D[64] = {
  1,0,3,0, 2,0,3,0, 1,0,3,0, 2,0,3,0,
  1,0,3,0, 2,0,3,0, 1,0,3,0, 2,0,3,0,
  1,0,3,0, 2,0,3,0, 1,0,3,0, 2,0,3,0,
  1,0,3,0, 2,0,3,0, 1,0,2,0, 1,0,2,0
};

// 2. Stranger Things (Sigla originale Netflix: arpeggio puro C-E-G-B-C5-B-G-E in sedicesimi con basso pulsante!)
static const uint8_t JB2_L[64] = {
  60,64,67,71, 72,71,67,64, 60,64,67,71, 72,71,67,64,
  60,64,67,71, 72,71,67,64, 60,64,67,71, 72,71,67,64,
  60,64,67,71, 72,71,67,64, 60,64,67,71, 72,71,67,64,
  60,64,67,71, 72,71,67,64, 60,64,67,71, 72,71,67,64
};
static const uint8_t JB2_H[64] = {
  72,255,255,255, 255,255,255,255, 76,255,255,255, 255,255,255,255,
  79,255,255,255, 255,255,255,255, 76,255,255,255, 255,255,255,255,
  72,255,255,255, 255,255,255,255, 79,255,255,255, 255,255,255,255,
  83,255,255,255, 255,255,255,255, 79,255,255,255, 255,255,255,255
};
static const uint8_t JB2_B[64] = {
  48,0,48,0, 0,0,0,0, 48,0,48,0, 0,0,0,0,
  48,0,48,0, 0,0,0,0, 48,0,50,0, 52,0,0,0,
  53,0,53,0, 0,0,0,0, 53,0,53,0, 0,0,0,0,
  55,0,55,0, 0,0,0,0, 52,0,50,0, 48,0,0,0
};
static const uint8_t JB2_D[64] = {
  1,0,1,0, 0,0,3,0, 1,0,1,0, 0,0,3,0,
  1,0,1,0, 0,0,3,0, 1,0,1,0, 2,0,3,0,
  1,0,1,0, 0,0,3,0, 1,0,1,0, 0,0,3,0,
  1,0,1,0, 2,0,3,0, 1,0,2,0, 2,0,3,0
};

// 3. Indiana Jones (Raiders March — John Williams, Do Maggiore, ritmo puntato originale, 64 step!)
static const uint8_t JB3_L[64] = {
  64,255,255,65, 67,255,72,255, 255,255,255,255, 0,0,62,255,
  255,64,65,255, 255,255,255,255, 255,255,255,255, 0,0,67,255,
  255,69,71,255, 77,255,255,255, 255,255,0,0, 0,0,69,255,
  255,71,72,255, 255,0,74,255, 255,0,76,255, 255,255,255,0
};
static const uint8_t JB3_H[64] = {
  60,255,0,62, 64,255,67,255, 255,255,255,0, 0,0,57,255,
  0,60,62,255, 255,255,255,255, 255,0,0,0, 0,0,62,255,
  0,65,67,255, 71,255,255,255, 255,0,0,0, 0,0,65,255,
  0,67,67,255, 0,0,71,255, 0,0,72,255, 255,255,0,0
};
static const uint8_t JB3_B[64] = {
  48,0,0,0, 55,0,48,0, 55,0,48,0, 55,0,50,0,
  53,0,53,0, 57,0,53,0, 57,0,53,0, 50,0,55,0,
  55,0,59,0, 55,0,59,0, 55,0,50,0, 55,0,53,0,
  53,0,48,0, 55,0,55,0, 59,0,48,0, 55,0,48,0
};
static const uint8_t JB3_D[64] = {
  1,0,3,0, 2,0,3,0, 1,0,3,0, 2,0,3,0,
  1,0,3,0, 2,0,3,0, 1,0,3,0, 2,3,2,0,
  1,0,3,0, 2,0,3,0, 1,0,3,0, 2,0,3,0,
  1,0,3,0, 2,0,3,0, 1,0,2,0, 1,2,1,0
};

// 4. Super Mario Bros (Overworld Theme originale — Koji Kondo, Do Maggiore, 64 step!)
static const uint8_t JB4_L[64] = {
  76,76,0,76, 0,72,76,0, 79,0,0,0, 67,0,0,0,
  72,0,0,67, 0,0,64,0, 0,69,0,71, 0,70,69,0,
  67,0,76,0, 79,0,81,0, 77,79,0,76, 0,72,74,71,
  72,0,0,67, 0,0,64,0, 0,69,0,71, 0,70,69,0
};
static const uint8_t JB4_H[64] = {
  66,66,0,66, 0,66,66,0, 71,0,0,0, 59,0,0,0,
  64,0,0,60, 0,0,55,0, 0,60,0,62, 0,61,60,0,
  60,0,67,0, 71,0,72,0, 69,71,0,67, 0,64,65,62,
  64,0,0,60, 0,0,55,0, 0,60,0,62, 0,61,60,0
};
static const uint8_t JB4_B[64] = {
  50,50,0,50, 0,50,50,0, 55,0,0,0, 55,0,0,0,
  55,0,0,52, 0,0,48,0, 0,53,0,55, 0,54,53,0,
  52,0,60,0, 64,0,65,0, 62,64,0,60, 0,57,59,55,
  55,0,0,52, 0,0,48,0, 0,53,0,55, 0,54,53,0
};
static const uint8_t JB4_D[64] = {
  1,3,0,2, 0,3,1,0, 2,0,3,0, 1,0,2,0,
  1,0,3,2, 0,3,1,0, 3,2,0,1, 0,3,2,0,
  1,0,3,0, 2,0,3,0, 1,3,0,2, 0,3,1,2,
  1,0,3,2, 0,3,1,0, 3,2,0,1, 0,3,2,0
};

// 5. Tetris 8-Bit (Korobeiniki — Tema A GameBoy originale, La minore, 64 step!)
static const uint8_t JB5_L[64] = {
  76,255,71,72, 74,255,72,71, 69,255,69,72, 76,255,74,72,
  71,255,255,72, 74,255,76,255, 72,255,69,255, 69,255,0,0,
  0,74,255,77, 81,255,79,77, 76,255,255,72, 76,255,74,72,
  71,255,71,72, 74,255,76,255, 72,255,69,255, 69,255,0,0
};
static const uint8_t JB5_H[64] = {
  71,255,68,69, 71,255,69,68, 64,255,64,69, 72,255,71,69,
  68,255,255,69, 71,255,71,255, 69,255,64,255, 64,255,0,0,
  0,69,255,74, 77,255,76,74, 72,255,255,69, 72,255,71,69,
  68,255,68,69, 71,255,71,255, 69,255,64,255, 64,255,0,0
};
static const uint8_t JB5_B[64] = {
  52,0,64,0, 52,0,64,0, 57,0,69,0, 57,0,69,0,
  56,0,68,0, 52,0,64,0, 57,0,69,0, 57,60,64,0,
  50,0,62,0, 50,0,62,0, 48,0,60,0, 48,0,60,0,
  52,0,64,0, 56,0,68,0, 57,0,69,0, 57,0,52,0
};
static const uint8_t JB5_D[64] = {
  1,3,2,3, 1,3,2,3, 1,3,2,3, 1,3,2,3,
  1,3,2,3, 1,3,2,3, 1,3,2,3, 1,2,2,0,
  1,3,2,3, 1,3,2,3, 1,3,2,3, 1,3,2,3,
  1,3,2,3, 1,3,2,3, 1,3,2,3, 1,2,1,0
};

// 6. Jingle Bells 8-Bit (Natale originale in Do Maggiore, 64 step con C5 puntata!)
static const uint8_t JB6_L[64] = {
  76,0,76,0, 76,255,0,0, 76,0,76,0, 76,255,0,0,
  76,0,79,0, 72,255,255,74, 76,255,255,255, 255,255,0,0,
  77,0,77,0, 77,255,0,77, 77,0,76,0, 76,0,76,76,
  76,0,74,0, 74,0,76,0, 74,255,255,0, 79,255,255,0
};
static const uint8_t JB6_H[64] = {
  72,0,72,0, 72,255,0,0, 72,0,72,0, 72,255,0,0,
  72,0,72,0, 67,255,255,71, 72,255,255,255, 255,255,0,0,
  72,0,72,0, 72,255,0,72, 72,0,72,0, 72,0,72,72,
  71,0,71,0, 71,0,71,0, 71,255,255,0, 74,255,255,0
};
static const uint8_t JB6_B[64] = {
  48,0,0,0, 55,0,0,0, 48,0,0,0, 55,0,0,0,
  48,0,55,0, 48,0,55,0, 48,0,52,0, 55,0,0,0,
  53,0,0,0, 57,0,0,0, 48,0,0,0, 55,0,0,0,
  50,0,0,0, 55,0,0,0, 55,0,50,0, 55,0,0,0
};
static const uint8_t JB6_D[64] = {
  1,0,3,0, 2,0,3,0, 1,0,3,0, 2,0,3,0,
  1,0,3,0, 2,0,3,0, 1,0,2,0, 2,3,3,0,
  1,0,3,0, 2,0,3,0, 1,0,3,0, 2,0,3,3,
  1,0,3,0, 2,0,3,0, 1,0,2,0, 1,2,2,0
};

// 7. Tanti Auguri 8-Bit (Happy Birthday originale in Do Maggiore 3/4, 64 step esatti!)
static const uint8_t JB7_L[64] = {
  67,0,67,69, 255,0,67,255, 0,72,255,0, 71,255,255,0,
  67,0,67,69, 255,0,67,255, 0,74,255,0, 72,255,255,0,
  67,0,67,79, 255,0,76,255, 0,72,255,0, 71,255,69,255,
  77,0,77,76, 255,0,72,255, 0,74,255,0, 72,255,255,0
};
static const uint8_t JB7_H[64] = {
  60,0,60,64, 255,0,64,255, 0,67,255,0, 67,255,255,0,
  62,0,62,65, 255,0,65,255, 0,67,255,0, 64,255,255,0,
  60,0,60,72, 255,0,72,255, 0,67,255,0, 65,255,64,255,
  72,0,72,72, 255,0,67,255, 0,67,255,0, 64,255,255,0
};
static const uint8_t JB7_B[64] = {
  48,0,0,52, 0,0,55,0, 0,48,0,0, 55,0,59,0,
  55,0,0,59, 0,0,55,0, 0,50,0,0, 48,0,52,0,
  48,0,0,52, 0,0,55,0, 0,53,0,0, 57,0,53,0,
  53,0,0,48, 0,0,55,0, 0,55,0,0, 48,0,55,0
};
static const uint8_t JB7_D[64] = {
  1,0,3,2, 0,3,1,0, 3,2,0,3, 1,0,2,0,
  1,0,3,2, 0,3,1,0, 3,2,0,3, 1,0,2,0,
  1,0,3,2, 0,3,1,0, 3,2,0,3, 1,0,2,3,
  1,0,3,2, 0,3,1,0, 3,2,0,3, 1,2,1,0
};

// 8. We Wish You a Merry Christmas 8-Bit (Do Maggiore, 64 step!)
static const uint8_t JB8_L[64] = {
  67,0, 72,0,72,74, 72,71, 69,0,69,0, 69,0, 74,0,
  74,76, 74,72, 71,0,67,0, 67,0, 76,0,76,77, 76,74,
  72,0,69,0, 67,67, 69,0,74,0, 71,0, 72,255,255,0,
  67,0, 72,0,72,0, 72,0, 71,255,0,71, 72,255,255,0
};
static const uint8_t JB8_H[64] = {
  64,0, 67,0,67,69, 67,67, 65,0,65,0, 65,0, 69,0,
  69,72, 69,67, 67,0,62,0, 62,0, 72,0,72,72, 72,69,
  67,0,65,0, 62,62, 65,0,69,0, 67,0, 67,255,255,0,
  64,0, 67,0,67,0, 67,0, 67,255,0,67, 67,255,255,0
};
static const uint8_t JB8_B[64] = {
  48,0, 48,0,0,0, 52,0, 53,0,53,0, 53,0, 50,0,
  50,0, 54,0, 55,0,55,0, 55,0, 48,0,0,0, 52,0,
  53,0,53,0, 55,0, 53,0,50,0, 55,0, 48,0,55,0,
  48,0, 48,0,52,0, 55,0, 55,0,50,0, 48,0,55,0
};
static const uint8_t JB8_D[64] = {
  3,0, 1,0,3,0, 2,0, 1,0,3,0, 3,0, 1,0,
  3,0, 2,0, 1,0,3,0, 3,0, 1,0,3,0, 2,0,
  1,0,3,0, 3,3, 1,0,2,0, 2,0, 1,3,3,0,
  3,0, 1,0,3,0, 2,0, 1,0,3,2, 1,3,3,0
};

// 9. Astro del Ciel / Silent Night 8-Bit (Carillon dolce in Do Maggiore, 64 step!)
static const uint8_t JB9_L[64] = {
  67,255,255,69, 67,255,64,255, 255,255,0,0, 67,255,255,69,
  67,255,64,255, 255,255,0,0, 74,255,255,0, 74,255,71,255,
  255,255,0,0, 72,255,255,0, 72,255,67,255, 255,255,0,0,
  69,255,69,0, 72,255,71,69, 67,255,69,67, 64,255,255,0
};
static const uint8_t JB9_H[64] = {
  64,255,255,65, 64,255,60,255, 255,255,0,0, 64,255,255,65,
  64,255,60,255, 255,255,0,0, 71,255,255,0, 71,255,67,255,
  255,255,0,0, 67,255,255,0, 67,255,64,255, 255,255,0,0,
  65,255,65,0, 69,255,67,65, 64,255,65,64, 60,255,255,0
};
static const uint8_t JB9_B[64] = {
  48,0,0,52, 55,0,48,0, 0,0,0,0, 48,0,0,52,
  55,0,48,0, 0,0,0,0, 55,0,0,0, 50,0,55,0,
  0,0,0,0, 48,0,0,0, 52,0,48,0, 0,0,0,0,
  53,0,57,0, 53,0,53,0, 48,0,52,0, 48,0,0,0
};
static const uint8_t JB9_D[64] = {
  3,0,0,0, 0,0,3,0, 0,0,0,0, 3,0,0,0,
  0,0,3,0, 0,0,0,0, 3,0,0,0, 0,0,3,0,
  0,0,0,0, 3,0,0,0, 0,0,3,0, 0,0,0,0,
  3,0,0,0, 3,0,0,0, 3,0,0,0, 3,0,0,0
};

// 10. Deck the Halls 8-Bit (Do Maggiore allegro fa-la-la-la-la, 64 step!)
static const uint8_t JB10_L[64] = {
  79,255,0,77, 76,0,74,0, 72,0,74,0, 76,0,72,0,
  74,76,77,74, 76,255,0,74, 72,0,71,0, 72,255,0,0,
  79,255,0,77, 76,0,74,0, 72,0,74,0, 76,0,72,0,
  74,76,77,74, 76,255,0,74, 72,0,71,0, 72,255,255,0
};
static const uint8_t JB10_H[64] = {
  76,255,0,74, 72,0,71,0, 67,0,71,0, 72,0,67,0,
  71,72,74,71, 72,255,0,71, 67,0,67,0, 67,255,0,0,
  76,255,0,74, 72,0,71,0, 67,0,71,0, 72,0,67,0,
  71,72,74,71, 72,255,0,71, 67,0,67,0, 67,255,255,0
};
static const uint8_t JB10_B[64] = {
  48,0,0,0, 52,0,55,0, 48,0,55,0, 48,0,52,0,
  55,0,50,0, 48,0,55,0, 48,0,55,0, 48,0,55,0,
  48,0,0,0, 52,0,55,0, 48,0,55,0, 48,0,52,0,
  55,0,50,0, 48,0,55,0, 48,0,55,0, 48,0,55,0
};
static const uint8_t JB10_D[64] = {
  1,0,3,0, 2,0,3,0, 1,0,3,0, 2,0,3,0,
  1,3,2,3, 1,0,3,0, 2,0,3,0, 1,2,3,0,
  1,0,3,0, 2,0,3,0, 1,0,3,0, 2,0,3,0,
  1,3,2,3, 1,0,3,0, 2,0,3,0, 1,2,1,0
};

#define JUKEBOX_COUNT 33
static const JukeboxTrack jukeboxTracks[JUKEBOX_COUNT] = {
  // 0..5: Classici Sempre Visibili (holidayId = 0)
  {"MARCIA IMPERIALE", 204, 64, 2, 0, JB0_L,  JB0_H,  JB0_B,  JB0_D},
  {"POPCORN 8-BIT",    284, 64, 3, 0, JB1_L,  JB1_H,  JB1_B,  JB1_D},
  {"STRANGER THINGS",  172, 64, 2, 0, JB2_L,  JB2_H,  JB2_B,  JB2_D},
  {"INDIANA JONES",    248, 64, 2, 0, JB3_L,  JB3_H,  JB3_B,  JB3_D},
  {"SUPER MARIO 8B",   196, 64, 2, 0, JB4_L,  JB4_H,  JB4_B,  JB4_D},
  {"TETRIS 8-BIT",     152, 64, 2, 0, JB5_L,  JB5_H,  JB5_B,  JB5_D},
  // 6, 8, 9, 10: Natale (holidayId = 9, 1-31 Dic) — 7: Mac 1984 / Compleanno (holidayId = 3)
  {"JINGLE BELLS 8B",  236, 64, 3, 9, JB6_L,  JB6_H,  JB6_B,  JB6_D},
  {"TANTI AUGURI 8B",  176, 64, 2, 3, JB7_L,  JB7_H,  JB7_B,  JB7_D},
  {"WE WISH YOU XMAS", 216, 64, 3, 9, JB8_L,  JB8_H,  JB8_B,  JB8_D},
  {"ASTRO DEL CIEL",   138, 64, 2, 9, JB9_L,  JB9_H,  JB9_B,  JB9_D},
  {"DECK THE HALLS",   232, 64, 3, 9, JB10_L, JB10_H, JB10_B, JB10_D},
  // 11..13: Capodanno (holidayId = 1, 1-3 Gen)
  {"AULD LANG SYNE",   164, 64, 2, 1, JB11_L, JB11_H, JB11_B, JB11_D},
  {"RADETZKY MARCH",   244, 64, 3, 1, JB12_L, JB12_H, JB12_B, JB12_D},
  {"FINAL COUNTDOWN",  236, 64, 2, 1, JB13_L, JB13_H, JB13_B, JB13_D},
  // 14..15: Befana / Epifania (holidayId = 2, 4-6 Gen)
  {"LA BEFANA VIEN",   216, 64, 3, 2, JB14_L, JB14_H, JB14_B, JB14_D},
  {"SCOPA MAGICA 8B",  240, 64, 3, 2, JB15_L, JB15_H, JB15_B, JB15_D},
  // 16..17: Compleanno Mac 1984 (holidayId = 3, 24 Gen — con 7 Tanti Auguri)
  {"CHARIOTS OF MAC",  172, 64, 2, 3, JB16_L, JB16_H, JB16_B, JB16_D},
  {"MAC 1984 RAGTIME", 224, 64, 3, 3, JB17_L, JB17_H, JB17_B, JB17_D},
  // 18..20: San Valentino (holidayId = 4, 12-15 Feb)
  {"VALZER D'AMORE",   168, 64, 2, 4, JB18_L, JB18_H, JB18_B, JB18_D},
  {"BALLATA DOLCE",    148, 64, 2, 4, JB19_L, JB19_H, JB19_B, JB19_D},
  {"PER ELISA 8-BIT",  196, 64, 2, 4, JB20_L, JB20_H, JB20_B, JB20_D},
  // 21..23: Carnevale (holidayId = 5, auto da Pasqua)
  {"MARCIA DEL CIRCO", 252, 64, 3, 5, JB21_L, JB21_H, JB21_B, JB21_D},
  {"TARANTELLA 8-BIT", 268, 64, 3, 5, JB22_L, JB22_H, JB22_B, JB22_D},
  {"SAMBA CARNEVALE",  248, 64, 3, 5, JB23_L, JB23_H, JB23_B, JB23_D},
  // 24..26: Pasqua & Primavera (holidayId = 6, auto da Pasqua)
  {"INNO ALLA GIOIA",  192, 64, 2, 6, JB24_L, JB24_H, JB24_B, JB24_D},
  {"PRIMAVERA 8-BIT",  212, 64, 2, 6, JB25_L, JB25_H, JB25_B, JB25_D},
  {"CAMPANE PASQUA",   188, 64, 2, 6, JB26_L, JB26_H, JB26_B, JB26_D},
  // 27..29: Ferragosto / Estate (holidayId = 7, 10-16 Ago)
  {"CALYPSO BEACH",    228, 64, 3, 7, JB27_L, JB27_H, JB27_B, JB27_D},
  {"SURF ROCK 8-BIT",  260, 64, 3, 7, JB28_L, JB28_H, JB28_B, JB28_D},
  {"FIESTA TROPICA",   232, 64, 3, 7, JB29_L, JB29_H, JB29_B, JB29_D},
  // 30..32: Halloween (holidayId = 8, 25-31 Ott)
  {"TOCCATA RE MIN",   184, 64, 2, 8, JB30_L, JB30_H, JB30_B, JB30_D},
  {"GHOSTBUSTERS 8B",  232, 64, 3, 8, JB31_L, JB31_H, JB31_B, JB31_D},
  {"MARCIA SPETTRALE", 168, 64, 2, 8, JB32_L, JB32_H, JB32_B, JB32_D}
};

volatile int8_t jukeboxPendingId = -1;
volatile uint8_t jukeboxPendingRole = 0; // 0=Solo (4 voci), 1=Orchestra SOLISTA (4 voci), 2=Orchestra BAND (4 voci)
volatile uint8_t jukeboxActiveRole = 0;
volatile bool jukeboxStopReq = false;
volatile bool jukeboxPlaying = false;
int8_t jukeboxCurrentId = 0;

// --- Jukebox Automatico Periodico (es. ogni 20 min, configurabile da Web Dashboard) ---
bool jukeboxAutoEnabled = true;          // Salvato su Preferences ("jb_auto_en")
int jukeboxAutoMins = 20;                // Salvato su Preferences ("jb_auto_min") - 1..180 min
unsigned long lastAutoJukeboxTime = 0;
int8_t lastAutoJukeboxTrack = -1;

// --- Theremin 6-DOF (controllato live dal Giroscopio/Inclinazione) ---
static const float THEREMIN_SCALE_HZ[10] = {
  261.63f, 293.66f, 329.63f, 392.00f, 440.00f, // C4, D4, E4, G4, A4
  523.25f, 587.33f, 659.25f, 783.99f, 880.00f  // C5, D5, E5, G5, A5
};
static const char* const THEREMIN_NOTE_NAMES[10] = {
  "DO 4", "RE 4", "MI 4", "SOL 4", "LA 4",
  "DO 5", "RE 5", "MI 5", "SOL 5", "LA 5"
};
volatile bool thereminActive = false;
volatile bool thereminMuted = false;
volatile float thereminTargetHz = 523.25f;
volatile float thereminVibDepth = 0.015f;
volatile float thereminBright = 0.45f;
volatile int8_t thereminNoteIdx = 5;

void stopAudioStudio();
void startJukeboxSong(int8_t trackId, uint8_t role = 0);
int8_t pickSeasonalJukeboxTrack(int8_t avoidId = -1);
int8_t nextSeasonalJukeboxTrack(int8_t curId, int dir);
void playWebSynthNote(float hz, uint16_t durMs);
void enterThereminMode();
void exitThereminMode();

static int16_t sinTable[256]; // Lookup table seno 512 B: ~50x più veloce di sinf() su ESP32-C3 (no FPU!)

static inline float fastSinTurns(float turns) {
  return sinTable[((int32_t)(turns * 256.0f)) & 255] * (1.0f / 32767.0f);
}

static inline float fastFracPos(float x) {
  return x - (float)((int32_t)x);
}

static inline float audioFastNoise(uint32_t &s) {
  s ^= s << 13;
  s ^= s >> 17;
  s ^= s << 5;
  return ((int32_t)(s & 0xFFFF) - 32768) * (1.0f / 32768.0f);
}

static inline bool isHolidayJingleActive() {
  return (activeSound >= SND_XMAS_JINGLE && activeSound <= SND_HOL_HALLOWEEN);
}

void triggerSound(enum SoundEffect snd, uint16_t durationMs) {
  if (!audioReady || savedVolume <= 0) return;
  unsigned long now = millis();
  bool isInteractive = (now - lastInteractionTime <= 4500UL) || alarmRinging ||
                       isAnyInteractiveGameMood(currentMood) ||
                       (snd == SND_NOTIFY_PING || snd == SND_NOTIFY_RING ||
                        snd == SND_POMODORO_DONE || snd == SND_BONK ||
                        snd == SND_HOURLY_CHIME || snd == SND_SYNTH_NOTE ||
                        snd == SND_LEVEL_UP ||
                        (snd >= SND_XMAS_JINGLE && snd <= SND_HOL_HALLOWEEN));

  // Non interrompere Jukebox, WAV, Theremin o Jingle Festività con suoni autonomi di sottofondo
  if (!isInteractive && (jukeboxPlaying || wavPlaying || thereminActive || isHolidayJingleActive())) {
    return;
  }
  if (thereminActive && snd != SND_SYNTH_NOTE) {
    return;
  }

  // In modalità notte silenzia tutti i suoni autonomi (lascia solo interazioni immediate)
  if (nightModeEnabled && cachedNightAudio && !isInteractive) {
    return;
  }

  // I suoni autonomi suonano SOLO nella finestra sonora della gag schedulata o delle mini-storie logorroiche!
  if (!isInteractive) {
    if (talkLevel == 0 || amsPlaying || !allowAutoSoundWindow) return;
  }

  // Interrompe eventuale jukebox/wav/voce solo se arriva una notifica o nota piano interattiva
  if ((jukeboxPlaying || wavPlaying) && (snd == SND_NOTIFY_PING || snd == SND_NOTIFY_RING || snd == SND_BONK || snd == SND_SYNTH_NOTE)) {
    jukeboxStopReq = true;
    wavStopReq = true;
  }

  pendingSoundType = snd;
  pendingSoundDurMs = durationMs;
  activeSound = snd;
  hasPendingSound = true;
  if (audioTaskHandle != NULL) {
    xTaskNotifyGive(audioTaskHandle);
  }
}

void stopAudioStudio() {
  portENTER_CRITICAL(&audioStudioMux);
  jukeboxStopReq = true;
  jukeboxPendingId = -1;
  jukeboxPlaying = false;
  wavStopReq = true;
  wavStartReq = false;
  thereminActive = false;
  activeAudioMode = AMODE_SFX;
  portEXIT_CRITICAL(&audioStudioMux);
  if (audioTaskHandle != NULL) xTaskNotifyGive(audioTaskHandle);
}

void stopWavAndWait() {
  if (!wavPlaying && !wavStartReq) return;
  portENTER_CRITICAL(&audioStudioMux);
  wavStopReq = true;
  wavStartReq = false;
  portEXIT_CRITICAL(&audioStudioMux);
  if (audioTaskHandle != NULL) xTaskNotifyGive(audioTaskHandle);
  unsigned long t0 = millis();
  while (wavPlaying && (millis() - t0 < 200UL)) {
    delay(5);
  }
}

static String sanitizeWavFileName(const String &raw) {
  String s = raw;
  int slash = s.lastIndexOf('/');
  if (slash >= 0) s = s.substring(slash + 1);
  int bslash = s.lastIndexOf('\\');
  if (bslash >= 0) s = s.substring(bslash + 1);
  int dot = s.lastIndexOf('.');
  if (dot > 0) s = s.substring(0, dot);
  s.toLowerCase();
  String clean;
  for (unsigned int i = 0; i < s.length() && clean.length() < 16; i++) {
    char c = s.charAt(i);
    if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '-') clean += c;
    else if (c == ' ') clean += '_';
  }
  if (clean.length() == 0) clean = "clip";
  return clean + ".wav";
}

bool startWavClip(const String &fileName, int fxMode, bool isAlarm) {
  if (!audioReady || !littleFsReady || savedVolume <= 0) return false;
  String safe = sanitizeWavFileName(fileName);
  String fullPath = "/wav/" + safe;
  if (!LittleFS.exists(fullPath)) return false;

  stopWavAndWait();
  size_t clipBytes = 0;
  File szF = LittleFS.open(fullPath, "r");
  if (szF) { clipBytes = szF.size(); szF.close(); }
  uint8_t fx = (uint8_t)constrain(fxMode, 0, 4);
  int pClamped = wavFxPitchPct(fx);
  uint16_t pQ8 = (uint16_t)((pClamped * 256L) / 100L);
  unsigned long estMs = (clipBytes > 44) ? (((unsigned long)(clipBytes - 44) * 1000UL) / 16000UL) : 2000UL;
  estMs = (estMs * 100UL) / (unsigned long)pClamped + 500UL;
  estMs = constrain(estMs, 1200UL, 65000UL);

  String disp = safe;
  int dot = disp.lastIndexOf('.');
  if (dot > 0) disp = disp.substring(0, dot);
  disp.toUpperCase();
  if (disp.length() > 11) disp = disp.substring(0, 11);
  disp += " [";
  disp += wavFxShortLabel(fx);
  disp += "]";

  portENTER_CRITICAL(&audioStudioMux);
  thereminActive = false;
  jukeboxStopReq = true;
  jukeboxPendingId = -1;
  jukeboxPlaying = false;
  strncpy(wavPendingPath, fullPath.c_str(), sizeof(wavPendingPath) - 1);
  wavPendingPath[sizeof(wavPendingPath) - 1] = '\0';
  strncpy(wavDisplayTitle, disp.c_str(), sizeof(wavDisplayTitle) - 1);
  wavDisplayTitle[sizeof(wavDisplayTitle) - 1] = '\0';
  wavFxMode = fx;
  wavPitchQ8 = pQ8;
  wavLoopMode = isAlarm;
  wavStopReq = false;
  wavStartReq = true;
  wavPlaying = true;
  portEXIT_CRITICAL(&audioStudioMux);
  if (audioTaskHandle != NULL) xTaskNotifyGive(audioTaskHandle);

  if (!isAlarm) {
    unsigned long now = millis();
    lastInteractionTime = now;
    lastGagTime = now;
    storyLen = 0;
    storyIdx = 0;
    storyStepVoicePending = false;
    if (oledIsOff) setOledPower(true);
    display.invertDisplay(false);
    currentMood = MOOD_MUSIC;
    nextMood = MOOD_MUSIC;
    isTransitioning = false;
    isBlinking = false;
    lidClose = 0.0f;
    targetLidClose = 0.0f;
    targetEyeW = 34;
    targetEyeH = 34;
    stateStartTime = now;
    stateDuration = estMs;
  }
  return true;
}

static String findFirstSavedWav() {
  if (!littleFsReady) return "";
  File dir = LittleFS.open("/wav");
  if (!dir || !dir.isDirectory()) return "";
  File f = dir.openNextFile();
  while (f) {
    if (!f.isDirectory()) {
      String nm = String(f.name());
      int sl = nm.lastIndexOf('/');
      if (sl >= 0) nm = nm.substring(sl + 1);
      f.close();
      dir.close();
      return nm;
    }
    f.close();
    f = dir.openNextFile();
  }
  dir.close();
  return "";
}

void playWebSynthNote(float hz, uint16_t durMs) {
  if (!audioReady || savedVolume <= 0) return;
  synthNoteHz = constrain(hz, 120.0f, 2200.0f);
  lastInteractionTime = millis();
  if (oledIsOff) setOledPower(true);
  triggerSound(SND_SYNTH_NOTE, constrain(durMs, 90, 1200));
}

int8_t pickSeasonalJukeboxTrack(int8_t avoidId) {
  uint8_t hol = getActiveHoliday();
  int8_t pool[24];
  int cnt = 0;
  for (int8_t i = 0; i < JUKEBOX_COUNT && cnt < 22; i++) {
    uint8_t h = jukeboxTracks[i].holidayId;
    if (h == 0) {
      pool[cnt++] = i;
    } else if (hol > 0 && h == hol) {
      // Doppia probabilità ai brani della festività attiva!
      pool[cnt++] = i;
      if (cnt < 24) pool[cnt++] = i;
    }
  }
  if (cnt <= 0) return 0;
  int8_t pick = pool[esp_random() % (uint32_t)cnt];
  if (pick == avoidId && cnt > 1) {
    for (int tries = 0; tries < 5 && pick == avoidId; tries++) {
      pick = pool[esp_random() % (uint32_t)cnt];
    }
  }
  return pick;
}

int8_t nextSeasonalJukeboxTrack(int8_t curId, int dir) {
  uint8_t hol = getActiveHoliday();
  int step = (dir >= 0) ? 1 : -1;
  int idx = curId;
  for (int k = 0; k < JUKEBOX_COUNT; k++) {
    idx = (idx + step + JUKEBOX_COUNT) % JUKEBOX_COUNT;
    uint8_t h = jukeboxTracks[idx].holidayId;
    if (h == 0 || (hol > 0 && h == hol)) return (int8_t)idx;
  }
  return 0;
}

void startJukeboxSong(int8_t trackId, uint8_t role) {
  if (!audioReady || savedVolume <= 0) return;
  trackId = (trackId < 0) ? pickSeasonalJukeboxTrack(jukeboxCurrentId) : (int8_t)constrain((int)trackId, 0, JUKEBOX_COUNT - 1);
  uint8_t clampedRole = (role <= 2) ? role : 0;
  jukeboxCurrentId = trackId;
  jukeboxActiveRole = clampedRole;
  lastAutoJukeboxTime = millis();
  portENTER_CRITICAL(&audioStudioMux);
  thereminActive = false;
  jukeboxStopReq = false;
  jukeboxPendingId = trackId;
  jukeboxPendingRole = clampedRole;
  jukeboxPlaying = true;
  portEXIT_CRITICAL(&audioStudioMux);
  if (audioTaskHandle != NULL) xTaskNotifyGive(audioTaskHandle);

  unsigned long now = millis();
  lastInteractionTime = now;
  lastGagTime = now;
  storyLen = 0;
  storyIdx = 0;
  storyStepVoicePending = false;
  if (oledIsOff) setOledPower(true);
  const JukeboxTrack &tr = jukeboxTracks[trackId];
  unsigned long stepMs = 30000UL / max<uint16_t>(60, tr.bpm);
  unsigned long totalMs = stepMs * tr.steps * tr.loops + 500UL;
  display.invertDisplay(false);
  currentMood = MOOD_MUSIC;
  nextMood = MOOD_MUSIC;
  isTransitioning = false;
  isBlinking = false;
  lidClose = 0.0f;
  targetLidClose = 0.0f;
  targetEyeW = 34;
  targetEyeH = 34;
  stateStartTime = now;
  stateDuration = totalMs;
}

void enterThereminMode() {
  unsigned long now = millis();
  lastInteractionTime = now;
  lastGagTime = now;
  storyLen = 0;
  storyIdx = 0;
  storyStepVoicePending = false;
  if (oledIsOff) setOledPower(true);
  portENTER_CRITICAL(&audioStudioMux);
  jukeboxPlaying = false;
  jukeboxPendingId = -1;
  thereminActive = true;
  thereminMuted = false;
  thereminNoteIdx = 5;
  thereminTargetHz = THEREMIN_SCALE_HZ[5];
  thereminVibDepth = 0.015f;
  thereminBright = 0.50f;
  portEXIT_CRITICAL(&audioStudioMux);
  if (audioTaskHandle != NULL) xTaskNotifyGive(audioTaskHandle);

  isPickedUp = false;
  pickupChillMode = false;
  isFallenSide = false;
  display.invertDisplay(false);
  currentMood = MOOD_THEREMIN;
  nextMood = MOOD_THEREMIN;
  isTransitioning = false;
  isBlinking = false;
  lidClose = 0.0f;
  targetLidClose = 0.0f;
  stateStartTime = now;
  stateDuration = 60000UL;
}

void exitThereminMode() {
  stopAudioStudio();
  pickupCooldownUntil = millis() + 1800UL;
  forceMood(MOOD_HAPPY);
}

static void startAlarmSoundBurst(unsigned long now) {
  alarmLastSoundMs = now;
  if (alarmSoundMode >= 1 && alarmSoundMode <= 4) {
    // Suoneria Jukebox 4 voci in loop senza cambiare currentMood (resta su MOOD_ALARM!)
    static const int8_t alarmTracks[4] = {1, 0, 4, 5}; // Popcorn, Marcia Imp., Super Mario, Tetris
    int8_t tid = alarmTracks[alarmSoundMode - 1];
    jukeboxCurrentId = tid;
    jukeboxActiveRole = 0;
    portENTER_CRITICAL(&audioStudioMux);
    thereminActive = false;
    jukeboxStopReq = false;
    jukeboxPendingId = tid;
    jukeboxPendingRole = 0;
    jukeboxPlaying = true;
    portEXIT_CRITICAL(&audioStudioMux);
    if (audioTaskHandle != NULL) xTaskNotifyGive(audioTaskHandle);
  } else if (alarmSoundMode == 5) {
    triggerSound(SND_HOURLY_CHIME, 1250);
  } else if (alarmSoundMode == 6) {
    String clip = alarmWavFile;
    if (clip.length() == 0 || !littleFsReady || !LittleFS.exists("/wav/" + clip)) {
      clip = findFirstSavedWav();
    }
    if (clip.length() > 0 && startWavClip(clip, savedWavFx, true)) {
      return;
    }
    triggerSound(SND_NOTIFY_RING, 1050);
  } else {
    triggerSound(SND_NOTIFY_RING, 1050);
  }
}

void triggerAlarmRing(bool isTest) {
  unsigned long now = millis();
  if (!isTest) {
    struct tm ti;
    if (getFastLocalTime(ti)) lastAlarmDay = ti.tm_yday;
    if (!alarmRepeatDaily) {
      alarmEnabled = false;
      preferences.begin("mac-pet", false);
      preferences.putBool("alarm_en", false);
      preferences.end();
    }
  }
  alarmSnoozeActive = false;
  alarmRinging = true;
  alarmStartMs = now;
  manualSleepOff = false;
  oledAutoAway = false;
  if (oledIsOff) setOledPower(true);
  lastInteractionTime = now;
  isPickedUp = false;
  pickupChillMode = false;
  isFallenSide = false;
  display.invertDisplay(false);
  currentMood = MOOD_ALARM;
  nextMood = MOOD_ALARM;
  isTransitioning = false;
  isBlinking = false;
  lidClose = 0.0f;
  targetLidClose = 0.0f;
  stateStartTime = now;
  stateDuration = ALARM_MAX_RING_MS;
  startAlarmSoundBurst(now);
}

void snoozeAlarm() {
  unsigned long now = millis();
  alarmRinging = false;
  alarmSnoozeActive = true;
  alarmSnoozeEndMs = now + ALARM_SNOOZE_MS;
  stopAudioStudio();
  lastInteractionTime = now;
  forceMood(MOOD_SLEEPY);
  triggerSound(SND_SIGH, 580);
}

void stopAlarm() {
  unsigned long now = millis();
  alarmRinging = false;
  alarmSnoozeActive = false;
  stopAudioStudio();
  lastInteractionTime = now;
  forceMood(MOOD_HAPPY);
  triggerSound(SND_VOICE_GREET, 560);
}

unsigned long getTalkIntervalMs() {
  switch (talkLevel) {
    case 1: return 90000UL; // Introverso (~90s)
    case 2: return 30000UL; // Loquace (~30s, default)
    case 3: return 15000UL; // Chiacchierone (~15s)
    case 4: return 7000UL;  // Logorroico (~7s)
    default: return 0UL;    // Silenzioso (disattivo)
  }
}

void triggerRandomChatter() {
  if (!audioReady || savedVolume <= 0) return;
  if (petHappiness < 42 && random(100) < 55) {
    SoundEffect lowPool[] = {SND_VOICE_GRUMBLE, SND_SIGH, SND_VOICE_THINK, SND_CHATTER_CURIOUS};
    triggerSound(lowPool[random(4)], random(520, 820));
    return;
  }
  SoundEffect pool[] = {
    SND_CHATTER_HAPPY, SND_CHATTER_CURIOUS, SND_VOICE_GREET, SND_VOICE_SING,
    SND_VOICE_BABBLE, SND_VOICE_EXCITED, SND_VOICE_AFFECTION, SND_VOICE_THINK,
    SND_VOICE_WHISTLE, SND_GIGGLE
  };
  SoundEffect pick = pool[random(10)];
  uint16_t dur = 580;
  if (pick == SND_VOICE_BABBLE)      dur = random(820, 1150);
  else if (pick == SND_VOICE_SING)   dur = random(900, 1250);
  else if (pick == SND_VOICE_THINK)  dur = random(650, 900);
  else if (pick == SND_VOICE_WHISTLE) dur = random(550, 780);
  else if (pick == SND_VOICE_EXCITED) dur = random(580, 780);
  else if (pick == SND_VOICE_AFFECTION) dur = random(650, 880);
  else if (pick == SND_VOICE_GREET)  dur = random(520, 720);
  else if (pick == SND_GIGGLE)       dur = random(550, 720);
  else                               dur = random(420, 650);
  triggerSound(pick, dur);
}

void audioTask(void *pvParameters) {
  const int chunkSamples = 512; // 32 ms a 16 kHz -> zero underrun DMA anche durante OLED 60 FPS / WiFi / BLE!
  const float INV_SR = 1.0f / (float)SAMPLE_RATE;
  static int16_t stereoBuf[chunkSamples * 2]; // L + R identici per MAX98357A
  static int16_t echoBuf[2048];               // 128 ms di micro-eco/riverbero caldo (4 KB RAM)
  memset(echoBuf, 0, sizeof(echoBuf));
  uint16_t echoIdx = 0;
  int32_t lpStateQ15 = 0;

  enum AudioMode curMode = AMODE_SFX;
  enum SoundEffect curSound = SND_NONE;
  uint32_t soundSampleIndex = 0;
  uint32_t soundTotalSamples = 1;
  float invTotalSamples = 1.0f;
  float phase1 = 0.0f, phase2 = 0.0f, phase3 = 0.0f, phase4 = 0.0f;
  uint32_t rngState = 0x1984A55AUL;
  uint32_t soundSeed = 1;
  uint8_t silenceFlush = 4; // Pulizia iniziale DMA I2S

  // Stato Jukebox 4 voci (o Orchestra 4+4 = 8 Voci in Concerto 2x Stereo!) in interi 32-bit
  int8_t jbTrackId = 0;
  uint8_t jbRole = 0; // 0=Solo 4 voci, 1=Solista (Lead+Ottava+Arpeggio+Shaker), 2=Band (Harm+Accordo5a+SubBass+Drum)
  uint8_t jbStep = 0;
  uint8_t jbLoop = 0;
  uint32_t jbSampleInStep = 0;
  uint32_t jbStepSamples = 2000;
  uint32_t jbPhL = 0, jbPhL2 = 0, jbPhArp = 0, jbPhH = 0, jbPhCh = 0, jbPhB = 0, jbPhK = 0;
  uint32_t jbIncL = 0, jbIncL2 = 0, jbIncArp[3] = {0, 0, 0}, jbIncH = 0, jbIncCh = 0, jbIncB = 0;
  int32_t jbEnvL = 0, jbEnvL2 = 0, jbEnvH = 0, jbEnvB = 0; // Q15 (0..32767)
  int32_t jbAtkL = 0;                         // Rampa morbida anti-click 2 ms
  uint8_t jbDrumType = 0;

  // Stato Theremin 6-DOF
  float thCurHz = 523.25f;
  float thEnv = 0.0f;
  float thVibPhase = 0.0f;

  // Stato Player Audio WAV da LittleFS (8-bit o 16-bit mono, Pitch Chipmunk/Elio/Profondo Q8 in tempo reale!)
  File wavFile;
  static uint8_t wavBuf[1024];
  uint32_t wavBufLen = 0;
  uint32_t wavPosQ8 = 0;
  uint32_t wavStepQ8 = 256;
  uint32_t wavDataStart = 44;
  uint32_t wavDataEnd = 0;
  bool wavIs16Bit = false;
  int32_t wavLastS = 0;
  uint8_t curWavFx = 0;
  uint32_t wavRingPh = 0;
  int32_t wavEnvPeak = 12000;
  int32_t wavGainQ8 = 256;

  auto closeWavClean = [&]() {
    if (wavFile) wavFile.close();
    wavBufLen = 0;
    wavPosQ8 = 0;
    wavPlaying = false;
  };

  auto openWavAndParse = [&](const char *path, uint16_t pitchQ8) -> bool {
    closeWavClean();
    if (!littleFsReady) return false;
    wavFile = LittleFS.open(path, "r");
    if (!wavFile || wavFile.size() < 48) {
      closeWavClean();
      return false;
    }
    uint8_t hdr[44];
    size_t got = wavFile.read(hdr, 44);
    uint32_t sr = SAMPLE_RATE;
    wavIs16Bit = false;
    wavDataStart = 0;
    wavDataEnd = wavFile.size();
    if (got == 44 && hdr[0] == 'R' && hdr[1] == 'I' && hdr[2] == 'F' && hdr[3] == 'F' &&
        hdr[8] == 'W' && hdr[9] == 'A' && hdr[10] == 'V' && hdr[11] == 'E') {
      sr = (uint32_t)hdr[24] | ((uint32_t)hdr[25] << 8) | ((uint32_t)hdr[26] << 16) | ((uint32_t)hdr[27] << 24);
      if (sr < 4000 || sr > 48000) sr = SAMPLE_RATE;
      uint16_t bps = (uint16_t)hdr[34] | ((uint16_t)hdr[35] << 8);
      wavIs16Bit = (bps == 16);
      // Cerca il chunk "data" (di solito al byte 36)
      uint32_t pos = 12;
      wavDataStart = 44;
      while (pos + 8 <= wavFile.size() && pos < 256) {
        wavFile.seek(pos);
        uint8_t ch[8];
        if (wavFile.read(ch, 8) != 8) break;
        uint32_t csz = (uint32_t)ch[4] | ((uint32_t)ch[5] << 8) | ((uint32_t)ch[6] << 16) | ((uint32_t)ch[7] << 24);
        if (ch[0] == 'd' && ch[1] == 'a' && ch[2] == 't' && ch[3] == 'a') {
          wavDataStart = pos + 8;
          if (csz > 0 && (wavDataStart + csz) <= wavFile.size()) wavDataEnd = wavDataStart + csz;
          break;
        }
        pos += 8 + csz + (csz & 1);
      }
    }
    wavFile.seek(wavDataStart);
    wavBufLen = wavFile.read(wavBuf, sizeof(wavBuf));
    wavPosQ8 = 0;
    wavLastS = 0;
    uint32_t step = (uint32_t)(((uint64_t)sr * (uint64_t)pitchQ8) / (uint64_t)SAMPLE_RATE);
    wavStepQ8 = constrain(step, 80UL, 1024UL);
    Serial.printf("[WAV] open=%s sr=%u pitchQ8=%u stepQ8=%u bytes=%u\n",
                  path, (unsigned)sr, (unsigned)pitchQ8, (unsigned)wavStepQ8, (unsigned)(wavDataEnd - wavDataStart));
    return (wavBufLen >= (wavIs16Bit ? 4UL : 2UL));
  };

  auto hzToPhaseInc = [&](float hz) -> uint32_t {
    if (hz < 20.0f) return 0UL;
    return (uint32_t)(hz * (4294967296.0f / (float)SAMPLE_RATE));
  };

  auto loadJukeboxStep = [&]() {
    const JukeboxTrack &tr = jukeboxTracks[jbTrackId];
    uint8_t nL = tr.lead[jbStep];
    uint8_t nH = tr.harm[jbStep];
    uint8_t nB = tr.bass[jbStep];
    jbDrumType = tr.drum[jbStep];
    // Nota 0 = pausa morbida; 255 = TIENI NOTA fluida senza click/reset!; 48..96 = nuova nota
    if (nL == 0) {
      jbIncL = 0; jbIncL2 = 0; jbEnvL = 0; jbEnvL2 = 0;
    } else if (nL != 255) {
      jbIncL = hzToPhaseInc(midiToHzFast(nL));
      uint8_t nOct = (nL <= 84) ? (nL + 12) : nL;
      jbIncL2 = hzToPhaseInc(midiToHzFast(nOct));
      uint8_t n5 = (nL <= 89) ? (nL + 7) : (nL - 5);
      jbIncArp[0] = jbIncL;
      jbIncArp[1] = (nH >= 48 && nH <= 96) ? hzToPhaseInc(midiToHzFast(nH)) : jbIncL;
      jbIncArp[2] = hzToPhaseInc(midiToHzFast(n5));
      jbEnvL = 32767; jbEnvL2 = 32767; jbAtkL = 0;
    }
    if (nH == 0) {
      jbIncH = 0; jbEnvH = 0;
    } else if (nH != 255) {
      jbIncH = hzToPhaseInc(midiToHzFast(nH));
      jbEnvH = 32767;
    }
    if (nB == 0) {
      jbIncB = 0; jbIncCh = 0; jbEnvB = 0;
    } else if (nB != 255) {
      jbIncB = hzToPhaseInc(midiToHzFast(nB));
      uint8_t nCh = (nB <= 89) ? (nB + 7) : nB; // Quinta giusta orchestrale: sempre intonata in Maggiore e Minore!
      jbIncCh = hzToPhaseInc(midiToHzFast(nCh));
      jbEnvB = 32767;
    }
    jbPhK = 0;
    jbSampleInStep = 0;
  };

  for (;;) {
    // 1. Controlla richieste di cambio modalità (Stop / WAV / Theremin / Jukebox / SFX)
    if (wavStopReq) {
      wavStopReq = false;
      closeWavClean();
      if (curMode == AMODE_WAV) {
        curMode = AMODE_SFX;
        curSound = SND_NONE;
        activeAudioMode = AMODE_SFX;
        silenceFlush = 4;
      }
    }

    if (jukeboxStopReq) {
      jukeboxStopReq = false;
      if (curMode == AMODE_JUKEBOX) {
        curMode = AMODE_SFX;
        curSound = SND_NONE;
        jukeboxPlaying = false;
        activeAudioMode = AMODE_SFX;
        silenceFlush = 4;
      }
    }

    if (thereminActive) {
      if (curMode != AMODE_THEREMIN) {
        closeWavClean();
        curMode = AMODE_THEREMIN;
        activeAudioMode = AMODE_THEREMIN;
        curSound = SND_NONE;
        hasPendingSound = false;
        thCurHz = thereminTargetHz;
        thEnv = 0.0f;
        silenceFlush = 0;
      }
    } else if (curMode == AMODE_THEREMIN) {
      curMode = AMODE_SFX;
      activeAudioMode = AMODE_SFX;
      curSound = SND_NONE;
      silenceFlush = 4;
    }

    if (wavStartReq && curMode != AMODE_THEREMIN) {
      char pathCopy[40];
      uint16_t pCopy;
      uint8_t fxCopy;
      portENTER_CRITICAL(&audioStudioMux);
      wavStartReq = false;
      strncpy(pathCopy, wavPendingPath, sizeof(pathCopy) - 1);
      pathCopy[sizeof(pathCopy) - 1] = '\0';
      pCopy = wavPitchQ8;
      fxCopy = wavFxMode;
      portEXIT_CRITICAL(&audioStudioMux);
      if (openWavAndParse(pathCopy, pCopy)) {
        curMode = AMODE_WAV;
        activeAudioMode = AMODE_WAV;
        curWavFx = fxCopy;
        wavRingPh = 0;
        wavEnvPeak = 14000;
        wavGainQ8 = 320;
        curSound = SND_NONE;
        hasPendingSound = false;
        jukeboxPlaying = false;
        wavPlaying = true;
        silenceFlush = 0;
      } else {
        closeWavClean();
      }
    } else if (jukeboxPendingId >= 0) {
      closeWavClean();
      portENTER_CRITICAL(&audioStudioMux);
      jbTrackId = jukeboxPendingId;
      jbRole = jukeboxPendingRole;
      jukeboxPendingId = -1;
      portEXIT_CRITICAL(&audioStudioMux);
      if (jbTrackId >= 0 && jbTrackId < JUKEBOX_COUNT) {
        curMode = AMODE_JUKEBOX;
        activeAudioMode = AMODE_JUKEBOX;
        curSound = SND_NONE;
        hasPendingSound = false;
        jbStep = 0;
        jbLoop = 0;
        const JukeboxTrack &tr = jukeboxTracks[jbTrackId];
        jbStepSamples = max<uint32_t>(800UL, ((uint32_t)SAMPLE_RATE * 30UL) / max<uint16_t>(60, tr.bpm));
        jbPhL = jbPhL2 = jbPhArp = jbPhH = jbPhCh = jbPhB = jbPhK = 0;
        jbEnvL = jbEnvL2 = jbEnvH = jbEnvB = 0;
        jbIncArp[0] = jbIncArp[1] = jbIncArp[2] = 0;
        jbIncL2 = jbIncCh = 0;
        loadJukeboxStep();
        silenceFlush = 0;
      }
    } else if (hasPendingSound && curMode != AMODE_THEREMIN) {
      closeWavClean();
      hasPendingSound = false;
      curMode = AMODE_SFX;
      activeAudioMode = AMODE_SFX;
      jukeboxPlaying = false;
      curSound = pendingSoundType;
      soundSampleIndex = 0;
      soundTotalSamples = ((uint32_t)SAMPLE_RATE * pendingSoundDurMs) / 1000UL;
      if (soundTotalSamples < 1) soundTotalSamples = 1;
      invTotalSamples = 1.0f / (float)soundTotalSamples;
      phase1 = phase2 = phase3 = phase4 = 0.0f;
      silenceFlush = 0;
      rngState ^= rngState << 13; rngState ^= rngState >> 17; rngState ^= rngState << 5;
      soundSeed = rngState;
    }

    bool isIdle = (curMode == AMODE_SFX && curSound == SND_NONE);
    if (isIdle) {
      audioVizLevel = 0;
      for (int b = 0; b < 7; b++) audioVizBands[b] = 0;
      if (silenceFlush > 0) {
        if (silenceFlush == 3) {
          memset(echoBuf, 0, sizeof(echoBuf));
          lpStateQ15 = 0;
        }
        memset(stereoBuf, 0, sizeof(stereoBuf));
        if (i2s.write((uint8_t*)stereoBuf, sizeof(stereoBuf)) == 0) {
          vTaskDelay(pdMS_TO_TICKS(5));
        }
        silenceFlush--;
      } else {
        // Dorme a 0% CPU finché triggerSound / Jukebox / Speech / Theremin non svegliano il task in <1 ms
        ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(20));
      }
      continue;
    }

    int32_t volQ15 = (constrain(savedVolume, 0, 100) * 96); // ~9600 a 100%
    if (alarmRinging && savedVolume > 0 && savedVolume < 75) {
      volQ15 = 75 * 96; // La sveglia suona sempre ben udibile (bypassa eventuale volume basso o notte!)
    } else if (!alarmRinging && nightModeEnabled && cachedNightAudio && curMode == AMODE_SFX && curSound != SND_POMODORO_DONE) {
      volQ15 = (volQ15 * 30) / 100; // Volume soffuso notturno se svegliato
    }
    float pitch = myVoicePitch;

    // Parametri Master DSP in interi Q8 (0..256) -> 10x più veloce su ESP32-C3 senza FPU!
    int32_t lpAlphaQ8 = 160; // ~0.62
    int32_t echoMixQ8 = 36;  // ~0.14
    int32_t echoFbQ8  = 60;  // ~0.23
    if (curMode == AMODE_JUKEBOX) {
      lpAlphaQ8 = 136; echoMixQ8 = 54; echoFbQ8 = 70;
    } else if (curMode == AMODE_WAV) {
      // Sfrutta fino al 100% della dinamica DAC I2S MAX98357A (proporzionale al volume, 0 se Muto)
      volQ15 = min<int32_t>(32767, (volQ15 * 450) / 100);
      if (curWavFx == 3) {
        // Darth Vader: voce lenta e profonda con leggero riverbero da casco!
        lpAlphaQ8 = 135; echoMixQ8 = 42; echoFbQ8 = 64;
      } else if (curWavFx == 4) {
        // Robot / Dalek: Ring-Modulator 55 Hz + eco metallico sci-fi!
        lpAlphaQ8 = 210; echoMixQ8 = 28; echoFbQ8 = 48;
      } else if (curWavFx == 1 || curWavFx == 2) {
        // Chipmunk (1.52x) / Super Elio (1.90x): pulito e squillante!
        lpAlphaQ8 = 200; echoMixQ8 = 10; echoFbQ8 = 14;
      } else {
        // Voce Normale (1.00x): trasparente e morbida anti-fruscio 8-bit!
        lpAlphaQ8 = 192; echoMixQ8 = 10; echoFbQ8 = 14;
      }
    } else if (curMode == AMODE_THEREMIN) {
      lpAlphaQ8 = 60 + (int32_t)(thereminBright * 145.0f); echoMixQ8 = 66; echoFbQ8 = 84;
    } else if (curMode == AMODE_SFX && curSound == SND_MATRIX) {
      // Clip reale 16 kHz PCM "Clubbed to Death" (Rob Dougan): trasparente, punchy, zero eco artificiale!
      volQ15 = min<int32_t>(32767, (volQ15 * 185) / 100);
      lpAlphaQ8 = 232; echoMixQ8 = 0; echoFbQ8 = 0;
    } else if (curSound == SND_CUDDLE_PURR || curSound == SND_CUDDLE_COO) {
      // Suoni coccolosi vellutati: passa-basso caldo + riverbero soffice da carillon/fusa!
      lpAlphaQ8 = 128; echoMixQ8 = 52; echoFbQ8 = 72;
    } else if (curSound == SND_HOURLY_CHIME || curSound == SND_MAC_CHIME || curSound == SND_SYNTH_NOTE || curSound == SND_BTTF || curSound == SND_STRANGER || curSound == SND_LEVEL_UP || (curSound >= SND_XMAS_JINGLE && curSound <= SND_HOL_HALLOWEEN)) {
      lpAlphaQ8 = 152; echoMixQ8 = 64; echoFbQ8 = 82;
    } else if (curSound == SND_KNOCK || curSound == SND_GLASS_CRACK || curSound == SND_WHIP || curSound == SND_SNEEZE) {
      lpAlphaQ8 = 230; echoMixQ8 = 12; echoFbQ8 = 22;
    }

    uint32_t chunkEnergy = 0;

    for (int i = 0; i < chunkSamples; i++) {
      int32_t sampleQ15 = 0;

      if (curMode == AMODE_JUKEBOX) {
        // === MOTORE JUKEBOX CHIPTUNE POLIFONICO 4 VOCI IN INTERI 32-BIT (ZERO SCATTI!) ===
        if (jbSampleInStep >= jbStepSamples) {
          const JukeboxTrack &tr = jukeboxTracks[jbTrackId];
          jbStep++;
          if (jbStep >= tr.steps) {
            jbStep = 0;
            jbLoop++;
            if (jbLoop >= tr.loops) {
              curMode = AMODE_SFX;
              activeAudioMode = AMODE_SFX;
              jukeboxPlaying = false;
              silenceFlush = 4;
              stereoBuf[i * 2] = 0;
              stereoBuf[i * 2 + 1] = 0;
              continue;
            }
          }
          loadJukeboxStep();
        }

        int32_t mix = 0;
        if (jbRole == 1) {
          // === ORCHESTRA 2x — MAC #1 SOLISTA (4 STRUMENTI MELODICI: Lead + Campanello Ottava + Arpeggio + Shaker) ===
          // 1. Lead Principale in evidenza (Pulse 30% + Seno morbido)
          if (jbIncL > 0 && jbEnvL > 64) {
            jbPhL += jbIncL;
            if (jbAtkL < 32767) { jbAtkL += 960; if (jbAtkL > 32767) jbAtkL = 32767; }
            int32_t pw = ((jbPhL >> 24) < 76) ? 20000 : -20000;
            int32_t sn = sinTable[jbPhL >> 24];
            int32_t wave = (pw + sn) >> 1;
            int32_t env = (jbEnvL * jbAtkL) >> 15;
            mix += ((wave * env) >> 15) * 44 >> 7; // ~0.44 max
            if ((jbSampleInStep & 7) == 0 && jbEnvL > 10500) jbEnvL -= 16;
          }
          // 2. Campanello / Glockenspiel +1 Ottava (brillante, decay cristallino!)
          if (jbIncL2 > 0 && jbEnvL2 > 128) {
            jbPhL2 += jbIncL2;
            int32_t bell = sinTable[jbPhL2 >> 24];
            mix += ((bell * jbEnvL2) >> 15) * 26 >> 7;
            if ((jbSampleInStep & 3) == 0) jbEnvL2 = (jbEnvL2 * 246) >> 8;
          }
          // 3. Arpeggiatore Chiptune NES/C64 (cicla Lead -> Harm -> 5a ogni 48 ms)
          uint32_t arpInc = jbIncArp[(jbSampleInStep / 768U) % 3U];
          if (arpInc > 0 && jbEnvL > 64) {
            jbPhArp += arpInc;
            uint8_t p8 = (uint8_t)(jbPhArp >> 24);
            int32_t tri = (p8 < 128) ? ((int32_t)p8 * 512 - 32768) : (32767 - ((int32_t)(p8 - 128) * 512));
            mix += ((tri * jbEnvL) >> 15) * 18 >> 7;
          }
          // 4. Shaker / Hi-Hat leggero di spalla sul lato Solista
          if ((jbDrumType == 3 || jbDrumType == 4) && jbSampleInStep < 320) {
            rngState ^= rngState << 13; rngState ^= rngState >> 17; rngState ^= rngState << 5;
            int32_t nz = (int32_t)((int16_t)(rngState & 0xFFFF));
            int32_t hEnv = 320 - (int32_t)jbSampleInStep;
            mix += (nz * hEnv) / 3400;
          }
        } else if (jbRole == 2) {
          // === ORCHESTRA 2x — MAC #2 BAND (4 STRUMENTI ACCOMPAGNAMENTO: Pad Armonia + Accordo 5a + Sub-Basso + Batteria) ===
          // 1. Pad Armonico Caldo potenziato (Triangolo + Seno)
          if (jbIncH > 0 && jbEnvH > 64) {
            jbPhH += jbIncH;
            uint8_t p8 = (uint8_t)(jbPhH >> 24);
            int32_t tri = (p8 < 128) ? ((int32_t)p8 * 512 - 32768) : (32767 - ((int32_t)(p8 - 128) * 512));
            int32_t wave = (tri + sinTable[p8]) >> 1;
            mix += ((wave * jbEnvH) >> 15) * 34 >> 7;
            if ((jbSampleInStep & 7) == 0 && jbEnvH > 8500) jbEnvH -= 20;
          }
          // 2. Voce Accordo 5a Orchestrale (riempie il corpo armonico!)
          if (jbIncCh > 0 && jbEnvB > 64) {
            jbPhCh += jbIncCh;
            int32_t sCh = sinTable[jbPhCh >> 24];
            mix += ((sCh * jbEnvB) >> 15) * 24 >> 7;
          }
          // 3. Sub-Basso Punchy potenziato (Fondamentale + 2a armonica)
          if (jbIncB > 0 && jbEnvB > 64) {
            jbPhB += jbIncB;
            int32_t s1 = sinTable[jbPhB >> 24];
            int32_t s2 = sinTable[(jbPhB >> 23) & 255];
            int32_t wave = (s1 * 3 + s2 * 2) / 5;
            mix += ((wave * jbEnvB) >> 15) * 42 >> 7;
            if ((jbSampleInStep & 7) == 0 && jbEnvB > 7500) jbEnvB -= 28;
          }
          // 4. Batteria Completa Potenziata (Kick + Snare + Hi-Hat!)
          if (jbDrumType > 0) {
            if ((jbDrumType == 1 || jbDrumType == 4) && jbSampleInStep < 1350) {
              uint32_t kEnv = 1350 - jbSampleInStep;
              jbPhK += 15500000UL + (kEnv * 28000UL);
              mix += ((int32_t)sinTable[jbPhK >> 24] * (int32_t)kEnv) / 2900;
            }
            if (jbDrumType == 2 && jbSampleInStep < 1420) {
              rngState ^= rngState << 13; rngState ^= rngState >> 17; rngState ^= rngState << 5;
              int32_t nz = (int32_t)((int16_t)(rngState & 0xFFFF));
              int32_t sEnv = 1420 - (int32_t)jbSampleInStep;
              mix += (nz * sEnv) / 3800;
            }
            if ((jbDrumType == 3 || jbDrumType == 4) && jbSampleInStep < 420) {
              rngState ^= rngState << 13; rngState ^= rngState >> 17; rngState ^= rngState << 5;
              int32_t nz = (int32_t)((int16_t)(rngState & 0xFFFF));
              int32_t hEnv = 420 - (int32_t)jbSampleInStep;
              mix += (nz * hEnv) / 2300;
            }
          }
        } else {
          // === MODALITA SOLO CLASSICA (4 VOCI COMPLETE SU UN SOLO MAC) ===
          // 1. Lead (Pulse 30% + Seno morbido con attack anti-click 2ms e decay continuo senza scatti!)
          if (jbIncL > 0 && jbEnvL > 64) {
            jbPhL += jbIncL;
            if (jbAtkL < 32767) { jbAtkL += 960; if (jbAtkL > 32767) jbAtkL = 32767; }
            int32_t pw = ((jbPhL >> 24) < 76) ? 19000 : -19000;
            int32_t sn = sinTable[jbPhL >> 24];
            int32_t wave = (pw + sn) >> 1;
            int32_t env = (jbEnvL * jbAtkL) >> 15;
            mix += (wave * env) >> 17; // ~0.35 max
            if ((jbSampleInStep & 7) == 0 && jbEnvL > 9500) jbEnvL -= 18; // Decay morbido e naturale
          }
          // 2. Armonia (Triangolo + Seno caldi)
          if (jbIncH > 0 && jbEnvH > 64) {
            jbPhH += jbIncH;
            uint8_t p8 = (uint8_t)(jbPhH >> 24);
            int32_t tri = (p8 < 128) ? ((int32_t)p8 * 512 - 32768) : (32767 - ((int32_t)(p8 - 128) * 512));
            int32_t wave = (tri + sinTable[p8]) >> 1;
            mix += ((wave * jbEnvH) >> 15) * 24 >> 7; // ~0.19 max
            if ((jbSampleInStep & 7) == 0 && jbEnvH > 7000) jbEnvH -= 26;
          }
          // 3. Basso (Fondamentale + 2ª armonica per corpo perfetto sul mini-speaker!)
          if (jbIncB > 0 && jbEnvB > 64) {
            jbPhB += jbIncB;
            int32_t s1 = sinTable[jbPhB >> 24];
            int32_t s2 = sinTable[(jbPhB >> 23) & 255];
            int32_t wave = (s1 * 3 + s2 * 2) / 5;
            mix += ((wave * jbEnvB) >> 15) * 32 >> 7; // ~0.25 max
            if ((jbSampleInStep & 7) == 0 && jbEnvB > 6000) jbEnvB -= 32;
          }
          // 4. Percussioni (Kick / Snare / Hi-Hat in interi puri!)
          if (jbDrumType > 0) {
            if ((jbDrumType == 1 || jbDrumType == 4) && jbSampleInStep < 1280) {
              uint32_t kEnv = 1280 - jbSampleInStep;
              jbPhK += 16000000UL + (kEnv * 28000UL); // Sweep 195 -> 60 Hz
              mix += ((int32_t)sinTable[jbPhK >> 24] * (int32_t)kEnv) / 3600;
            }
            if (jbDrumType == 2 && jbSampleInStep < 1350) {
              rngState ^= rngState << 13; rngState ^= rngState >> 17; rngState ^= rngState << 5;
              int32_t nz = (int32_t)((int16_t)(rngState & 0xFFFF));
              int32_t sEnv = 1350 - (int32_t)jbSampleInStep;
              mix += (nz * sEnv) / 4800;
            }
            if ((jbDrumType == 3 || jbDrumType == 4) && jbSampleInStep < 380) {
              rngState ^= rngState << 13; rngState ^= rngState >> 17; rngState ^= rngState << 5;
              int32_t nz = (int32_t)((int16_t)(rngState & 0xFFFF));
              int32_t hEnv = 380 - (int32_t)jbSampleInStep;
              mix += (nz * hEnv) / 2600;
            }
          }
        }
        sampleQ15 = mix;
        jbSampleInStep++;
      } else if (curMode == AMODE_WAV) {
        // === PLAYER AUDIO WAV DA LITTLEFS CON PITCH CHIPMUNK / ELIO / PROFONDO IN VIRGOLA FISSA Q8 ===
        uint32_t bytesPerSmp = wavIs16Bit ? 2UL : 1UL;
        uint32_t smpCount = wavBufLen / bytesPerSmp;
        uint32_t idx = wavPosQ8 >> 8;
        if (idx + 1 >= smpCount) {
          // Ricarica blocco successivo dal file LittleFS tenendo l'ultimo campione per interpolazione senza click!
          if (smpCount > 0) {
            if (wavIs16Bit) {
              wavBuf[0] = wavBuf[(smpCount - 1) * 2];
              wavBuf[1] = wavBuf[(smpCount - 1) * 2 + 1];
            } else {
              wavBuf[0] = wavBuf[smpCount - 1];
            }
          }
          uint32_t keep = (smpCount > 0) ? bytesPerSmp : 0;
          uint32_t avail = (wavFile && wavFile.position() < wavDataEnd) ? (wavDataEnd - wavFile.position()) : 0;
          uint32_t toRead = min<uint32_t>(sizeof(wavBuf) - keep, avail);
          uint32_t got = (toRead > 0 && wavFile) ? wavFile.read(wavBuf + keep, toRead) : 0;
          if (got < bytesPerSmp) {
            if (wavLoopMode && wavFile) {
              wavFile.seek(wavDataStart);
              wavBufLen = wavFile.read(wavBuf, sizeof(wavBuf));
              wavPosQ8 = 0;
              idx = 0;
              smpCount = wavBufLen / bytesPerSmp;
            } else {
              closeWavClean();
              curMode = AMODE_SFX;
              activeAudioMode = AMODE_SFX;
              curSound = SND_NONE;
              silenceFlush = 4;
              sampleQ15 = 0;
              smpCount = 0;
            }
          } else {
            wavBufLen = keep + got;
            wavPosQ8 = (wavPosQ8 & 0xFF);
            idx = 0;
            smpCount = wavBufLen / bytesPerSmp;
          }
        }
        if (smpCount >= 2 && (idx + 1) < smpCount) {
          int32_t s0, s1;
          if (wavIs16Bit) {
            s0 = (int16_t)((uint16_t)wavBuf[idx * 2] | ((uint16_t)wavBuf[idx * 2 + 1] << 8));
            s1 = (int16_t)((uint16_t)wavBuf[(idx + 1) * 2] | ((uint16_t)wavBuf[(idx + 1) * 2 + 1] << 8));
          } else {
            s0 = ((int32_t)wavBuf[idx] - 128) << 8;
            s1 = ((int32_t)wavBuf[idx + 1] - 128) << 8;
          }
          int32_t frac = (int32_t)(wavPosQ8 & 0xFF);
          sampleQ15 = s0 + (((s1 - s0) * frac) >> 8);
          if (curWavFx == 4) {
            // Effetto Robot / Dalek in tempo reale: Ring-Modulator 55 Hz!
            wavRingPh += 14763950UL;
            int32_t mod = (sampleQ15 * (int32_t)sinTable[wavRingPh >> 24]) >> 15;
            sampleQ15 = (mod * 3 + sampleQ15) >> 2;
          }
          // Broadcast AGC morbido a inviluppo lento (+8 dB percepiti senza distorcere la forma d'onda né alzare il fruscio!)
          int32_t aRaw = (sampleQ15 >= 0) ? sampleQ15 : -sampleQ15;
          if (aRaw > wavEnvPeak) wavEnvPeak += (aRaw - wavEnvPeak) >> 3;
          else                   wavEnvPeak -= (wavEnvPeak - aRaw) >> 11;
          int32_t tgtG = 256;
          if (wavEnvPeak > 1400) {
            tgtG = (30000L << 8) / max<int32_t>(wavEnvPeak, 11500L);
            if (tgtG < 256) tgtG = 256;
            else if (tgtG > 660) tgtG = 660;
          }
          wavGainQ8 += (tgtG - wavGainQ8) >> 5;
          sampleQ15 = (sampleQ15 * wavGainQ8) >> 8;
          wavLastS = sampleQ15;
          wavPosQ8 += wavStepQ8;
        } else {
          sampleQ15 = 0;
        }
      } else if (curMode == AMODE_THEREMIN) {
        // === MOTORE THEREMIN 6-DOF CONTROLLATO DAL GIROSCOPIO ===
        float targetEnv = thereminMuted ? 0.0f : 1.0f;
        thEnv += (targetEnv - thEnv) * 0.0045f;
        thCurHz += (thereminTargetHz - thCurHz) * 0.0038f;
        thVibPhase += (5.2f + thereminVibDepth * 28.0f) * INV_SR;
        if (thVibPhase >= 1.0f) thVibPhase -= 1.0f;
        float vibHz = thCurHz * (1.0f + fastSinTurns(thVibPhase) * thereminVibDepth);
        phase1 += vibHz * INV_SR;
        phase2 += (vibHz * 2.0f) * INV_SR;
        phase3 += (vibHz * 3.0f) * INV_SR;
        float br = thereminBright;
        float thOut = (fastSinTurns(phase1) * 0.55f + fastSinTurns(phase2) * (0.14f + br * 0.24f) + fastSinTurns(phase3) * (br * 0.14f)) * thEnv * 0.78f;
        sampleQ15 = (int32_t)(thOut * 32767.0f);
      } else {
        // === MOTORE EFFETTI SONORI (54 EFFETTI SFX) ===
        if (soundSampleIndex >= soundTotalSamples) {
          stereoBuf[i * 2] = 0;
          stereoBuf[i * 2 + 1] = 0;
          if (curSound != SND_NONE) {
            curSound = SND_NONE;
            if (!hasPendingSound) activeSound = SND_NONE;
            silenceFlush = 4;
          }
          continue;
        }

        float t = (float)soundSampleIndex * INV_SR;
        float progress = (float)soundSampleIndex * invTotalSamples;
        float env = (1.0f - progress);
        float sample = 0.0f;

        switch (curSound) {
        case SND_MAC_CHIME: {
          // Classico accordo Macintosh Startup Chime (Fa Maggiore brillante F4/A4/C5 + ottave F5/A5/C6 per mini-speaker!)
          float attack = (t * 45.0f < 1.0f) ? (t * 45.0f) : 1.0f;
          float decay = (progress < 0.25f) ? 1.0f : (1.0f - (progress - 0.25f) * 1.3333f);
          if (decay < 0.0f) decay = 0.0f;
          float chimeEnv = attack * decay * (0.45f + 0.55f * decay);
          phase1 += 349.23f * INV_SR; // F4 (e 2x = F5 698 Hz)
          phase2 += 440.00f * INV_SR; // A4 (e 2x = A5 880 Hz)
          phase3 += 523.25f * INV_SR; // C5 (e 2x = C6 1046 Hz)
          float lowChord  = fastSinTurns(phase1) * 0.22f + fastSinTurns(phase2) * 0.20f + fastSinTurns(phase3) * 0.22f;
          float highChord = fastSinTurns(phase1 * 2.0f) * 0.20f + fastSinTurns(phase2 * 2.0f) * 0.16f + fastSinTurns(phase3 * 2.0f) * 0.18f;
          sample = (lowChord + highChord * (0.55f + 0.45f * env)) * chimeEnv * 0.90f;
          break;
        }
        case SND_SAD_MAC: {
          float freq = 330.0f;
          if (progress > 0.75f)      freq = 196.0f;
          else if (progress > 0.50f) freq = 246.94f;
          else if (progress > 0.25f) freq = 293.66f;
          phase1 += freq * INV_SR;
          sample = (fastFracPos(phase1) > 0.5f ? 0.35f : -0.35f) * env;
          break;
        }
        case SND_HAPPY_TRILL: {
          float freq = (650.0f + fastSinTurns(t * 7.16f) * 280.0f + progress * 350.0f) * pitch;
          phase1 += freq * INV_SR;
          sample = fastSinTurns(phase1) * 0.45f * env;
          break;
        }
        case SND_PURR: {
          // Fusa morbide con armoniche udibili su mini-speaker (220/330/440 Hz + leggero soffio a 26 Hz)
          float mod = 0.35f + 0.65f * (0.5f + 0.5f * fastSinTurns(t * 26.0f));
          float noise = audioFastNoise(rngState);
          phase1 += (220.0f * pitch) * INV_SR;
          phase2 += (330.0f * pitch) * INV_SR;
          phase3 += (440.0f * pitch) * INV_SR;
          sample = (fastSinTurns(phase1) * 0.28f + fastSinTurns(phase2) * 0.24f + fastSinTurns(phase3) * 0.16f + noise * 0.14f) * mod * 0.72f;
          break;
        }
        case SND_CUDDLE_PURR: {
          // Fusa vellutate ultra-leggere (ZERO divisioni float, zero picchi 155Hz/CPU su Priority 4!)
          float fadeIn  = (progress < 0.08f) ? (progress * 12.5f) : 1.0f;
          float fadeOut = (progress > 0.82f) ? ((1.0f - progress) * 5.556f) : 1.0f;
          float breath  = 0.56f + 0.44f * fastSinTurns(t * 1.35f + 0.85f);
          float flutter = 0.52f + 0.48f * fastSinTurns(t * 23.0f);
          phase1 += (210.0f * pitch) * INV_SR;
          phase2 += (315.0f * pitch) * INV_SR;
          float purr = (fastSinTurns(phase1) * 0.28f + fastSinTurns(phase2) * 0.18f) * flutter * breath;
          // Tenero mugolio ascendente liscio (A4 -> C#5 -> E5, moltiplicazioni pure senza divisioni!)
          float coo = 0.0f;
          if (progress >= 0.14f && progress <= 0.84f) {
            float cp = (progress - 0.14f) * 1.4286f; // 0..1
            float baseF = (cp < 0.45f) ? (440.0f + cp * 253.3f) : (554.0f + (cp - 0.45f) * 190.9f);
            phase3 += (baseF * pitch) * INV_SR;
            float cEnv = fastSinTurns(cp * 0.5f);
            coo = fastSinTurns(phase3) * 0.34f * cEnv;
          }
          sample = (purr + coo) * fadeIn * fadeOut * 0.88f;
          break;
        }
        case SND_CUDDLE_COO: {
          // Doppio versetto tenerissimo "mhh~ aww~" + 3 campanellini carillon d'amore (E6-G#6-B6) su letto di fusa!
          float fadeIn  = (progress < 0.04f) ? (progress * 25.0f) : 1.0f;
          float fadeOut = (progress > 0.86f) ? ((1.0f - progress) * 7.143f) : 1.0f;
          float flutter = 0.48f + 0.52f * (0.5f + 0.5f * fastSinTurns(t * 22.0f));
          phase1 += (162.0f * pitch) * INV_SR;
          float purrBed = (fastSinTurns(phase1) * 0.20f + fastSinTurns(phase1 * 1.5f) * 0.12f) * flutter * fadeIn;
          float voice = 0.0f;
          if (progress < 0.24f) {
            float p = progress / 0.24f;
            float f = (390.0f + p * 155.0f + fastSinTurns(t * 6.0f) * 8.0f) * pitch;
            phase2 += f * INV_SR;
            voice = (fastSinTurns(phase2) * 0.38f + fastSinTurns(phase2 * 2.0f) * 0.09f) * (0.5f - 0.5f * fastSinTurns(p + 0.25f));
          } else if (progress >= 0.27f && progress < 0.58f) {
            float p = (progress - 0.27f) / 0.31f;
            float f = (587.0f + fastSinTurns(p * 0.5f) * 165.0f + fastSinTurns(t * 6.2f) * 11.0f) * pitch;
            phase2 += f * INV_SR;
            voice = (fastSinTurns(phase2) * 0.42f + fastSinTurns(phase2 * 2.0f) * 0.10f) * (0.5f - 0.5f * fastSinTurns(p + 0.25f));
          } else if (progress >= 0.58f && progress < 0.96f) {
            static const float loveBell[3] = {1318.51f, 1661.22f, 1975.53f}; // E6, G#6, B6
            float pos = (progress - 0.58f) / 0.38f * 3.0f;
            int bi = min(2, (int)pos);
            float inB = pos - (float)bi;
            phase3 += (loveBell[bi] * pitch) * INV_SR;
            float bEnv = (1.0f - inB * 0.72f) * min(1.0f, inB * 10.0f);
            voice = (fastSinTurns(phase3) * 0.30f + fastSinTurns(phase3 * 2.0f) * 0.07f) * bEnv;
          }
          sample = (purrBed + voice) * fadeOut;
          break;
        }
        case SND_DIZZY: {
          float freq = 420.0f + fastSinTurns(t * 4.46f) * 220.0f;
          phase1 += freq * INV_SR;
          sample = fastSinTurns(phase1) * 0.4f * env;
          break;
        }
        case SND_GLASS_CRACK: {
          float noise = audioFastNoise(rngState);
          float burst = (fastFracPos(t * 16.6667f) < 0.417f) ? 1.0f : 0.15f;
          sample = noise * burst * env * 0.7f;
          break;
        }
        case SND_LASER_SABER: {
          float freq = 95.0f + fastSinTurns(t * 2.86f) * 8.0f;
          phase1 += freq * INV_SR;
          float saw = fastFracPos(phase1) * 2.0f - 1.0f;
          sample = saw * 0.38f * fastSinTurns(progress * 0.5f);
          break;
        }
        case SND_BOMB_EXPLODE: {
          float noise = audioFastNoise(rngState);
          phase1 += (75.0f * (1.0f - progress * 0.6f)) * INV_SR;
          sample = (noise * 0.6f + fastSinTurns(phase1) * 0.4f) * env * 0.8f;
          break;
        }
        case SND_CRT_OFF: {
          float freq = 4500.0f * (1.0f - progress * 0.85f);
          phase1 += freq * INV_SR;
          sample = fastSinTurns(phase1) * 0.35f * env;
          break;
        }
        case SND_GLITCH: {
          float freq = 120.0f + ((int)(t * 30.0f) % 7) * 190.0f;
          phase1 += freq * INV_SR;
          sample = (fastFracPos(phase1) > 0.5f ? 0.4f : -0.4f) * env;
          break;
        }
        case SND_SURPRISE: {
          float freq = (360.0f + progress * 900.0f) * pitch;
          phase1 += freq * INV_SR;
          sample = fastSinTurns(phase1) * 0.45f * fastSinTurns(progress * 0.5f);
          break;
        }
        case SND_SNEEZE: {
          float noise = audioFastNoise(rngState);
          float attack = (t * 35.0f < 1.0f) ? (t * 35.0f) : 1.0f;
          phase1 += ((600.0f - progress * 350.0f) * pitch) * INV_SR;
          sample = (noise * 0.70f + fastSinTurns(phase1) * 0.30f) * attack * env * 0.75f;
          break;
        }
        case SND_YAWN: {
          float freq = (520.0f - progress * 290.0f + fastSinTurns(t * 3.18f) * 16.0f) * pitch;
          phase1 += freq * INV_SR;
          sample = fastSinTurns(phase1) * 0.34f * fastSinTurns(progress * 0.5f);
          break;
        }
        case SND_VADER_BREATH: {
          float cycNorm = fastFracPos(t * 0.66667f); // ciclo 1.5s -> 0..1
          float noise = audioFastNoise(rngState);
          if (cycNorm < 0.433f) {
            float bEnv = fastSinTurns((cycNorm * 2.3077f) * 0.5f);
            phase1 += 130.0f * INV_SR;
            sample = (noise * 0.45f + fastSinTurns(phase1) * 0.25f) * bEnv * 0.45f;
          } else if (cycNorm > 0.50f && cycNorm < 0.933f) {
            float bEnv = fastSinTurns(((cycNorm - 0.50f) * 2.3077f) * 0.5f);
            phase1 += 95.0f * INV_SR;
            sample = (noise * 0.50f + fastSinTurns(phase1) * 0.22f) * bEnv * 0.40f;
          }
          break;
        }
        case SND_JAWS: {
          // Contrabbasso Jaws ottimizzato per mini-speaker (armoniche 165/330/495 Hz + dente di sega caldo!)
          float beatRate = 1.82f + progress * 1.4f;
          float pos = t * beatRate;
          int noteIdx = (int)pos;
          float inNote = pos - (float)noteIdx;
          float baseFreq = (noteIdx & 1) ? 174.61f : 164.81f; // F3 / E3 (udibile + armoniche 2x/3x)
          phase1 += baseFreq * INV_SR;
          phase2 += (baseFreq * 2.0f) * INV_SR;
          phase3 += (baseFreq * 3.0f) * INV_SR;
          float saw = fastFracPos(phase1) * 2.0f - 1.0f;
          float noteEnv = (inNote < 0.74f) ? fastSinTurns((inNote * 1.3514f) * 0.5f) : 0.0f;
          sample = (saw * 0.30f + fastSinTurns(phase2) * 0.32f + fastSinTurns(phase3) * 0.22f) * noteEnv * 0.80f;
          break;
        }
        case SND_PING: {
          phase1 += 880.0f * INV_SR;
          sample = (fastFracPos(phase1) > 0.5f ? 0.32f : -0.32f) * env;
          break;
        }
        case SND_PONG: {
          phase1 += 660.0f * INV_SR;
          sample = (fastFracPos(phase1) > 0.5f ? 0.32f : -0.32f) * env;
          break;
        }
        case SND_SHIVER: {
          float burst = (fastFracPos(t * 15.3846f) < 0.5f) ? 1.0f : 0.0f;
          phase1 += (310.0f + fastSinTurns(t * 14.32f) * 60.0f) * INV_SR;
          sample = fastSinTurns(phase1) * burst * 0.28f * env;
          break;
        }
        case SND_POMODORO_DONE: {
          float freq = 523.25f;
          if (progress > 0.75f)      freq = 1046.50f;
          else if (progress > 0.50f) freq = 783.99f;
          else if (progress > 0.25f) freq = 659.25f;
          phase1 += freq * INV_SR;
          phase2 += (freq * 1.5f) * INV_SR;
          float noteP = fastFracPos(progress * 4.0f);
          float noteEnv = (1.0f - noteP * 0.75f);
          sample = (fastSinTurns(phase1) * 0.45f + fastSinTurns(phase2) * 0.15f) * noteEnv;
          break;
        }
        case SND_EMO_BEAT: {
          static const float melody[] = {523.25f, 659.25f, 783.99f, 659.25f, 880.00f, 783.99f, 659.25f, 587.33f};
          float pos = t * 5.5556f; // 1 / 0.18s
          int step = ((int)pos) & 7;
          float stepPos = pos - (float)((int)pos);
          phase1 += melody[step] * INV_SR;
          phase2 += (110.0f * (1.0f - stepPos * 0.55f)) * INV_SR;
          float lead = (fastFracPos(phase1) > 0.5f ? 0.22f : -0.22f) * (1.0f - stepPos * 0.7f);
          float kick = ((step & 1) == 0) ? (fastSinTurns(phase2) * 0.35f * (1.0f - stepPos)) : 0.0f;
          sample = (lead + kick) * (1.0f - progress * 0.25f);
          break;
        }
        case SND_ARCADE: {
          static const float notes[] = {440.0f, 554.37f, 659.25f, 880.0f, 659.25f, 1108.7f};
          int step = (int)(progress * 6.0f);
          if (step > 5) step = 5;
          phase1 += notes[step] * INV_SR;
          sample = (fastFracPos(phase1) > 0.5f ? 0.30f : -0.30f) * env;
          break;
        }
        case SND_MAGIC: {
          float freq = 520.0f + progress * 1080.0f + fastSinTurns(t * 8.75f) * 90.0f;
          phase1 += freq * INV_SR;
          phase2 += (freq * 1.5f) * INV_SR;
          sample = (fastSinTurns(phase1) * 0.38f + fastSinTurns(phase2) * 0.20f) * fastSinTurns(progress * 0.5f);
          break;
        }
        case SND_ANGRY: {
          float freq = (105.0f - progress * 28.0f + fastSinTurns(t * 5.09f) * 10.0f) * pitch;
          phase1 += freq * INV_SR;
          float saw = fastFracPos(phase1) * 2.0f - 1.0f;
          sample = saw * 0.42f * fastSinTurns(progress * 0.5f);
          break;
        }
        case SND_SHY: {
          float freq = ((progress < 0.45f) ? (620.0f - progress * 240.0f) : (520.0f + (progress - 0.45f) * 320.0f)) * pitch;
          phase1 += freq * INV_SR;
          sample = fastSinTurns(phase1) * 0.30f * fastSinTurns(progress * 0.5f);
          break;
        }
        case SND_DICE_ROLL: {
          if (progress < 0.80f) {
            float tickRate = 18.0f - progress * 10.0f;
            float pos = t * tickRate;
            int idx = (int)pos;
            float p = pos - (float)idx;
            float freq = 480.0f + (idx & 3) * 140.0f;
            phase1 += freq * INV_SR;
            sample = (p < 0.35f) ? (fastSinTurns(phase1) * 0.36f * (1.0f - p * 2.857f)) : 0.0f;
          } else {
            phase1 += 1046.5f * INV_SR;
            sample = fastSinTurns(phase1) * 0.42f * (1.0f - (progress - 0.80f) * 5.0f);
          }
          break;
        }
        case SND_BONK: {
          // Impatto "BONK!" pieno + boing elastico ben udibile su mini-speaker (260..540 Hz + armonica 2x)
          if (progress < 0.26f) {
            float p = progress * 3.8462f;
            float noise = audioFastNoise(rngState);
            float freq = 380.0f - p * 180.0f;
            phase1 += freq * INV_SR;
            phase2 += (freq * 2.0f) * INV_SR;
            sample = (fastSinTurns(phase1) * 0.48f + fastSinTurns(phase2) * 0.26f + noise * 0.36f * (1.0f - p)) * 0.88f;
          } else {
            float p = (progress - 0.26f) * 1.3514f;
            float freq = 270.0f + fastSinTurns(p * 0.5f) * 280.0f + fastSinTurns(t * 22.0f) * 35.0f;
            phase1 += freq * INV_SR;
            phase2 += (freq * 2.0f) * INV_SR;
            sample = (fastSinTurns(phase1) * 0.46f + fastSinTurns(phase2) * 0.18f) * (1.0f - p);
          }
          break;
        }
        case SND_CHATTER_HAPPY: {
          // Frase robotica allegra stile EMO/R2-D2: 4 sillabe con melodia che cambia ogni volta!
          static const float baseNotes[8] = {520.0f, 660.0f, 780.0f, 880.0f, 620.0f, 960.0f, 720.0f, 1040.0f};
          float sylPos = progress * 4.0f;
          int syl = (int)sylPos;
          if (syl > 3) syl = 3;
          float inSyl = sylPos - (float)syl;
          uint8_t idx = ((soundSeed >> (syl * 3)) + syl * 3) & 7;
          float slide = ((soundSeed >> (syl + 12)) & 1) ? (inSyl * 220.0f) : (-inSyl * 140.0f);
          float freq = (baseNotes[idx] + slide + fastSinTurns(t * 14.0f) * 28.0f) * pitch;
          phase1 += freq * INV_SR;
          phase2 += (freq * 2.0f) * INV_SR;
          float sEnv = (inSyl < 0.80f) ? fastSinTurns((inSyl * 1.25f) * 0.5f) : 0.0f;
          sample = (fastSinTurns(phase1) * 0.42f + fastSinTurns(phase2) * 0.14f) * sEnv;
          break;
        }
        case SND_CHATTER_CURIOUS: {
          // Versetto curioso/interrogativo verso l'alto ("mhm-bii?")
          float variant = ((soundSeed & 3) * 45.0f);
          float freq;
          float sEnv;
          if (progress < 0.38f) {
            float p = progress * 2.6316f;
            freq = (390.0f + variant - p * 40.0f) * pitch;
            sEnv = fastSinTurns(p * 0.5f) * 0.85f;
          } else if (progress < 0.48f) {
            freq = 400.0f;
            sEnv = 0.0f;
          } else {
            float p = (progress - 0.48f) * 1.923f;
            freq = (460.0f + variant + p * 460.0f) * pitch;
            sEnv = fastSinTurns(p * 0.5f);
          }
          phase1 += freq * INV_SR;
          sample = fastSinTurns(phase1) * 0.40f * sEnv;
          break;
        }
        case SND_GIGGLE: {
          // Risatina frizzante di 5 note saltellanti ("hi-hi-hi-hi-hii!")
          float sylPos = progress * 5.0f;
          int syl = (int)sylPos;
          if (syl > 4) syl = 4;
          float inSyl = sylPos - (float)syl;
          float baseF = 740.0f + (float)((soundSeed + syl * 2) & 3) * 110.0f + syl * 45.0f;
          float freq = (baseF + fastSinTurns(inSyl * 0.5f) * 190.0f) * pitch;
          phase1 += freq * INV_SR;
          float sEnv = (inSyl < 0.72f) ? fastSinTurns((inSyl * 1.3889f) * 0.5f) : 0.0f;
          sample = fastSinTurns(phase1) * 0.40f * sEnv;
          break;
        }
        case SND_SIGH: {
          // Sospiro morbido discendente (aria chiara + tono udibile 460 -> 260 Hz + armonica 2x)
          float noise = audioFastNoise(rngState);
          float freq = (460.0f - progress * 200.0f) * pitch;
          phase1 += freq * INV_SR;
          phase2 += (freq * 2.0f) * INV_SR;
          float sEnv = fastSinTurns(progress * 0.5f);
          sample = (fastSinTurns(phase1) * 0.32f + fastSinTurns(phase2) * 0.14f + noise * 0.26f) * sEnv;
          break;
        }
        case SND_HMM: {
          // "Hmmm..." dubbioso/sospettoso ben udibile (360 -> 470 Hz + armonica 2x)
          float freq = (360.0f - fastSinTurns(progress * 0.5f) * 45.0f + progress * 120.0f) * pitch;
          phase1 += freq * INV_SR;
          phase2 += (freq * 2.0f) * INV_SR;
          float sEnv = fastSinTurns(progress * 0.5f);
          sample = (fastSinTurns(phase1) * 0.40f + fastSinTurns(phase2) * 0.20f) * sEnv;
          break;
        }
        case SND_BUZZ: {
          // Ronzio realistico della mosca che si avvicina e si allontana
          float swoop = 0.45f + 0.55f * fastSinTurns(t * 2.4f);
          float freq = 185.0f + fastSinTurns(t * 3.7f) * 38.0f;
          phase1 += freq * INV_SR;
          float saw = fastFracPos(phase1) * 2.0f - 1.0f;
          sample = saw * 0.24f * swoop * fastSinTurns(progress * 0.5f);
          break;
        }
        case SND_BOING: {
          // Boing elastico cartoon per MOOD_DERP
          float freq = (210.0f + progress * 340.0f + fastSinTurns(t * 14.0f) * 140.0f * env) * pitch;
          phase1 += freq * INV_SR;
          sample = fastSinTurns(phase1) * 0.44f * env;
          break;
        }
        case SND_MATRIX: {
          // Estratto reale 16 kHz 8-bit PCM di "Clubbed to Death" (Rob Dougan — The Matrix, 0:25,17 -> 0:34,62!)
          if (soundSampleIndex < MATRIX_PCM_LEN) {
            int32_t s = (int32_t)pgm_read_byte(&MATRIX_PCM_DATA[soundSampleIndex]) - 128;
            sample = (float)s * (1.0f / 128.0f);
          }
          break;
        }
        case SND_SCAN: {
          // Scanner/radar sci-fi che oscilla su e giù (Ciclope)
          float freq = 340.0f + fastSinTurns(t * 1.4f) * 240.0f;
          phase1 += freq * INV_SR;
          sample = fastSinTurns(phase1) * 0.34f * fastSinTurns(progress * 0.5f);
          break;
        }
        case SND_HYPER: {
          // Scarica super veloce di bip iperattivi (Caffeina!)
          float pos = t * 18.0f;
          int step = (int)pos;
          float inStep = pos - (float)step;
          float freq = (680.0f + ((step * 5 + (soundSeed & 3)) & 7) * 135.0f) * pitch;
          phase1 += freq * INV_SR;
          float sEnv = (inStep < 0.65f) ? 1.0f : 0.0f;
          sample = fastSinTurns(phase1) * 0.34f * sEnv * (1.0f - progress * 0.3f);
          break;
        }
        case SND_WHIP: {
          // Sibilo crescente + schiocco secco della frusta di Indiana Jones!
          if (progress < 0.72f) {
            float p = progress * 1.3889f;
            float freq = 320.0f + p * p * 1850.0f;
            phase1 += freq * INV_SR;
            sample = fastSinTurns(phase1) * 0.34f * p;
          } else {
            float p = (progress - 0.72f) * 3.5714f;
            float noise = audioFastNoise(rngState);
            sample = noise * 0.85f * (1.0f - p) * (1.0f - p);
          }
          break;
        }
        case SND_RUMBLE: {
          // Rombo profondo del masso che rotola sempre più vicino
          float noise = audioFastNoise(rngState);
          float thump = 0.55f + 0.45f * fastSinTurns(t * 5.2f);
          phase1 += (68.0f + progress * 24.0f) * INV_SR;
          sample = (fastSinTurns(phase1) * 0.50f + noise * 0.35f) * thump * fastSinTurns(progress * 0.5f) * 0.70f;
          break;
        }
        case SND_STRANGER: {
          // Arpeggio synth anni '80 stile Stranger Things (C-E-G-B-C-B-G-E)
          static const float arp[8] = {130.81f, 164.81f, 196.00f, 246.94f, 261.63f, 246.94f, 196.00f, 164.81f};
          float pos = t * 6.5f;
          int step = ((int)pos) & 7;
          float inStep = pos - (float)((int)pos);
          phase1 += arp[step] * INV_SR;
          phase2 += (arp[step] * 2.0f) * INV_SR;
          float saw = (fastFracPos(phase1) * 2.0f - 1.0f) * 0.22f + fastSinTurns(phase2) * 0.24f;
          float sEnv = 1.0f - inStep * 0.55f;
          sample = saw * sEnv * fastSinTurns(progress * 0.5f);
          break;
        }
        case SND_MUNCH: {
          // 3 croccanti morsi ("crunch-crunch-crunch") / sorsata caffè
          float pos = progress * 3.0f;
          float inBite = pos - (float)((int)pos);
          if (inBite < 0.45f) {
            float p = inBite * 2.222f;
            float noise = audioFastNoise(rngState);
            float freq = (320.0f + p * 260.0f) * pitch;
            phase1 += freq * INV_SR;
            sample = (noise * 0.55f + fastSinTurns(phase1) * 0.25f) * fastSinTurns(p * 0.5f) * 0.60f;
          }
          break;
        }
        case SND_VOICE_GREET: {
          // Saluto caldo a due sillabe ("Ciao-ciaooo!" / "Hii-yaa!")
          float shift = (float)(soundSeed & 3) * 35.0f;
          float freq = 520.0f;
          float sEnv = 0.0f;
          if (progress < 0.36f) {
            float p = progress * 2.7778f;
            freq = (540.0f + shift + p * 280.0f) * pitch;
            sEnv = fastSinTurns(p * 0.5f);
          } else if (progress > 0.44f) {
            float p = (progress - 0.44f) * 1.7857f;
            freq = (660.0f + shift + fastSinTurns(p * 0.5f) * 260.0f + fastSinTurns(t * 16.0f) * 22.0f) * pitch;
            sEnv = fastSinTurns(p * 0.5f);
          }
          phase1 += freq * INV_SR;
          phase2 += (freq * 2.0f) * INV_SR;
          sample = (fastSinTurns(phase1) * 0.42f + fastSinTurns(phase2) * 0.14f) * sEnv;
          break;
        }
        case SND_VOICE_SING: {
          // Canticchia una mini melodia pentatonica di 6 note ("la-la-la-lì-laa!")
          static const float penta[8] = {523.25f, 587.33f, 659.25f, 783.99f, 880.00f, 1046.50f, 880.00f, 783.99f};
          float pos = progress * 6.0f;
          int note = (int)pos;
          if (note > 5) note = 5;
          float inNote = pos - (float)note;
          uint8_t idx = ((soundSeed >> (note * 2)) + note) & 7;
          float freq = (penta[idx] + fastSinTurns(t * 9.0f) * 14.0f) * pitch;
          phase1 += freq * INV_SR;
          phase2 += (freq * 1.5f) * INV_SR;
          float sEnv = (inNote < 0.82f) ? fastSinTurns((inNote * 1.2195f) * 0.5f) : 0.0f;
          sample = (fastSinTurns(phase1) * 0.40f + fastSinTurns(phase2) * 0.12f) * sEnv;
          break;
        }
        case SND_VOICE_BABBLE: {
          // Discorso buffo e veloce da 7 sillabe stile R2-D2/Vector che racconta una storia!
          static const float sylFreqs[8] = {440.0f, 590.0f, 740.0f, 920.0f, 510.0f, 830.0f, 1060.0f, 650.0f};
          float pos = progress * 7.0f;
          int syl = (int)pos;
          if (syl > 6) syl = 6;
          float inSyl = pos - (float)syl;
          uint32_t h = (soundSeed ^ (syl * 0x9E37UL));
          uint8_t idx = h & 7;
          float glideDir = ((h >> 3) & 1) ? 260.0f : -210.0f;
          float vib = ((h >> 4) & 1) ? (fastSinTurns(t * 24.0f) * 55.0f) : 0.0f;
          float freq = (sylFreqs[idx] + inSyl * glideDir + vib) * pitch;
          if (freq < 220.0f) freq = 220.0f;
          phase1 += freq * INV_SR;
          phase2 += (freq * 2.0f) * INV_SR;
          // Piccola pausa naturale tra una parola e l'altra (sillaba 3 più corta)
          float gate = (syl == 3) ? 0.55f : 0.78f;
          float sEnv = (inSyl < gate) ? fastSinTurns((inSyl / gate) * 0.5f) : 0.0f;
          sample = (fastSinTurns(phase1) * 0.40f + fastSinTurns(phase2) * 0.16f) * sEnv;
          break;
        }
        case SND_VOICE_EXCITED: {
          // Esclamazione entusiasta ("Wooo-hoo!!" / "Yip-piii!!")
          float shift = (float)(soundSeed & 3) * 40.0f;
          float freq = 600.0f;
          float sEnv = 0.0f;
          if (progress < 0.34f) {
            float p = progress * 2.9412f;
            freq = (580.0f + shift + p * 340.0f) * pitch;
            sEnv = fastSinTurns(p * 0.5f);
          } else if (progress > 0.40f) {
            float p = (progress - 0.40f) * 1.6667f;
            freq = (720.0f + shift + p * p * 540.0f + fastSinTurns(t * 22.0f) * 35.0f) * pitch;
            sEnv = fastSinTurns(p * 0.5f);
          }
          phase1 += freq * INV_SR;
          phase2 += (freq * 2.0f) * INV_SR;
          sample = (fastSinTurns(phase1) * 0.42f + fastSinTurns(phase2) * 0.15f) * sEnv;
          break;
        }
        case SND_VOICE_AFFECTION: {
          // Versetto tenero stile Wall-E ("Aww-wuuu~") morbido e vellutato
          float shift = (float)(soundSeed & 3) * 28.0f;
          float curve = fastSinTurns(progress * 0.5f);
          float freq = (420.0f + shift + curve * 210.0f - progress * 90.0f + fastSinTurns(t * 11.0f) * 15.0f) * pitch;
          phase1 += freq * INV_SR;
          phase2 += (freq * 2.0f) * INV_SR;
          float sEnv = curve * (1.0f - progress * 0.25f);
          sample = (fastSinTurns(phase1) * 0.44f + fastSinTurns(phase2) * 0.10f) * sEnv;
          break;
        }
        case SND_VOICE_THINK: {
          // Borbottio pensieroso + lampadina finale ("Mmm-bup... bii!") con armonica 2x ben udibile
          float freq = 380.0f;
          float sEnv = 0.0f;
          if (progress < 0.38f) {
            float p = progress * 2.6316f;
            freq = (370.0f + fastSinTurns(p * 0.5f) * 75.0f) * pitch;
            sEnv = fastSinTurns(p * 0.5f) * 0.90f;
          } else if (progress > 0.46f && progress < 0.68f) {
            float p = (progress - 0.46f) * 4.545f;
            freq = (450.0f - p * 95.0f) * pitch;
            sEnv = fastSinTurns(p * 0.5f) * 0.90f;
          } else if (progress > 0.74f) {
            float p = (progress - 0.74f) * 3.846f;
            freq = (780.0f + p * 340.0f) * pitch;
            sEnv = fastSinTurns(p * 0.5f);
          }
          phase1 += freq * INV_SR;
          phase2 += (freq * 2.0f) * INV_SR;
          sample = (fastSinTurns(phase1) * 0.42f + fastSinTurns(phase2) * 0.18f) * sEnv;
          break;
        }
        case SND_VOICE_WHISTLE: {
          // Doppio fischietto simpatico ("fiuuu-fiu!") puro e pulito
          float shift = (float)(soundSeed & 3) * 60.0f;
          float freq = 1200.0f;
          float sEnv = 0.0f;
          if (progress < 0.55f) {
            float p = progress * 1.8182f;
            freq = (1380.0f + shift - p * 420.0f + fastSinTurns(t * 10.0f) * 18.0f) * pitch;
            sEnv = fastSinTurns(p * 0.5f);
          } else if (progress > 0.64f) {
            float p = (progress - 0.64f) * 2.7778f;
            freq = (1080.0f + shift + p * 460.0f) * pitch;
            sEnv = fastSinTurns(p * 0.5f);
          }
          phase1 += freq * INV_SR;
          sample = fastSinTurns(phase1) * 0.36f * sEnv;
          break;
        }
        case SND_VOICE_GRUMBLE: {
          // Brontolio articolato buffo da 4 sillabe basse ("mrr-bup-mrr-grr")
          float pos = progress * 4.0f;
          int syl = (int)pos;
          if (syl > 3) syl = 3;
          float inSyl = pos - (float)syl;
          float baseF = 165.0f + (float)((soundSeed + syl * 3) & 3) * 32.0f;
          float freq = (baseF - inSyl * 38.0f + fastSinTurns(t * 28.0f) * 16.0f) * pitch;
          phase1 += freq * INV_SR;
          float saw = fastFracPos(phase1) * 2.0f - 1.0f;
          float sEnv = (inSyl < 0.78f) ? fastSinTurns((inSyl * 1.282f) * 0.5f) : 0.0f;
          sample = (saw * 0.26f + fastSinTurns(phase1) * 0.22f) * sEnv;
          break;
        }
        case SND_NOTIFY_PING: {
          // Tri-tono cristallino stile iPhone/Mac (C6 -> E6 -> G6)
          static const float triNotes[3] = {1046.50f, 1318.51f, 1567.98f};
          float pos = progress * 3.0f;
          int idx = (int)pos;
          if (idx > 2) idx = 2;
          float inN = pos - (float)idx;
          float freq = triNotes[idx];
          phase1 += freq * INV_SR;
          phase2 += (freq * 2.0f) * INV_SR;
          float sEnv = (1.0f - inN * 0.65f) * fastSinTurns(min(1.0f, inN * 4.5f) * 0.25f);
          sample = (fastSinTurns(phase1) * 0.42f + fastSinTurns(phase2) * 0.14f) * sEnv;
          break;
        }
        case SND_NOTIFY_RING: {
          // Doppio squillo telefono squillante (2 trilli modulati a 20 Hz)
          float seg = progress * 2.0f;
          float inSeg = seg - (float)((int)seg);
          if (inSeg < 0.72f) {
            float p = inSeg * 1.3889f;
            float trill = (fastSinTurns(t * 20.0f) > 0.0f) ? 1.0f : 0.0f;
            float f1 = trill > 0.5f ? 987.77f : 1174.66f; // B5 / D6
            phase1 += f1 * INV_SR;
            phase2 += (f1 * 1.5f) * INV_SR;
            float sEnv = fastSinTurns(p * 0.5f);
            sample = (fastSinTurns(phase1) * 0.40f + fastSinTurns(phase2) * 0.16f) * sEnv;
          }
          break;
        }
        case SND_KNOCK: {
          // Bussata realistica sul vetro dello schermo ("TOC!"): tono risonante + click vetroso secco
          float dec = (1.0f - progress) * (1.0f - progress);
          float clickEnv = (progress < 0.22f) ? (1.0f - progress * 4.545f) : 0.0f;
          float noise = audioFastNoise(rngState);
          phase1 += (240.0f - progress * 95.0f) * INV_SR;
          phase2 += (680.0f - progress * 180.0f) * INV_SR;
          phase3 += 1350.0f * INV_SR;
          sample = (fastSinTurns(phase1) * 0.55f + fastSinTurns(phase2) * 0.25f) * dec
                 + (fastSinTurns(phase3) * 0.28f + noise * 0.42f) * clickEnv;
          break;
        }
        case SND_BTTF: {
          // Ritorno al Futuro: turbina DeLorean fino a 88 MPH -> scarica salto temporale -> accordo eroico anni '80!
          if (progress < 0.54f) {
            float p = progress * 1.85185f; // 0..1
            float whineF = 180.0f + p * p * 1020.0f;
            float pulseRate = 5.0f + p * 18.0f;
            float mod = 0.55f + 0.45f * fastSinTurns(t * pulseRate);
            phase1 += whineF * INV_SR;
            phase2 += (whineF * 1.5f) * INV_SR;
            sample = (fastSinTurns(phase1) * 0.34f + fastSinTurns(phase2) * 0.18f) * mod * (0.35f + 0.65f * p);
          } else if (progress < 0.72f) {
            float p = (progress - 0.54f) * 5.5556f;
            float noise = audioFastNoise(rngState);
            float zap = (fastFracPos(t * 26.0f) < 0.5f) ? 1.0f : 0.25f;
            phase1 += (950.0f - p * 780.0f) * INV_SR;
            sample = (noise * 0.58f * zap + fastSinTurns(phase1) * 0.42f) * (1.0f - p * 0.55f);
          } else {
            float p = (progress - 0.72f) * 3.5714f;
            float envH = fastSinTurns(min(1.0f, p * 3.5f) * 0.25f) * (1.0f - p * 0.65f);
            // Accordo fanfara eroico Bb4 (466.16) + F5 (698.46) + Bb5 (932.33)
            phase1 += 466.16f * INV_SR;
            phase2 += 698.46f * INV_SR;
            phase3 += 932.33f * INV_SR;
            float saw1 = fastFracPos(phase1) * 2.0f - 1.0f;
            sample = (saw1 * 0.18f + fastSinTurns(phase1) * 0.26f + fastSinTurns(phase2) * 0.24f + fastSinTurns(phase3) * 0.22f) * envH;
          }
          break;
        }
        case SND_HOURLY_CHIME: {
          // Carillon orario caldo stile Classic Mac / Westminster (4 note cristalline E5 -> C5 -> D5 -> G4 -> C6)
          static const float chimeNotes[4] = {659.25f, 523.25f, 587.33f, 783.99f};
          float pos = progress * 4.0f;
          int idx = (int)pos;
          if (idx > 3) idx = 3;
          float inN = pos - (float)idx;
          float freq = chimeNotes[idx];
          phase1 += freq * INV_SR;
          phase2 += (freq * 2.0f) * INV_SR;
          phase3 += (freq * 3.0f) * INV_SR;
          float atk = (inN < 0.05f) ? (inN * 20.0f) : 1.0f;
          float dec = (1.0f - inN * 0.72f) * (1.0f - inN * 0.45f);
          sample = (fastSinTurns(phase1) * 0.48f + fastSinTurns(phase2) * 0.24f + fastSinTurns(phase3) * 0.10f) * atk * dec;
          break;
        }
        case SND_SYNTH_NOTE: {
          // Nota calda stile Piano Elettrico DX7 per la Mini Tastiera Web!
          float freq = synthNoteHz;
          phase1 += freq * INV_SR;
          phase2 += (freq * 2.0f) * INV_SR;
          phase3 += (freq * 3.0f) * INV_SR;
          float atk = (progress < 0.04f) ? (progress * 25.0f) : 1.0f;
          float dec = (1.0f - progress) * (1.0f - progress * 0.4f);
          float fm = fastSinTurns(phase2) * (0.35f * (1.0f - progress));
          sample = (fastSinTurns(phase1 + fm * 0.12f) * 0.54f + fastSinTurns(phase2) * 0.22f + fastSinTurns(phase3) * 0.08f) * atk * dec;
          break;
        }
        case SND_XMAS_JINGLE:
        case SND_XMAS_BELLS:
        case SND_XMAS_DECK:
        case SND_HOL_NEWYEAR:
        case SND_HOL_BEFANA:
        case SND_HOL_BDAY:
        case SND_HOL_VALENTINE:
        case SND_HOL_CARNIVAL:
        case SND_HOL_EASTER:
        case SND_HOL_SUMMER:
        case SND_HOL_HALLOWEEN: {
          // Motore unificato Jingle Festività (~5,3–6,4 s) con sustain reale (-1.0f = tieni nota, 0.0f = pausa) e timbri dedicati!
          static const float jbNotes[32] = {
            // Natale 1: Jingle Bells completo
            659.25f, 659.25f, 659.25f, -1.0f,   659.25f, 659.25f, 659.25f, -1.0f,
            659.25f, 783.99f, 523.25f, 587.33f, 659.25f, -1.0f,   -1.0f,   0.0f,
            698.46f, 698.46f, 698.46f, 698.46f, 698.46f, 659.25f, 659.25f, 659.25f,
            783.99f, 783.99f, 698.46f, 587.33f, 523.25f, -1.0f,   -1.0f,   0.0f
          };
          static const float wwNotes[48] = {
            // Natale 2: We Wish You a Merry Christmas (3/4 completo)
            392.00f, -1.0f,
            523.25f, -1.0f, 523.25f, 587.33f, 523.25f, 493.88f,
            440.00f, -1.0f, 440.00f, -1.0f,   440.00f, -1.0f,
            587.33f, -1.0f, 587.33f, 659.25f, 587.33f, 523.25f,
            493.88f, -1.0f, 392.00f, -1.0f,   392.00f, -1.0f,
            659.25f, -1.0f, 659.25f, 698.46f, 659.25f, 587.33f,
            523.25f, -1.0f, 440.00f, -1.0f,   392.00f, 392.00f,
            440.00f, -1.0f, 587.33f, -1.0f,   493.88f, -1.0f,
            523.25f, -1.0f, -1.0f,   -1.0f
          };
          static const float dhNotes[32] = {
            // Natale 3: Deck the Halls completo
            783.99f, -1.0f, -1.0f,   698.46f, 659.25f, -1.0f,   587.33f, -1.0f,
            523.25f, -1.0f, 587.33f, -1.0f,   659.25f, -1.0f,   523.25f, -1.0f,
            587.33f, 659.25f, 698.46f, 587.33f, 659.25f, -1.0f, -1.0f,   587.33f,
            523.25f, -1.0f, 493.88f, -1.0f,   523.25f, -1.0f,   -1.0f,   0.0f
          };
          static const float nyNotes[40] = {
            // Capodanno: Auld Lang Syne (Valzer delle Candele) in Do Maggiore
            392.00f, -1.0f, 523.25f, -1.0f, -1.0f, 523.25f, 523.25f, -1.0f,
            659.25f, -1.0f, 587.33f, -1.0f, -1.0f, 523.25f, 587.33f, -1.0f,
            659.25f, -1.0f, 523.25f, -1.0f, -1.0f, 523.25f, 659.25f, -1.0f,
            783.99f, -1.0f, 880.00f, -1.0f, -1.0f, -1.0f,   -1.0f,   -1.0f,
            783.99f, -1.0f, 659.25f, -1.0f, 587.33f, -1.0f, 523.25f, -1.0f
          };
          static const float bfNotes[40] = {
            // Befana: Marcetta folk fiabesca ("La Befana vien di notte...")
            659.25f, 659.25f, 880.00f, -1.0f,   783.99f, 698.46f, 659.25f, -1.0f,
            587.33f, 659.25f, 698.46f, 587.33f, 659.25f, -1.0f,   523.25f, -1.0f,
            659.25f, 659.25f, 880.00f, -1.0f,   987.77f, 880.00f, 783.99f, -1.0f,
            698.46f, 659.25f, 587.33f, 493.88f, 523.25f, -1.0f,   659.25f, -1.0f,
            783.99f, 698.46f, 659.25f, 587.33f, 523.25f, -1.0f,   -1.0f,   0.0f
          };
          static const float bdNotes[48] = {
            // Compleanno Mac 1984: Tanti Auguri a Te completo (tutti e 4 i versi!)
            392.00f, 392.00f, 440.00f, -1.0f, 392.00f, -1.0f, 523.25f, -1.0f, 493.88f, -1.0f, -1.0f, 0.0f,
            392.00f, 392.00f, 440.00f, -1.0f, 392.00f, -1.0f, 587.33f, -1.0f, 523.25f, -1.0f, -1.0f, 0.0f,
            392.00f, 392.00f, 783.99f, -1.0f, 659.25f, -1.0f, 523.25f, -1.0f, 493.88f, -1.0f, 440.00f, -1.0f,
            698.46f, 698.46f, 659.25f, -1.0f, 523.25f, -1.0f, 587.33f, -1.0f, 523.25f, -1.0f, -1.0f, 0.0f
          };
          static const float vlNotes[36] = {
            // San Valentino: Valzer romantico carillon dolce (3/4)
            659.25f, -1.0f, 783.99f, 1046.50f, -1.0f, 987.77f, 880.00f, -1.0f, 783.99f, 659.25f, -1.0f, -1.0f,
            698.46f, -1.0f, 880.00f, 783.99f,  -1.0f, 698.46f, 659.25f, -1.0f, 587.33f, 523.25f, -1.0f, -1.0f,
            587.33f, -1.0f, 698.46f, 880.00f,  -1.0f, 783.99f, 698.46f, -1.0f, 659.25f, 587.33f, 659.25f, 523.25f
          };
          static const float cvNotes[40] = {
            // Carnevale: Marcia allegra del Circo & Tarantella!
            523.25f, 493.88f, 466.16f, 440.00f, 415.30f, 392.00f, 369.99f, 349.23f,
            329.63f, 349.23f, 392.00f, 440.00f, 493.88f, 523.25f, 587.33f, -1.0f,
            659.25f, 783.99f, 659.25f, 523.25f, 587.33f, 698.46f, 587.33f, 493.88f,
            523.25f, 659.25f, 783.99f, 880.00f, 783.99f, 698.46f, 659.25f, 587.33f,
            523.25f, 659.25f, 783.99f, 1046.50f, 1046.50f, -1.0f, -1.0f,   0.0f
          };
          static const float eaNotes[40] = {
            // Pasqua: Campane di Primavera / Inno alla Gioia festoso!
            659.25f, -1.0f, 659.25f, -1.0f, 698.46f, -1.0f, 783.99f, -1.0f,
            783.99f, -1.0f, 698.46f, -1.0f, 659.25f, -1.0f, 587.33f, -1.0f,
            523.25f, -1.0f, 523.25f, -1.0f, 587.33f, -1.0f, 659.25f, -1.0f,
            659.25f, -1.0f, -1.0f,   587.33f, 587.33f, -1.0f, -1.0f, 0.0f,
            659.25f, 698.46f, 783.99f, 659.25f, 587.33f, 659.25f, 523.25f, -1.0f
          };
          static const float smNotes[36] = {
            // Ferragosto / Estate: Calypso & Marimba soleggiata!
            783.99f, 659.25f, 523.25f, -1.0f, 659.25f, 783.99f, 880.00f, -1.0f,
            783.99f, 659.25f, 587.33f, 659.25f, 523.25f, -1.0f, 0.0f,    0.0f,
            880.00f, 783.99f, 659.25f, -1.0f, 698.46f, 659.25f, 587.33f, -1.0f,
            659.25f, 783.99f, 1046.50f, 880.00f, 783.99f, -1.0f, 659.25f, -1.0f,
            783.99f, 880.00f, 1046.50f, -1.0f
          };
          static const float hwNotes[40] = {
            // Halloween: Toccata in Re minore (Bach) + cadenza organo gotico!
            880.00f, 783.99f, 880.00f, -1.0f, -1.0f, -1.0f, 783.99f, 698.46f,
            659.25f, 587.33f, 554.37f, -1.0f, 587.33f, -1.0f, -1.0f, -1.0f,
            440.00f, 392.00f, 440.00f, -1.0f, 329.63f, 349.23f, 277.18f, 293.66f,
            293.66f, -1.0f,   0.0f,    0.0f,  587.33f, 698.46f, 880.00f, 932.33f,
            880.00f, 698.46f, 659.25f, 554.37f, 587.33f, -1.0f, -1.0f,   -1.0f
          };

          static float xmasCurFreq = 0.0f;
          static int xmasLastIdx = -1;
          static float xmasNoteAge = 0.0f;
          static float xmasEnv = 0.0f;
          if (soundSampleIndex == 0) {
            xmasCurFreq = 0.0f;
            xmasLastIdx = -1;
            xmasNoteAge = 0.0f;
            xmasEnv = 0.0f;
          }
          const float *mel = jbNotes;
          int melLen = 32;
          if (curSound == SND_XMAS_BELLS)        { mel = wwNotes; melLen = 48; }
          else if (curSound == SND_XMAS_DECK)    { mel = dhNotes; melLen = 32; }
          else if (curSound == SND_HOL_NEWYEAR)  { mel = nyNotes; melLen = 40; }
          else if (curSound == SND_HOL_BEFANA)   { mel = bfNotes; melLen = 40; }
          else if (curSound == SND_HOL_BDAY)     { mel = bdNotes; melLen = 48; }
          else if (curSound == SND_HOL_VALENTINE){ mel = vlNotes; melLen = 36; }
          else if (curSound == SND_HOL_CARNIVAL) { mel = cvNotes; melLen = 40; }
          else if (curSound == SND_HOL_EASTER)   { mel = eaNotes; melLen = 40; }
          else if (curSound == SND_HOL_SUMMER)   { mel = smNotes; melLen = 36; }
          else if (curSound == SND_HOL_HALLOWEEN){ mel = hwNotes; melLen = 40; }

          float pos = progress * (float)melLen;
          int idx = (int)pos;
          if (idx >= melLen) idx = melLen - 1;
          float inN = pos - (float)idx;
          if (idx != xmasLastIdx) {
            xmasLastIdx = idx;
            float nf = mel[idx];
            if (nf > 10.0f) {
              xmasCurFreq = nf;
              xmasNoteAge = 0.0f;
              xmasEnv = 1.0f;
            } else if (nf == 0.0f) {
              xmasCurFreq = 0.0f;
              xmasEnv = 0.0f;
            }
          }
          xmasNoteAge += INV_SR;
          if (xmasCurFreq > 10.0f) {
            if (curSound == SND_HOL_HALLOWEEN) {
              // Timbro Organo Gotico da cattedrale con leggero vibrato spettrale!
              float vib = 1.0f + fastSinTurns(t * 5.2f) * 0.008f;
              float f = xmasCurFreq * vib;
              phase1 += f * INV_SR;
              phase2 += (f * 2.0f) * INV_SR;
              phase3 += (f * 3.0f) * INV_SR;
              phase4 += (f * 0.5f) * INV_SR;
              xmasEnv *= 0.99990f; // Sustain lungo da canne d'organo
              float atk = (xmasNoteAge < 0.015f) ? (xmasNoteAge * 66.6f) : 1.0f;
              sample = (fastSinTurns(phase1) * 0.36f + fastSinTurns(phase2) * 0.20f +
                        fastSinTurns(phase3) * 0.16f + fastSinTurns(phase4) * 0.22f) * (atk * xmasEnv);
            } else if (curSound == SND_HOL_VALENTINE) {
              // Carillon romantico morbido / flauto caldo
              phase1 += xmasCurFreq * INV_SR;
              phase2 += (xmasCurFreq * 2.0f) * INV_SR;
              xmasEnv *= 0.99982f;
              float atk = (xmasNoteAge < 0.018f) ? (xmasNoteAge * 55.5f) : 1.0f;
              sample = (fastSinTurns(phase1) * 0.56f + fastSinTurns(phase2) * 0.18f) * (atk * xmasEnv);
            } else if (curSound == SND_HOL_CARNIVAL || curSound == SND_HOL_SUMMER) {
              // Marimba / Xilofono brillante e saltellante
              phase1 += xmasCurFreq * INV_SR;
              phase2 += (xmasCurFreq * 4.0f) * INV_SR;
              xmasEnv *= 0.99968f;
              float atk = (xmasNoteAge < 0.004f) ? (xmasNoteAge * 250.0f) : 1.0f;
              sample = (fastSinTurns(phase1) * 0.58f + fastSinTurns(phase2) * 0.18f) * (atk * xmasEnv);
            } else {
              // Carillon cristallino / Glockenspiel festoso (Natale, Capodanno, Befana, Pasqua, Compleanno)
              phase1 += xmasCurFreq * INV_SR;
              phase2 += (xmasCurFreq * 2.0f) * INV_SR;
              phase3 += (xmasCurFreq * 3.0f) * INV_SR;
              xmasEnv *= 0.9997875f;
              float atk = (xmasNoteAge < 0.008f) ? (xmasNoteAge * 125.0f) : 1.0f;
              sample = (fastSinTurns(phase1) * 0.46f + fastSinTurns(phase2) * 0.24f + fastSinTurns(phase3) * 0.10f) * (atk * xmasEnv);
            }
          }
          // Campanellini da slitta / festa sugli accenti (non su Halloween né San Valentino!)
          if (curSound != SND_HOL_HALLOWEEN && curSound != SND_HOL_VALENTINE) {
            int bellDiv = (curSound == SND_XMAS_BELLS) ? 6 : 4;
            if ((idx % bellDiv == 0) && inN < 0.26f) {
              float bellNoise = audioFastNoise(rngState);
              phase4 += 3150.0f * INV_SR;
              sample += (fastSinTurns(phase4) * 0.06f + bellNoise * 0.035f) * (1.0f - inN * 3.8f);
            }
          }
          break;
        }
        case SND_LEVEL_UP: {
          // Fanfara 8-bit RPG / Arcade Level-Up ascendente con accordo finale scintillante (~2.5s)
          static const float lvNotes[16] = {
            523.25f, 659.25f, 783.99f, 1046.50f,  -1.0f,   0.0f, 783.99f,  880.00f,
            987.77f, 1046.50f, 1318.51f, 1567.98f, 1046.50f, -1.0f, -1.0f, -1.0f
          };
          static float lvFreq = 0.0f;
          static int lvLastIdx = -1;
          static float lvAge = 0.0f;
          static float lvEnv = 0.0f;
          if (soundSampleIndex == 0) {
            lvFreq = 0.0f; lvLastIdx = -1; lvAge = 0.0f; lvEnv = 0.0f;
          }
          float pos = progress * 16.0f;
          int idx = (int)pos;
          if (idx > 15) idx = 15;
          if (idx != lvLastIdx) {
            lvLastIdx = idx;
            float nf = lvNotes[idx];
            if (nf > 10.0f) {
              lvFreq = nf;
              lvAge = 0.0f;
              lvEnv = 1.0f;
            } else if (nf == 0.0f) {
              lvFreq = 0.0f;
              lvEnv = 0.0f;
            }
          }
          lvAge += INV_SR;
          if (lvFreq > 10.0f) {
            float vib = (idx >= 12) ? (1.0f + fastSinTurns(t * 7.5f) * 0.007f) : 1.0f;
            float f = lvFreq * vib;
            phase1 += f * INV_SR;
            phase2 += (f * 2.0f) * INV_SR;
            float atk = (lvAge < 0.006f) ? (lvAge * 166.6f) : 1.0f;
            lvEnv *= (idx >= 12) ? 0.99988f : 0.99974f;
            float lead = fastSinTurns(phase1) * 0.48f + fastSinTurns(phase2) * 0.24f;
            if (idx >= 12) {
              // Accordo trionfale finale (DO6 + MI6 + SOL5) con brillio 8-bit!
              phase3 += (1318.51f * vib) * INV_SR;
              phase4 += (783.99f * vib) * INV_SR;
              lead += fastSinTurns(phase3) * 0.22f + fastSinTurns(phase4) * 0.20f;
            } else {
              phase3 += (f * 0.5f) * INV_SR;
              lead += fastSinTurns(phase3) * 0.16f;
            }
            sample = lead * (atk * lvEnv);
          }
          break;
        }
        default: break;
      }
      if (sample > 1.2f) sample = 1.2f;
      else if (sample < -1.2f) sample = -1.2f;
      sampleQ15 = (int32_t)(sample * 32767.0f);
      soundSampleIndex++;
      } // fine AMODE_SFX

      if (phase1 >= 1024.0f) phase1 -= 1024.0f;
      if (phase2 >= 1024.0f) phase2 -= 1024.0f;
      if (phase3 >= 1024.0f) phase3 -= 1024.0f;
      if (phase4 >= 1024.0f) phase4 -= 1024.0f;

      // === MASTER DSP IN INTERI 32-BIT: Filtro Passa-Basso Caldo + Micro-Eco (128 ms) + Soft Clipping ===
      lpStateQ15 += ((sampleQ15 - lpStateQ15) * lpAlphaQ8) >> 8;
      int32_t wetQ15 = (int32_t)echoBuf[echoIdx];
      int32_t outQ15 = lpStateQ15 + ((wetQ15 * echoMixQ8) >> 8);
      int32_t fbQ15 = ((lpStateQ15 * 166) >> 8) + ((wetQ15 * echoFbQ8) >> 8);
      if (fbQ15 > 31000) fbQ15 = 31000;
      else if (fbQ15 < -31000) fbQ15 = -31000;
      echoBuf[echoIdx] = (int16_t)fbQ15;
      echoIdx = (echoIdx + 1) & 2047;

      // Soft-clipping caldo veloce in interi (previene distorsioni dure anche con 4 voci + boost vocale)
      int32_t absQ = (outQ15 >= 0) ? outQ15 : -outQ15;
      int32_t clipKnee = (curMode == AMODE_WAV) ? 29000 : 24000;
      if (absQ > clipKnee) {
        int32_t over = absQ - clipKnee;
        int32_t head = 32767 - clipKnee;
        int32_t comp = clipKnee + (over * head) / (over + 16000);
        outQ15 = (outQ15 >= 0) ? comp : -comp;
      }
      if (outQ15 > 32767) outQ15 = 32767;
      else if (outQ15 < -32767) outQ15 = -32767;
      chunkEnergy += (uint32_t)((outQ15 >= 0) ? outQ15 : -outQ15);

      int32_t scaled = (outQ15 * volQ15) >> 15;
      if (scaled > 32500) scaled = 32500;
      else if (scaled < -32500) scaled = -32500;
      int16_t pcm = (int16_t)scaled;
      stereoBuf[i * 2] = pcm;
      stereoBuf[i * 2 + 1] = pcm;
    }

    // Aggiorna livello audio live (0..100) e 7 bande per bocca parlante & equalizzatore OLED!
    int lvl = (int)((chunkEnergy / (uint32_t)chunkSamples) / 135UL);
    if (lvl > 100) lvl = 100;
    audioVizLevel = (uint8_t)lvl;
    for (int b = 0; b < 7; b++) {
      uint32_t h = (rngState ^ (uint32_t)(b * 7919 + echoIdx));
      int bandV = (lvl * (60 + (int)(h & 63))) / 100;
      if (bandV > 100) bandV = 100;
      audioVizBands[b] = (uint8_t)bandV;
    }

    if (i2s.write((uint8_t*)stereoBuf, sizeof(stereoBuf)) == 0) {
      vTaskDelay(pdMS_TO_TICKS(5));
    }
  }
}

void setupI2S() {
  for (int i = 0; i < 256; i++) {
    sinTable[i] = (int16_t)(sinf((float)i * 6.2831853f / 256.0f) * 32767.0f);
  }
  i2s.setPins(I2S_BCLK, I2S_LRC, I2S_DIN);
  if (i2s.begin(I2S_MODE_STD, SAMPLE_RATE, I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_STEREO)) {
    audioReady = true;
    // Priorità 4 (sopra loop OLED 60FPS / HTTP / BLE) così Jukebox e Voce sono 100% fluidi senza mai scattare!
    xTaskCreate(audioTask, "audioTask", 4096, NULL, 4, &audioTaskHandle);
    Serial.printf("OK: Audio I2S attivo (BCLK=%d, LRC=%d, DIN=%d, vol=%d%%)\n", I2S_BCLK, I2S_LRC, I2S_DIN, savedVolume);
  } else {
    Serial.println(F("ERRORE: Audio I2S i2s.begin() fallito!"));
  }
}

// =========================================================================
// METEO OPENWEATHERMAP & WIFI
// =========================================================================
String getWeatherDescIT(int code) {
  if (code >= 200 && code < 300) return "TEMPORALE";
  if (code >= 300 && code < 400) return "PIOGGERELLA";
  if (code >= 500 && code < 600) return "PIOGGIA";
  if (code >= 600 && code < 700) return "NEVE";
  if (code >= 700 && code < 800) return "NEBBIA";
  if (code == 800) return "SERENO";
  if (code == 801 || code == 802) return "POCO NUVOLOSO";
  if (code == 803 || code == 804) return "NUVOLOSO";
  return "METEO";
}

String urlEncode(const String& str) {
  String encoded = "";
  char code0, code1;
  for (unsigned int i = 0; i < str.length(); i++) {
    unsigned char c = (unsigned char)str.charAt(i);
    if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.') {
      encoded += (char)c;
    } else if (c == ' ') {
      encoded += '+';
    } else {
      code1 = (c & 0xf) + '0';
      if ((c & 0xf) > 9) code1 = (c & 0xf) - 10 + 'A';
      unsigned char hi = (c >> 4) & 0xf;
      code0 = hi + '0';
      if (hi > 9) code0 = hi - 10 + 'A';
      encoded += '%';
      encoded += code0;
      encoded += code1;
    }
  }
  return encoded;
}

void saveWiFiParamsCallback() {
  preferences.begin("mac-pet", false);
  String k = custom_api_key.getValue(); k.trim();
  String c = custom_city.getValue(); c.trim();
  String v = custom_volume.getValue(); v.trim();
  String n = custom_night.getValue(); n.trim();
  if (k.length() > 0) {
    savedApiKey = k;
    preferences.putString("api_key", savedApiKey);
  }
  if (c.length() > 0) {
    strncpy(savedCity, c.c_str(), sizeof(savedCity) - 1);
    savedCity[sizeof(savedCity) - 1] = '\0';
    preferences.putString("city", savedCity);
  }
  if (v.length() > 0) {
    savedVolume = constrain(v.toInt(), 0, 100);
    preferences.putInt("volume", savedVolume);
  }
  if (n.length() > 0) {
    nightModeEnabled = (n.toInt() != 0);
    preferences.putBool("night_mode", nightModeEnabled);
  }
  preferences.end();
}

void configModeCallback(WiFiManager *myWiFiManager) {
  display.invertDisplay(false);
  display.clearDisplay();
  // Finestra stile Classic Mac OS per configurazione WiFi
  display.drawRect(0, 0, 128, 64, SSD1306_WHITE);
  display.fillRect(0, 0, 128, 12, SSD1306_WHITE);
  display.fillRect(3, 3, 6, 6, SSD1306_BLACK);
  display.setTextSize(1);
  display.setTextColor(SSD1306_BLACK);
  display.setCursor(16, 2);
  display.print("WIFI SETUP");
  display.setTextColor(SSD1306_WHITE);
  display.setCursor(8, 18);
  display.print("Connetti WiFi a:");
  display.setCursor(8, 31);
  display.print("AP: ");
  display.print(myWiFiManager->getConfigPortalSSID());
  display.setCursor(8, 46);
  display.print("IP: 192.168.4.1");
  flushOledDisplay();
}

static int mapWmoToOwmCode(int wmo) {
  if (wmo == 0) return 800;                                      // Sereno
  if (wmo == 1 || wmo == 2) return 801;                          // Poco nuvoloso
  if (wmo == 3) return 804;                                      // Nuvoloso
  if (wmo == 45 || wmo == 48) return 741;                        // Nebbia
  if (wmo >= 51 && wmo <= 57) return 300;                        // Pioggerella
  if ((wmo >= 61 && wmo <= 67) || (wmo >= 80 && wmo <= 82)) return 500; // Pioggia
  if ((wmo >= 71 && wmo <= 77) || wmo == 85 || wmo == 86) return 600;   // Neve
  if (wmo >= 95 && wmo <= 99) return 200;                        // Temporale
  return 800;
}

static bool fetchOpenMeteo(struct WeatherSnapshot &out, bool hourlyOnly = false) {
  String rawCity = String(savedCity);
  rawCity.trim();
  if (rawCity.length() == 0) rawCity = "Roma";

  // 1. Risolve la città in (lat, lon) via Geocoding gratuito Open-Meteo (cache in RAM finché la città non cambia!)
  if (!geoCacheValid || !geoCacheCity.equalsIgnoreCase(rawCity)) {
    String cityOnly = rawCity;
    String countryCode = "";
    int comma = rawCity.indexOf(',');
    if (comma > 0) {
      cityOnly = rawCity.substring(0, comma);
      cityOnly.trim();
      countryCode = rawCity.substring(comma + 1);
      countryCode.trim();
      countryCode.toUpperCase();
    }
    String geoUrl = "http://geocoding-api.open-meteo.com/v1/search?name=" +
                    urlEncode(cityOnly) + "&count=1&language=it&format=json";
    if (countryCode.length() == 2) {
      geoUrl += "&countryCode=" + countryCode;
    }

    HTTPClient httpGeo;
    httpGeo.begin(geoUrl);
    httpGeo.setTimeout(3500);
    int gCode = httpGeo.GET();
    bool gotCoords = false;
    if (gCode == HTTP_CODE_OK) {
      String gPayload = httpGeo.getString();
      JsonDocument gDoc;
      if (!deserializeJson(gDoc, gPayload) && gDoc["results"].size() > 0) {
        geoCacheLat = gDoc["results"][0]["latitude"].as<float>();
        geoCacheLon = gDoc["results"][0]["longitude"].as<float>();
        geoCacheCity = rawCity;
        geoCacheValid = true;
        gotCoords = true;
      }
    }
    httpGeo.end();
    if (!gotCoords) {
      if (!hourlyOnly) {
        strncpy(out.desc, "CITTA NON TROVATA", sizeof(out.desc) - 1);
        out.desc[sizeof(out.desc) - 1] = '\0';
      }
      return false;
    }
  }

  // 2. Scarica meteo attuale + dettagli (percepita, vento, pressione) + prossime 6 ore + prossimi 3 giorni da Open-Meteo (0 API Key, ~1.4KB!)
  char mUrl[420];
  snprintf(mUrl, sizeof(mUrl),
           "http://api.open-meteo.com/v1/forecast?latitude=%.4f&longitude=%.4f"
           "&current=temperature_2m,apparent_temperature,relative_humidity_2m,weather_code,wind_speed_10m,surface_pressure"
           "&hourly=temperature_2m,weather_code,precipitation_probability"
           "&daily=weather_code,temperature_2m_max,temperature_2m_min,sunrise,sunset,uv_index_max,precipitation_probability_max"
           "&timeformat=unixtime&forecast_hours=7&forecast_days=4",
           geoCacheLat, geoCacheLon);

  HTTPClient httpM;
  httpM.begin(mUrl);
  httpM.setTimeout(4000);
  int mCode = httpM.GET();
  bool ok = false;
  if (mCode == HTTP_CODE_OK) {
    String mPayload = httpM.getString();
    JsonDocument mDoc;
    if (!deserializeJson(mDoc, mPayload)) {
      if (!mDoc["current"]["apparent_temperature"].isNull()) out.feelsLike = mDoc["current"]["apparent_temperature"].as<float>();
      if (!mDoc["current"]["wind_speed_10m"].isNull())       out.windKmh   = mDoc["current"]["wind_speed_10m"].as<float>();
      if (!mDoc["current"]["surface_pressure"].isNull())     out.pressure  = (int16_t)lroundf(mDoc["current"]["surface_pressure"].as<float>());
      if (!hourlyOnly && !mDoc["current"]["temperature_2m"].isNull()) {
        int wmo = mDoc["current"]["weather_code"].as<int>();
        out.code = mapWmoToOwmCode(wmo);
        String d = getWeatherDescIT(out.code);
        strncpy(out.desc, d.c_str(), sizeof(out.desc) - 1);
        out.desc[sizeof(out.desc) - 1] = '\0';
        out.temp = mDoc["current"]["temperature_2m"].as<float>();
        out.hum  = mDoc["current"]["relative_humidity_2m"].as<int>();
        if (mDoc["daily"]["sunrise"].size() > 0) out.sunrise = mDoc["daily"]["sunrise"][0].as<long>();
        if (mDoc["daily"]["sunset"].size() > 0)  out.sunset  = mDoc["daily"]["sunset"][0].as<long>();
        out.source = 2; // Open-Meteo (Gratis)
        out.valid = true;
        ok = true;
      }
      // Parsing dettagli giornalieri (Oggi Min/Max + UV Max + Prossimi 3 giorni!)
      JsonArray dTimes = mDoc["daily"]["time"];
      JsonArray dCodes = mDoc["daily"]["weather_code"];
      JsonArray dMaxs  = mDoc["daily"]["temperature_2m_max"];
      JsonArray dMins  = mDoc["daily"]["temperature_2m_min"];
      JsonArray dUvs   = mDoc["daily"]["uv_index_max"];
      JsonArray dProbs = mDoc["daily"]["precipitation_probability_max"];
      if (dMaxs.size() > 0 && dMins.size() > 0) {
        out.todayMax = (int8_t)constrain((int)lroundf(dMaxs[0].as<float>()), -40, 60);
        out.todayMin = (int8_t)constrain((int)lroundf(dMins[0].as<float>()), -40, 60);
      }
      if (dUvs.size() > 0) out.uvMax = dUvs[0].as<float>();
      if (dTimes.size() >= 4 && dCodes.size() >= 4 && dMaxs.size() >= 4 && dMins.size() >= 4) {
        for (int j = 0; j < 3; j++) {
          time_t dts = (time_t)dTimes[j + 1].as<long>() + 43200L; // mezzogiorno locale per giorno settimana sicuro
          struct tm dtm;
          localtime_r(&dts, &dtm);
          out.dailyWday[j] = (uint8_t)(dtm.tm_wday % 7);
          out.dailyCode[j] = (int16_t)mapWmoToOwmCode(dCodes[j + 1].as<int>());
          out.dailyMin[j]  = (int8_t)constrain((int)lroundf(dMins[j + 1].as<float>()), -40, 60);
          out.dailyMax[j]  = (int8_t)constrain((int)lroundf(dMaxs[j + 1].as<float>()), -40, 60);
          out.dailyProb[j] = (dProbs.size() >= 4) ? (uint8_t)constrain(dProbs[j + 1].as<int>(), 0, 100) : 0;
        }
        out.dailyValid = true;
      }
      // Parsing previsioni prossime 6 ore (+1h..+6h) per Scrivania Pro & Avviso Ombrellino!
      JsonArray hTimes = mDoc["hourly"]["time"];
      JsonArray hTemps = mDoc["hourly"]["temperature_2m"];
      JsonArray hCodes = mDoc["hourly"]["weather_code"];
      JsonArray hProbs = mDoc["hourly"]["precipitation_probability"];
      if (hTimes.size() >= 7 && hTemps.size() >= 7 && hCodes.size() >= 7) {
        out.rainInHours = 0;
        out.rainAlertProb = 0;
        out.rainAlertCode = 800;
        for (int k = 0; k < 6; k++) {
          time_t ts = (time_t)hTimes[k + 1].as<long>();
          struct tm htm;
          localtime_r(&ts, &htm);
          out.hourlyHour[k] = (int8_t)htm.tm_hour;
          out.hourlyTemp[k] = (int8_t)constrain((int)lroundf(hTemps[k + 1].as<float>()), -40, 60);
          int owmC = mapWmoToOwmCode(hCodes[k + 1].as<int>());
          out.hourlyCode[k] = (int16_t)owmC;
          uint8_t pr = (hProbs.size() >= 7) ? (uint8_t)constrain(hProbs[k + 1].as<int>(), 0, 100) : 0;
          out.hourlyProb[k] = pr;
          bool wetCode = (owmC >= 200 && owmC < 700);
          if (out.rainInHours == 0 && (wetCode || pr >= 45)) {
            out.rainInHours = (int8_t)(k + 1); // Tra 1..6 ore!
            out.rainAlertProb = (pr > 0) ? pr : 60;
            out.rainAlertCode = wetCode ? (int16_t)owmC : 500;
          }
        }
        out.hourlyValid = true;
        if (hourlyOnly) ok = true;
      }
    }
  }
  httpM.end();
  return ok;
}

void fetchWeatherSync(struct WeatherSnapshot &out) {
  out.valid = weatherValid;
  out.code = weatherCode;
  out.temp = weatherTemp;
  out.hum = weatherHum;
  out.sunrise = sunriseTime;
  out.sunset = sunsetTime;
  out.source = weatherSource;
  out.hourlyValid = hourlyValid;
  for (int k = 0; k < 6; k++) {
    out.hourlyHour[k] = hourlyHour[k];
    out.hourlyTemp[k] = hourlyTemp[k];
    out.hourlyCode[k] = hourlyCode[k];
    out.hourlyProb[k] = hourlyProb[k];
  }
  out.rainInHours = rainInHours;
  out.rainAlertProb = rainAlertProb;
  out.rainAlertCode = rainAlertCode;
  out.feelsLike = weatherFeelsLike;
  out.windKmh = weatherWindKmh;
  out.pressure = weatherPressure;
  out.uvMax = weatherUvMax;
  out.todayMin = todayTempMin;
  out.todayMax = todayTempMax;
  out.dailyValid = dailyValid;
  for (int j = 0; j < 3; j++) {
    out.dailyWday[j] = dailyWday[j];
    out.dailyCode[j] = dailyCode[j];
    out.dailyMin[j] = dailyMin[j];
    out.dailyMax[j] = dailyMax[j];
    out.dailyProb[j] = dailyProb[j];
  }
  strncpy(out.desc, weatherDesc.c_str(), sizeof(out.desc) - 1);
  out.desc[sizeof(out.desc) - 1] = '\0';

  if (WiFi.status() != WL_CONNECTED) return;

  // Se l'utente ha inserito una OpenWeatherMap API Key -> usa OpenWeatherMap (con fallback automatico su Open-Meteo!)
  if (savedApiKey.length() > 0) {
    HTTPClient http;
    String cityQuery = String(savedCity);
    if (cityQuery.equalsIgnoreCase("Roma")) cityQuery = "Rome";
    if (cityQuery.indexOf(',') == -1) cityQuery += ",IT";

    String url = "http://api.openweathermap.org/data/2.5/weather?q=" +
                 urlEncode(cityQuery) + "&units=metric&appid=" + savedApiKey + "&lang=it";

    http.begin(url);
    http.setTimeout(3000);
    int httpCode = http.GET();

    if (httpCode == HTTP_CODE_OK) {
      String payload = http.getString();
      JsonDocument doc;
      if (!deserializeJson(doc, payload)) {
        out.code = doc["weather"][0]["id"].as<int>();
        String d = getWeatherDescIT(out.code);
        strncpy(out.desc, d.c_str(), sizeof(out.desc) - 1);
        out.desc[sizeof(out.desc) - 1] = '\0';
        out.temp = doc["main"]["temp"].as<float>();
        out.hum  = doc["main"]["humidity"].as<int>();
        out.sunrise = doc["sys"]["sunrise"].as<long>();
        out.sunset  = doc["sys"]["sunset"].as<long>();
        out.source = 1; // OpenWeatherMap
        out.valid = true;
        http.end();
        // Scarica comunque le previsioni orarie gratuite da Open-Meteo per Scrivania Pro!
        fetchOpenMeteo(out, true);
        return;
      }
    }
    http.end();
    // Fallback automatico gratuito su Open-Meteo se OpenWeatherMap non risponde o la chiave non è valida!
  }

  // Sorgente gratuita predefinita: Open-Meteo (zero API Key!)
  fetchOpenMeteo(out, false);
}

void weatherFetchTask(void *pvParameters) {
  WeatherSnapshot localSnap;
  fetchWeatherSync(localSnap);
  pendingWeather = localSnap;
  hasPendingWeather = true;
  weatherFetchInProgress = false;
  vTaskDelete(NULL);
}

void startAsyncWeatherFetch() {
  if (weatherFetchInProgress || WiFi.status() != WL_CONNECTED) return;
  weatherFetchInProgress = true;
  if (xTaskCreate(weatherFetchTask, "weatherTask", 8192, NULL, 1, NULL) != pdPASS) {
    weatherFetchInProgress = false;
  }
}

void applyPendingWeatherIfReady() {
  if (!hasPendingWeather) return;
  hasPendingWeather = false;
  weatherValid  = pendingWeather.valid;
  weatherCode   = pendingWeather.code;
  weatherTemp   = pendingWeather.temp;
  weatherHum    = pendingWeather.hum;
  sunriseTime   = pendingWeather.sunrise;
  sunsetTime    = pendingWeather.sunset;
  weatherSource = pendingWeather.source;
  weatherDesc   = String(pendingWeather.desc);
  weatherFeelsLike = pendingWeather.feelsLike;
  weatherWindKmh   = pendingWeather.windKmh;
  weatherPressure  = pendingWeather.pressure;
  weatherUvMax     = pendingWeather.uvMax;
  todayTempMin     = pendingWeather.todayMin;
  todayTempMax     = pendingWeather.todayMax;
  if (pendingWeather.dailyValid) {
    dailyValid = true;
    for (int j = 0; j < 3; j++) {
      dailyWday[j] = pendingWeather.dailyWday[j];
      dailyCode[j] = pendingWeather.dailyCode[j];
      dailyMin[j]  = pendingWeather.dailyMin[j];
      dailyMax[j]  = pendingWeather.dailyMax[j];
      dailyProb[j] = pendingWeather.dailyProb[j];
    }
  }
  if (pendingWeather.hourlyValid) {
    hourlyValid = true;
    for (int k = 0; k < 6; k++) {
      hourlyHour[k] = pendingWeather.hourlyHour[k];
      hourlyTemp[k] = pendingWeather.hourlyTemp[k];
      hourlyCode[k] = pendingWeather.hourlyCode[k];
      hourlyProb[k] = pendingWeather.hourlyProb[k];
    }
    rainInHours   = pendingWeather.rainInHours;
    rainAlertProb = pendingWeather.rainAlertProb;
    rainAlertCode = pendingWeather.rainAlertCode;
  }
}

// Lettura ora locale istantanea e non bloccante (nessun delay se NTP non sincronizzato)
bool getFastLocalTime(struct tm &timeinfo) {
  time_t nowEpoch;
  time(&nowEpoch);
  if (nowEpoch < 1700000000L) return false;
  localtime_r(&nowEpoch, &timeinfo);
  return true;
}

bool isNightHours() {
  struct tm ti;
  if (!getFastLocalTime(ti)) return false;
  int curMin = ti.tm_hour * 60 + ti.tm_min;
  if (nightStartMin < nightEndMin) {
    return (curMin >= nightStartMin && curMin < nightEndMin);
  } else if (nightStartMin > nightEndMin) {
    return (curMin >= nightStartMin || curMin < nightEndMin);
  }
  return false;
}

bool isPreBedtime() {
  if (!nightModeEnabled || isNightHours()) return false;
  struct tm ti;
  if (!getFastLocalTime(ti)) return false;
  int curMin = ti.tm_hour * 60 + ti.tm_min;
  int diff = (nightStartMin - curMin + 1440) % 1440;
  return (diff > 0 && diff <= 30);
}

static void oledSendCmd1(uint8_t c) {
  Wire.beginTransmission(0x3C);
  Wire.write(0x00);
  Wire.write(c);
  Wire.endTransmission();
}

static void oledSendCmd2(uint8_t c1, uint8_t c2) {
  Wire.beginTransmission(0x3C);
  Wire.write(0x00);
  Wire.write(c1);
  Wire.write(c2);
  Wire.endTransmission();
}

static uint8_t lastOledBuf[1024];
static bool oledForceFullFlush = true;

void applyOledDriverConfig() {
  if (oledType == 1) {
    // Inizializzazione completa e pulita per SH1106 1.3" (128x64 su RAM 132 colonne)
    // Ripristina Start Line (0x40), Offset (0xD3 0x00), Multiplex (0xA8 0x3F) e COM Pins (0xDA 0x12)
    // che display.begin() di Adafruit_SSD1306 poteva aver alterato con 0x21 0x00 0x7F!
    oledSendCmd1(0xAE);        // Display OFF
    oledSendCmd2(0xD5, 0xF0);  // Clock divide = 1, Oscillator MAX (~150 Hz refresh verticale senza sfarfallio!)
    oledSendCmd2(0xA8, 0x3F);  // Multiplex ratio = 64 righe
    oledSendCmd2(0xD3, 0x00);  // Display offset = 0
    oledSendCmd1(0x40);        // Display start line = 0
    oledSendCmd2(0xAD, 0x8B);  // DC-DC charge pump ON
    oledSendCmd1(0x33);        // Pump voltage 9.0V (MAX luminosità SH1106 1.3"!)
    oledSendCmd1(0xA1);        // Segment remap
    oledSendCmd1(0xC8);        // COM output scan direction
    oledSendCmd2(0xDA, 0x12);  // COM pins hardware config (128x64)
    oledSendCmd2(0x81, 0xFF);  // Contrast MAX 100%
    oledSendCmd2(0xD9, 0xF1);  // Pre-charge period alta luminosità (allineato a SSD1306)
    oledSendCmd2(0xDB, 0x40);  // VCOMH deselect level MAX
    oledSendCmd1(0xA4);        // Entire display ON (segue RAM)
    oledSendCmd1(0xA6);        // Normal display (non invertito)
    oledSendCmd1(0xAF);        // Display ON
  } else {
    // Ripristina modalità orizzontale standard per SSD1306 0.96"
    oledSendCmd2(0x20, 0x00);
    oledSendCmd1(0x40);
    oledSendCmd2(0xD3, 0x00);
    oledSendCmd2(0xA8, 0x3F);
    oledSendCmd2(0xDA, 0x12);
    oledSendCmd1(0xAF);
  }
  oledForceFullFlush = true;
  flushOledDisplay();
}

void flushOledDisplay() {
  if (oledType == 0) {
    display.display();
    return;
  }
  // Driver nativo SH1106 1.3" ULTRA-VELOCE e anti-tearing (60+ FPS!):
  // 1) Bus I2C a 500 kHz durante il burst OLED (immune EMI speaker, poi ripristina 400 kHz per APDS-9960)
  // 2) Dirty-page diffing (salta le pagine invariate)
  // 3) Verifica ACK I2C: se un burst subisce disturbo, ritenta al frame successivo senza spezzare l'immagine!
  const uint8_t *buf = display.getBuffer();
  if (!buf) return;
  bool anySent = false;
  Wire.setClock(500000UL);
  for (uint8_t page = 0; page < 8; page++) {
    const uint8_t *rowPtr = buf + ((uint16_t)page * 128U);
    uint8_t *prevPtr = lastOledBuf + ((uint16_t)page * 128U);
    if (!oledForceFullFlush && memcmp(rowPtr, prevPtr, 128) == 0) {
      continue; // Pagina identica al frame precedente -> salta tutto l'I2C!
    }
    if (!anySent) {
      oledSendCmd1(0x40); // Start Line = 0 una sola volta se c'è almeno 1 pagina da aggiornare
      anySent = true;
    }
    Wire.beginTransmission(0x3C);
    Wire.write(0x00);
    Wire.write((uint8_t)(0xB0 | page)); // Pagina 0..7
    Wire.write(0x02);                   // Colonna bassa = 2 (offset hardware SH1106)
    Wire.write(0x10);                   // Colonna alta = 0
    uint8_t rcCmd = Wire.endTransmission();

    Wire.beginTransmission(0x3C);
    Wire.write(0x40);                   // Intera pagina (1 + 128 = 129 byte in 1 solo burst!)
    Wire.write(rowPtr, 128);
    uint8_t rcDat = Wire.endTransmission();

    if (rcCmd == 0 && rcDat == 0) {
      memcpy(prevPtr, rowPtr, 128);
    }
  }
  Wire.setClock(400000UL);
  oledForceFullFlush = false;
}

void setOledPower(bool on) {
  if (on && oledIsOff) {
    display.ssd1306_command(SSD1306_DISPLAYON);
    oledIsOff = false;
    manualSleepOff = false;
    oledAutoAway = false;
    oledForceFullFlush = true;
  } else if (!on && !oledIsOff) {
    display.invertDisplay(false);
    display.clearDisplay();
    oledForceFullFlush = true;
    flushOledDisplay();
    display.ssd1306_command(SSD1306_DISPLAYOFF);
    oledIsOff = true;
  }
}

// =========================================================================
// DRIVER NATIVO APDS-9960 (0x39 su I2C HW GPIO 8/9 — AUTO-RILEVATO!)
// Gesture UDLR a mezz'aria + Prossimità + Colori RGB + Buio stanza
// =========================================================================
static char hwI2cScanStr[48] = "";

static void scanHwI2cBus() {
  hwI2cScanStr[0] = '\0';
  int pos = 0;
  for (uint8_t addr = 0x08; addr <= 0x77; addr++) {
    Wire.beginTransmission(addr);
    if (Wire.endTransmission() == 0) {
      pos += snprintf(hwI2cScanStr + pos, sizeof(hwI2cScanStr) - pos, "%s0x%02X", (pos > 0 ? " " : ""), addr);
      if (pos >= (int)sizeof(hwI2cScanStr) - 6) break;
    }
  }
  Serial.printf("I2C HW (GPIO %d/%d) dispositivi trovati: %s\n", OLED_SDA, OLED_SCL,
                hwI2cScanStr[0] ? hwI2cScanStr : "NESSUNO");
}

static bool apdsWriteReg(uint8_t reg, uint8_t val) {
  Wire.beginTransmission(APDS_ADDR);
  Wire.write(reg);
  Wire.write(val);
  return (Wire.endTransmission(true) == 0);
}

static bool apdsReadReg(uint8_t reg, uint8_t &val) {
  Wire.beginTransmission(APDS_ADDR);
  Wire.write(reg);
  if (Wire.endTransmission(true) != 0) return false;
  if (Wire.requestFrom((uint8_t)APDS_ADDR, (uint8_t)1) != 1) return false;
  val = Wire.read();
  return true;
}

static uint8_t apdsReadBlock(uint8_t reg, uint8_t *buf, uint8_t len) {
  Wire.beginTransmission(APDS_ADDR);
  Wire.write(reg);
  if (Wire.endTransmission(true) != 0) return 0;
  uint8_t got = Wire.requestFrom((uint8_t)APDS_ADDR, len);
  for (uint8_t i = 0; i < got; i++) buf[i] = Wire.read();
  return got;
}

bool initApds9960() {
  // Prova prima a 100 kHz per massima compatibilità anche con cloni e fili lunghi!
  Wire.setClock(100000);
  delay(10);
  uint8_t id = 0;
  bool ack = apdsReadReg(0x92, id);
  if (!ack) {
    Wire.setClock(400000);
    Serial.println(F("INFO: APDS-9960 non risponde su I2C 0x39 (non montato o controllo cavi SDA=8/SCL=9/3.3V/GND)."));
    return false;
  }
  Serial.printf("INFO: Risposta su I2C 0x39 -> ID(0x92)=0x%02X\n", id);
  if (id == 0xFF) {
    Wire.setClock(400000);
    return false;
  }

  apdsWriteReg(0x80, 0x00); // ENABLE = OFF durante configurazione
  delay(5);
  apdsWriteReg(0x81, 0xDB); // ATIME ~103ms (RGBC reattivo)
  apdsWriteReg(0x8D, 0x60); // CONFIG1: default wait
  apdsWriteReg(0x8E, 0x87); // PPULSE: 16us, 8 impulsi (pulito senza abbagliare la fessura PLA bianca!)
  apdsWriteReg(0x8F, 0x09); // CONTROL: LDRIVE=100mA, PGAIN=4x, AGAIN=4x
  apdsWriteReg(0x90, 0x01); // CONFIG2: LED_BOOST = 100% (con 300% il PLA bianco rifletteva > GPENTH bloccando il FIFO!)
  apdsWriteReg(0x9F, 0x00); // CONFIG3: tutti i fotodiodi attivi
  // Configurazione Gesture Engine bilanciata per scocca PLA (baseline ~20-35) + clone 0x9E
  apdsWriteReg(0xA0, 62);   // GPENTH: soglia entrata gesture ben sopra riflesso PLA anche in piena luce
  apdsWriteReg(0xA1, 42);   // GEXTH: soglia uscita gesture (zero falsi inneschi a riposo)
  apdsWriteReg(0xA2, 0x00); // GCONF1: FIFO threshold = 1 dataset (zero gesti persi!)
  apdsWriteReg(0xA3, 0x41); // GCONF2: GGAIN=4x, GLDRIVE=100mA, GWTIME=2.8ms (stabile su clone 0x9E!)
  apdsWriteReg(0xA6, 0x89); // GPULSE: 16us, 10 impulsi
  apdsWriteReg(0xAA, 0x00); // GCONF3: tutte le 4 direzioni attive
  apdsWriteReg(0xAB, 0x04); // GCONF4: GFIFO_CLR=1, GMODE=0 (auto-switch Prox/RGB <-> Gesture!)
  apdsWriteReg(0x80, 0x47); // ENABLE: GEN | PEN | AEN | PON
  apdsConnected = true;
  apdsThereminMode = false;
  Wire.setClock(400000);    // 400 kHz Fast-Mode I2C (ufficiale APDS-9960 & SH1106 -> 60 FPS fluidissimi!)
  Serial.printf("OK: APDS-9960 Pro rilevato su 0x39 (ID=0x%02X) — Gesture DX/SX / Air-Theremin / 5-RGB / Buio->Sonno attivi!\n", id);
  return true;
}

// Cambio stato ISTANTANEO ad alta priorità per Gesture/Flash/Colori (interrompe subito qualsiasi gag senza lag!)
static void forceMoodInstant(enum Mood m) {
  unsigned long now = millis();
  storyLen = 0;
  storyIdx = 0;
  storyStepVoicePending = false;
  isTransitioning = false;
  isBlinking = false;
  lidClose = 0.0f;
  targetLidClose = 0.0f;
  currentMood = m;
  nextMood = m;
  lastInteractionTime = now;
  lastGagTime = now;
  lastChatterVoiceTime = now;
  calmMovesSinceGag = 0;
  applyMoodTargets(m);
}

void loadApdsColors() {
  preferences.begin("mac-pet", true);
  for (int i = 0; i < 6; i++) {
    char key[6];
    snprintf(key, sizeof(key), "cc%d", i);
    uint32_t packed = preferences.getUInt(key, 0);
    if (packed != 0) {
      int16_t r = (int16_t)((packed >> 20) & 0x3FF);
      int16_t g = (int16_t)((packed >> 10) & 0x3FF);
      int16_t b = (int16_t)(packed & 0x3FF);
      if (r + g + b >= 950 && r + g + b <= 1050) {
        apdsColors[i] = {r, g, b, true};
        continue;
      }
    }
    apdsColors[i] = {DEFAULT_COL_PROTO[i][0], DEFAULT_COL_PROTO[i][1], DEFAULT_COL_PROTO[i][2], false};
  }
  preferences.end();
}

void resetApdsColors() {
  preferences.begin("mac-pet", false);
  for (int i = 0; i < 6; i++) {
    char key[6];
    snprintf(key, sizeof(key), "cc%d", i);
    preferences.remove(key);
    apdsColors[i] = {DEFAULT_COL_PROTO[i][0], DEFAULT_COL_PROTO[i][1], DEFAULT_COL_PROTO[i][2], false};
  }
  preferences.end();
  strncpy(apdsLastGesture, "COL RESET", sizeof(apdsLastGesture) - 1);
  forceMoodInstant(MOOD_WINK);
  triggerSound(SND_PING, 120);
}

void learnApdsColor(int slot) {
  if (!apdsConnected || slot < 0 || slot >= 6) return;
  static const char* const SLOT_NAMES[6]  = {"IMP.ROSSO", "IMP.VERDE", "IMP.BLU", "IMP.GIALLO", "IMP.VIOLA", "IMP.MANO"};
  static const char* const SLOT_TITLES[6] = {"ROSSO", "VERDE", "BLU", "GIALLO", "VIOLA", "MANO"};

  if (oledIsOff) setOledPower(true);
  display.invertDisplay(false);

  // 1. Mostra subito su OLED il countdown da 1,2s così hai il tempo di tenere ben ferma la card davanti al floppy!
  for (int step = 0; step < 12; step++) {
    display.clearDisplay();
    drawMacWindowFrame("IMPARA COLORE");
    display.setTextSize(1);
    display.setTextColor(SSD1306_WHITE);
    display.setCursor(10, 18);
    display.print("MOSTRA: ");
    display.print(SLOT_TITLES[slot]);
    display.setCursor(10, 31);
    display.print("TIENI FERMO 2-4 CM");
    display.drawRect(10, 45, 108, 10, SSD1306_WHITE);
    int fillW = ((step + 1) * 104) / 12;
    display.fillRect(12, 47, fillW, 6, SSD1306_WHITE);
    flushOledDisplay();
    delay(100);
  }

  // 2. Spegne LED IR (0x03 = solo AEN | PON), porta AGAIN a 16x (0x0A), scarta 1 ciclo sporco da IR e fa 4 letture pure!
  apdsWriteReg(0x80, 0x03);
  apdsWriteReg(0x8F, 0x0A); // LDRIVE=100mA, PGAIN=4x, AGAIN=16x
  apdsWriteReg(0xAB, 0x04);
  delay(145); // Scarta il 1° ciclo ALS che poteva avere ancora luce IR residua
  uint32_t sumC = 0, sumR = 0, sumG = 0, sumB = 0;
  int valid = 0;
  for (int s = 0; s < 4; s++) {
    delay(115);
    uint8_t rgb[8];
    if (apdsReadBlock(0x94, rgb, 8) == 8) {
      uint16_t cc = (uint16_t)rgb[0] | ((uint16_t)rgb[1] << 8);
      uint16_t rr = (uint16_t)rgb[2] | ((uint16_t)rgb[3] << 8);
      uint16_t gg = (uint16_t)rgb[4] | ((uint16_t)rgb[5] << 8);
      uint16_t bb = (uint16_t)rgb[6] | ((uint16_t)rgb[7] << 8);
      if ((uint32_t)rr + gg + bb >= 20) {
        sumC += cc; sumR += rr; sumG += gg; sumB += bb;
        valid++;
      }
    }
  }
  apdsWriteReg(0x8F, 0x09); // Ripristina AGAIN=4x standard
  apdsWriteReg(0xAB, 0x04);
  apdsWriteReg(0x80, 0x47); // Riattiva subito Gesture + Prox + RGB!
  apdsResetInspectReq = true;
  apdsGainSettleUntil = millis() + 450UL;

  if (valid == 0 || (sumR + sumG + sumB) == 0) {
    strncpy(apdsLastGesture, "TROPP.BUIO", sizeof(apdsLastGesture) - 1);
    display.clearDisplay();
    drawMacWindowFrame("IMPARA COLORE");
    display.setTextSize(1);
    display.setTextColor(SSD1306_WHITE);
    display.setCursor(18, 24);
    display.print("TROPPO BUIO!");
    display.setCursor(10, 40);
    display.print("ALLONTANA UN PO'");
    flushOledDisplay();
    triggerSound(SND_HMM, 350);
    delay(1400);
    forceMoodInstant(MOOD_IDLE);
    return;
  }

  uint32_t tot = sumR + sumG + sumB;
  int16_t nr = (int16_t)((sumR * 1000UL) / tot);
  int16_t ng = (int16_t)((sumG * 1000UL) / tot);
  int16_t nb = (int16_t)max<int>(0, 1000 - nr - ng);
  uint16_t avgClr = (uint16_t)(sumC / valid);
  apdsColors[slot] = {nr, ng, nb, true};

  uint32_t packed = (((uint32_t)nr & 0x3FF) << 20) | (((uint32_t)ng & 0x3FF) << 10) | ((uint32_t)nb & 0x3FF);
  char key[6];
  snprintf(key, sizeof(key), "cc%d", slot);
  preferences.begin("mac-pet", false);
  preferences.putUInt(key, packed);
  preferences.end();

  strncpy(apdsLastGesture, SLOT_NAMES[slot], sizeof(apdsLastGesture) - 1);
  apdsLastGesture[sizeof(apdsLastGesture) - 1] = '\0';
  Serial.printf("OK: Colore [%d] %s memorizzato -> chroma=(%d,%d,%d) rawAvgClr=%u\n",
                slot, SLOT_NAMES[slot], (int)nr, (int)ng, (int)nb, (unsigned)avgClr);

  // 3. Mostra conferma esplicita sull'OLED con i valori RGB appena letti!
  display.clearDisplay();
  drawMacWindowFrame("SALVATO!");
  display.setTextSize(1);
  display.setTextColor(SSD1306_WHITE);
  display.setCursor(10, 18);
  display.print(SLOT_TITLES[slot]);
  display.print(" OK!");
  display.setCursor(10, 32);
  display.printf("R:%d G:%d B:%d", (int)nr, (int)ng, (int)nb);
  display.setCursor(10, 46);
  display.printf("LUCE: %u", (unsigned)avgClr);
  flushOledDisplay();
  triggerSound(SND_HAPPY_TRILL, 520);
  delay(1500);
  forceMoodInstant(MOOD_HAPPY);
}

// Ritorna: 0..4 = Rosso/Verde/Blu/Giallo/Viola, -2 = Mano riconosciuta, -1 = Neutro/Sconosciuto
static int classifyApdsChroma(int16_t r, int16_t g, int16_t b, int16_t ambCr, int16_t ambCg, int16_t ambCb, uint32_t totRgb) {
  auto distSq = [](int16_t r1, int16_t g1, int16_t b1, int16_t r2, int16_t g2, int16_t b2) -> long {
    long dr = r1 - r2, dg = g1 - g2, db = b1 - b2;
    return dr * dr + dg * dg + db * db;
  };
  if (ambCr + ambCg + ambCb < 100) { ambCr = 333; ambCg = 333; ambCb = 334; }

  long dAmb = distSq(r, g, b, ambCr, ambCg, ambCb);
  long dHand = distSq(r, g, b, apdsColors[5].r, apdsColors[5].g, apdsColors[5].b);

  // In ombra/poca luce (es. mano che copre il sensore) serve saturazione un po' più netta per evitare rumore cromatico
  float minSat = (totRgb < 180UL) ? 38.0f : 26.0f;

  // 1. Classificazione a CONI DI TONALITÀ (Hue 360° centrato sul bianco neutro della stanza)
  float vx = (float)(r - ambCr);
  float vy = (float)(g - ambCg);
  float vz = (float)(b - ambCb);
  float vMag = sqrtf(vx * vx + vy * vy + vz * vz);

  int bestHueIdx = -1;
  float bestCos = -2.0f;
  int bestDistIdx = -1;
  long bestD = 9999999L;

  for (int i = 0; i < 5; i++) {
    long d = distSq(r, g, b, apdsColors[i].r, apdsColors[i].g, apdsColors[i].b);
    if (d < bestD) {
      bestD = d;
      bestDistIdx = i;
    }
    if (vMag >= minSat) {
      float px = (float)(apdsColors[i].r - ambCr);
      float py = (float)(apdsColors[i].g - ambCg);
      float pz = (float)(apdsColors[i].b - ambCb);
      float pMag = sqrtf(px * px + py * py + pz * pz);
      if (pMag >= 14.0f) {
        float cosSim = (vx * px + vy * py + vz * pz) / (vMag * pMag);
        if (cosSim > bestCos) {
          bestCos = cosSim;
          bestHueIdx = i;
        }
      }
    }
  }

  // 2. Competitore di prima classe "MANO" [5] (se addestrata):
  //    La pelle ha quasi lo stesso angolo Hue del Rosso ma saturazione molto più bassa e spesso sta in ombra!
  bool looksLikeHand = false;
  if (apdsColors[5].custom) {
    // A) Più vicino alla Mano che a qualsiasi colore (con margine 18% per ombra/luce variabile della pelle)
    if (dHand <= (95L * 95L) && dHand * 100L <= bestD * 118L) {
      looksLikeHand = true;
    }
    // B) Se il colore vincitore per angolo Hue condivide la stessa direzione della Mano (es. Rosso/Giallo),
    //    pretende che l'oggetto sia chiaramente più vicino al colore (più saturo) che alla Mano!
    if (!looksLikeHand && bestHueIdx >= 0) {
      float hx = (float)(apdsColors[5].r - ambCr);
      float hy = (float)(apdsColors[5].g - ambCg);
      float hz = (float)(apdsColors[5].b - ambCb);
      float hMag = sqrtf(hx * hx + hy * hy + hz * hz);
      float px = (float)(apdsColors[bestHueIdx].r - ambCr);
      float py = (float)(apdsColors[bestHueIdx].g - ambCg);
      float pz = (float)(apdsColors[bestHueIdx].b - ambCb);
      float pMag = sqrtf(px * px + py * py + pz * pz);
      float protoHandCos = (hMag >= 12.0f && pMag >= 12.0f) ? ((hx * px + hy * py + hz * pz) / (hMag * pMag)) : 0.0f;
      if (protoHandCos > 0.85f) {
        long dBestHue = distSq(r, g, b, apdsColors[bestHueIdx].r, apdsColors[bestHueIdx].g, apdsColors[bestHueIdx].b);
        if (dHand <= (110L * 110L) && dBestHue * 100L >= dHand * 85L) {
          looksLikeHand = true;
        }
      }
    }
  }

  // Tolleranza angolare ampia (±35° -> cos >= 0.82 sui colori imparati, ±30° -> cos >= 0.865 sui default)
  float minCos = (bestHueIdx >= 0 && apdsColors[bestHueIdx].custom) ? 0.82f : 0.865f;
  bool hueMatch = (!looksLikeHand && bestHueIdx >= 0 && vMag >= minSat && bestCos >= minCos);

  // 3. Fallback classico a distanza euclidea (garantisce 100% compatibilità con le card esatte)
  long dNeutral = (bestDistIdx >= 0 && apdsColors[bestDistIdx].custom && !apdsColors[5].custom) ? dAmb : min(dAmb, dHand);
  long maxAllowed = (bestDistIdx >= 0 && apdsColors[bestDistIdx].custom) ? (190L * 190L) : (145L * 145L);
  long neutRatio  = (bestDistIdx >= 0 && apdsColors[bestDistIdx].custom) ? 88L : 74L;
  bool distMatch  = (!looksLikeHand && bestDistIdx >= 0 && bestD <= maxAllowed && bestD * 100L < dNeutral * neutRatio);

  Serial.printf("APDS CHROMA (%d,%d,%d) tot=%lu vMag=%.0f hue=%d(cos=%.2f) dist=%d(d=%.0f,dH=%.0f,dA=%.0f) hand=%d\n",
                (int)r, (int)g, (int)b, (unsigned long)totRgb, vMag, bestHueIdx, bestCos,
                bestDistIdx, sqrtf((float)bestD), sqrtf((float)dHand), sqrtf((float)dAmb), looksLikeHand ? 1 : 0);

  if (looksLikeHand) return -2;
  if (hueMatch)      return bestHueIdx;
  if (distMatch)     return bestDistIdx;
  return -1;
}

static void handleApdsGesture(const char *dirName, int8_t dirCode, unsigned long now) {
  // Solo gesti orizzontali: dirCode 1=DESTRA, 2=SINISTRA (SU e GIU rimossi!)
  if (dirCode != 1 && dirCode != 2) return;
  apdsGestureCount++;
  Serial.printf("APDS GESTURE #%u: %s (code=%d)\n", (unsigned)apdsGestureCount, dirName, (int)dirCode);
  strncpy(apdsLastGesture, dirName, sizeof(apdsLastGesture) - 1);
  apdsLastGesture[sizeof(apdsLastGesture) - 1] = '\0';
  apdsLastActionMs = now;
  lastInteractionTime = now;
  lastGagTime = now;

  // Risveglia subito l'OLED se spento
  if (oledIsOff) {
    setOledPower(true);
    apdsSleepingByDark = false;
    forceMoodInstant(MOOD_SURPRISED);
    return;
  }

  // 1. Su Sveglia attiva: SINISTRA = Stop Sveglia, DESTRA = Snooze 5m!
  if (alarmRinging || currentMood == MOOD_ALARM) {
    if (dirCode == 2) stopAlarm();
    else snoozeAlarm();
    return;
  }

  // 2. Su Patata Bollente 2x (se ho io la bomba): DX o SX la lancia subito all'amico!
  if (currentMood == MOOD_HOT_POTATO && bombIsHere && !bombExploded) {
    tossHotPotatoToPeer(now);
    return;
  }

  // 3. Su Notifica / Chiamata Telefono (iPhone ANCS / Android): DESTRA = Rispondi chiamata, SINISTRA = Chiudi/Rifiuta!
  if (currentMood == MOOD_NOTIFY) {
    if (dirCode == 1 && notifyAncsCat == 1) {
      if (notifyAncsUid != 0) sendAncsNotificationAction(notifyAncsUid, 0);
      else if (bleAndroidMode) sendAndroidBleTx("ACT|CALL_ACCEPT");
      notifyAncsUid = 0;
      triggerSound(SND_VOICE_GREET, 420);
      forceMoodInstant(MOOD_HAPPY);
    } else {
      if (notifyAncsUid != 0 && (notifyAncsCat == 1 || notifyIcon == NICON_ALARM)) {
        sendAncsNotificationAction(notifyAncsUid, 1);
      } else if (bleAndroidMode && (notifyAncsCat == 1 || notifyIcon == NICON_ALARM)) {
        sendAndroidBleTx("ACT|CALL_REJECT");
      }
      notifyAncsUid = 0;
      forceMoodInstant(MOOD_WINK);
    }
    return;
  }

  // 4. Su Jukebox o Musica Telefono (AMS/Chronos): DX = Brano successivo, SX = Brano precedente!
  if (currentMood == MOOD_MUSIC && jukeboxPlaying) {
    if (dirCode == 1) startJukeboxSong(nextSeasonalJukeboxTrack(jukeboxCurrentId, +1));
    else              startJukeboxSong(nextSeasonalJukeboxTrack(jukeboxCurrentId, -1));
    return;
  }
  if (amsPlaying && (bleAmsReady || bleAndroidMode) && currentMood == MOOD_MUSIC) {
    if (dirCode == 1) sendAmsRemoteCommand(0x03); // Next
    else              sendAmsRemoteCommand(0x04); // Prev
    return;
  }

  // 5. Su Orologio: gesto DX / SX scorre il carosello 6 giochi (Arcade, Space, Breakout, Acchiappa, Simon, Magic 8-Ball)!
  if (currentMood == MOOD_CLOCK) {
    if (clockLauncherIdx < 0) clockLauncherIdx = (dirCode == 1) ? 0 : 5;
    else clockLauncherIdx = (dirCode == 1) ? ((clockLauncherIdx + 1) % 6) : ((clockLauncherIdx + 5) % 6);
    stateStartTime = now;
    stateDuration = 12000;
    triggerSound(SND_PING, 95);
    return;
  }

  // 5B. Su Meteo o Scrivania Pro: gesto DX / SX scorre le 4 pagine Meteo (Attuale -> 6 Ore -> Dettagli -> 3 Giorni)!
  if (currentMood == MOOD_WEATHER || currentMood == MOOD_DESK_PRO) {
    if (currentMood == MOOD_DESK_PRO) {
      weatherPageIdx = (dirCode == 1) ? 2 : 0;
      forceMoodInstant(MOOD_WEATHER);
    } else {
      weatherPageIdx = (dirCode == 1) ? ((weatherPageIdx + 1) % 4) : ((weatherPageIdx + 3) % 4);
    }
    stateStartTime = now;
    stateDuration = 12000;
    triggerSound(SND_PING, 95);
    return;
  }

  // 6. Su Mosca: un gesto DX o SX la scaccia subito (e se c'è l'amico vicino gliela passa sullo schermo!)
  if (currentMood == MOOD_FLY) {
    petHappiness = min(100, petHappiness + 5);
    if (isSocialPeerReady()) {
      flyPassedAway = true;
      macNetSend(MN_FLY_PASS, peerNodeId, (int16_t)(flyY * 10.0f), 0);
    }
    forceMoodInstant(MOOD_HAPPY);
    triggerSound(SND_GIGGLE, 550);
    return;
  }

  // 6. Telecomando a mezz'aria ISTANTANEO DX / SX con priorità assoluta sulle gag!
  petHappiness = min(100, petHappiness + 4);
  if (dirCode == 1) {
    // DESTRA: sguardo complice a destra + occhiolino allegro (o happy se già wink)
    forceMoodInstant((currentMood == MOOD_WINK) ? MOOD_HAPPY : MOOD_WINK);
    targetX = 12.0f;
    triggerSound(SND_CHATTER_HAPPY, 480);
  } else {
    // SINISTRA: Potere Jedi / Magia! (Star Wars / Eleven / Magia)
    uint8_t r = (uint8_t)(esp_random() % 3);
    forceMoodInstant((r == 0) ? MOOD_STARWARS : ((r == 1) ? MOOD_ELEVEN : MOOD_MAGIC));
    targetX = -12.0f;
  }
}

void updateApds9960(unsigned long now) {
  if (!apdsConnected || !apdsEnabled) return;

  // --- MODALITÀ AIR THEREMIN 62 Hz: PROX puro a ~300 Hz (PEN|PON senza AEN) e IR 100% anti-saturazione PLA! ---
  static float thProxSmooth = 0.0f;
  bool wantTheremin = (currentMood == MOOD_THEREMIN || thereminActive);
  if (wantTheremin != apdsThereminMode) {
    apdsThereminMode = wantTheremin;
    if (apdsThereminMode) {
      apdsWriteReg(0x80, 0x05); // Solo PEN | PON (spegne GEN e AEN -> PROX a 300 Hz istantaneo, zero attesa 103ms!)
      apdsWriteReg(0x8E, 0x89); // PPULSE 16us x 10 (ottima portata SENZA saturare il PLA bianco!)
      apdsWriteReg(0x8F, 0x09); // PGAIN 4x, LDRIVE 100mA
      apdsWriteReg(0x90, 0x01); // LED_BOOST = 100% (300% saturava a 255 sul PLA bloccando la nota!)
      apdsWriteReg(0xAB, 0x04);
      delay(40);
      uint16_t sumBase = 0;
      uint8_t gotBase = 0;
      for (int i = 0; i < 4; i++) {
        uint8_t b = 0;
        if (apdsReadReg(0x9C, b)) { sumBase += b; gotBase++; }
        delay(6);
      }
      apdsThereminBase = (gotBase > 0) ? min<uint8_t>((uint8_t)(sumBase / gotBase), 140) : apdsBaseProx;
      thProxSmooth = (float)apdsThereminBase;
      apdsThereminHandMs = 0;
      Serial.printf("OK: Air-Theremin avviato -> baseProx=%u\n", (unsigned)apdsThereminBase);
    } else {
      apdsWriteReg(0x8E, 0x87); // Ripristina PPULSE 16us x 8 (anti-riflesso PLA)
      apdsWriteReg(0x90, 0x01); // Ripristina LED_BOOST = 100%
      apdsWriteReg(0xAB, 0x04);
      apdsWriteReg(0x80, 0x47); // Ripristina GEN | PEN | AEN | PON
    }
  }
  if (apdsThereminMode) {
    if (now - apdsLastPollMs < 16UL) return; // ~62 Hz ultra-reattivo!
    apdsLastPollMs = now;
    uint8_t p = 0;
    if (apdsReadReg(0x9C, p)) {
      apdsProx = p;
      // Auto-calibra verso il basso se la mano si allontana oltre il minimo iniziale
      if (p < apdsThereminBase) apdsThereminBase = p;
      thProxSmooth = thProxSmooth * 0.50f + (float)p * 0.50f;
      float eff = thProxSmooth - (float)apdsThereminBase - 5.0f;
      if (eff > 0.0f) {
        apdsThereminHandMs = now;
        float maxSpan = (float)max(45, 240 - (int)apdsThereminBase);
        // Curva sqrtf: compensa la legge 1/d² dell'IR -> tutte e 10 le note spalmate tra 1 e 16 cm!
        float lin = constrain(eff / maxSpan, 0.0f, 1.0f);
        float normP = sqrtf(lin);
        int idx = constrain((int)(normP * 9.99f), 0, 9);
        thereminNoteIdx = (int8_t)idx;
        thereminTargetHz = THEREMIN_SCALE_HZ[idx];
        thereminBright = 0.25f + normP * 0.72f;
        thereminVibDepth = 0.008f + (1.0f - normP) * 0.032f;
        targetX = (normP - 0.5f) * 26.0f;
        targetY = (0.5f - normP) * 10.0f;
        lastInteractionTime = now;
      }
    }
    return;
  }

  static bool gActive = false;
  static uint8_t gCount = 0;
  static uint8_t gStartAvg = 0;
  static uint8_t gPeakAvg = 0;
  static uint8_t gBufU[32], gBufD[32], gBufL[32], gBufR[32];
  static unsigned long gStartMs = 0;
  static unsigned long gLastFifoMs = 0;
  static unsigned long gHighHoldStartMs = 0;

  // Stato ISPEZIONE FLOPPY (quando avvicini un oggetto/mano fermo davanti al sensore):
  // Gli occhi guardano giù a destra verso la porta floppy, fa 3 campionamenti RGB puri a IR spento,
  // e riconosce Colore (dai 5 imparati), Cucù (se buio), Flash (se torcia) o Mano/Neutro;
  // appena ti allontani torna subito in attesa delle Gesture DX/SX!
  static bool apdsInspectActive = false;
  static bool apdsInspectReacted = false;
  static bool apdsPureSampling = false;
  static uint8_t apdsRgbSamples = 0;
  static uint8_t apdsRgbAttempts = 0;
  static uint32_t apdsRgbSumR = 0, apdsRgbSumG = 0, apdsRgbSumB = 0;
  static unsigned long apdsNextSampleMs = 0;
  static unsigned long apdsRetryColorAt = 0;
  static unsigned long lastAlsReadMs = 0;
  static unsigned long lastFlashLockUntil = 0;
  static unsigned long lastContrastMs = 0;
  static uint8_t lastOledContrast = 0xFF;
  static float ambClr = 200.0f, ambR = 80.0f, ambG = 70.0f, ambB = 65.0f;
  static bool ambInit = false;

  if (apdsResetInspectReq) {
    apdsResetInspectReq = false;
    gActive = false; gCount = 0; gHighHoldStartMs = 0;
    apdsInspectActive = false; apdsInspectReacted = false;
    apdsPureSampling = false;
    apdsRetryColorAt = 0;
  }

  // INIBIZIONE TOTALE APDS-9960 (RGB, Gesture, Flash) quando il MacPlus si muove anche leggermente, è sollevato, inclinato, in mano, agitato o in giochi non-RGB!
  static bool wasApdsInhibited = false;
  static unsigned long lastInhibitFlushMs = 0;
  bool apdsInhibit = isPickedUp || pickupChillMode || isFallenSide || isTiltedNow || (handHoldSamples >= 1) ||
                     (holdStage > 0) || ((long)(now - touchApdsQuietUntil) < 0) ||
                     ((long)(now - pickupCooldownUntil) < 0) || ((long)(now - apdsMotionLockUntil) < 0) || (gyroEnv > 18.0f) ||
                     currentMood == MOOD_EIGHTBALL || currentMood == MOOD_SLAM ||
                     (isAnyInteractiveGameMood(currentMood) && currentMood != MOOD_SIMON);
  if (apdsInhibit) {
    if (!wasApdsInhibited || gActive || apdsInspectActive || apdsPureSampling || (now - lastInhibitFlushMs >= 150UL)) {
      bool wasInspect = (apdsInspectActive || apdsPureSampling);
      gActive = false;
      gCount = 0;
      gHighHoldStartMs = 0;
      apdsInspectActive = false;
      apdsInspectReacted = false;
      apdsPureSampling = false;
      apdsRetryColorAt = 0;
      apdsPrevProx = 0;
      if (wasInspect) {
        apdsWriteReg(0x8F, 0x09); // Ripristina AGAIN=4x standard
        apdsWriteReg(0x80, 0x47);
        apdsGainSettleUntil = now + 450UL;
      }
      apdsWriteReg(0xAB, 0x04); // Svuota sempre il FIFO hardware APDS così nessun gesto fantasma della mano resta in coda!
      lastInhibitFlushMs = now;
    }
    wasApdsInhibited = true;
    return;
  }
  if (wasApdsInhibited) {
    wasApdsInhibited = false;
    gActive = false;
    gCount = 0;
    gHighHoldStartMs = 0;
    apdsPrevProx = 0;
    apdsWriteReg(0xAB, 0x04); // Flush finale pulito prima di riaccettare gesture da scrivania
  }

  // Polling ultrarapido: 12 ms (~83 Hz) durante swipe, 20 ms a riposo
  unsigned long pollStep = gActive ? 12UL : 20UL;
  if (now - apdsLastPollMs < pollStep) return;
  apdsLastPollMs = now;

  // 1. GESTURE UDLR (attivo quando NON stai tenendo fermo qualcosa davanti al floppy)
  if (!apdsInspectActive) {
    uint8_t gstat = 0, gflvl = 0;
    bool fifoHasData = (apdsReadReg(0xAF, gstat) && (gstat & 0x01) && apdsReadReg(0xAE, gflvl) && gflvl > 0);
    if (fifoHasData && (!gActive || (now - gStartMs < 320UL))) {
      uint8_t toRead = min<uint8_t>(gflvl, 10);
      for (uint8_t k = 0; k < toRead; k++) {
        uint8_t raw[4];
        if (apdsReadBlock(0xFC, raw, 4) != 4) break;
        uint8_t u = raw[0], d = raw[1], l = raw[2], r = raw[3];
        uint16_t avg4 = ((uint16_t)u + d + l + r) / 4;
        uint8_t mx = max(max(u, d), max(l, r));
        if (mx >= 24) {
          if (!gActive) {
            gActive = true;
            gCount = 0;
            gStartAvg = (uint8_t)avg4;
            gPeakAvg = (uint8_t)avg4;
            gStartMs = now;
            gHighHoldStartMs = 0;
          }
          if (avg4 > gPeakAvg) gPeakAvg = (uint8_t)avg4;
          if (avg4 >= 70) {
            if (gHighHoldStartMs == 0) gHighHoldStartMs = now;
          } else {
            gHighHoldStartMs = 0;
          }
          if (gCount < 32) {
            gBufU[gCount] = u; gBufD[gCount] = d; gBufL[gCount] = l; gBufR[gCount] = r;
            gCount++;
          }
          gLastFifoMs = now;
        }
      }
      // AVVICINAMENTO IMPROVVISO VELOCE ("BUU!"): solo vero scatto rapidissimo da lontano (<95) fino a <2 cm (>=230) in <130ms (MAI in Simon/Giochi!)
      if (gActive && gHighHoldStartMs > 0 && (now - gHighHoldStartMs >= 55UL) && (now - gStartMs < 130UL) &&
          gStartAvg < 95 && gPeakAvg >= 230 && !oledIsOff && !alarmRinging && !isPickedUp && !pickupChillMode && !isFallenSide &&
          (long)(now - lastFlashLockUntil) >= 0 && (now - apdsLastActionMs >= 3500UL) &&
          currentMood != MOOD_THEREMIN && currentMood != MOOD_SLAM && currentMood != MOOD_NOTIFY && currentMood != MOOD_COOL &&
          currentMood != MOOD_SIMON && currentMood != MOOD_ARCADE_GAME && currentMood != MOOD_TUG_OF_WAR && currentMood != MOOD_EIGHTBALL) {
        gActive = false;
        gCount = 0;
        gPeakAvg = 0;
        gHighHoldStartMs = 0;
        apdsLastActionMs = now;
        strncpy(apdsLastGesture, "SPAVENTO!", sizeof(apdsLastGesture) - 1);
        forceMoodInstant(MOOD_SURPRISED);
        triggerSound(SND_SURPRISE, 320);
        // Entra subito in ispezione per leggere il colore subito dopo lo spavento!
        apdsInspectActive = true;
        apdsInspectReacted = false;
        apdsPureSampling = false;
        apdsRgbAttempts = 0;
        apdsRetryColorAt = now + 700UL;
        apdsWriteReg(0x80, 0x07);
        apdsWriteReg(0xAB, 0x04);
      }
    } else if (gActive && (gHighHoldStartMs > 0 && (now - gHighHoldStartMs >= 220UL) && (now - gStartMs >= 300UL))) {
      // Oggetto o mano tenuta ferma davanti al floppy (>300ms): entra subito in MODALITÀ ISPEZIONE FLOPPY!
      gActive = false;
      gCount = 0;
      gHighHoldStartMs = 0;
      apdsInspectActive = true;
      apdsInspectReacted = false;
      apdsPureSampling = true;
      apdsRgbSamples = 0;
      apdsRgbAttempts = 0;
      apdsRgbSumR = apdsRgbSumG = apdsRgbSumB = 0;
      apdsNextSampleMs = now + 240UL; // Scarta il 1° ciclo sporco da IR + attende 1° ciclo puro a 16x!
      apdsWriteReg(0x80, 0x03); // Spegne LED IR (0 mA!)
      apdsWriteReg(0x8F, 0x0A); // AGAIN=16x per 4x precisione cromatica RGB!
      apdsWriteReg(0xAB, 0x04);
      // Guarda subito in basso a destra verso la porta del floppy!
      if (!oledIsOff && (currentMood == MOOD_IDLE || currentMood == MOOD_LOOK)) {
        targetX = 7.0f; targetY = 10.0f; targetEyeW = 38; targetEyeH = 44;
      }
    } else if (gActive && ((now - gLastFifoMs >= 65UL) || (now - gStartMs >= 320UL))) {
      if (gCount >= 3 && (now - apdsLastActionMs >= 360UL)) {
        uint8_t minU = 255, minD = 255, minL = 255, minR = 255;
        uint8_t maxU = 0,   maxD = 0,   maxL = 0,   maxR = 0;
        for (uint8_t i = 0; i < gCount; i++) {
          if (gBufU[i] < minU) minU = gBufU[i];
          if (gBufD[i] < minD) minD = gBufD[i];
          if (gBufL[i] < minL) minL = gBufL[i];
          if (gBufR[i] < minR) minR = gBufR[i];
          if (gBufU[i] > maxU) maxU = gBufU[i];
          if (gBufD[i] > maxD) maxD = gBufD[i];
          if (gBufL[i] > maxL) maxL = gBufL[i];
          if (gBufR[i] > maxR) maxR = gBufR[i];
        }
        uint8_t spanUD = max((uint8_t)(maxU - minU), (uint8_t)(maxD - minD));
        uint8_t spanLR = max((uint8_t)(maxL - minL), (uint8_t)(maxR - minR));
        if (max(spanUD, spanLR) >= 22) {
          uint8_t q = max<uint8_t>(1, gCount / 3);
          long sU0 = 0, sD0 = 0, sL0 = 0, sR0 = 0;
          long sU1 = 0, sD1 = 0, sL1 = 0, sR1 = 0;
          for (uint8_t i = 0; i < q; i++) {
            sU0 += (gBufU[i] - minU); sD0 += (gBufD[i] - minD);
            sL0 += (gBufL[i] - minL); sR0 += (gBufR[i] - minR);
            uint8_t j = gCount - 1 - i;
            sU1 += (gBufU[j] - minU); sD1 += (gBufD[j] - minD);
            sL1 += (gBufL[j] - minL); sR1 += (gBufR[j] - minR);
          }
          int ud0 = (int)((sU0 - sD0) * 100L / (sU0 + sD0 + 4L));
          int ud1 = (int)((sU1 - sD1) * 100L / (sU1 + sD1 + 4L));
          int lr0 = (int)((sL0 - sR0) * 100L / (sL0 + sR0 + 4L));
          int lr1 = (int)((sL1 - sR1) * 100L / (sL1 + sR1 + 4L));
          int udDelta = ud1 - ud0;
          int lrDelta = lr1 - lr0;

          long wU = 0, wD = 0, wL = 0, wR = 0;
          long tU = 0, tD = 0, tL = 0, tR = 0;
          for (uint8_t i = 0; i < gCount; i++) {
            int cu = gBufU[i] - minU, cd = gBufD[i] - minD;
            int cl = gBufL[i] - minL, cr = gBufR[i] - minR;
            tU += (long)i * cu; wU += cu;
            tD += (long)i * cd; wD += cd;
            tL += (long)i * cl; wL += cl;
            tR += (long)i * cr; wR += cr;
          }
          int comUD = (int)((tU * 100L / (wU + 2L)) - (tD * 100L / (wD + 2L)));
          int comLR = (int)((tL * 100L / (wL + 2L)) - (tR * 100L / (wR + 2L)));
          udDelta += comUD / 2;
          lrDelta += comLR / 2;

          int effUD = (udDelta * 13) / 10;
          int effLR = lrDelta;
          // Proietta sugli assi reali in base alla rotazione fisica (apdsRot), mantenendo SOLO Destra/Sinistra!
          int worldH = 0, worldV = 0;
          switch (apdsRot & 0x03) {
            case 0: worldH =  effLR; worldV =  effUD; break; // 0°
            case 1: worldH = -effUD; worldV =  effLR; break; // 90° Orario (parità pinhole verificata!)
            case 2: worldH = -effLR; worldV = -effUD; break; // 180°
            case 3: worldH =  effUD; worldV = -effLR; break; // 270°
          }
          // Solo gesti orizzontali DX / SX (inibiti durante Simon Says e Arcade!)
          if (currentMood != MOOD_SIMON && currentMood != MOOD_ARCADE_GAME && currentMood != MOOD_TUG_OF_WAR &&
              abs(worldH) >= 18 && abs(worldH) * 10 >= abs(worldV) * 6) {
            if (worldH > 0) handleApdsGesture("DESTRA", 1, now);
            else            handleApdsGesture("SINISTRA", 2, now);
          }
        }
      }
      gActive = false;
      gCount = 0;
      gHighHoldStartMs = 0;
      apdsWriteReg(0xAB, 0x04);
    }
  }

  // 2. CAMPIONAMENTO MULTIPLO PURO (3 letture con LED IR spento a 16x mentre guarda la porta floppy!)
  if (apdsInspectActive && apdsPureSampling) {
    // Mantiene lo sguardo fisso verso la porta del floppy mentre esamina l'oggetto!
    if (!oledIsOff && !apdsSleepingByDark && (currentMood == MOOD_IDLE || currentMood == MOOD_LOOK)) {
      targetX = 7.0f; targetY = 10.0f; targetEyeW = 38; targetEyeH = 44;
    }
    if ((long)(now - apdsNextSampleMs) < 0) return;
    uint8_t rgb[8];
    if (apdsReadBlock(0x94, rgb, 8) == 8) {
      uint16_t clr = (uint16_t)rgb[0] | ((uint16_t)rgb[1] << 8);
      uint16_t rr  = (uint16_t)rgb[2] | ((uint16_t)rgb[3] << 8);
      uint16_t gg  = (uint16_t)rgb[4] | ((uint16_t)rgb[5] << 8);
      uint16_t bb  = (uint16_t)rgb[6] | ((uint16_t)rgb[7] << 8);
      uint16_t clr4x = clr / 3; // Su clone 0x9E 16x = ~3x di 4x
      apdsClear = clr4x; apdsR = rr; apdsG = gg; apdsB = bb;

      // Solo se è una VERA TORCIA accecante (non una card chiara e MAI durante Simon Says/Giochi!) -> Occhiali da sole!
      if (!oledIsOff && !alarmRinging && !isPickedUp && !isFallenSide && !jukeboxPlaying &&
          currentMood != MOOD_SIMON && currentMood != MOOD_ARCADE_GAME && currentMood != MOOD_TUG_OF_WAR && currentMood != MOOD_EIGHTBALL &&
          ambInit && clr4x > (uint16_t)(ambClr + 950.0f) && clr4x > (uint16_t)(ambClr * 2.25f)) {
        apdsPureSampling = false;
        apdsInspectReacted = true;
        apdsLastActionMs = now;
        lastFlashLockUntil = now + 4400UL;
        strncpy(apdsLastGesture, "FLASH!", sizeof(apdsLastGesture) - 1);
        apdsWriteReg(0x8F, 0x09); // Ripristina AGAIN=4x
        apdsWriteReg(0x80, 0x07); // Riattiva PEN per accorgersi quando ti allontani
        apdsGainSettleUntil = now + 450UL;
        forceMoodInstant(MOOD_COOL);
        stateDuration = 4500;
        triggerSound(SND_VOICE_WHISTLE, 650);
        return;
      }

      apdsRgbSumR += rr; apdsRgbSumG += gg; apdsRgbSumB += bb;
      apdsRgbSamples++;
      apdsNextSampleMs = now + 115UL;

      if (apdsRgbSamples >= 3) {
        apdsPureSampling = false;
        apdsWriteReg(0x8F, 0x09); // Ripristina AGAIN=4x standard
        apdsWriteReg(0x80, 0x07); // Riattiva PEN (mantiene GEN spento finché non ti allontani!)
        apdsGainSettleUntil = now + 450UL; // Attende cicli 4x puliti prima di leggere FLASH/ambClr!
        lastAlsReadMs = now;
        uint32_t tot = apdsRgbSumR + apdsRgbSumG + apdsRgbSumB;
        if (tot >= 75 && !apdsInspectReacted && !oledIsOff && !alarmRinging && !isPickedUp && !isFallenSide && !jukeboxPlaying &&
            (long)(now - lastFlashLockUntil) >= 0 && currentMood != MOOD_NOTIFY && currentMood != MOOD_THEREMIN) {
          int16_t cr = (int16_t)((apdsRgbSumR * 1000UL) / tot);
          int16_t cg = (int16_t)((apdsRgbSumG * 1000UL) / tot);
          int16_t cb = (int16_t)max<int>(0, 1000 - cr - cg);
          float aTot = max(30.0f, ambR + ambG + ambB);
          int16_t acr = (int16_t)(ambR * 1000.0f / aTot);
          int16_t acg = (int16_t)(ambG * 1000.0f / aTot);
          int16_t acb = (int16_t)max<int>(0, 1000 - acr - acg);

          int col = classifyApdsChroma(cr, cg, cb, acr, acg, acb, tot);
          if (currentMood == MOOD_SIMON) {
            // In SIMON SAYS accetta SOLO i 5 colori (0..4: Rosso/Verde/Blu/Giallo/Viola) — IGNORA COMPLETAMENTE Mano (-2)!
            if (simonPhase == 1 && col >= 0 && col < 5) {
              apdsInspectReacted = true;
              simonGotCol = (int8_t)col;
            } else if (simonPhase == 1 && apdsRgbAttempts < 4) {
              apdsRgbAttempts++;
              apdsRetryColorAt = now + 450UL;
            }
          } else if (col >= 0) {
            apdsInspectReacted = true;
            apdsLastActionMs = now;
            static const char* const COL_LABELS[5] = {"ROSSO!", "VERDE!", "BLU!", "GIALLO!", "VIOLA!"};
            static const Mood COL_MOODS[5] = {MOOD_LOVE, MOOD_MATRIX, MOOD_SHIVER, MOOD_STARSTRUCK, MOOD_MAGIC};
            strncpy(apdsLastGesture, COL_LABELS[col], sizeof(apdsLastGesture) - 1);
            if (col == 0 || col == 3) petHappiness = min(100, petHappiness + 6);
            addPetXp(5, false);
            forceMoodInstant(COL_MOODS[col]);
          } else if (col == -2) {
            // Mano riconosciuta: niente falso colore (es. Rosso/Giallo) e resta tranquillo!
            apdsInspectReacted = true;
            strncpy(apdsLastGesture, "MANO", sizeof(apdsLastGesture) - 1);
          } else if (apdsRgbAttempts < 2) {
            // Non ancora riconosciuto (magari stavi posizionando l'oggetto): ritenta tra 550 ms!
            apdsRgbAttempts++;
            apdsRetryColorAt = now + 550UL;
          }
        }
      }
    }
    return;
  }

  // 3. MONITORAGGIO PROSSIMITÀ + LUCE (110 ms): gestisce Ingresso/Uscita Ispezione Floppy, Spavento veloce, Flash, Cucù e Contrasto!
  if (!gActive && (now - lastAlsReadMs >= 110UL)) {
    lastAlsReadMs = now;
    uint8_t p = 0;
    bool gotP = apdsReadReg(0x9C, p);
    uint8_t rgb[8];
    bool gotRgb = (apdsReadBlock(0x94, rgb, 8) == 8);

    uint16_t newClr = apdsClear;
    if (gotRgb) {
      newClr = (uint16_t)rgb[0] | ((uint16_t)rgb[1] << 8);
      apdsR  = (uint16_t)rgb[2] | ((uint16_t)rgb[3] << 8);
      apdsG  = (uint16_t)rgb[4] | ((uint16_t)rgb[5] << 8);
      apdsB  = (uint16_t)rgb[6] | ((uint16_t)rgb[7] << 8);
    }

    int relP = 0;
    if (gotP) {
      if (p < 46) {
        if (p < apdsBaseProx) apdsBaseProx = p;
        else if ((now / 2000UL) % 2 == 0 && apdsBaseProx < p) apdsBaseProx = (uint8_t)((apdsBaseProx * 7 + p) / 8);
      }
      relP = max(0, (int)p - (int)apdsBaseProx);
    }

    // Aggiorna riferimento luce/bianco stanza SOLO a riposo lontano e dopo assestamento 4x
    bool gainSettled = ((long)(now - apdsGainSettleUntil) >= 0);
    if (gotRgb && gainSettled && !apdsInspectActive && (!gotP || relP < 20) && newClr >= 35 && newClr < 2500) {
      if (!ambInit) {
        ambClr = (float)newClr; ambR = (float)max<uint16_t>(10, apdsR);
        ambG = (float)max<uint16_t>(10, apdsG); ambB = (float)max<uint16_t>(10, apdsB);
        ambInit = true;
      } else {
        ambClr = ambClr * 0.94f + (float)newClr * 0.06f;
        ambR   = ambR   * 0.94f + (float)max<uint16_t>(10, apdsR) * 0.06f;
        ambG   = ambG   * 0.94f + (float)max<uint16_t>(10, apdsG) * 0.06f;
        ambB   = ambB   * 0.94f + (float)max<uint16_t>(10, apdsB) * 0.06f;
      }
    }

    // A) FLASH / TORCIA IMPROVVISA -> Occhiali da sole protetti 4,4s (MAI durante residuo 16x->4x o Simon Says/Giochi!)
    if (gotRgb && gainSettled && !oledIsOff && !alarmRinging && !isPickedUp && !isFallenSide && !jukeboxPlaying &&
        currentMood != MOOD_NOTIFY && currentMood != MOOD_COOL && currentMood != MOOD_SIMON &&
        currentMood != MOOD_ARCADE_GAME && currentMood != MOOD_TUG_OF_WAR && currentMood != MOOD_EIGHTBALL && ambInit &&
        newClr > (uint16_t)(ambClr + 950.0f) && newClr > (uint16_t)(ambClr * 2.25f) &&
        (now - apdsLastActionMs >= 3200UL)) {
      apdsLastActionMs = now;
      lastFlashLockUntil = now + 4400UL;
      apdsInspectReacted = true;
      strncpy(apdsLastGesture, "FLASH!", sizeof(apdsLastGesture) - 1);
      forceMoodInstant(MOOD_COOL);
      stateDuration = 4500;
      triggerSound(SND_VOICE_WHISTLE, 650);
    }

    if (gotP) {
      // B) AVVICINAMENTO IMPROVVISO VELOCE ("BUU!") -> Solo scatto molto brusco fino a <2 cm (MAI durante Simon Says/Giochi!)
      if (!apdsInspectActive && !oledIsOff && !alarmRinging && !isPickedUp && !pickupChillMode && !isFallenSide &&
          (long)(now - lastFlashLockUntil) >= 0 &&
          currentMood != MOOD_THEREMIN && currentMood != MOOD_SLAM && currentMood != MOOD_NOTIFY && currentMood != MOOD_COOL &&
          currentMood != MOOD_SIMON && currentMood != MOOD_ARCADE_GAME && currentMood != MOOD_TUG_OF_WAR && currentMood != MOOD_EIGHTBALL &&
          p >= 235 && (int)p - (int)apdsPrevProx >= 130 && (now - apdsLastActionMs >= 3500UL)) {
        apdsLastActionMs = now;
        strncpy(apdsLastGesture, "SPAVENTO!", sizeof(apdsLastGesture) - 1);
        forceMoodInstant(MOOD_SURPRISED);
        triggerSound(SND_SURPRISE, 320);
        // Entra subito in ispezione per leggere il colore subito dopo lo spavento!
        apdsInspectActive = true;
        apdsInspectReacted = false;
        apdsPureSampling = false;
        apdsRgbAttempts = 0;
        apdsRetryColorAt = now + 750UL;
        apdsWriteReg(0x80, 0x07);
        apdsWriteReg(0xAB, 0x04);
      }

      // C) INGRESSO / MANTENIMENTO / USCITA ISPEZIONE FLOPPY (Cucù rimosso del tutto -> solo lettura colori pura!)
      if (!apdsInspectActive && relP >= 42) {
        // Qualcosa avvicinato lentamente davanti al floppy -> guarda giù verso il floppy e fa 3 letture RGB pure a 16x!
        apdsInspectActive = true;
        apdsInspectReacted = false;
        apdsPureSampling = true;
        apdsRgbSamples = 0;
        apdsRgbAttempts = 0;
        apdsRgbSumR = apdsRgbSumG = apdsRgbSumB = 0;
        apdsNextSampleMs = now + 240UL; // Scarta 1° ciclo sporco da IR + 1° ciclo puro a 16x
        apdsWriteReg(0x80, 0x03); // Spegne IR per RGB puro
        apdsWriteReg(0x8F, 0x0A); // AGAIN=16x per 4x risoluzione cromatica!
        apdsWriteReg(0xAB, 0x04);
      } else if (apdsInspectActive) {
        if (relP < 25) {
          // Ti sei ALLONTANATO -> rialza lo sguardo e torna subito pronto alle Gesture DX/SX!
          apdsInspectActive = false;
          apdsInspectReacted = false;
          apdsPureSampling = false;
          apdsRetryColorAt = 0;
          apdsWriteReg(0xAB, 0x04);
          apdsWriteReg(0x80, 0x47); // Riattiva GEN | PEN | AEN | PON!
          if (!oledIsOff && !apdsSleepingByDark && (currentMood == MOOD_IDLE || currentMood == MOOD_LOOK)) {
            targetX = 0.0f; targetY = 0.0f; targetEyeW = 36; targetEyeH = 42;
          }
        } else {
          // Resta vicino al floppy: guarda giù verso il floppy e ritenta lettura colore se non ancora riconosciuto!
          if (!oledIsOff && !apdsSleepingByDark && (currentMood == MOOD_IDLE || currentMood == MOOD_LOOK)) {
            targetX = 7.0f; targetY = 10.0f; targetEyeW = 38; targetEyeH = 44;
          }
          if (!apdsInspectReacted && newClr >= 12 && apdsRetryColorAt > 0 && (long)(now - apdsRetryColorAt) >= 0) {
            apdsRetryColorAt = 0;
            apdsPureSampling = true;
            apdsRgbSamples = 0;
            apdsRgbSumR = apdsRgbSumG = apdsRgbSumB = 0;
            apdsNextSampleMs = now + 240UL; // Scarta 1° ciclo sporco da IR + 1° ciclo puro a 16x
            apdsWriteReg(0x80, 0x03);
            apdsWriteReg(0x8F, 0x0A); // AGAIN=16x!
          }
        }
      }
      apdsPrevProx = p;
      apdsProx = p;
    }

    if (gotRgb && gainSettled) {
      apdsPrevClear = newClr;
      apdsClear = newClr;

      // D) Contrasto OLED: sempre al 100% (0xFF) in luce normale; leggera attenuazione solo al buio pesto
      if (!oledIsOff && (now - lastContrastMs >= 2500UL)) {
        lastContrastMs = now;
        uint16_t dimThr = (uint16_t)max(1, apdsDarkThreshold / 2);
        uint8_t wantContrast = (apdsClear <= dimThr) ? 0xB8 : 0xFF;
        if (wantContrast != lastOledContrast) {
          lastOledContrast = wantContrast;
          oledSendCmd2(0x81, wantContrast);
        }
      }

      // E) SE DIVENTA BUIO SI METTE A DORMIRE! (MAI durante Simon Says / Giochi!)
      static unsigned long apdsLightSinceMs = 0;
      if (apdsDarkSleep && !alarmRinging && !jukeboxPlaying && !thereminActive && !pomodoroActive &&
          !isPickedUp && !isFallenSide && !isAnyInteractiveGameMood(currentMood) && currentMood != MOOD_EIGHTBALL) {
        uint16_t darkThr = (uint16_t)constrain(apdsDarkThreshold, 1, 250);
        if (apdsClear <= darkThr) {
          apdsLightSinceMs = 0;
          if (apdsDarkSinceMs == 0) apdsDarkSinceMs = now;
          unsigned long darkDur = now - apdsDarkSinceMs;
          if (!apdsSleepingByDark) {
            if (darkDur >= 5500UL) {
              apdsSleepingByDark = true;
              strncpy(apdsLastGesture, "BUIO->Zzz", sizeof(apdsLastGesture) - 1);
              if (isSocialPeerReady()) macNetSend(MN_DARK_SYNC, 0, 1, 0); // #11: Addormenta insieme anche l'amico Piccolo!
              forceMoodInstant(MOOD_ASLEEP);
            } else if (darkDur >= 2500UL && (currentMood == MOOD_IDLE || currentMood == MOOD_LOOK)) {
              forceMood(MOOD_SLEEPY);
            }
          }
        } else {
          // Stessa soglia esatta per la sveglia (apdsClear > darkThr) con debounce 1,2s anti-sfarfallio!
          apdsDarkSinceMs = 0;
          if (apdsSleepingByDark) {
            if (apdsLightSinceMs == 0) apdsLightSinceMs = now;
            if (now - apdsLightSinceMs >= 1200UL) {
              apdsSleepingByDark = false;
              apdsLightSinceMs = 0;
              strncpy(apdsLastGesture, "LUCE!", sizeof(apdsLastGesture) - 1);
              if (isSocialPeerReady()) macNetSend(MN_DARK_SYNC, 0, 0, 0); // #11: Sveglia insieme anche l'amico Piccolo!
              if (oledIsOff) setOledPower(true);
              lastInteractionTime = now;
              forceMood(MOOD_HAPPY);
              triggerSound(SND_VOICE_GREET, 540);
            }
          } else {
            apdsLightSinceMs = 0;
          }
        }
      } else {
        apdsDarkSinceMs = 0;
        apdsLightSinceMs = 0;
        apdsSleepingByDark = false;
      }
    }
  }
}

// =========================================================================
// RETE SOCIALE MACNET (ESP-NOW + PROSSIMITÀ RSSI + ANIMAZIONI CROSS-SCREEN)
// =========================================================================
const uint8_t MACNET_BCAST[6] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};

void onEspNowRecv(const esp_now_recv_info_t *info, const uint8_t *data, int len) {
  if (!data || len != (int)sizeof(MacNetPacket)) return;
  MacNetPacket pkt;
  memcpy(&pkt, data, sizeof(MacNetPacket));
  if (pkt.magic != 0x4D50 || pkt.version != 1) return;
  if (pkt.senderId == myNodeId) return; // Ignora eventuali echi propri

  uint8_t nextHead = (macNetRxHead + 1) % MACNET_RX_QUEUE_SIZE;
  if (nextHead == macNetRxTail) return; // Coda piena

  macNetRxQueue[macNetRxHead].pkt = pkt;
  macNetRxQueue[macNetRxHead].rssi = (info && info->rx_ctrl) ? (int8_t)info->rx_ctrl->rssi : -70;
  macNetRxHead = nextHead;
}

void setupMacNet() {
  uint8_t mac[6];
  WiFi.macAddress(mac);
  myNodeId = ((uint16_t)mac[4] << 8) | mac[5];
  if (myNodeId == 0) myNodeId = 0x1984;
  // Pitch vocale univoco per ciascun MacPlus (0.85x .. 1.18x)
  myVoicePitch = 0.85f + ((mac[5] % 12) * 0.03f);

  WiFi.mode(WIFI_STA);
  WiFi.setSleep(false); // Disattiva modem sleep: fondamentale per non perdere pacchetti broadcast ESP-NOW!
  // Se non ha alcun WiFi salvato, prepara STA offline su canale 1 per ESP-NOW.
  // Se invece ha credenziali WiFi salvate, NON chiamare WiFi.disconnect() così la riconnessione STA resta sempre attiva!
  if (WiFi.status() != WL_CONNECTED && !wifiHasSavedCreds) {
    WiFi.disconnect();
    esp_wifi_set_channel(1, WIFI_SECOND_CHAN_NONE);
  }

  if (macNetReady) {
    esp_now_deinit();
    macNetReady = false;
  }
  if (esp_now_init() != ESP_OK) {
    Serial.println(F("ATTENZIONE: ESP-NOW init fallito."));
    return;
  }
  esp_now_register_recv_cb(onEspNowRecv);

  esp_now_peer_info_t peerInfo = {};
  memcpy(peerInfo.peer_addr, MACNET_BCAST, 6);
  peerInfo.channel = 0; // Usa automaticamente il canale WiFi corrente!
  peerInfo.ifidx = WIFI_IF_STA;
  peerInfo.encrypt = false;
  if (!esp_now_is_peer_exist(MACNET_BCAST)) {
    esp_now_add_peer(&peerInfo);
  }
  macNetReady = true;
  uint8_t curCh = 0; wifi_second_chan_t secCh;
  esp_wifi_get_channel(&curCh, &secCh);
  Serial.printf("OK: MacNet ESP-NOW attivo! ID=0x%04X, pitch=%.2f, CH=%u\n", myNodeId, myVoicePitch, (unsigned)curCh);
}

void macNetSend(uint8_t msgType, uint16_t targetId, int16_t arg1, int16_t arg2) {
  if (!macNetReady || !socialEnabled) return;
  MacNetPacket pkt;
  pkt.magic = 0x4D50;
  pkt.version = 1;
  pkt.msgType = msgType;
  pkt.senderId = myNodeId;
  pkt.targetId = targetId;
  pkt.senderPos = (int8_t)myDeskPos;
  pkt.senderMood = (uint8_t)currentMood;
  pkt.senderSick = petIsSick ? 1 : 0;
  pkt.arg1 = arg1;
  pkt.arg2 = arg2;
  pkt.seq = ++macNetSeq;
  esp_now_send(MACNET_BCAST, (const uint8_t *)&pkt, sizeof(pkt));
}

bool isSocialPeerReady() {
  if (!socialEnabled || !peerOnline) return false;
  if (socialProximityOnly && ((int)round(peerRssiSmooth) < socialRssiMin)) return false;
  return true;
}

// 1 = Sinistra sulla scrivania, 2 = Destra sulla scrivania (auto-negoziato se entrambi su Auto!)
int8_t getEffectiveSide() {
  if (myDeskPos == 1 || myDeskPos == 2) return (int8_t)myDeskPos;
  if (peerDeskPos == 1) return 2;
  if (peerDeskPos == 2) return 1;
  return (myNodeId < peerNodeId) ? 1 : 2;
}

void startRpsBattleAsInitiator() {
  unsigned long now = millis();
  rpsBattleActive = true;
  rpsPeerChoice = -1;
  rpsOutcomeScheduled = false;
  rpsChoice = (uint8_t)((esp_random() ^ micros() ^ ((uint32_t)myNodeId * 2654435761UL)) % 3U);
  currentMood = MOOD_RPS;
  nextMood = MOOD_RPS;
  isTransitioning = false;
  lidClose = 0.0f;
  targetLidClose = 0.0f;
  stateStartTime = now;
  stateDuration = 4600;
  lastInteractionTime = now;
  triggerSound(SND_DICE_ROLL, 1400);
  if (isSocialPeerReady()) {
    macNetSend(MN_RPS_START, peerNodeId, (int16_t)rpsChoice, 0);
  }
}

void startPong2xMatch(unsigned long now) {
  pongCooldownUntil = 0;
  pongMatchStartMs = now;
  pongMyScore = 0;
  pongPeerScore = 0;
  pongRally = 0;
  pongPadY = 38.0f;
  pongPointBannerUntil = 0;
  pongLastPointMine = false;
  pongSmashQueued = false;
  ballIsHere = true;
  ballAwaySince = 0;
  ballX = 64.0f;
  ballY = 38.0f;
  ballVX = (getEffectiveSide() == 1) ? 3.4f : -3.4f;
  ballVY = (random(2) == 0) ? 1.9f : -1.9f;
  forceMood(MOOD_PINGPONG);
}

void finishPongMatch(unsigned long now, bool iWon, bool isTie) {
  pongCooldownUntil = now + 6000UL;
  pongMatchStartMs = 0;
  pongPointBannerUntil = 0;
  pongSmashQueued = false;
  if (iWon) {
    petHappiness = min(100, petHappiness + 12);
    addPetXp(15, false);
    forceMood(MOOD_OVERJOYED);
  } else if (isTie) {
    petHappiness = min(100, petHappiness + 6);
    forceMood(MOOD_HAPPY);
  } else {
    forceMood((random(2) == 0) ? MOOD_EYEROLL : MOOD_ANGRY);
  }
}

void startDiceBattleAsInitiator() {
  unsigned long now = millis();
  diceBattleActive = true;
  dicePeerValue = -1;
  diceOutcomeScheduled = false;
  diceValue = (uint8_t)(1U + ((esp_random() ^ micros() ^ ((uint32_t)myNodeId * 2654435761UL)) % 6U));
  display.invertDisplay(false);
  currentMood = MOOD_DICE;
  nextMood = MOOD_DICE;
  isTransitioning = false;
  lidClose = 0.0f;
  targetLidClose = 0.0f;
  stateStartTime = now;
  stateDuration = 4600;
  lastInteractionTime = now;
  triggerSound(SND_DICE_ROLL, 1400);
  if (isSocialPeerReady()) {
    macNetSend(MN_DICE_START, peerNodeId, (int16_t)diceValue, 0);
  }
}

void startLaserDuelAsInitiator() {
  unsigned long now = millis();
  display.invertDisplay(false);
  laserRole = 1; // Carica e spara verso l'amico!
  laserVolley = 1;
  laserPacketSent = false;
  laserImpactDone = false;
  currentMood = MOOD_LASER_DUEL;
  nextMood = MOOD_LASER_DUEL;
  isTransitioning = false;
  lidClose = 0.0f;
  targetLidClose = 0.0f;
  targetX = (getEffectiveSide() == 1) ? 11.0f : -11.0f;
  targetY = 0.0f;
  stateStartTime = now;
  stateDuration = 4800;
  lastInteractionTime = now;
  triggerSound(SND_LASER_SABER, 650);
}

void tossHotPotatoToPeer(unsigned long now) {
  if (!bombIsHere || bombExploded) return;
  bombIsHere = false;
  bombTossingAnim = true;
  bombTossAnimStart = now;
  bombWaitingSince = now;
  stateStartTime = now;
  stateDuration = 11000;
  lastInteractionTime = now;
  triggerSound(SND_PING, 110);
  if (isSocialPeerReady()) {
    macNetSend(MN_BOMB_PASS, peerNodeId, bombFuseMs, 0);
  }
}

void startHotPotatoAsInitiator() {
  unsigned long now = millis();
  display.invertDisplay(false);
  bombIsHere = true;
  bombExploded = false;
  bombTossingAnim = false;
  bombFuseMs = (int16_t)random(6500, 10500);
  bombLastTickMs = now;
  bombLastBeepMs = now;
  bombAutoTossAt = now + (unsigned long)random(1100, 2100);
  bombWaitingSince = now;
  currentMood = MOOD_HOT_POTATO;
  nextMood = MOOD_HOT_POTATO;
  isTransitioning = false;
  lidClose = 0.0f;
  targetLidClose = 0.0f;
  stateStartTime = now;
  stateDuration = 14000;
  lastInteractionTime = now;
  triggerSound(SND_PING, 120);
}

static uint8_t pickCopycatMood(uint8_t avoidMood) {
  static const uint8_t pool[8] = {
    (uint8_t)MOOD_DERP, (uint8_t)MOOD_CYCLOPS, (uint8_t)MOOD_WINK, (uint8_t)MOOD_COOL,
    (uint8_t)MOOD_STARWARS, (uint8_t)MOOD_SHIVER, (uint8_t)MOOD_MAGIC, (uint8_t)MOOD_BTTF
  };
  uint8_t chosen = pool[esp_random() % 8];
  if (chosen == avoidMood) chosen = pool[(esp_random() + 3) % 8];
  return chosen;
}

void startCopycatAsInitiator() {
  unsigned long now = millis();
  copycatRound = 1;
  copycatTargetMood = pickCopycatMood(0);
  forceMood((Mood)copycatTargetMood);
  stateDuration = 2500;
  if (isSocialPeerReady()) {
    macNetSend(MN_COPYCAT, peerNodeId, (int16_t)copycatTargetMood, (int16_t)copycatRound);
    pendingSocialAction = 7; // Schedula Round 2!
    pendingSocialTime = now + 2600;
    pendingSocialArg1 = (int16_t)copycatTargetMood;
    pendingSocialArg2 = 2;
  }
}

void startJukeboxSync2x(int8_t trackId) {
  if (trackId < 0) {
    trackId = pickSeasonalJukeboxTrack(lastAutoJukeboxTrack);
    lastAutoJukeboxTrack = trackId;
  }
  if (isSocialPeerReady()) {
    // Orchestra Stereo 4+4 = 8 Voci! Uno suona i 4 strumenti Solisti (role=1), l'altro i 4 di Accompagnamento Band (role=2)!
    uint8_t myRole = (getEffectiveSide() == 1) ? 1 : 2;
    uint8_t peerRole = (myRole == 1) ? 2 : 1;
    macNetSend(MN_JUKEBOX_SYNC, peerNodeId, (int16_t)trackId, (int16_t)peerRole);
    startJukeboxSong(trackId, myRole);
  } else {
    startJukeboxSong(trackId, 0);
  }
}

void handleMacNetPacket(const MacNetPacket &pkt, int8_t rssi, unsigned long now) {
  // Aggiorna presenza & media mobile RSSI del vicino
  bool wasOffline = !peerOnline || (peerNodeId != pkt.senderId);
  peerNodeId = pkt.senderId;
  peerDeskPos = pkt.senderPos;
  peerLastSeen = now;
  peerLastRssi = rssi;
  if (wasOffline) {
    peerRssiSmooth = (float)rssi;
    greetedCurrentPeer = false;
    uint8_t curCh = 0; wifi_second_chan_t secCh;
    esp_wifi_get_channel(&curCh, &secCh);
    Serial.printf("OK: Amico MacNet trovato! ID=0x%04X RSSI=%d dBm (CH=%u)\n", peerNodeId, (int)rssi, (unsigned)curCh);
  } else {
    peerRssiSmooth = peerRssiSmooth * 0.70f + (float)rssi * 0.30f;
  }
  peerOnline = true;

  if (!socialEnabled) return;
  if (socialProximityOnly && ((int)round(peerRssiSmooth) < socialRssiMin)) return;
  if (pkt.targetId != 0 && pkt.targetId != myNodeId) return;

  // Non disturbare durante sonno notturno con OLED spento (eccetto MN_DARK_SYNC luce!)
  if (oledIsOff && pkt.msgType != MN_DARK_SYNC) return;
  // Non interrompere MAI un gioco interattivo (Simon, Arcade, Space, Breakout, Acchiappa), Magic 8-Ball o Theremin!
  if (pkt.msgType != MN_HEARTBEAT && pkt.msgType != MN_TUG_PULL && pkt.msgType != MN_TUG_END &&
      (isAnyInteractiveGameMood(currentMood) || currentMood == MOOD_EIGHTBALL || currentMood == MOOD_THEREMIN)) {
    return;
  }
  // Non interrompere mai un jingle di festività o un brano Jukebox con giochi social autonomi!
  if (pkt.msgType != MN_HEARTBEAT && pkt.msgType != MN_JUKEBOX_SYNC && pkt.msgType != MN_DARK_SYNC &&
      (currentMood == MOOD_HOLIDAY || jukeboxPlaying || isHolidayJingleActive())) {
    return;
  }

  int8_t mySide = getEffectiveSide();
  float lookTowardPeerX = (mySide == 1) ? 13.0f : -13.0f; // Se sono a Sinistra guardo a Destra (+13), e viceversa!

  switch (pkt.msgType) {
    case MN_HEARTBEAT:
      // Primo incontro: il Mac con ID più basso saluta per primo!
      if (!greetedCurrentPeer && myNodeId < peerNodeId &&
          (currentMood == MOOD_IDLE || currentMood == MOOD_LOOK)) {
        greetedCurrentPeer = true;
        lastSocialChatter = now;
        targetX = lookTowardPeerX;
        macNetSend(MN_HELLO, peerNodeId, 0, 0);
        forceMood(MOOD_LOVE);
      }
      break;

    case MN_HELLO:
      greetedCurrentPeer = true;
      lastSocialChatter = now;
      if (currentMood != MOOD_SLAM && holdStage == 0) {
        targetX = lookTowardPeerX;
        // Risponde dopo 450 ms per creare un vero dialogo alternato!
        pendingSocialAction = 1;
        pendingSocialTime = now + 450;
        pendingSocialArg1 = pkt.senderId;
      }
      break;

    case MN_CHIRP_REPLY:
      greetedCurrentPeer = true;
      lastSocialChatter = now;
      petHappiness = min(100, petHappiness + 4);
      if (currentMood == MOOD_IDLE || currentMood == MOOD_LOOK || currentMood == MOOD_LOVE) {
        targetX = lookTowardPeerX;
        forceMood((random(2) == 0) ? MOOD_WINK : MOOD_HAPPY);
      }
      break;

    case MN_BALL_PASS: {
      // La pallina da Ping-Pong entra dal lato dell'amico! (Partita 2x al meglio dei 3 punti, cap 28s)
      if (currentMood != MOOD_SLAM && !alarmRinging && holdStage == 0 && now >= pongCooldownUntil) {
        if (currentMood != MOOD_PINGPONG || pongMatchStartMs == 0) {
          pongMatchStartMs = now;
          pongMyScore = 0;
          pongPeerScore = 0;
          pongRally = 0;
          pongPadY = 38.0f;
          pongPointBannerUntil = 0;
          pongSmashQueued = false;
        }
        unsigned long playedMs = now - pongMatchStartMs;
        if (playedMs >= PONG_2X_MAX_MS) {
          finishPongMatch(now, pongMyScore > pongPeerScore, pongMyScore == pongPeerScore);
          break;
        }
        unsigned long remMs = PONG_2X_MAX_MS - playedMs;
        currentMood = MOOD_PINGPONG;
        nextMood = MOOD_PINGPONG;
        isTransitioning = false;
        lidClose = 0.0f;
        targetLidClose = 0.0f;
        targetEyeW = 30.0f;
        targetEyeH = 32.0f;
        stateStartTime = now;
        stateDuration = min<unsigned long>(7500UL, remMs + 300UL);
        lastInteractionTime = now;
        ballIsHere = true;
        ballY = constrain(pkt.arg1 / 10.0f, 20.0f, 58.0f);
        ballVY = constrain(pkt.arg2 / 10.0f, -3.2f, 3.2f);
        if (fabs(ballVY) < 1.1f) ballVY = (ballVY >= 0) ? 1.4f : -1.4f;
        pongRally++;
        float spd = min(5.4f, 3.4f + (float)pongRally * 0.24f);
        if (mySide == 2) {
          ballX = 8.0f;
          ballVX = spd; // Entra da sinistra e corre verso la mia racchetta destra!
        } else {
          ballX = 120.0f;
          ballVX = -spd; // Entra da destra e corre verso la mia racchetta sinistra!
        }
        triggerSound(SND_PING, 60);
      }
      break;
    }

    case MN_PONG_POINT: {
      // L'amico ha mancato la pallina -> PUNTO PER ME! (arg1 = mio punteggio, arg2 = suo punteggio)
      if (currentMood == MOOD_PINGPONG && !alarmRinging && now >= pongCooldownUntil) {
        pongMyScore = (uint8_t)constrain(pkt.arg1, 0, 9);
        pongPeerScore = (uint8_t)constrain(pkt.arg2, 0, 9);
        pongRally = 0;
        pongLastPointMine = true;
        pongPointBannerUntil = now + 950UL;
        ballIsHere = false;
        ballAwaySince = now;
        stateStartTime = now;
        stateDuration = 7500UL;
        lastInteractionTime = now;
        if (pongMyScore >= 3) {
          triggerSound(SND_LEVEL_UP, 950);
          finishPongMatch(now, true, false);
        } else {
          triggerSound(SND_HAPPY_TRILL, 360);
        }
      }
      break;
    }

    case MN_FLY_PASS:
      // La mosca entra dallo schermo dell'amico!
      if (currentMood == MOOD_IDLE || currentMood == MOOD_LOOK || currentMood == MOOD_FLY) {
        flyPassedAway = false;
        flyAngle = (mySide == 2) ? 4.71f : 1.57f; // Entra dal bordo dell'amico
        flyY = constrain(pkt.arg1 / 10.0f, 10.0f, 54.0f);
        currentMood = MOOD_FLY;
        nextMood = MOOD_FLY;
        isTransitioning = false;
        lidClose = 0.0f;
        targetLidClose = 0.0f;
        targetEyeW = 36.0f;
        targetEyeH = 42.0f;
        stateStartTime = now;
        stateDuration = 4800;
        lastInteractionTime = now;
      }
      break;

    case MN_SLAM_WAVE:
      // Effetto Domino: l'amico ha appena sbattuto verso di noi -> ci spaventiamo o riceviamo l'onda d'urto!
      if (currentMood != MOOD_SLAM && holdStage == 0) {
        lastSlamSyncTime = now;
        pendingSocialAction = 3;
        pendingSocialTime = now + 200; // Sincronizzato con il BONK dell'amico
        pendingSocialArg1 = pkt.arg1;
      }
      break;

    case MN_PARTY:
      // DJ Party sincronizzato!
      if (currentMood != MOOD_MUSIC && currentMood != MOOD_SLAM && holdStage == 0) {
        lastPartySyncTime = now;
        petHappiness = min(100, petHappiness + 6);
        forceMood(MOOD_MUSIC);
      }
      break;

    case MN_YAWN:
      // Sbadiglio contagioso dopo 900 ms!
      if (currentMood == MOOD_IDLE || currentMood == MOOD_LOOK || currentMood == MOOD_BORED) {
        lastYawnSyncTime = now;
        pendingSocialAction = 2;
        pendingSocialTime = now + 900;
      }
      break;

    case MN_SNEEZE:
      // L'amico ha starnutito -> ci spaventiamo (e se è raffreddato 15% chance di contagio!)
      if (currentMood == MOOD_IDLE || currentMood == MOOD_LOOK) {
        if (pkt.senderSick && !petIsSick && random(100) < 15) {
          petIsSick = true;
        }
        forceMood(MOOD_SURPRISED);
      }
      break;

    case MN_PETTING:
      // Gelosia! L'amico viene coccolato -> lo guardiamo storto/gelosi!
      if ((currentMood == MOOD_IDLE || currentMood == MOOD_LOOK) && holdStage == 0) {
        targetX = lookTowardPeerX;
        forceMood((random(2) == 0) ? MOOD_SUSPICIOUS : MOOD_ANGRY);
      }
      break;

    case MN_RPS_START:
      // Sfida a Morra Cinese ricevuta dall'amico!
      if (currentMood != MOOD_SLAM && holdStage == 0) {
        rpsBattleActive = true;
        rpsPeerChoice = (int8_t)constrain(pkt.arg1, 0, 2);
        rpsChoice = (uint8_t)((esp_random() ^ micros() ^ ((uint32_t)myNodeId * 2246822519UL)) % 3U);
        rpsOutcomeScheduled = false;
        currentMood = MOOD_RPS;
        nextMood = MOOD_RPS;
        isTransitioning = false;
        lidClose = 0.0f;
        targetLidClose = 0.0f;
        stateStartTime = now;
        stateDuration = 4600;
        lastInteractionTime = now;
        triggerSound(SND_DICE_ROLL, 1400);
        // Risponde subito con la propria mossa
        macNetSend(MN_RPS_REPLY, pkt.senderId, (int16_t)rpsChoice, 0);
        // Schedula reazione vittoria/sconfitta dopo 3.3s (così prima vediamo le mosse!)
        pendingSocialAction = 4;
        pendingSocialTime = now + 3300;
        rpsOutcomeScheduled = true;
      }
      break;

    case MN_RPS_REPLY:
      if (rpsBattleActive && currentMood == MOOD_RPS) {
        rpsPeerChoice = (int8_t)constrain(pkt.arg1, 0, 2);
        if (!rpsOutcomeScheduled) {
          pendingSocialAction = 4;
          pendingSocialTime = stateStartTime + 3300;
          if ((long)(pendingSocialTime - now) < 600) pendingSocialTime = now + 600;
          rpsOutcomeScheduled = true;
        }
      }
      break;

    case MN_DICE_START:
      if (currentMood != MOOD_SLAM && !alarmRinging && holdStage == 0) {
        diceBattleActive = true;
        dicePeerValue = (int8_t)constrain(pkt.arg1, 1, 6);
        diceValue = (uint8_t)(1U + ((esp_random() ^ micros() ^ ((uint32_t)myNodeId * 2246822519UL)) % 6U));
        diceOutcomeScheduled = false;
        display.invertDisplay(false);
        currentMood = MOOD_DICE;
        nextMood = MOOD_DICE;
        isTransitioning = false;
        lidClose = 0.0f;
        targetLidClose = 0.0f;
        stateStartTime = now;
        stateDuration = 4600;
        lastInteractionTime = now;
        triggerSound(SND_DICE_ROLL, 1400);
        macNetSend(MN_DICE_REPLY, pkt.senderId, (int16_t)diceValue, 0);
        pendingSocialAction = 5;
        pendingSocialTime = now + 3300;
        diceOutcomeScheduled = true;
      }
      break;

    case MN_DICE_REPLY:
      if (diceBattleActive && currentMood == MOOD_DICE) {
        dicePeerValue = (int8_t)constrain(pkt.arg1, 1, 6);
        if (!diceOutcomeScheduled) {
          pendingSocialAction = 5;
          pendingSocialTime = stateStartTime + 3300;
          if ((long)(pendingSocialTime - now) < 600) pendingSocialTime = now + 600;
          diceOutcomeScheduled = true;
        }
      }
      break;

    case MN_LASER_FIRE:
      if (currentMood != MOOD_SLAM && !alarmRinging && holdStage == 0) {
        display.invertDisplay(false);
        laserVolley = (uint8_t)constrain(pkt.arg1 + 1, 1, 6);
        laserPacketSent = false;
        laserImpactDone = false;
        // 62% scudo + contrattacco (fino al 3o scambio), altrimenti colpo a segno KO!
        bool isHit = (laserVolley >= 4) || (random(100) < 38);
        laserRole = isHit ? 3 : 2;
        currentMood = MOOD_LASER_DUEL;
        nextMood = MOOD_LASER_DUEL;
        isTransitioning = false;
        lidClose = 0.0f;
        targetLidClose = 0.0f;
        targetX = lookTowardPeerX;
        targetY = 0.0f;
        stateStartTime = now;
        stateDuration = isHit ? 1750 : 4800;
        lastInteractionTime = now;
        triggerSound(SND_LASER_SABER, 420);
      }
      break;

    case MN_LASER_HIT:
      // Abbiamo colpito l'amico! Festeggiamo da vero Jedi/Arcade!
      if (!alarmRinging && holdStage == 0) {
        laserRole = 0;
        petHappiness = min(100, petHappiness + 10);
        forceMood((random(2) == 0) ? MOOD_COOL : MOOD_OVERJOYED);
      }
      break;

    case MN_BOMB_PASS:
      if (currentMood != MOOD_SLAM && !alarmRinging && holdStage == 0) {
        display.invertDisplay(false);
        bombIsHere = true;
        bombExploded = false;
        bombTossingAnim = false;
        bombFuseMs = max<int16_t>(380, pkt.arg1);
        bombLastTickMs = now;
        bombLastBeepMs = now;
        bombAutoTossAt = now + (unsigned long)random(950, 1950);
        bombWaitingSince = now;
        currentMood = MOOD_HOT_POTATO;
        nextMood = MOOD_HOT_POTATO;
        isTransitioning = false;
        lidClose = 0.0f;
        targetLidClose = 0.0f;
        stateStartTime = now;
        stateDuration = 14000;
        lastInteractionTime = now;
        triggerSound(SND_PONG, 110);
      }
      break;

    case MN_BOMB_BOOM:
      // La bomba è esplosa in mano all'amico! Siamo salvi e ridiamo!
      if (currentMood == MOOD_HOT_POTATO && !bombIsHere) {
        petHappiness = min(100, petHappiness + 10);
        forceMood(MOOD_OVERJOYED);
        triggerSound(SND_GIGGLE, 750);
      }
      break;

    case MN_COPYCAT:
      if (currentMood != MOOD_SLAM && !alarmRinging && holdStage == 0) {
        pendingSocialAction = 6;
        pendingSocialTime = now + 520;
        pendingSocialArg1 = pkt.arg1; // Mood da imitare
        pendingSocialArg2 = pkt.arg2; // Numero round (1..3)
      }
      break;

    case MN_JUKEBOX_SYNC:
      if (!alarmRinging && holdStage == 0) {
        petHappiness = min(100, petHappiness + 8);
        uint8_t r = (pkt.arg2 == 1 || pkt.arg2 == 2) ? (uint8_t)pkt.arg2 : 0;
        startJukeboxSong((int8_t)constrain(pkt.arg1, 0, JUKEBOX_COUNT - 1), r);
      }
      break;

    case MN_TUG_START:
      // Sfida 2x Tiro alla Fune avviata dall'amico!
      if (!alarmRinging && holdStage == 0 && currentMood != MOOD_SLAM) {
        tugPos = 0;
        tugStartMs = now;
  tugNextAiPullMs = 0;
        tugFinished = false;
        tugWon = false;
        display.invertDisplay(false);
        currentMood = MOOD_TUG_OF_WAR;
        nextMood = MOOD_TUG_OF_WAR;
        isTransitioning = false;
        lidClose = 0.0f; targetLidClose = 0.0f;
        stateStartTime = now; stateDuration = 16000UL;
        lastInteractionTime = now;
        triggerSound(SND_ARCADE, 650);
      }
      break;

    case MN_TUG_PULL:
      if (currentMood == MOOD_TUG_OF_WAR && !tugFinished) {
        tugPos = constrain((int16_t)(tugPos + pkt.arg1), (int16_t)-100, (int16_t)100);
        triggerSound(SND_PONG, 50);
      }
      break;

    case MN_TUG_END:
      if (currentMood == MOOD_TUG_OF_WAR && !tugFinished) {
        tugFinished = true;
        int8_t winnerSide = (int8_t)pkt.arg1;
        bool iWin = (winnerSide == getEffectiveSide());
        if (iWin) {
          petHappiness = min(100, petHappiness + 12);
          addPetXp(20, false);
          forceMood(MOOD_OVERJOYED);
        } else {
          forceMood(MOOD_DIZZY);
        }
      }
      break;

    case MN_DARK_SYNC:
      // #11: Sincronizzazione Buio -> Sonno & Risveglio dal MacPlus Big con APDS-9960!
      if (!alarmRinging && !pomodoroActive && !jukeboxPlaying && !thereminActive && !isPickedUp && !isFallenSide) {
        if (pkt.arg1 == 1) {
          if (!apdsSleepingByDark) {
            apdsSleepingByDark = true;
            forceMoodInstant(MOOD_ASLEEP);
          }
        } else if (pkt.arg1 == 0) {
          if (apdsSleepingByDark) {
            apdsSleepingByDark = false;
            if (oledIsOff) setOledPower(true);
            lastInteractionTime = now;
            forceMood(MOOD_HAPPY);
            triggerSound(SND_VOICE_GREET, 540);
          }
        }
      }
      break;

    case MN_HOLIDAY_SYNC:
      // #11: Sincronizzazione Festività 2x (Natale, Befana, Pasqua, Halloween, ecc. insieme!)
      if (!alarmRinging && holdStage == 0 && (now - lastHolidaySyncTime > 10000UL) &&
          currentMood != MOOD_HOLIDAY && currentMood != MOOD_SLAM) {
        lastHolidaySyncTime = now;
        forcedHoliday = (uint8_t)constrain(pkt.arg1, 1, 9);
        holidayVariant = (uint8_t)constrain(pkt.arg2, 0, 14);
        holidaySyncedVariantPending = true;
        forceMood(MOOD_HOLIDAY);
      }
      break;

    case MN_SOCIAL_INT: {
      // Sincronizza l'intervallo giochi 2x spontanei modificato dalla Dashboard dell'amico!
      int newInt = (pkt.arg1 <= 0) ? 0 : constrain((int)pkt.arg1, 15, 3600);
      if (newInt != socialGameIntervalSec) {
        socialGameIntervalSec = newInt;
        lastSocialChatter = now;
        preferences.begin("mac-pet", false);
        preferences.putInt("soc_int", socialGameIntervalSec);
        preferences.end();
      }
      break;
    }

    default: break;
  }
}

void updateMacNet(unsigned long now) {
  if (!macNetReady) return;

  // 1. Svuota in sicurezza la coda di ricezione ESP-NOW nel contesto di loop()
  while (macNetRxTail != macNetRxHead) {
    MacNetRxItem item = macNetRxQueue[macNetRxTail];
    macNetRxTail = (macNetRxTail + 1) % MACNET_RX_QUEUE_SIZE;
    handleMacNetPacket(item.pkt, item.rssi, now);
  }

  // 2. Timeout peer offline dopo 9 secondi senza heartbeat
  if (peerOnline && (now - peerLastSeen > 9000UL)) {
    peerOnline = false;
    greetedCurrentPeer = false;
  }

  // 3. Auto-scansione canali 1..13 se offline senza amico (SOLO fuori dalla finestra di riconnessione WiFi, altrimenti interrompe il STA!)
  static uint8_t scanCh = 1;
  static unsigned long lastScanStepMs = 0;
  bool wifiBusyReconn = (wifiHasSavedCreds && (long)(now - wifiReconnectingUntil) < 0);
  if (socialEnabled && !peerOnline && WiFi.status() != WL_CONNECTED && !wifiBusyReconn && (now - lastScanStepMs >= 1100UL)) {
    lastScanStepMs = now;
    scanCh = (scanCh % 13) + 1;
    esp_wifi_set_channel(scanCh, WIFI_SECOND_CHAN_NONE);
    macNetSend(MN_HEARTBEAT, 0, 0, 0);
    lastHeartbeatSent = now;
  }

  // 4. Heartbeat ogni 2,5 secondi
  if (socialEnabled && (now - lastHeartbeatSent >= 2500UL)) {
    lastHeartbeatSent = now;
    macNetSend(MN_HEARTBEAT, 0, 0, 0);
  }

  // 4. Mazzo Mescolato (Shuffle Bag) di TUTTI i 10 Giochi 2x Spontanei all'intervallo configurato (default ~65s, 0=Solo manuale!)
  if (socialGameIntervalSec > 0 && isSocialPeerReady() && !oledIsOff && !alarmRinging && holdStage == 0 &&
      (currentMood == MOOD_IDLE || currentMood == MOOD_LOOK) &&
      (myNodeId < peerNodeId) && (now - lastSocialChatter >= (unsigned long)socialGameIntervalSec * 1000UL)) {
    lastSocialChatter = now;
    static const uint8_t SOCIAL_BAG_LEN = 10;
    static uint8_t socialBag[SOCIAL_BAG_LEN] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9};
    static uint8_t socialBagIdx = SOCIAL_BAG_LEN;
    static uint8_t lastSocialPick = 255;

    if (socialBagIdx >= SOCIAL_BAG_LEN) {
      // Fisher-Yates shuffle
      for (int i = SOCIAL_BAG_LEN - 1; i > 0; i--) {
        int j = (int)(esp_random() % (uint32_t)(i + 1));
        uint8_t tmp = socialBag[i];
        socialBag[i] = socialBag[j];
        socialBag[j] = tmp;
      }
      // Evita che il primo del nuovo mazzo coincida con l'ultimo del giro precedente
      if (socialBag[0] == lastSocialPick) {
        uint8_t tmp = socialBag[0];
        socialBag[0] = socialBag[SOCIAL_BAG_LEN - 1];
        socialBag[SOCIAL_BAG_LEN - 1] = tmp;
      }
      socialBagIdx = 0;
    }

    uint8_t pick = socialBag[socialBagIdx++];
    lastSocialPick = pick;
    if (pick == 0) {
      targetX = (getEffectiveSide() == 1) ? 13.0f : -13.0f;
      macNetSend(MN_HELLO, peerNodeId, 0, 0);
      forceMood((random(2) == 0) ? MOOD_HAPPY : MOOD_LOVE);
    } else if (pick == 1) {
      startPong2xMatch(now);
    } else if (pick == 2) {
      startLaserDuelAsInitiator();
    } else if (pick == 3) {
      startHotPotatoAsInitiator();
    } else if (pick == 4) {
      startDiceBattleAsInitiator();
    } else if (pick == 5) {
      startRpsBattleAsInitiator();
    } else if (pick == 6) {
      startCopycatAsInitiator();
    } else if (pick == 7) {
      startTugOfWarAsInitiator();
    } else if (pick == 8) {
      lastPartySyncTime = now;
      macNetSend(MN_PARTY, peerNodeId, 0, 0);
      forceMood(MOOD_MUSIC);
    } else {
      if (savedVolume > 0 && !cachedNightAudio) startJukeboxSync2x(-1);
      else                                      startLaserDuelAsInitiator();
    }
  }

  // 5. Esegue eventuale azione social differita (dialogo, sbadiglio, domino, Morra, Dadi, Scimmieggia)
  if (pendingSocialAction != 0 && (long)(now - pendingSocialTime) >= 0) {
    uint8_t act = pendingSocialAction;
    int16_t a1 = pendingSocialArg1;
    int16_t a2 = pendingSocialArg2;
    pendingSocialAction = 0;

    if (oledIsOff || holdStage > 0 || alarmRinging || currentMood == MOOD_HOLIDAY || jukeboxPlaying || isHolidayJingleActive() ||
        isAnyInteractiveGameMood(currentMood) || currentMood == MOOD_EIGHTBALL || currentMood == MOOD_THEREMIN) return;

    if (act == 1) {
      // Risposta vocale al saluto dell'amico!
      macNetSend(MN_CHIRP_REPLY, (uint16_t)a1, 0, 0);
      petHappiness = min(100, petHappiness + 5);
      forceMood((random(2) == 0) ? MOOD_LOVE : MOOD_WINK);
    } else if (act == 2) {
      // Sbadiglio contagioso!
      if (currentMood == MOOD_IDLE || currentMood == MOOD_LOOK) forceMood(MOOD_YAWN);
    } else if (act == 3) {
      // Effetto Domino dallo schianto dell'amico!
      if (currentMood != MOOD_SLAM) {
        if (random(2) == 0) triggerEyeSlam((int8_t)a1, 5.5f);
        else                forceMood(MOOD_SURPRISED);
      }
    } else if (act == 4 && rpsBattleActive && rpsPeerChoice >= 0) {
      // Esito Sfida Morra Cinese! (0=Sasso, 1=Carta, 2=Forbice)
      rpsBattleActive = false;
      rpsOutcomeScheduled = false;
      if (rpsChoice == rpsPeerChoice) {
        forceMood(MOOD_SURPRISED); // Pareggio!
      } else if ((rpsChoice == 0 && rpsPeerChoice == 2) ||
                 (rpsChoice == 1 && rpsPeerChoice == 0) ||
                 (rpsChoice == 2 && rpsPeerChoice == 1)) {
        petHappiness = min(100, petHappiness + 10);
        forceMood(MOOD_OVERJOYED); // Vittoria!
      } else {
        forceMood((random(2) == 0) ? MOOD_ANGRY : MOOD_SAD_MAC); // Sconfitta!
      }
      rpsPeerChoice = -1;
    } else if (act == 5 && diceBattleActive && dicePeerValue > 0) {
      // Esito Sfida Dadi 2x!
      diceBattleActive = false;
      diceOutcomeScheduled = false;
      if ((int8_t)diceValue == dicePeerValue) {
        forceMood(MOOD_SURPRISED); // Pareggio!
      } else if ((int8_t)diceValue > dicePeerValue) {
        petHappiness = min(100, petHappiness + 10);
        forceMood(MOOD_OVERJOYED); // Vittoria!
      } else {
        forceMood((random(2) == 0) ? MOOD_ANGRY : MOOD_SAD_MAC); // Sconfitta!
      }
      dicePeerValue = -1;
    } else if (act == 6) {
      // Scimmieggia (Follower): imita esattamente la faccina fatta dall'amico!
      if (a1 >= 0 && a1 < (int16_t)MOOD_ALARM) {
        forceMood((Mood)a1);
        stateDuration = 2200;
      }
      if (a2 >= 3) {
        pendingSocialAction = 8;
        pendingSocialTime = now + 2250;
      }
    } else if (act == 7) {
      // Scimmieggia (Leader): lancia il round successivo (2 o 3)!
      uint8_t nextRound = (uint8_t)a2;
      uint8_t nextFace = pickCopycatMood((uint8_t)a1);
      forceMood((Mood)nextFace);
      stateDuration = 2400;
      if (isSocialPeerReady()) {
        macNetSend(MN_COPYCAT, peerNodeId, (int16_t)nextFace, (int16_t)nextRound);
      }
      if (nextRound < 3) {
        pendingSocialAction = 7;
        pendingSocialTime = now + 2550;
        pendingSocialArg1 = (int16_t)nextFace;
        pendingSocialArg2 = (int16_t)(nextRound + 1);
      } else {
        pendingSocialAction = 8;
        pendingSocialTime = now + 2600;
      }
    } else if (act == 8) {
      // Risata finale sincronizzata dopo Scimmieggia!
      petHappiness = min(100, petHappiness + 8);
      forceMood(MOOD_HAPPY);
      triggerSound(SND_GIGGLE, 750);
    }
  }
}

// =========================================================================
// BLUETOOTH BLE IPHONE NATIVO — APPLE ANCS + AMS MUSICA + AZIONI + PRESENZA
// =========================================================================
static const char* ANCS_SVC_UUID_STR = "7905F431-B5CE-4E99-A40F-4B1E122D00D0";
static const char* ANCS_NS_UUID_STR  = "9FBF120D-6301-42D9-8C58-25E699A21DBD";
static const char* ANCS_CP_UUID_STR  = "69D1D8F3-45E1-49A8-9821-9BBDFDAAD9D9";
static const char* ANCS_DS_UUID_STR  = "22EAC6E9-24D6-4BB5-BE44-B36ACE7C7BFB";

static const char* AMS_SVC_UUID_STR  = "89D3502B-0F36-433A-8EF4-C502AD55F8DC";
static const char* AMS_RC_UUID_STR   = "9B3C81D8-57B1-4A8A-B8DF-0E56F7CA51C2";
static const char* AMS_EU_UUID_STR   = "2F7CABCE-808D-411F-9A0C-BB92BA96C102";

#define BLE_NOTIFY_Q_SIZE 4
static BleNotifyItem bleNotifyQ[BLE_NOTIFY_Q_SIZE];
static volatile uint8_t bleNotifyHead = 0;
static volatile uint8_t bleNotifyTail = 0;
static portMUX_TYPE bleNotifyMux = portMUX_INITIALIZER_UNLOCKED;

struct AncsUidEvent {
  uint32_t uid;
  uint8_t catId;
  uint8_t flags;
};
#define ANCS_UID_Q_SIZE 6
static AncsUidEvent ancsUidQ[ANCS_UID_Q_SIZE];
static volatile uint8_t ancsUidHead = 0;
static volatile uint8_t ancsUidTail = 0;

static TaskHandle_t ancsTaskHandle = nullptr;
static BLEServer *pBleServer = nullptr;
static BLECharacteristic *pNusTxChar = nullptr;

// UUID Nordic UART Service (NUS) per supporto nativo Android (MacroDroid, Tasker, Chronos, Web Bluetooth)
static const char* NUS_SVC_UUID_STR = "6E400001-B5A3-F393-E0A9-E50E24DCCA9E";
static const char* NUS_RX_UUID_STR  = "6E400002-B5A3-F393-E0A9-E50E24DCCA9E";
static const char* NUS_TX_UUID_STR  = "6E400003-B5A3-F393-E0A9-E50E24DCCA9E";

// Buffer di riassemblaggio risposte Data Source ANCS (multi-pacchetto TLV)
static uint8_t ancsRxBuf[256];
static volatile uint16_t ancsRxLen = 0;
static volatile bool ancsWaitingData = false;
static volatile uint32_t ancsExpectUid = 0;
static volatile uint8_t ancsExpectCat = 0;
static volatile uint8_t ancsExpectFlags = 0;
static volatile unsigned long ancsReqStartMs = 0;
static volatile bool ancsAuthPending = false;
static volatile bool ancsDisconnPending = false;

static void ancsUnreadAdd(uint32_t uid) {
  if (uid == 0) return;
  portENTER_CRITICAL(&bleNotifyMux);
  for (uint8_t i = 0; i < ancsUnreadCount; i++) {
    if (ancsUnreadUids[i] == uid) {
      portEXIT_CRITICAL(&bleNotifyMux);
      return;
    }
  }
  if (ancsUnreadCount < ANCS_UNREAD_MAX) {
    ancsUnreadUids[ancsUnreadCount++] = uid;
  } else {
    memmove(&ancsUnreadUids[0], &ancsUnreadUids[1], (ANCS_UNREAD_MAX - 1) * sizeof(uint32_t));
    ancsUnreadUids[ANCS_UNREAD_MAX - 1] = uid;
  }
  portEXIT_CRITICAL(&bleNotifyMux);
}

void ancsUnreadRemove(uint32_t uid) {
  if (uid == 0) return;
  portENTER_CRITICAL(&bleNotifyMux);
  for (uint8_t i = 0; i < ancsUnreadCount; i++) {
    if (ancsUnreadUids[i] == uid) {
      for (uint8_t j = i; j + 1 < ancsUnreadCount; j++) {
        ancsUnreadUids[j] = ancsUnreadUids[j + 1];
      }
      ancsUnreadCount--;
      break;
    }
  }
  portEXIT_CRITICAL(&bleNotifyMux);
}

static void enqueueBleNotify(uint8_t icon, const char *title, const char *msg, unsigned long durMs,
                             uint32_t uid = 0, uint8_t flags = 0, uint8_t catId = 0) {
  if (icon == NICON_MAIL || catId == 6) return; // Filtro Email disattivate a video
  portENTER_CRITICAL(&bleNotifyMux);
  uint8_t nextH = (bleNotifyHead + 1) % BLE_NOTIFY_Q_SIZE;
  if (nextH == bleNotifyTail) {
    bleNotifyTail = (bleNotifyTail + 1) % BLE_NOTIFY_Q_SIZE;
  }
  BleNotifyItem &it = bleNotifyQ[bleNotifyHead];
  it.icon = icon;
  it.uid = uid;
  it.flags = flags;
  it.catId = catId;
  strncpy(it.title, title ? title : "IPHONE", sizeof(it.title) - 1);
  it.title[sizeof(it.title) - 1] = '\0';
  strncpy(it.msg, msg ? msg : "", sizeof(it.msg) - 1);
  it.msg[sizeof(it.msg) - 1] = '\0';
  it.durMs = durMs;
  bleNotifyHead = nextH;
  portEXIT_CRITICAL(&bleNotifyMux);
}

static void enqueueAncsUid(uint32_t uid, uint8_t catId, uint8_t flags) {
  portENTER_CRITICAL(&bleNotifyMux);
  uint8_t nextH = (ancsUidHead + 1) % ANCS_UID_Q_SIZE;
  if (nextH != ancsUidTail) {
    ancsUidQ[ancsUidHead].uid = uid;
    ancsUidQ[ancsUidHead].catId = catId;
    ancsUidQ[ancsUidHead].flags = flags;
    ancsUidHead = nextH;
  }
  portEXIT_CRITICAL(&bleNotifyMux);
  if (ancsTaskHandle) xTaskNotifyGive(ancsTaskHandle);
}

static bool dequeueAncsUid(uint32_t &outUid, uint8_t &outCat, uint8_t &outFlags) {
  bool ok = false;
  portENTER_CRITICAL(&bleNotifyMux);
  if (ancsUidHead != ancsUidTail) {
    outUid = ancsUidQ[ancsUidTail].uid;
    outCat = ancsUidQ[ancsUidTail].catId;
    outFlags = ancsUidQ[ancsUidTail].flags;
    ancsUidTail = (ancsUidTail + 1) % ANCS_UID_Q_SIZE;
    ok = true;
  }
  portEXIT_CRITICAL(&bleNotifyMux);
  return ok;
}

void sendAncsNotificationAction(uint32_t uid, uint8_t actionId) {
  if (!bleAncsReady || uid == 0) return;
  portENTER_CRITICAL(&bleNotifyMux);
  ancsPendingActUid = uid;
  ancsPendingActId = actionId; // 0 = Positive (Rispondi), 1 = Negative (Rifiuta / Cancella)
  portEXIT_CRITICAL(&bleNotifyMux);
  if (ancsTaskHandle) xTaskNotifyGive(ancsTaskHandle);
}

void sendAndroidBleTx(const char *msg) {
  if (!bleAndroidMode || !bleIphoneConnected || !pNusTxChar || !msg) return;
  pNusTxChar->setValue((uint8_t *)msg, strlen(msg));
  pNusTxChar->notify();
}

static void sendChronosRaw(const uint8_t *buf, size_t len) {
  if (!bleIphoneConnected || !pNusTxChar || !buf || len == 0) return;
  pNusTxChar->setValue((uint8_t *)buf, len);
  pNusTxChar->notify();
}

static void sendChronosInfo() {
  // Handshake ChronosESP32 v1.9.1 così l'app Chronos su Android sincronizza notifiche, chiamate, ora e musica!
  static const uint8_t infoCmd[20] = {
    0xAB, 0x00, 0x11, 0xFF, 0x92, 0xC0, 0x01, 0x5B, 0x00, 0xFB,
    0x1E, 0x40, 0xC0, 0x0E, 0x32, 0x28, 0x00, 0xE2, 0x00, 0x80
  };
  sendChronosRaw(infoCmd, sizeof(infoCmd));
}

void sendAmsRemoteCommand(uint8_t cmdId) {
  if (bleAmsReady) {
    portENTER_CRITICAL(&bleNotifyMux);
    amsPendingCmd = cmdId; // 0x02 = Toggle Play/Pause, 0x03 = Next, 0x04 = Prev
    portEXIT_CRITICAL(&bleNotifyMux);
    if (ancsTaskHandle) xTaskNotifyGive(ancsTaskHandle);
  } else if (bleChronosMode && bleIphoneConnected) {
    // Controlli musica nativi Chronos Android (MUSIC_TOGGLE=0x9900, NEXT=0x9D03, PREV=0x9D02)
    uint16_t ctrl = (cmdId == 0x03) ? 0x9D03 : ((cmdId == 0x04) ? 0x9D02 : 0x9900);
    uint8_t musicCmd[7] = {0xAB, 0x00, 0x04, 0xFF, (uint8_t)(ctrl >> 8), 0x80, (uint8_t)(ctrl & 0xFF)};
    sendChronosRaw(musicCmd, sizeof(musicCmd));
  } else if (bleAndroidMode && bleIphoneConnected) {
    if (cmdId == 0x02)      sendAndroidBleTx("ACT|PLAY_PAUSE");
    else if (cmdId == 0x03) sendAndroidBleTx("ACT|NEXT");
    else if (cmdId == 0x04) sendAndroidBleTx("ACT|PREV");
  }
}

static uint8_t ancsCatToIcon(uint8_t catId) {
  switch (catId) {
    case 1: return NICON_CALL; // Incoming Call
    case 2: return NICON_CALL; // Missed Call
    case 4: return NICON_MSG;  // Social (WhatsApp, SMS, Telegram, iMessage)
    case 5: return NICON_CAL;  // Schedule / Calendar
    case 6: return NICON_MAIL; // Email
    default: return NICON_BELL;
  }
}

static const char* ancsCatDefaultTitle(uint8_t catId) {
  switch (catId) {
    case 1: return "CHIAMATA!";
    case 2: return "PERSA";
    case 4: return "MESSAGGIO";
    case 5: return "CALENDARIO";
    case 6: return "EMAIL";
    default: return "IPHONE";
  }
}

static bool isEmailAppId(const char *appId) {
  if (!appId || appId[0] == '\0') return false;
  String a(appId);
  a.toLowerCase();
  return (a.indexOf("mail") >= 0 || a.indexOf("outlook") >= 0 ||
          a.indexOf("inbox") >= 0 || a.indexOf("thunderbird") >= 0 ||
          a.indexOf("aerogram") >= 0 || a.indexOf("postbox") >= 0 ||
          a.indexOf("edison") >= 0);
}

static bool isSmsOrWhatsappAppId(const char *appId) {
  if (!appId || appId[0] == '\0') return false;
  String a(appId);
  a.toLowerCase();
  return (a.indexOf("mobilesms") >= 0 || a.indexOf("whatsapp") >= 0 ||
          a.indexOf(".sms") >= 0 || a.indexOf(".mms") >= 0);
}

static void ancsDispatchParsed(uint32_t uid, uint8_t catId, uint8_t flags, const char *appId, const char *title, const char *msg) {
  // Modalità "Solo SMS & WhatsApp" (attiva di default!): filtra TUTTE le altre app e il badge non lette!
  if (bleOnlySmsWa) {
    if (!isSmsOrWhatsappAppId(appId)) {
      ancsUnreadRemove(uid);
      Serial.printf("ANCS SKIP (solo SMS/WA): app=%s cat=%u\n", appId ? appId : "", catId);
      return;
    }
    ancsUnreadAdd(uid);
    const char *useTitle = (title && title[0] != '\0') ? title : "MESSAGGIO";
    const char *useMsg   = (msg && msg[0] != '\0') ? msg : useTitle;
    enqueueBleNotify(NICON_MSG, useTitle, useMsg, 0UL, uid, flags, 4);
    return;
  }

  // Modalità completa (se disattivata da Dashboard): filtra comunque le Email
  if (catId == 6 || isEmailAppId(appId)) {
    ancsUnreadRemove(uid);
    return;
  }
  uint8_t icon = ancsCatToIcon(catId);
  bool isAlarm = (appId && strstr(appId, "mobiletimer") != nullptr);
  if (isAlarm) {
    icon = NICON_ALARM;
  }
  const char *useTitle = (title && title[0] != '\0') ? title : (isAlarm ? "TIMER!" : ancsCatDefaultTitle(catId));
  const char *useMsg = (msg && msg[0] != '\0') ? msg : (catId == 1 ? "IN ARRIVO..." : (isAlarm ? "SVEGLIA / TIMER!" : useTitle));
  unsigned long dur = (catId == 1 || isAlarm) ? 11000UL : 0UL;
  enqueueBleNotify(icon, useTitle, useMsg, dur, uid, flags, catId);
}

static void ancsHandleNotificationSource(const uint8_t *pData, size_t len) {
  if (!pData || len < 8) return;
  uint8_t eventId = pData[0];    // 0=Added, 1=Modified, 2=Removed
  uint8_t eventFlags = pData[1]; // bit 2=PreExisting, bit 3=PositiveAction, bit 4=NegativeAction
  uint8_t catId = pData[2];
  uint32_t uid = (uint32_t)pData[4] | ((uint32_t)pData[5] << 8) |
                 ((uint32_t)pData[6] << 16) | ((uint32_t)pData[7] << 24);

  if (eventId == 2) {
    // Notifica letta/chiusa su iPhone: rimuove il badge non lette e chiude eventuale chiamata/banner attivo!
    ancsUnreadRemove(uid);
    if (notifyAncsUid != 0 && notifyAncsUid == uid) {
      bleDismissCurrentNotify = true;
    }
    return;
  }
  if (eventId != 0) return;          // Solo nuove notifiche
  if (eventFlags & 0x04) return;     // Ignora notifiche vecchie già presenti su iPhone
  if (catId == 6) return;            // Ignora sempre le notifiche Email (categoria ANCS 6)
  if (bleOnlySmsWa && catId != 4 && catId != 0) return; // Solo SMS/WhatsApp (cat 4 Social, più 0 come fallback -> verificato su AppID!)

  if (!bleOnlySmsWa && (catId == 2 || catId == 4)) {
    ancsUnreadAdd(uid);
  }
  bleAncsRxCount++;
  Serial.printf("ANCS NS: new uid=%lu cat=%u flags=0x%02X\n", (unsigned long)uid, catId, eventFlags);
  enqueueAncsUid(uid, catId, eventFlags);
}

static void ancsTryParseDataBuffer(bool forceFlush) {
  if (!ancsWaitingData) return;
  uint16_t n = ancsRxLen;
  if (n < 5) {
    if (forceFlush) {
      uint32_t u = ancsExpectUid;
      uint8_t c = ancsExpectCat;
      uint8_t f = ancsExpectFlags;
      ancsWaitingData = false;
      if (c == 1) ancsDispatchParsed(u, 1, f, "", "CHIAMATA!", "IN ARRIVO...");
    }
    return;
  }
  if (ancsRxBuf[0] != 0x00) {
    if (forceFlush) ancsWaitingData = false;
    return;
  }
  uint32_t respUid = (uint32_t)ancsRxBuf[1] | ((uint32_t)ancsRxBuf[2] << 8) |
                     ((uint32_t)ancsRxBuf[3] << 16) | ((uint32_t)ancsRxBuf[4] << 24);
  if (respUid != ancsExpectUid) {
    if (forceFlush) ancsWaitingData = false;
    return;
  }

  char appBuf[44] = "";
  char titleBuf[28] = "";
  char msgBuf[68] = "";
  bool gotTitle = false;
  bool gotMsg = false;
  uint16_t pos = 5;

  while (pos + 3 <= n) {
    uint8_t attrId = ancsRxBuf[pos];
    uint16_t attrLen = (uint16_t)ancsRxBuf[pos + 1] | ((uint16_t)ancsRxBuf[pos + 2] << 8);
    pos += 3;
    if (pos + attrLen > n) {
      if (!forceFlush) return;
      attrLen = n - pos;
    }
    if (attrId == 0) {
      uint16_t cp = min<uint16_t>(attrLen, sizeof(appBuf) - 1);
      memcpy(appBuf, ancsRxBuf + pos, cp);
      appBuf[cp] = '\0';
    } else if (attrId == 1) {
      uint16_t cp = min<uint16_t>(attrLen, sizeof(titleBuf) - 1);
      memcpy(titleBuf, ancsRxBuf + pos, cp);
      titleBuf[cp] = '\0';
      gotTitle = true;
    } else if (attrId == 3) {
      uint16_t cp = min<uint16_t>(attrLen, sizeof(msgBuf) - 1);
      memcpy(msgBuf, ancsRxBuf + pos, cp);
      msgBuf[cp] = '\0';
      gotMsg = true;
    }
    pos += attrLen;
  }

  if ((gotTitle && gotMsg) || forceFlush) {
    uint32_t u = ancsExpectUid;
    uint8_t cat = ancsExpectCat;
    uint8_t flg = ancsExpectFlags;
    ancsWaitingData = false;
    ancsRxLen = 0;
    if (gotTitle || gotMsg || cat == 1) {
      ancsDispatchParsed(u, cat, flg, appBuf, titleBuf, msgBuf);
    }
  }
}

static void ancsHandleDataSource(const uint8_t *pData, size_t len) {
  if (!pData || len == 0 || !ancsWaitingData) return;
  uint16_t space = sizeof(ancsRxBuf) - ancsRxLen;
  uint16_t cp = (len < space) ? (uint16_t)len : space;
  if (cp > 0) {
    memcpy(ancsRxBuf + ancsRxLen, pData, cp);
    ancsRxLen += cp;
  }
  ancsTryParseDataBuffer(false);
  if (!ancsWaitingData && ancsTaskHandle) {
    xTaskNotifyGive(ancsTaskHandle);
  }
}

// --- Parser Apple Media Service (AMS: PlaybackInfo + Artist + Title) ---
static void amsHandleEntityUpdate(const uint8_t *pData, size_t len) {
  if (!pData || len < 3) return;
  uint8_t entityId = pData[0]; // 0=Player, 1=Queue, 2=Track
  uint8_t attrId   = pData[1];
  const char *val  = (const char *)(pData + 3);
  size_t valLen    = len - 3;

  if (entityId == 0 && attrId == 1 && valLen >= 1) {
    // PlaybackInfo: "<state>,<rate>,<elapsed>" -> '1' = Playing, '0' = Paused
    bool nowPlaying = (val[0] == '1');
    bool wasPlaying = amsPlaying;
    amsPlaying = nowPlaying;
    if (nowPlaying && !wasPlaying) {
      amsTrackUpdated = true;
    }
    Serial.printf("AMS: playback=%s\n", nowPlaying ? "PLAYING" : "PAUSED");
  } else if (entityId == 2 && attrId == 0) {
    // Track Artist
    portENTER_CRITICAL(&bleNotifyMux);
    size_t cp = min<size_t>(valLen, sizeof(amsArtist) - 1);
    memcpy(amsArtist, val, cp);
    amsArtist[cp] = '\0';
    portEXIT_CRITICAL(&bleNotifyMux);
    if (amsPlaying) amsTrackUpdated = true;
  } else if (entityId == 2 && attrId == 2) {
    // Track Title
    bool changed = false;
    portENTER_CRITICAL(&bleNotifyMux);
    size_t cp = min<size_t>(valLen, sizeof(amsTitle) - 1);
    char tmp[48];
    memcpy(tmp, val, cp);
    tmp[cp] = '\0';
    if (strcmp(amsTitle, tmp) != 0) {
      strcpy(amsTitle, tmp);
      changed = true;
    }
    portEXIT_CRITICAL(&bleNotifyMux);
    if (changed && amsPlaying) amsTrackUpdated = true;
  }
}

#if defined(CONFIG_BLUEDROID_ENABLED)
static esp_bd_addr_t ancsPeerAddr;
static esp_ble_addr_type_t ancsPeerAddrType = BLE_ADDR_TYPE_RANDOM;
static BLEClient *pAncsClient = nullptr;
static BLERemoteCharacteristic *pAncsCpChar = nullptr;
static BLERemoteCharacteristic *pAmsRcChar = nullptr;

class MacBleServerCallbacks : public BLEServerCallbacks {
  void onConnect(BLEServer *pServer, esp_ble_gatts_cb_param_t *param) override {
    bleIphoneConnected = true;
    bleEverConnected = true;
    bleDisconnectedAt = 0;
    bleWakeFromReconnect = true;
    memcpy(ancsPeerAddr, param->connect.remote_bda, sizeof(esp_bd_addr_t));
    esp_ble_set_encryption(param->connect.remote_bda, ESP_BLE_SEC_ENCRYPT_NO_MITM);
    Serial.println(F("BLE: iPhone connesso, avvio sicurezza/pairing..."));
  }
  void onDisconnect(BLEServer *pServer) override {
    bleIphoneConnected = false;
    bleAncsReady = false;
    bleAmsReady = false;
    bleAndroidMode = false;
    bleChronosMode = false;
    amsPlaying = false;
    ancsWaitingData = false;
    bleDisconnectedAt = millis();
    ancsDisconnPending = true;
    if (ancsTaskHandle) xTaskNotifyGive(ancsTaskHandle);
    Serial.println(F("BLE: Telefono disconnesso, riprendo advertising."));
  }
};

class MacBleSecurityCallbacks : public BLESecurityCallbacks {
  uint32_t onPassKeyRequest() override { return 123456; }
  void onPassKeyNotify(uint32_t pass_key) override {}
  bool onConfirmPIN(uint32_t pin) override { return true; }
  bool onSecurityRequest() override { return true; }
  void onAuthenticationComplete(esp_ble_auth_cmpl_t desc) override {
    if (desc.success) {
      memcpy(ancsPeerAddr, desc.bd_addr, sizeof(esp_bd_addr_t));
      ancsPeerAddrType = desc.addr_type;
      bleIphoneConnected = true;
      bleEverConnected = true;
      bleDisconnectedAt = 0;
      ancsAuthPending = true;
      if (ancsTaskHandle) xTaskNotifyGive(ancsTaskHandle);
      Serial.println(F("BLE: Pairing/Crittografia iPhone OK!"));
    } else {
      Serial.printf("BLE: Autenticazione fallita (reason=0x%X)\n", desc.fail_reason);
    }
  }
};

static void ancsCleanupClient() {
  pAncsCpChar = nullptr;
  pAmsRcChar = nullptr;
  bleAncsReady = false;
  bleAmsReady = false;
  amsPlaying = false;
  if (pAncsClient != nullptr) {
    if (pAncsClient->isConnected()) pAncsClient->disconnect();
    delete pAncsClient;
    pAncsClient = nullptr;
  }
}

static bool ancsConnectAndSubscribe() {
  ancsCleanupClient();
  vTaskDelay(pdMS_TO_TICKS(350));
  if (!bleIphoneConnected) return false;

  pAncsClient = BLEDevice::createClient();
  if (!pAncsClient) return false;

  BLEAddress addr(ancsPeerAddr, ancsPeerAddrType);
  if (!pAncsClient->connect(addr, ancsPeerAddrType, 5000)) {
    Serial.println(F("ANCS: connect GATT client fallita."));
    ancsCleanupClient();
    return false;
  }
  pAncsClient->setMTU(247);
  BLERemoteService *pSvc = pAncsClient->getService(BLEUUID(ANCS_SVC_UUID_STR));
  if (!pSvc) {
    Serial.println(F("ANCS: servizio Apple ANCS non trovato (permesso notifiche?)."));
    ancsCleanupClient();
    return false;
  }
  BLERemoteCharacteristic *pDs = pSvc->getCharacteristic(BLEUUID(ANCS_DS_UUID_STR));
  BLERemoteCharacteristic *pNs = pSvc->getCharacteristic(BLEUUID(ANCS_NS_UUID_STR));
  pAncsCpChar = pSvc->getCharacteristic(BLEUUID(ANCS_CP_UUID_STR));
  if (!pDs || !pNs || !pAncsCpChar) {
    Serial.println(F("ANCS: caratteristiche mancanti."));
    ancsCleanupClient();
    return false;
  }

  pDs->registerForNotify([](BLERemoteCharacteristic *, uint8_t *data, size_t len, bool) {
    ancsHandleDataSource(data, len);
  }, true, true);
  vTaskDelay(pdMS_TO_TICKS(120));
  pNs->registerForNotify([](BLERemoteCharacteristic *, uint8_t *data, size_t len, bool) {
    ancsHandleNotificationSource(data, len);
  }, true, true);

  bleAncsReady = true;
  Serial.println(F("OK: Apple ANCS attivo!"));

  // Scoperta opzionale Apple Media Service (AMS) per DJ Mode & controllo musica
  BLERemoteService *pAms = pAncsClient->getService(BLEUUID(AMS_SVC_UUID_STR));
  if (pAms) {
    pAmsRcChar = pAms->getCharacteristic(BLEUUID(AMS_RC_UUID_STR));
    BLERemoteCharacteristic *pEu = pAms->getCharacteristic(BLEUUID(AMS_EU_UUID_STR));
    if (pAmsRcChar && pEu) {
      pEu->registerForNotify([](BLERemoteCharacteristic *, uint8_t *data, size_t len, bool) {
        amsHandleEntityUpdate(data, len);
      }, true, true);
      vTaskDelay(pdMS_TO_TICKS(80));
      uint8_t subPlayer[2] = {0x00, 0x01};
      uint8_t subTrack[3]  = {0x02, 0x00, 0x02};
      pEu->writeValue(subPlayer, sizeof(subPlayer), true);
      vTaskDelay(pdMS_TO_TICKS(60));
      pEu->writeValue(subTrack, sizeof(subTrack), true);
      bleAmsReady = true;
      Serial.println(F("OK: Apple Media Service (AMS) attivo!"));
    }
  }
  return true;
}

static void ancsWriteControlPoint(const uint8_t *cmd, size_t len) {
  if (pAncsCpChar && bleAncsReady) {
    pAncsCpChar->writeValue((uint8_t *)cmd, len, true);
  }
}

static void amsWriteRemoteCmd(uint8_t cmdId) {
  if (pAmsRcChar && bleAmsReady) {
    pAmsRcChar->writeValue(&cmdId, 1, true);
  }
}

#elif defined(CONFIG_NIMBLE_ENABLED)
static volatile uint16_t ancsConnHandle = BLE_HS_CONN_HANDLE_NONE;
static volatile uint16_t ancsSvcStart = 0, ancsSvcEnd = 0;
static volatile uint16_t ancsNsValH = 0, ancsNsCccdH = 0;
static volatile uint16_t ancsDsValH = 0, ancsDsCccdH = 0;
static volatile uint16_t ancsCpValH = 0;
static volatile uint16_t amsSvcStart = 0, amsSvcEnd = 0;
static volatile uint16_t amsRcValH = 0, amsEuValH = 0, amsEuCccdH = 0;
static volatile int ancsDiscStepDone = 0;
static volatile int ancsLastWriteStatus = 0;
static struct ble_gap_event_listener ancsGapListener;

static const ble_uuid128_t ANCS_SVC_UUID128 = BLE_UUID128_INIT(
  0xD0, 0x00, 0x2D, 0x12, 0x1E, 0x4B, 0x0F, 0xA4, 0x99, 0x4E, 0xCE, 0xB5, 0x31, 0xF4, 0x05, 0x79
);
static const ble_uuid128_t ANCS_NS_UUID128 = BLE_UUID128_INIT(
  0xBD, 0x1D, 0xA2, 0x99, 0xE6, 0x25, 0x58, 0x8C, 0xD9, 0x42, 0x01, 0x63, 0x0D, 0x12, 0xBF, 0x9F
);
static const ble_uuid128_t ANCS_CP_UUID128 = BLE_UUID128_INIT(
  0xD9, 0xD9, 0xAA, 0xFD, 0xBD, 0x9B, 0x21, 0x98, 0xA8, 0x49, 0xE1, 0x45, 0xF3, 0xD8, 0xD1, 0x69
);
static const ble_uuid128_t ANCS_DS_UUID128 = BLE_UUID128_INIT(
  0xFB, 0x7B, 0x7C, 0xCE, 0x6A, 0xB3, 0x44, 0xBE, 0xB5, 0x4B, 0xD6, 0x24, 0xE9, 0xC6, 0xEA, 0x22
);

// Apple Media Service (AMS) 128-bit UUIDs (little-endian)
static const ble_uuid128_t AMS_SVC_UUID128 = BLE_UUID128_INIT(
  0xDC, 0xF8, 0x55, 0xAD, 0x02, 0xC5, 0xF4, 0x8E, 0x3A, 0x43, 0x36, 0x0F, 0x2B, 0x50, 0xD3, 0x89
);
static const ble_uuid128_t AMS_RC_UUID128 = BLE_UUID128_INIT(
  0xC2, 0x51, 0xCA, 0xF7, 0x56, 0x0E, 0xDF, 0xB8, 0x8A, 0x4A, 0xB1, 0x57, 0xD8, 0x81, 0x3C, 0x9B
);
static const ble_uuid128_t AMS_EU_UUID128 = BLE_UUID128_INIT(
  0x02, 0xC1, 0x96, 0xBA, 0x92, 0xBB, 0x0C, 0x9A, 0x1F, 0x41, 0x8D, 0x80, 0xCE, 0xAB, 0x7C, 0x2F
);

static int ancsNimbleGapListenerCb(struct ble_gap_event *event, void *arg) {
  if (event->type == BLE_GAP_EVENT_NOTIFY_RX && event->notify_rx.conn_handle == ancsConnHandle) {
    uint16_t attrH = event->notify_rx.attr_handle;
    uint8_t tmp[192];
    uint16_t outLen = 0;
    uint16_t pktLen = OS_MBUF_PKTLEN(event->notify_rx.om);
    if (pktLen > sizeof(tmp)) pktLen = sizeof(tmp);
    if (ble_hs_mbuf_to_flat(event->notify_rx.om, tmp, pktLen, &outLen) == 0 && outLen > 0) {
      if (attrH == ancsNsValH)      ancsHandleNotificationSource(tmp, outLen);
      else if (attrH == ancsDsValH) ancsHandleDataSource(tmp, outLen);
      else if (attrH == amsEuValH)  amsHandleEntityUpdate(tmp, outLen);
    }
  }
  return 0;
}

static int ancsNimbleSvcCb(uint16_t conn_handle, const struct ble_gatt_error *error,
                           const struct ble_gatt_svc *service, void *arg) {
  if (error->status == 0 && service != nullptr) {
    if (arg == (void *)1) {
      amsSvcStart = service->start_handle;
      amsSvcEnd   = service->end_handle;
    } else {
      ancsSvcStart = service->start_handle;
      ancsSvcEnd   = service->end_handle;
    }
  } else {
    ancsDiscStepDone = 1;
    if (ancsTaskHandle) xTaskNotifyGive(ancsTaskHandle);
  }
  return 0;
}

static int ancsNimbleChrCb(uint16_t conn_handle, const struct ble_gatt_error *error,
                           const struct ble_gatt_chr *chr, void *arg) {
  if (error->status == 0 && chr != nullptr) {
    if (arg == (void *)1) {
      if (ble_uuid_cmp(&chr->uuid.u, &AMS_RC_UUID128.u) == 0)      amsRcValH = chr->val_handle;
      else if (ble_uuid_cmp(&chr->uuid.u, &AMS_EU_UUID128.u) == 0) amsEuValH = chr->val_handle;
    } else {
      if (ble_uuid_cmp(&chr->uuid.u, &ANCS_NS_UUID128.u) == 0)      ancsNsValH = chr->val_handle;
      else if (ble_uuid_cmp(&chr->uuid.u, &ANCS_DS_UUID128.u) == 0) ancsDsValH = chr->val_handle;
      else if (ble_uuid_cmp(&chr->uuid.u, &ANCS_CP_UUID128.u) == 0) ancsCpValH = chr->val_handle;
    }
  } else {
    ancsDiscStepDone = 1;
    if (ancsTaskHandle) xTaskNotifyGive(ancsTaskHandle);
  }
  return 0;
}

static int ancsNimbleDscCb(uint16_t conn_handle, const struct ble_gatt_error *error,
                           uint16_t chr_val_handle, const struct ble_gatt_dsc *dsc, void *arg) {
  if (error->status == 0 && dsc != nullptr) {
    if (dsc->uuid.u.type == BLE_UUID_TYPE_16 && dsc->uuid.u16.value == 0x2902) {
      uint16_t *target = (uint16_t *)arg;
      if (target && *target == 0) *target = dsc->handle;
    }
  } else {
    ancsDiscStepDone = 1;
    if (ancsTaskHandle) xTaskNotifyGive(ancsTaskHandle);
  }
  return 0;
}

static int ancsNimbleWriteCb(uint16_t conn_handle, const struct ble_gatt_error *error,
                             struct ble_gatt_attr *attr, void *arg) {
  ancsLastWriteStatus = error ? error->status : 0;
  ancsDiscStepDone = 1;
  if (ancsTaskHandle) xTaskNotifyGive(ancsTaskHandle);
  return 0;
}

static int ancsNimbleCpWriteCb(uint16_t conn_handle, const struct ble_gatt_error *error,
                               struct ble_gatt_attr *attr, void *arg) {
  if (error && error->status != 0) {
    Serial.printf("ANCS/AMS write err=%d\n", error->status);
  }
  return 0;
}

static bool ancsNimbleWaitStep(uint32_t timeoutMs) {
  unsigned long t0 = millis();
  while (!ancsDiscStepDone && (millis() - t0 < timeoutMs)) {
    ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(50));
  }
  return ancsDiscStepDone != 0;
}

class MacBleServerCallbacks : public BLEServerCallbacks {
  void onConnect(BLEServer *pServer, ble_gap_conn_desc *desc) override {
    bleIphoneConnected = true;
    bleEverConnected = true;
    bleDisconnectedAt = 0;
    bleWakeFromReconnect = true;
    ancsConnHandle = desc->conn_handle;
    ble_gap_security_initiate(desc->conn_handle);
    Serial.println(F("BLE (NimBLE): iPhone connesso, avvio pairing/crittografia..."));
  }
  void onDisconnect(BLEServer *pServer, ble_gap_conn_desc *desc) override {
    bleIphoneConnected = false;
    bleAncsReady = false;
    bleAmsReady = false;
    bleAndroidMode = false;
    bleChronosMode = false;
    amsPlaying = false;
    ancsWaitingData = false;
    bleDisconnectedAt = millis();
    ancsConnHandle = BLE_HS_CONN_HANDLE_NONE;
    ancsDisconnPending = true;
    if (ancsTaskHandle) xTaskNotifyGive(ancsTaskHandle);
    Serial.println(F("BLE (NimBLE): Telefono disconnesso, riprendo advertising."));
  }
};

class MacBleSecurityCallbacks : public BLESecurityCallbacks {
  uint32_t onPassKeyRequest() override { return 123456; }
  void onPassKeyNotify(uint32_t pass_key) override {}
  bool onConfirmPIN(uint32_t pin) override { return true; }
  bool onSecurityRequest() override { return true; }
  void onAuthenticationComplete(ble_gap_conn_desc *desc) override {
    if (desc && desc->sec_state.encrypted) {
      ancsConnHandle = desc->conn_handle;
      bleIphoneConnected = true;
      bleEverConnected = true;
      bleDisconnectedAt = 0;
      ancsAuthPending = true;
      if (ancsTaskHandle) xTaskNotifyGive(ancsTaskHandle);
      Serial.println(F("BLE (NimBLE): Pairing/Crittografia iPhone OK!"));
    }
  }
};

static void ancsCleanupClient() {
  bleAncsReady = false;
  bleAmsReady = false;
  amsPlaying = false;
  ancsSvcStart = ancsSvcEnd = 0;
  ancsNsValH = ancsNsCccdH = ancsDsValH = ancsDsCccdH = ancsCpValH = 0;
  amsSvcStart = amsSvcEnd = 0;
  amsRcValH = amsEuValH = amsEuCccdH = 0;
}

static void amsConnectAndSubscribeNimble() {
  if (!bleIphoneConnected || ancsConnHandle == BLE_HS_CONN_HANDLE_NONE) return;

  // 1. Scoperta servizio Apple Media Service (AMS)
  ancsDiscStepDone = 0;
  if (ble_gattc_disc_svc_by_uuid(ancsConnHandle, &AMS_SVC_UUID128.u, ancsNimbleSvcCb, (void *)1) != 0) return;
  if (!ancsNimbleWaitStep(3000) || amsSvcStart == 0) return;

  // 2. Scoperta caratteristiche AMS (Remote Command + Entity Update)
  ancsDiscStepDone = 0;
  if (ble_gattc_disc_all_chrs(ancsConnHandle, amsSvcStart, amsSvcEnd, ancsNimbleChrCb, (void *)1) != 0) return;
  if (!ancsNimbleWaitStep(3000) || !amsRcValH || !amsEuValH) return;

  // 3. Scoperta CCCD (0x2902) di Entity Update
  uint16_t euCccd = 0;
  uint16_t sEnd = amsSvcEnd;
  uint16_t euVal = amsEuValH;
  uint16_t euEnd = ((uint16_t)(euVal + 3) < sEnd) ? (uint16_t)(euVal + 3) : sEnd;
  ancsDiscStepDone = 0;
  ble_gattc_disc_all_dscs(ancsConnHandle, euVal, euEnd, ancsNimbleDscCb, &euCccd);
  ancsNimbleWaitStep(2500);
  amsEuCccdH = euCccd ? euCccd : (euVal + 1);

  // 4. Abilita notifiche su Entity Update + iscrivi PlaybackInfo (Player) e Artist+Title (Track)
  uint8_t enNotify[2] = {0x01, 0x00};
  ancsDiscStepDone = 0;
  ancsLastWriteStatus = -1;
  if (ble_gattc_write_flat(ancsConnHandle, amsEuCccdH, enNotify, 2, ancsNimbleWriteCb, nullptr) != 0) return;
  if (!ancsNimbleWaitStep(2500) || ancsLastWriteStatus != 0) return;

  vTaskDelay(pdMS_TO_TICKS(80));
  uint8_t subPlayer[2] = {0x00, 0x01};       // EntityID=0 (Player), AttrID=1 (PlaybackInfo)
  ancsDiscStepDone = 0;
  ble_gattc_write_flat(ancsConnHandle, amsEuValH, subPlayer, sizeof(subPlayer), ancsNimbleWriteCb, nullptr);
  ancsNimbleWaitStep(2000);

  vTaskDelay(pdMS_TO_TICKS(60));
  uint8_t subTrack[3] = {0x02, 0x00, 0x02};  // EntityID=2 (Track), AttrID=0 (Artist), AttrID=2 (Title)
  ancsDiscStepDone = 0;
  ble_gattc_write_flat(ancsConnHandle, amsEuValH, subTrack, sizeof(subTrack), ancsNimbleWriteCb, nullptr);
  ancsNimbleWaitStep(2000);

  bleAmsReady = true;
  Serial.println(F("OK: Apple Media Service (AMS NimBLE) attivo!"));
}

static bool ancsConnectAndSubscribe() {
  ancsCleanupClient();
  vTaskDelay(pdMS_TO_TICKS(350));
  if (!bleIphoneConnected || ancsConnHandle == BLE_HS_CONN_HANDLE_NONE) return false;

  ble_gattc_exchange_mtu(ancsConnHandle, nullptr, nullptr);
  vTaskDelay(pdMS_TO_TICKS(150));

  // 1. Scoperta servizio Apple ANCS
  ancsDiscStepDone = 0;
  if (ble_gattc_disc_svc_by_uuid(ancsConnHandle, &ANCS_SVC_UUID128.u, ancsNimbleSvcCb, nullptr) != 0) return false;
  if (!ancsNimbleWaitStep(4000) || ancsSvcStart == 0) return false;

  // 2. Scoperta caratteristiche ANCS (NS, DS, CP)
  ancsDiscStepDone = 0;
  if (ble_gattc_disc_all_chrs(ancsConnHandle, ancsSvcStart, ancsSvcEnd, ancsNimbleChrCb, nullptr) != 0) return false;
  if (!ancsNimbleWaitStep(4000) || !ancsNsValH || !ancsDsValH || !ancsCpValH) return false;

  // 3. Scoperta CCCD (0x2902) delimitata a ciascuna caratteristica
  uint16_t dsCccd = 0, nsCccd = 0;
  uint16_t svcEnd = ancsSvcEnd;
  uint16_t dsVal = ancsDsValH;
  uint16_t nsVal = ancsNsValH;
  uint16_t dsEnd = ((uint16_t)(dsVal + 3) < svcEnd) ? (uint16_t)(dsVal + 3) : svcEnd;
  uint16_t nsEnd = ((uint16_t)(nsVal + 3) < svcEnd) ? (uint16_t)(nsVal + 3) : svcEnd;

  ancsDiscStepDone = 0;
  ble_gattc_disc_all_dscs(ancsConnHandle, dsVal, dsEnd, ancsNimbleDscCb, &dsCccd);
  ancsNimbleWaitStep(3000);
  ancsDsCccdH = dsCccd ? dsCccd : (dsVal + 1);

  ancsDiscStepDone = 0;
  ble_gattc_disc_all_dscs(ancsConnHandle, nsVal, nsEnd, ancsNimbleDscCb, &nsCccd);
  ancsNimbleWaitStep(3000);
  ancsNsCccdH = nsCccd ? nsCccd : (nsVal + 1);

  Serial.printf("ANCS handles: NS=%u(cccd=%u) DS=%u(cccd=%u) CP=%u\n",
                nsVal, ancsNsCccdH, dsVal, ancsDsCccdH, ancsCpValH);

  // 4. Sottoscrizione Data Source PRIMA, Notification Source DOPO!
  uint8_t enNotify[2] = {0x01, 0x00};
  ancsDiscStepDone = 0;
  ancsLastWriteStatus = -1;
  if (ble_gattc_write_flat(ancsConnHandle, ancsDsCccdH, enNotify, 2, ancsNimbleWriteCb, nullptr) != 0) return false;
  if (!ancsNimbleWaitStep(3000) || ancsLastWriteStatus != 0) {
    Serial.printf("ANCS DS CCCD write failed status=%d\n", ancsLastWriteStatus);
    return false;
  }

  vTaskDelay(pdMS_TO_TICKS(120));
  ancsDiscStepDone = 0;
  ancsLastWriteStatus = -1;
  if (ble_gattc_write_flat(ancsConnHandle, ancsNsCccdH, enNotify, 2, ancsNimbleWriteCb, nullptr) != 0) return false;
  if (!ancsNimbleWaitStep(3000) || ancsLastWriteStatus != 0) {
    Serial.printf("ANCS NS CCCD write failed status=%d\n", ancsLastWriteStatus);
    return false;
  }

  bleAncsReady = true;
  Serial.println(F("OK: Apple ANCS (NimBLE) attivo!"));

  // 5. Subito dopo ANCS, attiva anche Apple Media Service (AMS) sulla stessa connessione!
  vTaskDelay(pdMS_TO_TICKS(120));
  amsConnectAndSubscribeNimble();
  return true;
}

static void ancsWriteControlPoint(const uint8_t *cmd, size_t len) {
  if (bleAncsReady && ancsConnHandle != BLE_HS_CONN_HANDLE_NONE && ancsCpValH != 0) {
    ble_gattc_write_flat(ancsConnHandle, ancsCpValH, cmd, (uint16_t)len, ancsNimbleCpWriteCb, nullptr);
  }
}

static void amsWriteRemoteCmd(uint8_t cmdId) {
  if (bleAmsReady && ancsConnHandle != BLE_HS_CONN_HANDLE_NONE && amsRcValH != 0) {
    ble_gattc_write_flat(ancsConnHandle, amsRcValH, &cmdId, 1, ancsNimbleCpWriteCb, nullptr);
  }
}
#endif

static void ancsTask(void *param) {
  int authRetries = 0;
  unsigned long nextRetryMs = 0;
  for (;;) {
    ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(120));

    if (ancsDisconnPending) {
      ancsDisconnPending = false;
      authRetries = 0;
      ancsCleanupClient();
    }

    if (!bleAndroidMode && (ancsAuthPending || (authRetries > 0 && bleIphoneConnected && !bleAncsReady && (long)(millis() - nextRetryMs) >= 0))) {
      if (ancsAuthPending) {
        ancsAuthPending = false;
        authRetries = 2;
      }
      if (ancsConnectAndSubscribe()) {
        authRetries = 0;
        bleAndroidMode = false;
        unsigned long now = millis();
        if (bleLastWelcomeTime == 0 || (now - bleLastWelcomeTime > 180000UL)) {
          bleLastWelcomeTime = now;
          enqueueBleNotify(NICON_HOME, "IPHONE OK!", "BENTORNATO!", 4500UL);
        }
      } else if (authRetries > 0) {
        authRetries--;
        if (authRetries == 0 && bleIphoneConnected && !bleAncsReady) {
          // Nessun servizio Apple ANCS rilevato -> telefono Android connesso via BLE GATT (Chronos / ANS / UART)!
          bleAndroidMode = true;
          sendChronosInfo();
          unsigned long now = millis();
          if (bleLastWelcomeTime == 0 || (now - bleLastWelcomeTime > 180000UL)) {
            bleLastWelcomeTime = now;
            enqueueBleNotify(NICON_HOME, "ANDROID OK!", "BENTORNATO!", 4500UL);
          }
          Serial.println(F("OK: Modalita Android BLE (Chronos + ANS + Nordic UART) attiva!"));
        } else {
          nextRetryMs = millis() + 1400UL;
        }
      }
    }

    if (bleChronosSendInfo && bleIphoneConnected) {
      bleChronosSendInfo = false;
      vTaskDelay(pdMS_TO_TICKS(150));
      sendChronosInfo();
    }

    // Esegue eventuale azione ANCS pendente verso iPhone (Rispondi / Rifiuta / Cancella)
    if (bleAncsReady && ancsPendingActId != 0xFF) {
      uint32_t actUid;
      uint8_t actId;
      portENTER_CRITICAL(&bleNotifyMux);
      actUid = ancsPendingActUid;
      actId = ancsPendingActId;
      ancsPendingActId = 0xFF;
      portEXIT_CRITICAL(&bleNotifyMux);
      uint8_t actCmd[6] = {
        0x02, // CommandIDPerformNotificationAction
        (uint8_t)(actUid & 0xFF),
        (uint8_t)((actUid >> 8) & 0xFF),
        (uint8_t)((actUid >> 16) & 0xFF),
        (uint8_t)((actUid >> 24) & 0xFF),
        actId // 0 = Positive, 1 = Negative
      };
      ancsWriteControlPoint(actCmd, sizeof(actCmd));
      Serial.printf("ANCS Action sent: uid=%lu act=%u\n", (unsigned long)actUid, actId);
    }

    // Esegue eventuale comando musica AMS pendente verso iPhone (Play/Pausa, Next, Prev)
    if (bleAmsReady && amsPendingCmd != 0xFF) {
      uint8_t cmd;
      portENTER_CRITICAL(&bleNotifyMux);
      cmd = amsPendingCmd;
      amsPendingCmd = 0xFF;
      portEXIT_CRITICAL(&bleNotifyMux);
      amsWriteRemoteCmd(cmd);
      Serial.printf("AMS RemoteCmd sent: 0x%02X\n", cmd);
    }

    // Timeout su risposta Data Source multi-pacchetto
    if (ancsWaitingData && (millis() - ancsReqStartMs > 460UL)) {
      ancsTryParseDataBuffer(true);
    }

    // Richiede AppIdentifier + Titolo (max 24B) + Messaggio (max 56B) per la prossima notifica
    if (bleAncsReady && !ancsWaitingData) {
      uint32_t evUid = 0;
      uint8_t evCat = 0;
      uint8_t evFlags = 0;
      if (dequeueAncsUid(evUid, evCat, evFlags)) {
        ancsRxLen = 0;
        ancsExpectUid = evUid;
        ancsExpectCat = evCat;
        ancsExpectFlags = evFlags;
        ancsReqStartMs = millis();
        ancsWaitingData = true;
        uint8_t cmd[12] = {
          0x00, // CommandIDGetNotificationAttributes
          (uint8_t)(evUid & 0xFF),
          (uint8_t)((evUid >> 8) & 0xFF),
          (uint8_t)((evUid >> 16) & 0xFF),
          (uint8_t)((evUid >> 24) & 0xFF),
          0x00,           // AttrID 0: AppIdentifier (senza max-len per specifica Apple ANCS)
          0x01, 24, 0x00, // AttrID 1: Title (max 24 byte)
          0x03, 56, 0x00  // AttrID 3: Message (max 56 byte)
        };
        ancsWriteControlPoint(cmd, sizeof(cmd));
      }
    }
  }
}

// --- Callback GATT Server per Android (Alert Notification Service 0x1811 + Nordic UART RX/TX) ---
class MacAnsWriteCallbacks : public BLECharacteristicCallbacks {
  void onWrite(BLECharacteristic *pChr) override {
    const uint8_t *raw = pChr->getData();
    size_t len = pChr->getLength();
    if (!raw || len < 3) return;
    bleAndroidMode = true;
    bleIphoneConnected = true;
    uint8_t ansCat = raw[0];
    if (ansCat == 1) return; // Ignora Email su Bluetooth SIG ANS (0x1811)
    if (bleOnlySmsWa && ansCat != 5 && ansCat != 9) return; // Solo SMS (5) & Messaggi Istantanei/WhatsApp (9)
    // Mappa categorie standard Bluetooth SIG Alert Notification Service (0x1811)
    uint8_t icon = NICON_BELL;
    uint8_t catId = 0;
    const char *defTitle = "ANDROID";
    if (ansCat == 3)      { icon = NICON_CALL; catId = 1; defTitle = "CHIAMATA!"; }
    else if (ansCat == 4) { icon = NICON_CALL; catId = 2; defTitle = "PERSA"; }
    else if (ansCat == 5 || ansCat == 9) { icon = NICON_MSG; catId = 4; defTitle = "MESSAGGIO"; }
    else if (ansCat == 7) { icon = NICON_CAL;  catId = 5; defTitle = "CALENDARIO"; }

    char buf[96];
    size_t cp = min<size_t>(len - 2, sizeof(buf) - 1);
    memcpy(buf, raw + 2, cp);
    buf[cp] = '\0';
    for (size_t i = 0; i < cp; i++) {
      if (buf[i] == '\0') buf[i] = ':';
    }
    String s(buf);
    s.trim();
    String title = defTitle;
    String msg = s;
    int sep = s.indexOf(':');
    if (sep <= 0) sep = s.indexOf('\n');
    if (sep > 0 && sep < 24) {
      title = s.substring(0, sep);
      msg = s.substring(sep + 1);
      title.trim();
      msg.trim();
    }
    if (msg.length() == 0) msg = title;
    bleAncsRxCount++;
    enqueueBleNotify(icon, title.c_str(), msg.c_str(), (catId == 1) ? 11000UL : 0UL, 0, 0, catId);
  }
};

// --- Parser Protocollo Binario Chronos (fbiego ChronosESP32 su Nordic UART 6E400002) ---
static uint8_t chronosBuf[512];
static uint16_t chronosExpLen = 0;
static bool chronosAssembling = false;

static const char* chronosAppLabel(uint8_t icon) {
  switch (icon) {
    case 0x03: return "SMS";
    case 0x04: return "EMAIL";
    case 0x08: return "SKYPE";
    case 0x09: return "MESSENGER";
    case 0x0A: return "WHATSAPP";
    case 0x0E: return "LINE";
    case 0x10: return "FACEBOOK";
    case 0x11: return "TWITTER";
    case 0x12: return "INSTAGRAM";
    case 0x16: return "TELEGRAM";
    case 0x17: return "VIBER";
    default:   return "ANDROID";
  }
}

static void handleChronosPacket(const uint8_t *d, uint16_t len) {
  if (!d || len < 6 || d[0] != 0xAB) return;
  if (!bleChronosMode) {
    bleChronosMode = true;
    bleAndroidMode = true;
    bleChronosSendInfo = true;
    if (ancsTaskHandle) xTaskNotifyGive(ancsTaskHandle);
  }
  uint8_t cmd = d[4];
  switch (cmd) {
    case 0x71: // Trova dispositivo da app Chronos!
      enqueueBleNotify(NICON_BELL, "CHRONOS!", "ECCOMI QUI!", 6000UL, 0, 0, 0);
      break;

    case 0x72: { // Notifiche & Chiamate Android via Chronos!
      if (len < 8) break;
      uint8_t icon = d[6];
      uint8_t state = d[7];
      String message;
      message.reserve(len - 8);
      for (uint16_t i = 8; i < len; i++) {
        if (d[i] != 0) message += (char)d[i];
      }
      message.trim();

      if (icon == 0x01) {
        if (bleOnlySmsWa) break; // Solo SMS & WhatsApp!
        // Chiamata in arrivo!
        bleAncsRxCount++;
        enqueueBleNotify(NICON_CALL, "CHIAMATA!", message.length() ? message.c_str() : "IN ARRIVO...", 11000UL, 0, 0, 1);
      } else if (icon == 0x02) {
        // Chiamata terminata/risposta su Android -> chiude subito lo squillo sull'OLED!
        bleDismissCurrentNotify = true;
      } else if (state == 0x02 && message.length() > 0) {
        if (icon == 0x04) break; // Ignora notifiche Email da Chronos Android
        if (bleOnlySmsWa && icon != 0x03 && icon != 0x0A) break; // Solo SMS (0x03) & WhatsApp (0x0A)!
        String title = chronosAppLabel(icon);
        String body = message;
        int colon = message.indexOf(':');
        int nl = message.indexOf('\n');
        if (colon > 0 && colon < 28 && (nl < 0 || nl > colon)) {
          title = message.substring(0, colon);
          body = message.substring(colon + 1);
          title.trim();
          body.trim();
        }
        if (body.length() == 0) body = title;
        bleAncsRxCount++;
        enqueueBleNotify(NICON_MSG, title.c_str(), body.c_str(), 0UL, 0, 0, 4);
      }
      break;
    }

    case 0x93: { // Sincronizzazione Data/Ora da Chronos (funziona anche SENZA WiFi!)
      if (len >= 14) {
        struct tm curTi;
        if (!getFastLocalTime(curTi)) {
          struct tm t = {};
          t.tm_year = (((int)d[7] << 8) | d[8]) - 1900;
          t.tm_mon  = (int)d[9] - 1;
          t.tm_mday = (int)d[10];
          t.tm_hour = (int)d[11];
          t.tm_min  = (int)d[12];
          t.tm_sec  = (int)d[13];
          t.tm_isdst = -1;
          time_t ep = mktime(&t);
          if (ep > 1700000000L) {
            struct timeval tv = { ep, 0 };
            settimeofday(&tv, nullptr);
            Serial.println(F("OK: Ora locale sincronizzata via Chronos BLE!"));
          }
        }
      }
      break;
    }

    case 0x9D: { // Musica Android Now Playing (Play/Pausa + Titolo + Artista -> DJ Mode!)
      if (d[3] == 0xFE && len >= 7) {
        uint8_t sub = d[5];
        if (sub == 0x80) {
          bool playingNow = (d[6] == 1);
          bool wasP = amsPlaying;
          amsPlaying = playingNow;
          if (playingNow && !wasP) amsTrackUpdated = true;
        } else if (sub == 0x81) {
          String tr;
          for (uint16_t i = 7; i < len && d[i] != 0; i++) tr += (char)d[i];
          tr.trim();
          portENTER_CRITICAL(&bleNotifyMux);
          strncpy(amsTitle, tr.c_str(), sizeof(amsTitle) - 1); amsTitle[sizeof(amsTitle) - 1] = '\0';
          portEXIT_CRITICAL(&bleNotifyMux);
          if (amsPlaying) amsTrackUpdated = true;
        } else if (sub == 0x82) {
          String ar;
          for (uint16_t i = 7; i < len && d[i] != 0; i++) ar += (char)d[i];
          ar.trim();
          portENTER_CRITICAL(&bleNotifyMux);
          strncpy(amsArtist, ar.c_str(), sizeof(amsArtist) - 1); amsArtist[sizeof(amsArtist) - 1] = '\0';
          portEXIT_CRITICAL(&bleNotifyMux);
          if (amsPlaying) amsTrackUpdated = true;
        }
      }
      break;
    }

    default: break;
  }
}

class MacNusRxCallbacks : public BLECharacteristicCallbacks {
  void onWrite(BLECharacteristic *pChr) override {
    const uint8_t *raw = pChr->getData();
    size_t len = pChr->getLength();
    if (!raw || len == 0) return;
    bleAndroidMode = true;
    bleIphoneConnected = true;

    // 1. Rilevamento automatico protocollo binario Chronos (app Android gratuita "Chronos" su Play Store!)
    if (len >= 4 && (raw[0] == 0xAB || raw[0] == 0xEA) && (raw[3] == 0xFE || raw[3] == 0xFF)) {
      uint16_t total = ((uint16_t)raw[1] << 8) + raw[2] + 3;
      if (total > sizeof(chronosBuf)) total = sizeof(chronosBuf);
      chronosExpLen = total;
      size_t cp = min<size_t>(len, sizeof(chronosBuf));
      memcpy(chronosBuf, raw, cp);
      if (chronosExpLen <= cp) {
        chronosAssembling = false;
        handleChronosPacket(chronosBuf, chronosExpLen);
      } else {
        chronosAssembling = true;
      }
      return;
    }
    if (chronosAssembling && raw[0] < 0x20) {
      size_t offset = 20 + ((size_t)raw[0] * 19);
      if (len > 1 && offset < sizeof(chronosBuf)) {
        size_t cp = min<size_t>(len - 1, sizeof(chronosBuf) - offset);
        memcpy(chronosBuf + offset, raw + 1, cp);
        if (chronosExpLen <= offset + cp) {
          chronosAssembling = false;
          handleChronosPacket(chronosBuf, chronosExpLen);
        }
      }
      return;
    }
    chronosAssembling = false;

    // 2. Protocollo testuale universale (MacroDroid, Tasker, Serial Bluetooth Terminal, Web Bluetooth)
    char buf[128];
    size_t cp = min<size_t>(len, sizeof(buf) - 1);
    memcpy(buf, raw, cp);
    buf[cp] = '\0';
    String line(buf);
    line.trim();
    if (line.length() == 0) return;

    int p1 = line.indexOf('|');
    if (p1 < 0) {
      // Testo semplice diretto (es. da Serial Bluetooth Terminal / app generica)
      bleAncsRxCount++;
      enqueueBleNotify(NICON_MSG, "ANDROID", line.c_str(), 0UL, 0, 0, 4);
      return;
    }

    String kind = line.substring(0, p1);
    kind.trim();
    kind.toUpperCase();
    String rest = line.substring(p1 + 1);

    if (kind == "MEDIA") {
      int p2 = rest.indexOf('|');
      String state = (p2 < 0) ? rest : rest.substring(0, p2);
      state.trim(); state.toUpperCase();
      if (state == "PLAY" || state == "1") {
        String trackPart = (p2 >= 0) ? rest.substring(p2 + 1) : "";
        int p3 = trackPart.indexOf('|');
        String tr = (p3 < 0) ? trackPart : trackPart.substring(0, p3);
        String ar = (p3 >= 0) ? trackPart.substring(p3 + 1) : "";
        tr.trim(); ar.trim();
        portENTER_CRITICAL(&bleNotifyMux);
        strncpy(amsTitle, tr.c_str(), sizeof(amsTitle) - 1); amsTitle[sizeof(amsTitle) - 1] = '\0';
        strncpy(amsArtist, ar.c_str(), sizeof(amsArtist) - 1); amsArtist[sizeof(amsArtist) - 1] = '\0';
        portEXIT_CRITICAL(&bleNotifyMux);
        amsPlaying = true;
        amsTrackUpdated = true;
      } else {
        amsPlaying = false;
      }
      return;
    }

    if (kind == "CMD") {
      rest.trim();
      rest.toLowerCase();
      portENTER_CRITICAL(&bleNotifyMux);
      strncpy(bleAndroidCmd, rest.c_str(), sizeof(bleAndroidCmd) - 1);
      bleAndroidCmd[sizeof(bleAndroidCmd) - 1] = '\0';
      bleAndroidCmdPending = true;
      portEXIT_CRITICAL(&bleNotifyMux);
      return;
    }

    // Notifiche: MSG|Titolo|Testo, SMS|..., WA|..., CALL|..., CAL|..., ALARM|..., NOTIFY|... (MAIL ignorata)
    if (kind == "MAIL" || kind == "EMAIL") return;
    if (bleOnlySmsWa && kind != "MSG" && kind != "SMS" && kind != "WA" && kind != "WHATSAPP") return;
    int p2 = rest.indexOf('|');
    String title = (p2 < 0) ? kind : rest.substring(0, p2);
    String msg   = (p2 < 0) ? rest : rest.substring(p2 + 1);
    title.trim(); msg.trim();
    uint8_t icon = NICON_MSG;
    uint8_t catId = 4;
    if (kind == "CALL")       { icon = NICON_CALL;  catId = 1; }
    else if (kind == "CAL")   { icon = NICON_CAL;   catId = 5; }
    else if (kind == "ALARM") { icon = NICON_ALARM; catId = 0; }
    else if (kind == "NOTIFY" || kind == "BELL") { icon = NICON_BELL; catId = 0; }
    bleAncsRxCount++;
    enqueueBleNotify(icon, title.c_str(), msg.c_str(), (catId == 1 || icon == NICON_ALARM) ? 11000UL : 0UL, 0, 0, catId);
  }
};

static BLECharacteristic *pBleMfgChar = nullptr;

String getEffectiveBleName() {
  if (bleCustomName[0] != '\0') return String(bleCustomName);
  char buf[16];
  snprintf(buf, sizeof(buf), "MacPet-%04X", (unsigned)myNodeId);
  return String(buf);
}

void applyBleAdvertisingData(const String &bleName, bool updateGapName) {
  BLEAdvertising *pAdv = BLEDevice::getAdvertising();
  if (!pAdv) return;
  pAdv->stop();
  delay(80); // Attende fermo completo dello stack NimBLE prima di riscrivere i pacchetti ADV/SCAN_RSP!

  if (updateGapName) {
#if defined(CONFIG_NIMBLE_ENABLED)
    ble_svc_gap_device_name_set(bleName.c_str());
#elif defined(CONFIG_BLUEDROID_ENABLED)
    esp_ble_gap_set_device_name(bleName.c_str());
#endif
    if (pBleMfgChar) pBleMfgChar->setValue(bleName.c_str());
  }

  // Advertising principale con Apple ANCS Service Solicitation (AD type 0x15) + Appearance Watch (0x00C0)
  // così iPhone ANCS+AMS continua a funzionare al 100%!
  BLEAdvertisementData advData;
  advData.setFlags(0x06); // LE General Discoverable + BR/EDR Not Supported
  advData.setAppearance(0x00C0); // Generic Watch
  char ancsSol[18] = {
    0x11, 0x15, // Length 17, AD Type 0x15 (128-bit Service Solicitation UUID)
    (char)0xD0, 0x00, 0x2D, 0x12, 0x1E, 0x4B, 0x0F, (char)0xA4,
    (char)0x99, 0x4E, (char)0xCE, (char)0xB5, 0x31, (char)0xF4, 0x05, 0x79
  };
  advData.addData(ancsSol, sizeof(ancsSol));
  pAdv->setAdvertisementData(advData);

  // Scan Response (max 31 byte): nome visibile in abbinamento + UUID Nordic UART (18B) se nome <= 11 char!
  BLEAdvertisementData scanResp;
  scanResp.setName(bleName);
  if (bleName.length() <= 11) {
    scanResp.setCompleteServices(BLEUUID(NUS_SVC_UUID_STR));
  }
  pAdv->setScanResponseData(scanResp);
  pAdv->setMinInterval(0x0080); // 80 ms (amichevole con WiFi/ESP-NOW)
  pAdv->setMaxInterval(0x0100); // 160 ms
  pAdv->start();
}

void unpairBleDevice() {
  if (!bleStackActive) {
    triggerBleNotify(NICON_BELL, "BLUETOOTH", "BT non attivo!", 3500UL);
    return;
  }
  Serial.println(F("BLE: Dissociazione e reset chiavi di bonding in corso..."));
#if defined(CONFIG_NIMBLE_ENABLED)
  if (ancsConnHandle != BLE_HS_CONN_HANDLE_NONE) {
    ble_gap_terminate(ancsConnHandle, BLE_ERR_REM_USER_CONN_TERM);
    delay(160);
  }
  ble_store_clear();
  ancsConnHandle = BLE_HS_CONN_HANDLE_NONE;
#elif defined(CONFIG_BLUEDROID_ENABLED)
  if (pBleServer && bleIphoneConnected) {
    pBleServer->disconnect(pBleServer->getConnId());
    delay(160);
  }
  int devNum = esp_ble_get_bond_device_num();
  if (devNum > 0) {
    esp_ble_bond_dev_t *devList = (esp_ble_bond_dev_t *)malloc(sizeof(esp_ble_bond_dev_t) * devNum);
    if (devList) {
      if (esp_ble_get_bond_device_list(&devNum, devList) == ESP_OK) {
        for (int i = 0; i < devNum; i++) {
          esp_ble_remove_bond_device(devList[i].bd_addr);
        }
      }
      free(devList);
    }
  }
#endif
  bleIphoneConnected = false;
  bleAncsReady = false;
  bleAmsReady = false;
  bleAndroidMode = false;
  bleChronosMode = false;
  amsPlaying = false;
  ancsWaitingData = false;
  ancsUnreadCount = 0;
  bleEverConnected = false;
  bleDisconnectedAt = 0;
  ancsDisconnPending = true;
  if (ancsTaskHandle) xTaskNotifyGive(ancsTaskHandle);

  String btName = getEffectiveBleName();
  applyBleAdvertisingData(btName, true);
  Serial.printf("BLE: Bonding azzerato! Pronto ad abbinare '%s'.\n", btName.c_str());
  String msg = "Abbina " + btName;
  triggerBleNotify(NICON_BELL, "BT DISSOCIATO!", msg.c_str(), 5000UL);
}

void setupBleAncs() {
  if (!bleEnabled || bleStackActive) return;

  String btName = getEffectiveBleName();
  BLEDevice::init(btName);
#if defined(CONFIG_NIMBLE_ENABLED)
  // Se è impostato un nome BT personalizzato, deriva un indirizzo BLE Static Random deterministico
  // da (MAC + nome): evita al 100% la cache nome iOS/Android del vecchio "MacPet-XXXX" mantenendo
  // il bonding ANCS/AMS fisso e stabile a ogni riavvio!
  if (bleCustomName[0] != '\0') {
    uint64_t h = 14695981039346656037ULL ^ ((uint64_t)myNodeId << 16);
    for (const char *p = bleCustomName; *p; p++) {
      h ^= (uint8_t)(*p);
      h *= 1099511628211ULL;
    }
    uint8_t rndAddr[6];
    for (int i = 0; i < 6; i++) rndAddr[i] = (uint8_t)((h >> (i * 8)) & 0xFF);
    rndAddr[5] |= 0xC0;                      // Static Random Device Address (top 2 bit MSB = 11)
    rndAddr[0] = (rndAddr[0] & 0xFC) | 0x02; // Evita pattern tutti 0 o tutti 1
    if (BLEDevice::setOwnAddr(rndAddr)) {
      BLEDevice::setOwnAddrType(BLE_OWN_ADDR_RANDOM);
      Serial.printf("BLE: Indirizzo Static Random per '%s': %02X:%02X:%02X:%02X:%02X:%02X\n",
                    btName.c_str(), rndAddr[5], rndAddr[4], rndAddr[3], rndAddr[2], rndAddr[1], rndAddr[0]);
    }
  }
#endif
  BLEDevice::setSecurityCallbacks(new MacBleSecurityCallbacks());

  BLESecurity::setAuthenticationMode(true, false, true); // Bonding + Secure Connections (Just Works)
  BLESecurity::setCapability(ESP_IO_CAP_NONE);
  BLESecurity::setInitEncryptionKey(ESP_BLE_ENC_KEY_MASK | ESP_BLE_ID_KEY_MASK);
  BLESecurity::setRespEncryptionKey(ESP_BLE_ENC_KEY_MASK | ESP_BLE_ID_KEY_MASK);
#if defined(CONFIG_BLUEDROID_ENABLED)
  BLESecurity::setEncryptionLevel(ESP_BLE_SEC_ENCRYPT_NO_MITM);
#elif defined(CONFIG_NIMBLE_ENABLED)
  ble_gap_event_listener_register(&ancsGapListener, ancsNimbleGapListenerCb, nullptr);
#endif

  pBleServer = BLEDevice::createServer();
  pBleServer->setCallbacks(new MacBleServerCallbacks());
  pBleServer->advertiseOnDisconnect(true);

  // Servizio 1: Device Information (0x180A) gradito da iOS e Android
  BLEService *pDevInfo = pBleServer->createService(BLEUUID((uint16_t)0x180A));
  pBleMfgChar = pDevInfo->createCharacteristic(BLEUUID((uint16_t)0x2A29), BLECharacteristic::PROPERTY_READ);
  pBleMfgChar->setValue(btName.c_str());
  pDevInfo->start();

  // Servizio 2 (Android): Alert Notification Service standard Bluetooth SIG (0x1811 / New Alert 0x2A46)
  BLEService *pAns = pBleServer->createService(BLEUUID((uint16_t)0x1811));
  BLECharacteristic *pNewAlert = pAns->createCharacteristic(
    BLEUUID((uint16_t)0x2A46),
    BLECharacteristic::PROPERTY_WRITE | BLECharacteristic::PROPERTY_WRITE_NR
  );
  pNewAlert->setCallbacks(new MacAnsWriteCallbacks());
  pAns->start();

  // Servizio 3 (Android / Universale): Nordic UART Service (NUS RX/TX per MacroDroid, Tasker, Chronos, Web Bluetooth)
  BLEService *pNus = pBleServer->createService(BLEUUID(NUS_SVC_UUID_STR));
  BLECharacteristic *pNusRx = pNus->createCharacteristic(
    BLEUUID(NUS_RX_UUID_STR),
    BLECharacteristic::PROPERTY_WRITE | BLECharacteristic::PROPERTY_WRITE_NR
  );
  pNusRx->setCallbacks(new MacNusRxCallbacks());
  pNusTxChar = pNus->createCharacteristic(
    BLEUUID(NUS_TX_UUID_STR),
    BLECharacteristic::PROPERTY_NOTIFY | BLECharacteristic::PROPERTY_READ
  );
  pNusTxChar->setValue("READY");
  pNus->start();

  applyBleAdvertisingData(btName, false);

  xTaskCreate(ancsTask, "ancsTask", 6144, NULL, 1, &ancsTaskHandle);
  bleStackActive = true;
  Serial.printf("OK: Bluetooth BLE Dual (iPhone ANCS/AMS + Android ANS/NUS) avviato come '%s'!\n", btName.c_str());
}

String sanitizeOledText(const String &in, int maxLen) {
  String out;
  out.reserve(maxLen);
  const uint8_t *s = (const uint8_t *)in.c_str();
  size_t len = in.length();
  for (size_t i = 0; i < len && (int)out.length() < maxLen; ) {
    uint8_t c = s[i];
    if (c >= 32 && c <= 126) {
      out += (char)c;
      i++;
    } else if (c == 0xC3 && i + 1 < len) {
      // Lettere accentate UTF-8 italiane/europee
      uint8_t c2 = s[i + 1];
      char rep = ' ';
      if (c2 == 0xA0 || c2 == 0xA1 || c2 == 0xA2 || c2 == 0xA4) rep = 'a';
      else if (c2 == 0x80 || c2 == 0x81 || c2 == 0x82 || c2 == 0x84) rep = 'A';
      else if (c2 == 0xA8 || c2 == 0xA9 || c2 == 0xAA || c2 == 0xAB) rep = 'e';
      else if (c2 == 0x88 || c2 == 0x89 || c2 == 0x8A || c2 == 0x8B) rep = 'E';
      else if (c2 == 0xAC || c2 == 0xAD || c2 == 0xAE || c2 == 0xAF) rep = 'i';
      else if (c2 == 0x8C || c2 == 0x8D || c2 == 0x8E || c2 == 0x8F) rep = 'I';
      else if (c2 == 0xB2 || c2 == 0xB3 || c2 == 0xB4 || c2 == 0xB6) rep = 'o';
      else if (c2 == 0x92 || c2 == 0x93 || c2 == 0x94 || c2 == 0x96) rep = 'O';
      else if (c2 == 0xB9 || c2 == 0xBA || c2 == 0xBB || c2 == 0xBC) rep = 'u';
      else if (c2 == 0x99 || c2 == 0x9A || c2 == 0x9B || c2 == 0x9C) rep = 'U';
      else if (c2 == 0xA7) rep = 'c';
      else if (c2 == 0x87) rep = 'C';
      else if (c2 == 0xB1) rep = 'n';
      else if (c2 == 0x91) rep = 'N';
      if (rep != ' ') out += rep;
      i += 2;
    } else if (c == 0xE2 && i + 2 < len) {
      // Virgolette tipografiche iOS & Euro
      if (s[i + 1] == 0x80 && (s[i + 2] == 0x98 || s[i + 2] == 0x99)) out += '\'';
      else if (s[i + 1] == 0x80 && (s[i + 2] == 0x9C || s[i + 2] == 0x9D)) out += '"';
      else if (s[i + 1] == 0x80 && (s[i + 2] == 0x93 || s[i + 2] == 0x94)) out += '-';
      else if (s[i + 1] == 0x82 && s[i + 2] == 0xAC) out += "EUR";
      i += 3;
    } else if ((c & 0xE0) == 0xC0) {
      i += 2;
    } else if ((c & 0xF0) == 0xE0) {
      i += 3;
    } else if ((c & 0xF8) == 0xF0) {
      i += 4; // Salta emoji 4 byte senza spazzatura grafica
    } else {
      if (c == '\n' || c == '\r' || c == '\t') out += ' ';
      i++;
    }
  }
  out.trim();
  return out;
}

bool isVipSender(const String &sender) {
  if (bleVipContacts[0] == '\0') return false;
  String sLow = sender;
  sLow.toLowerCase();
  sLow.trim();
  if (sLow.length() == 0) return false;

  String list = String(bleVipContacts);
  int start = 0;
  while (start < (int)list.length()) {
    int comma = list.indexOf(',', start);
    String tok = (comma < 0) ? list.substring(start) : list.substring(start, comma);
    tok.trim();
    tok.toLowerCase();
    if (tok.length() >= 2 && sLow.indexOf(tok) >= 0) {
      return true;
    }
    if (comma < 0) break;
    start = comma + 1;
  }
  return false;
}

void triggerBleNotify(uint8_t icon, const char *title, const char *msg, unsigned long durMs,
                      uint32_t uid, uint8_t flags, uint8_t catId) {
  if (icon == NICON_MAIL || catId == 6) return; // Filtro Email disattivate a video
  unsigned long now = millis();
  // Non svegliare l'OLED durante la notte profonda o se spento manualmente (ma sveglia se era Auto-Away!)
  if (oledIsOff && !oledAutoAway && (manualSleepOff || (nightModeEnabled && isNightHours()))) return;
  if (oledIsOff) setOledPower(true);

  String cleanTitle = sanitizeOledText(String(title ? title : "IPHONE"), 16);
  cleanTitle.toUpperCase();
  if (cleanTitle.length() == 0) cleanTitle = "IPHONE";

  String cleanMsg = sanitizeOledText(String(msg ? msg : ""), 64);
  if (cleanMsg.length() == 0) cleanMsg = cleanTitle;

  bool vip = (icon != NICON_CALL && icon != NICON_ALARM && icon != NICON_HOME) && isVipSender(cleanTitle);
  if (vip) {
    icon = NICON_VIP;
    petHappiness = min(100, petHappiness + 6);
  }

  notifyIcon = icon;
  notifyAncsUid = uid;
  notifyAncsFlags = flags;
  notifyAncsCat = catId;
  notifyHoldHandled = false;
  strncpy(notifyTitle, cleanTitle.c_str(), sizeof(notifyTitle) - 1);
  notifyTitle[sizeof(notifyTitle) - 1] = '\0';
  strncpy(notifyMsg, cleanMsg.c_str(), sizeof(notifyMsg) - 1);
  notifyMsg[sizeof(notifyMsg) - 1] = '\0';

  if (durMs > 0) {
    notifyDurMs = durMs;
  } else {
    int msgLen = cleanMsg.length();
    if (msgLen <= 9) notifyDurMs = 7500UL;
    else             notifyDurMs = constrain((unsigned long)(4200 + msgLen * 290), 8000UL, 14500UL);
  }

  display.invertDisplay(false);
  currentMood = MOOD_NOTIFY;
  nextMood = MOOD_NOTIFY;
  isTransitioning = false;
  isBlinking = false;
  lidClose = 0.0f;
  targetLidClose = 0.0f;
  stateStartTime = now;
  stateDuration = notifyDurMs;
  lastInteractionTime = now;
  calmMovesSinceGag = 0;

  if (icon == NICON_CALL || icon == NICON_ALARM) triggerSound(SND_NOTIFY_RING, 1300);
  else if (icon == NICON_VIP)                    triggerSound(SND_VOICE_AFFECTION, 720);
  else if (icon == NICON_HOME)                   triggerSound(SND_VOICE_GREET, 680);
  else                                           triggerSound(SND_NOTIFY_PING, 560);
}

void processPendingBleNotify(unsigned long now) {
  // 1. Risveglio automatico al rientro dell'iPhone se l'OLED era spento in Auto-Away
  if (bleWakeFromReconnect) {
    bleWakeFromReconnect = false;
    if (oledIsOff && oledAutoAway && !manualSleepOff && !(nightModeEnabled && nightOledOff && isNightHours())) {
      setOledPower(true);
      lastInteractionTime = now;
    }
  }

  // 2. Chiude subito una notifica/chiamata sull'OLED se è stata letta/risposta su iPhone!
  if (bleDismissCurrentNotify) {
    bleDismissCurrentNotify = false;
    if (currentMood == MOOD_NOTIFY) {
      notifyAncsUid = 0;
      forceMood(MOOD_IDLE);
    }
  }

  // 2B. Esegue eventuale comando remoto arrivato via BLE UART da Android (CMD|...)
  if (bleAndroidCmdPending) {
    char cmdBuf[24];
    portENTER_CRITICAL(&bleNotifyMux);
    strncpy(cmdBuf, bleAndroidCmd, sizeof(cmdBuf) - 1);
    cmdBuf[sizeof(cmdBuf) - 1] = '\0';
    bleAndroidCmdPending = false;
    portEXIT_CRITICAL(&bleNotifyMux);
    String c(cmdBuf);
    if (oledIsOff) setOledPower(true);
    lastInteractionTime = now;
    if (c == "talk")          triggerRandomChatter();
    else if (c == "story")    startRandomMiniStory(now);
    else if (c == "pet")      { petHappiness = min(100, petHappiness + 8); forceMood(MOOD_LOVE); }
    else if (c == "knock")    forceMood(MOOD_KNOCK);
    else if (c == "bttf")     forceMood(MOOD_BTTF);
    else if (c == "music")    forceMood(MOOD_MUSIC);
    else if (c == "magic")    forceMood(MOOD_MAGIC);
    else if (c == "gaming")   forceMood(MOOD_GAMING);
    else if (c == "eat")      forceMood(MOOD_EAT);
    else if (c == "rps")      forceMood(MOOD_RPS);
    else if (c == "dice")     forceMood(MOOD_DICE);
    else if (c == "mac")      forceMood(MOOD_HAPPY_MAC);
    else if (c == "weather")  forceMood(MOOD_WEATHER);
    else if (c == "clock")    forceMood(MOOD_CLOCK);
    else if (c == "starwars") forceMood(MOOD_STARWARS);
    else if (c == "stranger") forceMood(MOOD_STRANGER);
    else if (c == "matrix")   forceMood(MOOD_MATRIX);
  }

  // 3. Drena coda notifiche ANCS / Android in arrivo
  BleNotifyItem it;
  bool hasItem = false;
  portENTER_CRITICAL(&bleNotifyMux);
  if (bleNotifyHead != bleNotifyTail) {
    it = bleNotifyQ[bleNotifyTail];
    bleNotifyTail = (bleNotifyTail + 1) % BLE_NOTIFY_Q_SIZE;
    hasItem = true;
  }
  portEXIT_CRITICAL(&bleNotifyMux);
  if (hasItem) {
    // Non interrompere mai un gioco attivo, Magic 8-Ball, Theremin o jingle festivo col banner "BENTORNATO!"!
    bool inActiveGame = (isAnyInteractiveGameMood(currentMood) || currentMood == MOOD_EIGHTBALL ||
                         currentMood == MOOD_THEREMIN || currentMood == MOOD_HOLIDAY ||
                         currentMood == MOOD_LEVEL_UP || currentMood == MOOD_ABOUT_MAC ||
                         jukeboxPlaying || wavPlaying);
    if (it.icon == NICON_HOME && inActiveGame) {
      return;
    }
    triggerBleNotify(it.icon, it.title, it.msg, it.durMs, it.uid, it.flags, it.catId);
    return;
  }

  // 4. Apple Media Service (AMS): aggiorna stringa Now Playing e attiva DJ Mode automatico!
  static bool prevAmsPlaying = false;
  if (prevAmsPlaying && !amsPlaying && currentMood == MOOD_MUSIC && !oledIsOff) {
    // Appena metti in pausa la musica dopo aver fatto il DJ: occhiolino soddisfatto!
    allowAutoSoundWindow = false;
    nextMood = MOOD_WINK;
    isTransitioning = true;
    targetLidClose = 1.0f;
  }
  prevAmsPlaying = amsPlaying;

  if (amsTrackUpdated) {
    amsTrackUpdated = false;
    char tCopy[48], aCopy[40];
    portENTER_CRITICAL(&bleNotifyMux);
    strncpy(tCopy, amsTitle, sizeof(tCopy) - 1); tCopy[sizeof(tCopy) - 1] = '\0';
    strncpy(aCopy, amsArtist, sizeof(aCopy) - 1); aCopy[sizeof(aCopy) - 1] = '\0';
    portEXIT_CRITICAL(&bleNotifyMux);

    String cleanT = sanitizeOledText(String(tCopy), 44);
    String cleanA = sanitizeOledText(String(aCopy), 36);
    String combined = cleanT;
    if (cleanA.length() > 0) {
      if (combined.length() > 0) combined += " - ";
      combined += cleanA;
    }
    strncpy(amsNowPlayingDisp, combined.c_str(), sizeof(amsNowPlayingDisp) - 1);
    amsNowPlayingDisp[sizeof(amsNowPlayingDisp) - 1] = '\0';

    if (amsPlaying && !oledIsOff && holdStage == 0 &&
        currentMood != MOOD_NOTIFY && currentMood != MOOD_SLAM) {
      display.invertDisplay(false);
      currentMood = MOOD_MUSIC;
      nextMood = MOOD_MUSIC;
      isTransitioning = false;
      isBlinking = false;
      lidClose = 0.0f;
      targetLidClose = 0.0f;
      targetEyeW = 34;
      targetEyeH = 34;
      stateStartTime = now;
      stateDuration = 9000UL;
      lastAmsDjCameoTime = now;
      lastInteractionTime = now;
    }
  }
}

// =========================================================================
// WEB DASHBOARD LOCALE STILE CLASSIC MACINTOSH (http://macplus.local)
// =========================================================================
String formatHHMM(int totalMins) {
  totalMins = ((totalMins % 1440) + 1440) % 1440;
  char buf[6];
  snprintf(buf, sizeof(buf), "%02d:%02d", totalMins / 60, totalMins % 60);
  return String(buf);
}

int parseHHMM(const String &s, int fallback) {
  int sep = s.indexOf(':');
  if (sep < 1) return fallback;
  int hh = s.substring(0, sep).toInt();
  int mm = s.substring(sep + 1).toInt();
  if (hh < 0 || hh > 23 || mm < 0 || mm > 59) return fallback;
  return hh * 60 + mm;
}

String htmlEscape(const String &s) {
  String out;
  out.reserve(s.length() + 8);
  for (unsigned int i = 0; i < s.length(); i++) {
    char c = s.charAt(i);
    if (c == '&') out += "&amp;";
    else if (c == '<') out += "&lt;";
    else if (c == '>') out += "&gt;";
    else if (c == '"') out += "&quot;";
    else out += c;
  }
  return out;
}

const char* getMoodLabel(enum Mood m) {
  if (oledIsOff) return "OLED SPENTO";
  switch (m) {
    case MOOD_IDLE: return "Idle";
    case MOOD_LOOK: return "Guardando";
    case MOOD_HAPPY: return "Felice";
    case MOOD_ASLEEP: return "Addormentato (Zzz)";
    case MOOD_SLEEPY: return "Assonnato";
    case MOOD_WEATHER: return "Finestra Meteo";
    case MOOD_WEATHER_REACT: return "Reazione Meteo";
    case MOOD_CLOCK: return "Orologio";
    case MOOD_POMODORO: return pomodoroBreak ? "Pomodoro (Pausa)" : "Pomodoro (Focus)";
    case MOOD_HAPPY_MAC: return "Happy Mac";
    case MOOD_SAD_MAC: return "Sad Mac";
    case MOOD_PURR: return "Fusa";
    case MOOD_LOVE: return "Innamorato";
    case MOOD_STARWARS: return "Star Wars";
    case MOOD_STRANGER: return "Stranger Things";
    case MOOD_MATRIX: return "Matrix";
    case MOOD_HOLIDAY: return "Festivita";
    case MOOD_MUSIC: return "Musica / DJ";
    case MOOD_GAMING: return "Gaming";
    case MOOD_MAGIC: return "Magia!";
    case MOOD_EAT: return "Caffe / Snack";
    case MOOD_ANGRY: return "Offeso / Arrabbiato";
    case MOOD_SHY: return "Timido";
    case MOOD_BORED: return "Annoiato";
    case MOOD_SICK: return "Raffreddato!";
    case MOOD_RPS: return "Sasso-Carta-Forbice";
    case MOOD_DICE: return "Lancio Dado";
    case MOOD_SLAM: return "Impatto Cornice!";
    case MOOD_NOTIFY: return "Notifica Telefono";
    case MOOD_PICKED_UP: return "FURIBONDO! (Mettimi giu!)";
    case MOOD_KNOCK: return "Bussa sullo schermo!";
    case MOOD_BTTF: return "Ritorno al Futuro (88 MPH)";
    case MOOD_FALLEN_SIDE: return (fallenSideDir > 0) ? "Caduto a Destra! (Aiuto!)" : "Caduto a Sinistra! (Aiuto!)";
    case MOOD_THEREMIN: return "Theremin 6-DOF Live!";
    case MOOD_ALARM: return "SVEGLIA! STA SUONANDO!";
    case MOOD_LASER_DUEL: return "Battaglia Laser 2x!";
    case MOOD_HOT_POTATO: return "Patata Bollente 2x!";
    case MOOD_ABOUT_MAC: return "About This Macintosh";
    case MOOD_EIGHTBALL: return "Magic 8-Ball!";
    case MOOD_ARCADE_GAME: return "Flappy Mac Arcade!";
    case MOOD_SIMON: return "Simon Says Colori!";
    case MOOD_SCREENSAVER: return "Salvaschermo Mac!";
    case MOOD_TUG_OF_WAR: return "Tiro alla Fune 2x!";
    case MOOD_LEVEL_UP: return "LEVEL UP!";
    case MOOD_DESK_PRO: return "Scrivania Pro (Previsioni)";
    case MOOD_SPACE_MAC: return "Space Mac!";
    case MOOD_BREAKOUT: return "Breakout Mac!";
    case MOOD_CATCH_GAME: return "Acchiappa Floppy!";
    case MOOD_CUDDLE: return "Coccoloso!";
    default: return "Animazione";
  }
}

void requestMpuRecalibration(unsigned long delayMs) {
  if (!mpuConnected) return;
  mpuCalibrated = false;
  calibCount = 0;
  calibSumX = calibSumY = calibSumZ = 0.0f;
  calibSumGx = calibSumGy = calibSumGz = 0.0f;
  calibHasPrev = false;
  isPickedUp = false;
  pickupChillMode = false;
  isFallenSide = false;
  handHoldSamples = 0;
  deskRestSamples = 0;
  chillDeskSamples = 0;
  sideFallSamples = 0;
  sideUprightSamples = 0;
  liftImpulseTime = 0;
  mpuCalibAllowTime = millis() + delayMs;
}

void handleWebRoot() {
  struct tm ti;
  String nowStr = "Sync NTP...";
  if (getFastLocalTime(ti)) {
    char tbuf[20];
    snprintf(tbuf, sizeof(tbuf), "%02d:%02d (%02d/%02d/%04d)",
             ti.tm_hour, ti.tm_min, ti.tm_mday, ti.tm_mon + 1, ti.tm_year + 1900);
    nowStr = String(tbuf);
  }

  String wSrc = (weatherSource == 1) ? " &bull; OpenWeatherMap" : ((weatherSource == 2) ? " &bull; Open-Meteo" : "");
  String weatherStr = weatherValid
      ? (String(savedCity) + ": " + String(weatherTemp, 1) + "&deg;C, " + weatherDesc + " (" + String(weatherHum) + "%)" + wSrc)
      : (String(savedCity) + ": " + weatherDesc);

  String pomoStr = "Spento";
  if (pomodoroActive) {
    long rem = (long)(pomodoroEndTime - millis());
    if (rem < 0) rem = 0;
    int m = (rem / 1000) / 60;
    int s = (rem / 1000) % 60;
    char pbuf[32];
    snprintf(pbuf, sizeof(pbuf), "%s %02d:%02d", pomodoroBreak ? "Pausa" : "Focus", m, s);
    pomoStr = String(pbuf);
  }

  String mpuStr = !mpuConnected ? "Non rilevato"
      : (mpuCalibrated
         ? ("OK | Picco: " + String(recentDynPeak, 1) + " m/s&sup2; (Base " + String(baseAx, 1) + "/" + String(baseAy, 1) + "/" + String(baseAz, 1) + ")")
         : "In attesa di fermo...");

  String html;
  html.reserve(22500);
  html += F("<!DOCTYPE html><html lang='it'><head><meta charset='UTF-8'>"
            "<meta name='viewport' content='width=device-width,initial-scale=1'>"
            "<title>MacPlus-Pet Control Panel</title><style>"
            "*{box-sizing:border-box}"
            "body{margin:0;padding:14px;background:#cfcfcf;background-image:radial-gradient(#999 1px,transparent 0);background-size:4px 4px;font-family:-apple-system,BlinkMacSystemFont,'Segoe UI',monospace;color:#111}"
            ".win{max-width:520px;margin:0 auto;background:#fff;border:2px solid #000;box-shadow:4px 4px 0 #000}"
            ".bar{display:flex;align-items:center;padding:5px 8px;border-bottom:2px solid #000;background:repeating-linear-gradient(0deg,#000 0,#000 1px,#fff 1px,#fff 3px)}"
            ".box{width:12px;height:12px;border:2px solid #000;background:#fff;margin-right:8px;flex-shrink:0}"
            ".title{margin:0 auto;background:#fff;padding:0 10px;font-weight:700;font-size:14px;letter-spacing:.5px}"
            ".body{padding:14px}"
            ".msg{background:#000;color:#fff;padding:8px 10px;margin-bottom:12px;font-size:13px;text-align:center}"
            ".card{border:1.5px solid #000;padding:10px 12px;margin-bottom:12px}"
            ".card h3{margin:0 0 8px 0;font-size:13px;text-transform:uppercase;border-bottom:1px solid #000;padding-bottom:4px}"
            ".kv{display:flex;justify-content:space-between;font-size:13px;padding:3px 0;gap:8px}"
            ".kv b{text-align:right}"
            ".meter{height:10px;border:1.5px solid #000;background:#fff;margin:3px 0 8px}"
            ".meter>div{height:100%;background:#000}"
            "label{display:block;font-size:13px;font-weight:600;margin:8px 0 4px}"
            "input[type=text],input[type=password],input[type=time],input[type=number]{width:100%;max-width:100%;min-width:0;display:block;padding:8px;border:1.5px solid #000;font-size:14px;background:#fff;border-radius:0;-webkit-appearance:none;appearance:none}"
            "input[type=range]{width:100%;accent-color:#000}"
            ".row{display:grid;grid-template-columns:minmax(0,1fr) minmax(0,1fr);gap:10px}"
            ".row>div{min-width:0}"
            ".chk{display:flex;align-items:center;gap:8px;font-size:13px;font-weight:600;margin:8px 0;cursor:pointer}"
            ".chk input{width:18px;height:18px;accent-color:#000}"
            ".btn{display:inline-block;padding:8px 10px;border:1.5px solid #000;background:#fff;color:#000;text-decoration:none;font-size:12px;font-weight:700;text-align:center;cursor:pointer;box-shadow:2px 2px 0 #000}"
            ".btn:active{transform:translate(1px,1px);box-shadow:1px 1px 0 #000}"
            ".btn-primary{width:100%;background:#000;color:#fff;padding:10px;font-size:14px;margin-top:10px}"
            ".grid{display:grid;grid-template-columns:repeat(3,1fr);gap:8px}"
            ".piano{display:flex;position:relative;height:76px;margin-top:8px;user-select:none;touch-action:manipulation}"
            ".pk{flex:1;border:1.5px solid #000;background:#fff;color:#000;font-size:10px;font-weight:700;display:flex;align-items:flex-end;justify-content:center;padding-bottom:4px;cursor:pointer}"
            ".pk:active{background:#ddd}"
            ".pkb{position:absolute;top:0;width:8.5%;height:46px;background:#111;color:#fff;border:1.5px solid #000;z-index:2;font-size:9px;cursor:pointer;padding:0}"
            ".pkb:active{background:#555}"
            ".foot{font-size:11px;color:#444;text-align:center;margin-top:8px}"
            "</style></head><body><div class='win'>"
            "<div class='bar'><div class='box'></div><div class='title'>MacPlus-Pet Control Panel</div></div>"
            "<div class='body'>");

  if (localServer.hasArg("saved")) {
    html += F("<div class='msg'>Impostazioni salvate e applicate!</div>");
  } else if (localServer.hasArg("recalib")) {
    html += F("<div class='msg'>Ricalibrazione GY-521 avviata: lascia fermo il Mac per 2s!</div>");
  } else if (localServer.hasArg("cured")) {
    html += F("<div class='msg'>Pet curato! Ora si sente benissimo!</div>");
  } else if (localServer.hasArg("wavmsg")) {
    String wm2 = localServer.arg("wavmsg");
    if (wm2 == "deleted")      html += F("<div class='msg'>Clip audio eliminata! Memoria Flash liberata.</div>");
    else if (wm2 == "cleared") html += F("<div class='msg'>Tutte le clip WAV eliminate! Flash audio vuota.</div>");
    else if (wm2 == "alarm")   html += F("<div class='msg'>Clip impostata come Suoneria Sveglia Personalizzata!</div>");
  }

  // Card 1: Stato live + Emotion Engine stile EMO
  html += F("<div class='card'><h3>Stato &amp; Emozioni</h3>");
  html += "<div class='kv'><span>Ora locale</span><b>" + nowStr + "</b></div>";
  html += "<div class='kv'><span>Stato Pet</span><b>" + String(getMoodLabel(currentMood)) + "</b></div>";
  html += "<div class='kv'><span>Umore</span><b>" + String(petHappiness) + "%</b></div>"
          "<div class='meter'><div style='width:" + String(petHappiness) + "%'></div></div>";
  html += "<div class='kv'><span>Energia</span><b>" + String(petEnergy) + "%</b></div>"
          "<div class='meter'><div style='width:" + String(petEnergy) + "%'></div></div>";
  html += "<div class='kv'><span>Meteo</span><b>" + weatherStr + "</b></div>";
  String deskProStr = deskProEnabled ? "ATTIVA" : "Spenta";
  if (hourlyValid) {
    if (rainInHours > 0) {
      const char *wKind = (rainAlertCode >= 600 && rainAlertCode < 700) ? "NEVE"
                          : ((rainAlertCode >= 200 && rainAlertCode < 300) ? "TEMPORALE" : "PIOGGIA");
      deskProStr += " &bull; " + String(wKind) + " tra " + String(rainInHours) + "h (" + String(rainAlertProb) + "%)!";
    } else {
      int8_t mn = hourlyTemp[0], mx = hourlyTemp[0];
      for (int k = 1; k < 6; k++) { if (hourlyTemp[k] < mn) mn = hourlyTemp[k]; if (hourlyTemp[k] > mx) mx = hourlyTemp[k]; }
      deskProStr += " &bull; 6h Asciutto (" + String(mn) + ".." + String(mx) + "&deg;C)";
    }
  }
  html += "<div class='kv'><span>Scrivania Pro</span><b>" + deskProStr + "</b></div>";
  if (weatherValid && dailyValid) {
    html += "<div class='kv'><span>Dettagli Meteo</span><b>Percep. " + String(weatherFeelsLike, 1) + "&deg;C &bull; Vento " +
            String(weatherWindKmh, 0) + " km/h &bull; " + String(weatherPressure) + " hPa &bull; UV " + String(weatherUvMax, 1) + "</b></div>";
  }
  html += "<div class='kv'><span>Festivit&agrave; (Auto)</span><b>" + String(getHolidayName(getActiveHoliday())) + "</b></div>";
  html += "<div class='kv'><span>Pomodoro</span><b>" + pomoStr + "</b></div>";
  String alarmStr = "Spenta";
  if (alarmRinging) {
    alarmStr = "STA SUONANDO!";
  } else if (alarmSnoozeActive) {
    long remS = max(0L, (long)(alarmSnoozeEndMs - millis()) / 1000L);
    alarmStr = "SNOOZE (" + String((remS + 59) / 60) + " min)";
  } else if (alarmEnabled) {
    alarmStr = "Attiva alle " + formatHHMM(alarmTimeMin) + (alarmRepeatDaily ? " (ogni giorno)" : " (una volta)");
  }
  html += "<div class='kv'><span>Sveglia</span><b>" + alarmStr + "</b></div>";
  if (alarmRinging || alarmSnoozeActive) {
    html += F("<div class='grid' style='grid-template-columns:repeat(2,1fr);margin:6px 0'>"
              "<a class='btn' href='/act?cmd=snooze_alarm'>Snooze 5 min</a>"
              "<a class='btn' href='/act?cmd=stop_alarm' style='background:#000;color:#fff'>Ferma Sveglia!</a></div>");
  }
  html += "<div class='kv'><span>Sensore GY-521</span><b>" + mpuStr + "</b></div>";
  if (apdsConnected) {
    html += "<div class='kv'><span>Sensore APDS-9960</span><b>OK | " + String(apdsLastGesture) + " (#" + String(apdsGestureCount) + " &bull; Prox " + String(apdsProx) + " / Base " + String(apdsBaseProx) + ")</b></div>";
  }
  String activeBtName = getEffectiveBleName();
  String bleStatusStr = !bleEnabled ? "Disattivo"
      : (bleAncsReady ? (String("iPhone (ANCS") + (bleAmsReady ? "+Musica" : "") + " &bull; Non lette: " + String((unsigned int)ancsUnreadCount) + ")")
         : (bleChronosMode ? "Android (Chronos BLE attivo!)"
            : (bleAndroidMode ? "Android (BLE Chronos/ANS/UART)"
               : (bleIphoneConnected ? "Connesso (Rilevamento...)" : ("Pronto: abbina \"" + htmlEscape(activeBtName) + "\"")))));
  html += "<div class='kv'><span>Bluetooth Telefono</span><b>" + bleStatusStr + "</b></div>";
  if (amsPlaying && amsNowPlayingDisp[0] != '\0') {
    html += "<div class='kv'><span>In riproduzione</span><b>" + htmlEscape(String(amsNowPlayingDisp)) + "</b></div>";
  }
  html += "<div class='kv'><span>WiFi / IP</span><b>" + WiFi.localIP().toString() + " (" + String(WiFi.RSSI()) + " dBm)</b></div>";
  html += F("</div>");

  // Card 1A: Menu Dedicato Tamagotchi & Crescita (Livello, XP, Cura Raffreddore, About Mac, Caffè/Snack)
  uint32_t xpInLv = 0, xpNeed = 300;
  uint32_t curLv = getPetLevelInfo(petXp, xpInLv, xpNeed);
  uint32_t xpPct = (xpNeed > 0) ? ((xpInLv * 100UL) / xpNeed) : 0;
  html += F("<div class='card'><h3>Tamagotchi &amp; Crescita</h3>");
  html += "<div class='kv'><span>Livello &amp; Grado</span><b>LV." + String(curLv) + " &bull; " + String(getPetRankTitle(curLv)) + "</b></div>";
  html += "<div class='kv'><span>Esperienza</span><b>" + String(petXp) + " XP (" + String(xpNeed - xpInLv) + " XP al LV." + String(curLv + 1) + ")</b></div>"
          "<div class='meter'><div style='width:" + String(xpPct) + "%'></div></div>";
  html += "<div class='kv'><span>Salute</span><b>" + String(petIsSick ? "RAFFREDDATO!" : "In forma") + "</b></div>";
  html += "<div class='kv'><span>Vita &amp; Coccole</span><b>" + String(petDaysAlive) + " gg &bull; " + String(petTotalPets) + " coccole</b></div>";
  html += "<div class='kv'><span>Record Giochi</span><b>Arc:" + String(arcadeHighScore) +
          " &bull; Spc:" + String(spaceHighScore) + " &bull; Brk:" + String(breakoutHighScore) +
          " &bull; Flp:" + String(catchHighScore) + " &bull; Sim:" + String(simonHighScore) + "</b></div>";
  html += F("<div class='grid' style='margin-top:8px;grid-template-columns:repeat(3,1fr)'>"
            "<a class='btn' href='/act?cmd=about'>About Mac</a>"
            "<a class='btn' href='/act?cmd=eat'>Dai Caff&egrave;/Snack</a>");
  if (petIsSick) {
    html += F("<a class='btn' href='/act?cmd=cure' style='background:#000;color:#fff'>Cura Raffreddore!</a>");
  } else {
    html += F("<a class='btn' href='/act?cmd=cure'>Cura Raffreddore</a>");
  }
  html += F("</div></div>");

  // Card 1B: Amici Vicini (MacNet ESP-NOW + Prossimità RSSI)
  char myIdHex[8];
  snprintf(myIdHex, sizeof(myIdHex), "0x%04X", myNodeId);
  String peerStr = "Nessun amico rilevato";
  if (peerOnline) {
    char pHex[8];
    snprintf(pHex, sizeof(pHex), "0x%04X", peerNodeId);
    int rssiVal = (int)round(peerRssiSmooth);
    bool nearOk = (rssiVal >= socialRssiMin);
    peerStr = "Online (" + String(pHex) + ") &bull; " + String(rssiVal) + " dBm (" + String(nearOk ? "VICINO" : "LONTANO") + ")";
  }
  String sideLabel = (getEffectiveSide() == 1) ? "Sinistra" : "Destra";
  if (myDeskPos == 0) sideLabel += " (Auto)";

  html += F("<div class='card'><h3>Amici Vicini (ESP-NOW)</h3>");
  html += "<div class='kv'><span>Il mio ID / Voce</span><b>" + String(myIdHex) + " &bull; Pitch " + String(myVoicePitch, 2) + "x</b></div>";
  html += "<div class='kv'><span>Lato Scrivania</span><b>" + sideLabel + "</b></div>";
  html += "<div class='kv'><span>Amico ESP-NOW</span><b>" + peerStr + "</b></div>";
  html += F("<div class='grid' style='margin-top:8px;grid-template-columns:repeat(3,1fr)'>"
            "<a class='btn' href='/act?cmd=soc_hello'>Saluta</a>"
            "<a class='btn' href='/act?cmd=soc_pong'>Ping-Pong 2x</a>"
            "<a class='btn' href='/act?cmd=soc_laser'>Laser 2x</a>"
            "<a class='btn' href='/act?cmd=soc_bomb'>Patata 2x</a>"
            "<a class='btn' href='/act?cmd=soc_rps'>Morra 2x</a>"
            "<a class='btn' href='/act?cmd=soc_dice'>Dadi 2x</a>"
            "<a class='btn' href='/act?cmd=soc_copycat'>Scimmieggia</a>"
            "<a class='btn' href='/act?cmd=soc_tug'>Tiro Fune 2x</a>"
            "<a class='btn' href='/act?cmd=soc_party'>DJ Party 2x</a>"
            "<a class='btn' href='/act?cmd=soc_jukebox'>Concerto 2x</a>"
            "</div></div>");

  // Card 2: Telecomando rapido & Mini-Giochi EMO
  html += F("<div class='card'><h3>Telecomando &amp; Giochi EMO</h3><div class='grid'>"
            "<a class='btn' href='/act?cmd=talk'>Parlami!</a>"
            "<a class='btn' href='/act?cmd=story'>Mini-Storia!</a>"
            "<a class='btn' href='/act?cmd=knock'>Bussa!</a>"
            "<a class='btn' href='/act?cmd=bttf'>Ritorno Futuro</a>"
            "<a class='btn' href='/act?cmd=pet'>Carezza</a>"
            "<a class='btn' href='/act?cmd=music'>DJ / Musica</a>"
            "<a class='btn' href='/act?cmd=magic'>Magia</a>"
            "<a class='btn' href='/act?cmd=gaming'>Gaming</a>"
            "<a class='btn' href='/act?cmd=arcade'>Arcade A/B</a>"
            "<a class='btn' href='/act?cmd=space'>Space Mac</a>"
            "<a class='btn' href='/act?cmd=breakout'>Breakout</a>"
            "<a class='btn' href='/act?cmd=catch'>Acchiappa!</a>"
            "<a class='btn' href='/act?cmd=simon'>Simon Colori</a>"
            "<a class='btn' href='/act?cmd=8ball'>Magic 8-Ball</a>"
            "<a class='btn' href='/act?cmd=saver'>Salvaschermo</a>"
            "<a class='btn' href='/act?cmd=rps'>Sasso-Carta</a>"
            "<a class='btn' href='/act?cmd=dice'>Lancia Dado</a>"
            "<a class='btn' href='/act?cmd=mac'>Happy Mac</a>"
            "<a class='btn' href='/act?cmd=weather'>Meteo</a>"
            "<a class='btn' href='/act?cmd=deskpro'>Previsioni Ore</a>"
            "<a class='btn' href='/act?cmd=toggle_deskpro'>");
  html += deskProEnabled ? F("Scrivania Pro: ON") : F("Scrivania Pro: OFF");
  html += F("</a><a class='btn' href='/act?cmd=clock'>Orologio</a>"
            "<a class='btn' href='/act?cmd=starwars'>Star Wars</a>"
            "<a class='btn' href='/act?cmd=stranger'>Stranger</a>"
            "<a class='btn' href='/act?cmd=matrix'>Matrix</a>"
            "<a class='btn' href='/act?cmd=pingpong'>Ping Pong</a>"
            "<a class='btn' href='/act?cmd=pomo'>");
  html += pomodoroActive ? F("Stop Pomo") : F("Pomodoro");
  html += F("</a><a class='btn' href='/act?cmd=refresh_weather'>Agg. Meteo</a>"
            "<a class='btn' href='/act?cmd=recalib'>Ricalibra GY</a>"
            "<a class='btn' href='/act?cmd=test_slam'>Test Impatto</a>"
            "<a class='btn' href='/debug'>Debug GY Live</a>"
            "<a class='btn' href='/act?cmd=toggle_oled'>");
  html += oledIsOff ? F("Accendi OLED") : F("Spegni OLED");
  html += F("</a></div></div>");

  // Card 2A: Festività Automatiche (Calendario NTP + Pasqua/Carnevale auto-calcolati + Anteprima)
  html += F("<div class='card'><h3>Festivit&agrave; Automatiche &amp; Anteprima</h3>");
  html += "<div class='kv'><span>Periodo Rilevato</span><b>" + String(getHolidayName(getActiveHoliday())) + "</b></div>";
  html += "<div class='kv'><span>Frequenza Jingle</span><b>" +
          (holidayCameoMins > 0 ? ("Ogni " + String(holidayCameoMins) + " min") : String("Spento (solo manuale)")) +
          "</b></div>";
  html += F("<div class='grid' style='margin-top:6px;grid-template-columns:repeat(3,1fr)'>"
            "<a class='btn' href='/act?cmd=hol_1'>Capodanno</a>"
            "<a class='btn' href='/act?cmd=hol_2'>Befana</a>"
            "<a class='btn' href='/act?cmd=hol_3'>Mac 1984</a>"
            "<a class='btn' href='/act?cmd=hol_4'>S.Valentino</a>"
            "<a class='btn' href='/act?cmd=hol_5'>Carnevale</a>"
            "<a class='btn' href='/act?cmd=hol_6'>Pasqua</a>"
            "<a class='btn' href='/act?cmd=hol_7'>Estate</a>"
            "<a class='btn' href='/act?cmd=hol_8'>Halloween</a>"
            "<a class='btn' href='/act?cmd=hol_9'>Natale!</a>"
            "</div></div>");

  // Card 2B: Audio Studio (Jukebox Chiptune 4 Voci + Orchestra 4+4 in 2x + Brani Stagionali Auto!)
  uint8_t curHolJb = getActiveHoliday();
  html += F("<div class='card'><h3>Audio Studio (MAX98357A)</h3>");
  html += "<div class='kv'><span>Jukebox Automatico</span><b>" +
          (jukeboxAutoEnabled ? ("Attivo (ogni " + String(jukeboxAutoMins) + " min)") : String("Spento")) +
          "</b></div>";
  html += F("<label style='margin-top:2px'>Jukebox Classici (4 Voci &bull; 4+4 in Concerto 2x)</label>"
            "<div class='grid'>"
            "<a class='btn' href='/act?cmd=jb0'>Marcia Imp.</a>"
            "<a class='btn' href='/act?cmd=jb1'>Popcorn 8-Bit</a>"
            "<a class='btn' href='/act?cmd=jb2'>Stranger 80s</a>"
            "<a class='btn' href='/act?cmd=jb3'>Indiana Jones</a>"
            "<a class='btn' href='/act?cmd=jb4'>Super Mario</a>"
            "<a class='btn' href='/act?cmd=jb5'>Tetris 8-Bit</a>"
            "<a class='btn' href='/act?cmd=matrix_real'>Clubbed Death</a>"
            "</div>");
  if (curHolJb > 0) {
    html += "<label style='margin-top:8px'>Brani Festivit&agrave; Attiva: " + String(getHolidayName(curHolJb)) + "</label><div class='grid'>";
    for (int i = 0; i < JUKEBOX_COUNT; i++) {
      if (jukeboxTracks[i].holidayId == curHolJb) {
        html += "<a class='btn' href='/act?cmd=jb" + String(i) + "'>" + htmlEscape(String(jukeboxTracks[i].title)) + "</a>";
      }
    }
    html += F("</div>");
  }
  html += F("<div class='grid' style='grid-template-columns:repeat(2,1fr);margin-top:8px'>"
            "<a class='btn' href='/act?cmd=soc_jukebox'>Concerto 2x (4+4!)</a>"
            "<a class='btn' href='/act?cmd=stop_audio' style='background:#000;color:#fff'>Stop Audio</a></div>");
  html += F("<details style='margin-top:8px;border:1px solid #000;padding:6px 8px'><summary style='cursor:pointer;font-size:12px;font-weight:700'>Archivio Brani Altre Festivit&agrave; (27 brani)</summary><div class='grid' style='margin-top:6px'>");
  for (int i = 0; i < JUKEBOX_COUNT; i++) {
    if (jukeboxTracks[i].holidayId > 0 && jukeboxTracks[i].holidayId != curHolJb) {
      html += "<a class='btn' style='font-size:11px;padding:6px 4px' href='/act?cmd=jb" + String(i) + "'>" + htmlEscape(String(jukeboxTracks[i].title)) + "</a>";
    }
  }
  html += F("</div></details>");
  html += F("<label style='margin-top:10px'>Strumento Theremin 6-DOF &amp; Mini Tastiera Live</label>"
            "<div class='grid' style='grid-template-columns:repeat(2,1fr);margin-bottom:6px'>"
            "<a class='btn' href='/act?cmd=theremin'>");
  html += thereminActive ? F("Stop Theremin") : F("Theremin 6D!");
  html += F("</a><a class='btn' href='/act?cmd=chime_test'>Test Carillon</a></div>"
            "<div class='piano'>"
            "<button type='button' class='pk' onpointerdown='pn(261.63)'>Do</button>"
            "<button type='button' class='pk' onpointerdown='pn(293.66)'>Re</button>"
            "<button type='button' class='pk' onpointerdown='pn(329.63)'>Mi</button>"
            "<button type='button' class='pk' onpointerdown='pn(349.23)'>Fa</button>"
            "<button type='button' class='pk' onpointerdown='pn(392.00)'>Sol</button>"
            "<button type='button' class='pk' onpointerdown='pn(440.00)'>La</button>"
            "<button type='button' class='pk' onpointerdown='pn(493.88)'>Si</button>"
            "<button type='button' class='pk' onpointerdown='pn(523.25)'>Do5</button>"
            "<button type='button' class='pkb' style='left:8.2%' onpointerdown='pn(277.18)'>#</button>"
            "<button type='button' class='pkb' style='left:20.7%' onpointerdown='pn(311.13)'>#</button>"
            "<button type='button' class='pkb' style='left:45.7%' onpointerdown='pn(369.99)'>#</button>"
            "<button type='button' class='pkb' style='left:58.2%' onpointerdown='pn(415.30)'>#</button>"
            "<button type='button' class='pkb' style='left:70.7%' onpointerdown='pn(466.16)'>#</button>"
            "</div>"
            "<script>function pn(f){fetch('/note?f='+f+'&d=340').catch(()=>{});}</script>"
            "</div>");

  // Card 2C: Audio WAV Personalizzato su Flash 1 MB (LittleFS) + Effetto Voce Chipmunk / Elio / Profondo!
  html += F("<div class='card'><h3>Audio WAV &amp; Voce Chipmunk (Flash)</h3>");
  if (!littleFsReady) {
    html += F("<div class='kv'><span>Memoria Flash Audio</span><b>Non inizializzata</b></div>");
  } else {
    size_t totB = LittleFS.totalBytes();
    size_t useB = LittleFS.usedBytes();
    size_t freeB = (totB > useB) ? (totB - useB) : 0;
    int pctUse = (totB > 0) ? (int)((useB * 100UL) / totB) : 0;
    int freeSec = (int)(freeB / 16000UL);
    html += "<div class='kv'><span>Spazio Usato / Totale</span><b>" + String((unsigned)(useB / 1024UL)) + " / " +
            String((unsigned)(totB / 1024UL)) + " KB (liberi ~" + String(freeSec) + "s)</b></div>"
            "<div class='meter'><div style='width:" + String(constrain(pctUse, 0, 100)) + "%'></div></div>";

    html += "<div style='font-size:12px;color:#333;margin-bottom:6px'>Effetto salvato per Sveglia WAV: <b>" +
            String(wavFxShortLabel((uint8_t)savedWavFx)) + "</b> (tocca un filtro sotto per testarlo subito!)</div>";

    // Lista clip salvate in /wav/ con 5 tasti effetto 1-tap + Sveglia + Elimina!
    int wavCount = 0;
    File wDir = LittleFS.open("/wav");
    if (wDir && wDir.isDirectory()) {
      File wf = wDir.openNextFile();
      while (wf) {
        if (!wf.isDirectory()) {
          String fn = String(wf.name());
          int sl = fn.lastIndexOf('/');
          if (sl >= 0) fn = fn.substring(sl + 1);
          size_t fsz = wf.size();
          float sec = (fsz > 44) ? ((float)(fsz - 44) / 16000.0f) : 0.0f;
          bool isAl = (alarmWavFile.length() > 0 && alarmWavFile.equalsIgnoreCase(fn));
          String escFn = htmlEscape(fn);
          html += "<div style='border:1px solid #000;padding:6px 8px;margin-bottom:6px'>"
                  "<div class='kv'><span><b>" + escFn + (isAl ? " [SVEGLIA]" : "") + "</b></span>"
                  "<span>" + String((unsigned)((fsz + 1023) / 1024)) + " KB (~" + String(sec, 1) + "s)</span></div>"
                  "<div class='grid' style='margin-top:4px;grid-template-columns:repeat(5,1fr);gap:4px'>"
                  "<button type='button' class='btn' style='padding:6px 2px;font-size:11px' onclick=\"pw('" + escFn + "',0)\">Norm</button>"
                  "<button type='button' class='btn' style='padding:6px 2px;font-size:11px' onclick=\"pw('" + escFn + "',1)\">Chipm</button>"
                  "<button type='button' class='btn' style='padding:6px 2px;font-size:11px' onclick=\"pw('" + escFn + "',2)\">Elio</button>"
                  "<button type='button' class='btn' style='padding:6px 2px;font-size:11px' onclick=\"pw('" + escFn + "',3)\">Vader</button>"
                  "<button type='button' class='btn' style='padding:6px 2px;font-size:11px' onclick=\"pw('" + escFn + "',4)\">Robot</button>"
                  "</div>"
                  "<div class='grid' style='margin-top:5px;grid-template-columns:repeat(2,1fr)'>"
                  "<a class='btn' href='/wav_alarm?f=" + urlEncode(fn) + "'>Usa come Sveglia</a>"
                  "<a class='btn' href='/wav_del?f=" + urlEncode(fn) + "' style='background:#000;color:#fff'>Elimina</a>"
                  "</div></div>";
          wavCount++;
        }
        wf.close();
        wf = wDir.openNextFile();
      }
      wDir.close();
    }
    if (wavCount == 0) {
      html += F("<div style='font-size:12px;color:#555;margin:4px 0 8px'>Nessuna clip salvata. Carica un file .wav/.mp3/.m4a qui sotto!</div>");
    } else {
      html += F("<div class='grid' style='grid-template-columns:repeat(2,1fr);margin-bottom:8px'>"
                "<a class='btn' href='/act?cmd=stop_audio'>Stop Audio</a>"
                "<a class='btn' href='/wav_clear' onclick=\"return confirm('Eliminare tutte le clip WAV?')\">Svuota Tutti</a></div>");
    }

    html += F("<label>Carica Audio (.wav / .mp3 / .m4a / Memo Vocale)</label>"
              "<input type='file' id='wf' accept='audio/*' style='width:100%;font-size:13px;margin-bottom:6px'>"
              "<input type='text' id='wn' maxlength='14' placeholder='Nome clip opzionale (es. ciao)' style='margin-bottom:6px'>"
              "<button type='button' class='btn btn-primary' style='margin-top:2px' onclick='upW()'>Converti 16kHz &amp; Salva</button>"
              "<div id='ws' style='font-size:12px;font-weight:700;margin-top:6px;text-align:center'></div>"
              "<script>"
              "async function pw(f,fx){var st=document.getElementById('ws');st.innerText='Avvio...';"
              "try{var r=await fetch('/wav_play?f='+encodeURIComponent(f)+'&fx='+fx+'&t='+Date.now(),{cache:'no-store'});"
              "st.innerText=await r.text();}catch(e){st.innerText='Errore rete';}}"
              "async function upW(){"
              "var inp=document.getElementById('wf'),st=document.getElementById('ws');"
              "if(!inp.files||!inp.files[0]){st.innerText='Seleziona prima un file audio!';return;}"
              "try{"
              "var file=inp.files[0];st.innerText='Decodifica audio...';"
              "var ab=await file.arrayBuffer();"
              "var AC=window.AudioContext||window.webkitAudioContext;"
              "var ac=new AC();var buf=await ac.decodeAudioData(ab);"
              "var sr=buf.sampleRate,ch0=buf.getChannelData(0),ch1=(buf.numberOfChannels>1)?buf.getChannelData(1):null;"
              "var maxS=Math.min(Math.floor(buf.length*16000/sr),16000*42);"
              "var ratio=buf.length/maxS,pk=0.01,tmp=new Float32Array(maxS);"
              "for(var i=0;i<maxS;i++){var p=i*ratio,j=p|0,fr=p-j,j2=Math.min(j+1,buf.length-1);"
              "var v=ch0[j]+(ch0[j2]-ch0[j])*fr;"
              "if(ch1){v=(v+(ch1[j]+(ch1[j2]-ch1[j])*fr))*0.5;}"
              "tmp[i]=v;var av=Math.abs(v);if(av>pk)pk=av;}"
              "var g=0.96/pk,wav=new Uint8Array(44+maxS),dv=new DataView(wav.buffer);"
              "var wr=function(o,s){for(var k=0;k<s.length;k++)wav[o+k]=s.charCodeAt(k);};"
              "wr(0,'RIFF');dv.setUint32(4,36+maxS,true);wr(8,'WAVE');wr(12,'fmt ');"
              "dv.setUint32(16,16,true);dv.setUint16(20,1,true);dv.setUint16(22,1,true);"
              "dv.setUint32(24,16000,true);dv.setUint32(28,16000,true);dv.setUint16(32,1,true);dv.setUint16(34,8,true);"
              "wr(36,'data');dv.setUint32(40,maxS,true);"
              "for(var i=0;i<maxS;i++){var s=Math.round(tmp[i]*g*127)+128;wav[44+i]=s<0?0:(s>255?255:s);}"
              "var nm=(document.getElementById('wn').value||file.name||'clip').replace(/\\.[^.]+$/,'');"
              "st.innerText='Carico '+Math.round(wav.length/1024)+' KB ('+(maxS/16000).toFixed(1)+'s)...';"
              "var fd=new FormData();fd.append('file',new Blob([wav],{type:'audio/wav'}),nm+'.wav');"
              "var r=await fetch('/wav_upload?name='+encodeURIComponent(nm),{method:'POST',body:fd});"
              "if(r.ok){st.innerText='Salvato! Ricarico...';setTimeout(()=>location.reload(),450);}"
              "else{st.innerText='Errore: '+(await r.text());}"
              "if(ac.close)ac.close();"
              "}catch(e){st.innerText='Errore conversione: '+e.message;}"
              "}</script>");
  }
  html += F("</div>");

  // Card 3: Form impostazioni
  html += F("<form method='POST' action='/save'>");
  html += F("<div class='card'><h3>Notte &amp; Spegnimento OLED</h3>");
  html += "<label class='chk'><input type='checkbox' name='night_mode' value='1'";
  if (nightModeEnabled) html += " checked";
  html += F("> Attiva Modalit&agrave; Notte automatica</label>");

  html += F("<div class='row'><div><label>Spegnimento / Notte</label>"
            "<input type='time' name='night_start' value='");
  html += formatHHMM(nightStartMin);
  html += F("'></div><div><label>Riaccensione / Sveglia</label>"
            "<input type='time' name='night_end' value='");
  html += formatHHMM(nightEndMin);
  html += F("'></div></div>");

  html += "<label class='chk'><input type='checkbox' name='night_oled' value='1'";
  if (nightOledOff) html += " checked";
  html += F("> Spegni del tutto l'OLED di notte (altrimenti Zzz)</label></div>");

  html += F("<div class='card'><h3>Sveglia Classic Mac</h3>");
  html += "<label class='chk'><input type='checkbox' name='alarm_en' value='1'";
  if (alarmEnabled) html += " checked";
  html += F("> Attiva Sveglia (riaccende anche l'OLED di notte!)</label>");
  html += F("<div class='row'><div><label>Orario Sveglia</label>"
            "<input type='time' name='alarm_time' value='");
  html += formatHHMM(alarmTimeMin);
  html += F("'></div><div><label>Suoneria Sveglia</label>"
            "<select name='alarm_snd' style='width:100%;padding:8px;border:1.5px solid #000;background:#fff;font-size:14px'>"
            "<option value='0'");
  if (alarmSoundMode == 0) html += " selected";
  html += F(">Sveglia Classica Mac</option><option value='1'");
  if (alarmSoundMode == 1) html += " selected";
  html += F(">Popcorn 8-Bit</option><option value='2'");
  if (alarmSoundMode == 2) html += " selected";
  html += F(">Marcia Imperiale</option><option value='3'");
  if (alarmSoundMode == 3) html += " selected";
  html += F(">Super Mario 8-Bit</option><option value='4'");
  if (alarmSoundMode == 4) html += " selected";
  html += F(">Tetris 8-Bit</option><option value='5'");
  if (alarmSoundMode == 5) html += " selected";
  html += F(">Carillon Dolce</option><option value='6'");
  if (alarmSoundMode == 6) html += " selected";
  html += F(">Audio WAV Personalizzato</option></select></div></div>");
  html += "<label class='chk'><input type='checkbox' name='alarm_rep' value='1'";
  if (alarmRepeatDaily) html += " checked";
  html += F("> Ripeti ogni giorno (altrimenti una sola volta)</label>"
            "<div class='grid' style='grid-template-columns:repeat(2,1fr);margin-top:6px'>"
            "<a class='btn' href='/act?cmd=test_alarm'>Test Sveglia</a>"
            "<a class='btn' href='/act?cmd=stop_alarm'>Ferma / Annulla</a>"
            "</div></div>");

  html += F("<div class='card'><h3>Fisica GY-521 (Lancio Occhi)</h3>");
  html += F("<label>Sensibilit&agrave; Impatto Cornice</label>"
            "<select name='gy_sens' style='width:100%;padding:8px;border:1.5px solid #000;background:#fff;font-size:14px'>"
            "<option value='1'");
  if (gySensitivity == 1) html += " selected";
  html += F(">Bassa (serve uno scatto molto deciso)</option><option value='2'");
  if (gySensitivity == 2) html += " selected";
  html += F(">Normale / Media (consigliata)</option><option value='3'");
  if (gySensitivity == 3) html += " selected";
  html += F(">Alta (pi&ugrave; reattivo)</option></select>");
  html += F("<label>Asse Orizzontale (Destra / Sinistra)</label>"
            "<select name='gy_axis_x' style='width:100%;padding:8px;border:1.5px solid #000;background:#fff;font-size:14px'>"
            "<option value='0'");
  if (gyAxisX == 0) html += " selected";
  html += F(">Auto (Z)</option><option value='1'");
  if (gyAxisX == 1) html += " selected";
  html += F(">Asse X (prova se Dx/Sx non prende)</option><option value='2'");
  if (gyAxisX == 2) html += " selected";
  html += F(">Asse Z</option></select>");
  html += "<div class='row'><label class='chk'><input type='checkbox' name='gy_inv_x' value='1'";
  if (gyInvertX) html += " checked";
  html += F("> Inverti X (Dx/Sx)</label><label class='chk'><input type='checkbox' name='gy_inv_y' value='1'");
  if (gyInvertY) html += " checked";
  html += F("> Inverti Y (Su/Gi&ugrave;)</label></div></div>");

  html += F("<div class='card'><h3>Hardware &amp; Sensori (Standard / 1.3&quot; Big)</h3>");
  html += F("<label>Tipo Display OLED (128x64 I2C 0x3C)</label>"
            "<select name='oled_type' style='width:100%;padding:8px;border:1.5px solid #000;background:#fff;font-size:14px'>"
            "<option value='0'");
  if (oledType == 0) html += " selected";
  html += F(">SSD1306 0,96&quot; (Versione Standard)</option><option value='1'");
  if (oledType == 1) html += " selected";
  html += F(">SH1106 1,3&quot; (Versione Grande)</option></select>");
  html += "<label class='chk'><input type='checkbox' name='dual_touch' value='1'";
  if (dualTouchEnabled) html += " checked";
  html += F("> Doppio Touch Testa (GPIO 3 SX: 2x Orologio | GPIO 1 DX: 2x Meteo | carezza &amp; 2 mani)</label>");
  html += "<label class='chk'><input type='checkbox' name='apds_en' value='1'";
  if (apdsEnabled) html += " checked";
  html += String("> Sensore Gesture APDS-9960 (0x39: ") + (apdsConnected ? "RILEVATO!" : "non montato") + ")</label>";
  html += F("<label>Rotazione Sensore APDS-9960 (guardando fronte IR)</label>"
            "<select name='apds_rot' style='width:100%;padding:8px;border:1.5px solid #000;background:#fff;font-size:14px'>"
            "<option value='0'");
  if (apdsRot == 0) html += " selected";
  html += F(">0&deg; (Dritto)</option><option value='1'");
  if (apdsRot == 1) html += " selected";
  html += F(">90&deg; Orario (Destra)</option><option value='2'");
  if (apdsRot == 2) html += " selected";
  html += F(">180&deg; (Capovolto)</option><option value='3'");
  if (apdsRot == 3) html += " selected";
  html += F(">270&deg; Orario (Sinistra)</option></select>");
  html += "<label class='chk'><input type='checkbox' name='apds_dark' value='1'";
  if (apdsDarkSleep) html += " checked";
  html += F("> APDS-9960: Buio stanza = Modalit&agrave; Sonno automatica</label>");
  html += "<label>Soglia Luce Sonno APDS: <span id='dv'>" + String(apdsDarkThreshold) +
          "</span> (Dorme &le; <span id='dd'>" + String(apdsDarkThreshold) +
          "</span> &bull; Sveglia &gt; <span id='dw'>" + String(apdsDarkThreshold) + "</span>" +
          (apdsConnected ? (" &bull; Luce ora: <b>" + String(apdsClear) + "</b>") : String("")) + ")</label>"
          "<input type='range' name='apds_dth' min='1' max='250' step='1' value='" + String(apdsDarkThreshold) +
          "' oninput=\"var v=+this.value;document.getElementById('dv').innerText=v;document.getElementById('dd').innerText=v;document.getElementById('dw').innerText=v\">"
          "<div style='font-size:11px;color:#444;margin:-2px 0 6px'>1-5 = buio pesto &bull; 10-22 = penombra &bull; 80-150 = stanza poco illuminata (debounce 1,2s anti-sfarfallio)</div>";
  if (apdsConnected) {
    html += F("<label style='margin-top:8px'>Apprendimento Colori RGB (tieni la card a 2-4 cm dal floppy e premi: attendi 1,2s)</label>"
              "<div class='grid' style='grid-template-columns:repeat(3,1fr)'>");
    const char* cNames[6] = {"Rosso", "Verde", "Blu", "Giallo", "Viola", "Mano"};
    for (int i = 0; i < 6; i++) {
      html += "<a class='btn' href='/act?cmd=cal_c" + String(i) + "'>" + String(cNames[i]) + (apdsColors[i].custom ? " *" : "") + "</a>";
    }
    html += F("</div><p style='font-size:11px;margin:6px 0;color:#222'>");
    for (int i = 0; i < 6; i++) {
      html += String(cNames[i]) + ": <b>" + String(apdsColors[i].r) + "," + String(apdsColors[i].g) + "," + String(apdsColors[i].b) +
              "</b>" + (apdsColors[i].custom ? " (salvato)" : " (def)") + (i == 2 ? "<br>" : (i < 5 ? " &bull; " : ""));
    }
    html += "<br>Ultimo evento APDS: <b>" + htmlEscape(String(apdsLastGesture)) + "</b> (Luce:" + String(apdsClear) + ")</p>";
    html += F("<div style='margin-top:4px'><a class='btn' href='/act?cmd=cal_reset' style='width:100%'>Reset Colori Default</a></div>");
  }
  html += F("</div>");

  html += F("<div class='card'><h3>Rete Amici (ESP-NOW &amp; Nome)</h3>");
  html += "<label>Hostname mDNS (es. macplus o macplus2)</label>"
          "<input type='text' name='hostname' maxlength='23' value='" + htmlEscape(String(savedHostname)) + "'>";
  html += F("<label>Posizione sulla Scrivania</label>"
            "<select name='desk_pos' style='width:100%;padding:8px;border:1.5px solid #000;background:#fff;font-size:14px'>"
            "<option value='0'");
  if (myDeskPos == 0) html += " selected";
  html += F(">Auto (negoziato via ID)</option><option value='1'");
  if (myDeskPos == 1) html += " selected";
  html += F(">Sinistra (amico a destra)</option><option value='2'");
  if (myDeskPos == 2) html += " selected";
  html += F(">Destra (amico a sinistra)</option></select>");
  html += "<label class='chk'><input type='checkbox' name='soc_en' value='1'";
  if (socialEnabled) html += " checked";
  html += F("> Attiva interazione tra MacPlus (ESP-NOW)</label>");
  html += "<label class='chk'><input type='checkbox' name='soc_prox' value='1'";
  if (socialProximityOnly) html += " checked";
  html += F("> Solo se vicini (Prossimit&agrave; RSSI)</label>");
  html += "<label>Soglia Prossimit&agrave; RSSI: <span id='rv'>" + String(socialRssiMin) + "</span> dBm (pi&ugrave; alto = pi&ugrave; vicino)</label>"
          "<input type='range' name='soc_rssi' min='-75' max='-35' value='" + String(socialRssiMin) +
          "' oninput=\"document.getElementById('rv').innerText=this.value\">";
  html += "<label>Intervallo Giochi Spontanei tra MacPlus (secondi, 0=Solo manuale, 15-3600)</label>"
          "<input type='number' name='soc_int' min='0' max='3600' step='5' value='" + String(socialGameIntervalSec) + "'>"
          "<div style='font-size:11px;color:#444;margin:-2px 0 4px'>0 = solo da Dashboard &bull; 30 = frequente &bull; 65 = default (~1 min) &bull; 300 = 5 min &bull; 600 = 10 min (sincronizzato su entrambi!)</div></div>";

  char defBtBuf[16];
  snprintf(defBtBuf, sizeof(defBtBuf), "MacPet-%04X", (unsigned)myNodeId);
  html += F("<div class='card'><h3>Bluetooth (iPhone &amp; Android)</h3>");
  html += "<div class='kv'><span>Nome BT in abbinamento</span><b>" + htmlEscape(activeBtName) + "</b></div>";
  html += "<label>Nome Bluetooth personalizzato (vuoto = auto " + String(defBtBuf) + ")</label>"
          "<input type='text' name='ble_name' maxlength='20' placeholder='Auto: " + String(defBtBuf) + "' value='" + htmlEscape(String(bleCustomName)) + "'>"
          "<div style='font-size:11px;color:#444;margin:-2px 0 6px'>Al salvataggio il MacPlus si riavvia in 2s per applicare il nuovo nome BT (se il telefono lo ha gi&agrave; in cache, chiudi/riapri Bluetooth sul telefono). Entro 11 caratteri mantiene l'auto-ricerca Chronos.</div>";
  html += "<label class='chk'><input type='checkbox' name='ble_en' value='1'";
  if (bleEnabled) html += " checked";
  html += F("> Attiva notifiche &amp; musica via Bluetooth (iPhone ANCS + Android BLE)</label>");
  html += "<label class='chk'><input type='checkbox' name='ble_pres' value='1'";
  if (blePresenceAuto) html += " checked";
  html += F("> Presenza Automatica (spegni OLED se lontano &gt;3 min)</label>");
  html += "<label class='chk'><input type='checkbox' name='ble_sms_wa' value='1'";
  if (bleOnlySmsWa) html += " checked";
  html += F("> Notifiche solo SMS &amp; WhatsApp (ignora tutte le altre app)</label>");
  html += "<label>Contatti VIP (cuoricini, separati da virgola)</label>"
          "<input type='text' name='ble_vip' maxlength='63' placeholder='es. Maria, Mamma, Luca' value='" + htmlEscape(String(bleVipContacts)) + "'>";
  html += "<p style='font-size:12px;margin:6px 0 8px;color:#333'><b>iPhone:</b> abbina &quot;<b>" + htmlEscape(activeBtName) + "</b>&quot; (ANCS+Musica nativi). <b>Android:</b> usa l'app gratuita <b>Chronos</b> (Play Store, plug-and-play) oppure MacroDroid/Gadgetbridge (ANS <code>0x1811</code> / UART <code>6E400002</code>) o HTTP <code>/notify</code>.<br>Chiamata: <b>1x</b> Rifiuta &bull; <b>Hold</b> Rispondi. Musica DJ: <b>1x</b> Play/Pausa &bull; <b>2x</b> Succ.</p>"
            "<div class='grid' style='grid-template-columns:repeat(3,1fr);margin-bottom:8px'>"
            "<a class='btn' href='/act?cmd=ams_prev'>&laquo; Prec</a>"
            "<a class='btn' href='/act?cmd=ams_play'>Play/Pausa</a>"
            "<a class='btn' href='/act?cmd=ams_next'>Succ &raquo;</a>"
            "</div>"
            "<div class='grid' style='grid-template-columns:repeat(2,1fr)'>"
            "<a class='btn' href='/act?cmd=test_ble'>Test Notifica</a>"
            "<a class='btn' href='/act?cmd=ble_unpair' style='background:#000;color:#fff' onclick=\"return confirm('Dissociare il telefono e azzerare le chiavi Bluetooth? (Poi rimuovi il dispositivo anche dalle Impostazioni Bluetooth del telefono)')\">Dissocia BT</a>"
            "</div>"
            "<button class='btn btn-primary' type='submit' style='margin-top:8px'>Salva Nome &amp; Opzioni BT</button></div>";

  html += F("<div class='card'><h3>Audio &amp; Meteo</h3>");
  html += "<label>Volume Audio: <span id='vv'>" + String(savedVolume) + "</span>%</label>"
          "<input type='range' name='volume' min='0' max='100' value='" + String(savedVolume) +
          "' oninput=\"document.getElementById('vv').innerText=this.value\">";
  html += "<label class='chk'><input type='checkbox' name='chime_en' value='1'";
  if (hourlyChimeEnabled) html += " checked";
  html += F("> Rintocco carillon a ogni ora esatta (solo di giorno)</label>");
  html += "<label class='chk'><input type='checkbox' name='jb_auto_en' value='1'";
  if (jukeboxAutoEnabled) html += " checked";
  html += F("> Jukebox automatico (suona 1 brano a rotazione di giorno)</label>");
  html += "<label>Intervallo Jukebox Automatico (minuti, 1-180)</label>"
          "<input type='number' name='jb_auto_min' min='1' max='180' value='" + String(jukeboxAutoMins) + "'>";
  html += "<label>Intervallo Jingle Festivit&agrave; (minuti, 0=Spento, 1-180)</label>"
          "<input type='number' name='hol_min' min='0' max='180' value='" + String(holidayCameoMins) + "'>";
  html += F("<label>Personalit&agrave; &amp; Ritmo Gag (Attesa tra una gag sonora e l'altra)</label>"
            "<select name='talk_lvl' style='width:100%;padding:8px;border:1.5px solid #000;background:#fff;font-size:14px'>"
            "<option value='0'");
  if (talkLevel == 0) html += " selected";
  html += F(">Silenzioso (solo tocchi, urti e notifiche)</option><option value='1'");
  if (talkLevel == 1) html += " selected";
  html += F(">Introverso (1 gag ogni ~90 sec)</option><option value='2'");
  if (talkLevel == 2) html += " selected";
  html += F(">Loquace (1 gag ogni ~30 sec - consigliato)</option><option value='3'");
  if (talkLevel == 3) html += " selected";
  html += F(">Chiacchierone (1 gag ogni ~15 sec)</option><option value='4'");
  if (talkLevel == 4) html += " selected";
  html += F(">Logorroico (1 gag ogni ~7 sec)</option></select>");

  html += "<label class='chk'><input type='checkbox' name='desk_pro' value='1'";
  if (deskProEnabled) html += " checked";
  html += F("> Modalit&agrave; Scrivania Pro (alterna micro-widget previsioni prossime 6 ore &amp; avviso ombrellino)</label>");
  html += "<label>Citt&agrave; Meteo (es. Roma, Milano, London,GB)</label>"
          "<input type='text' name='city' maxlength='39' value='" + htmlEscape(String(savedCity)) + "'>";

  html += F("<label>OpenWeather API Key (opzionale &mdash; se vuota usa Open-Meteo Gratis!)</label>"
            "<input type='password' name='api_key' maxlength='59' placeholder='");
  html += (savedApiKey.length() > 0) ? F("API Key salvata (lascia vuoto per mantenerla)") : F("Opzionale: vuoto = Open-Meteo Gratis!");
  html += F("'>");
  if (savedApiKey.length() > 0) {
    html += F("<label class='chk'><input type='checkbox' name='clear_api' value='1'> Rimuovi API Key e usa Open-Meteo Gratis</label>");
  }

  html += F("<button class='btn btn-primary' type='submit'>Salva Impostazioni</button></div></form>");

  html += "<div class='foot'>Indirizzo: http://" + htmlEscape(String(savedHostname)) + ".local &bull; http://" + WiFi.localIP().toString() + "</div>";
  html += F("</div></div></body></html>");

  localServer.send(200, "text/html", html);
}

void handleWebSave() {
  bool newNight = localServer.hasArg("night_mode");
  bool newOledOff = localServer.hasArg("night_oled");
  int newStart = localServer.hasArg("night_start") ? parseHHMM(localServer.arg("night_start"), nightStartMin) : nightStartMin;
  int newEnd   = localServer.hasArg("night_end")   ? parseHHMM(localServer.arg("night_end"), nightEndMin)     : nightEndMin;
  int newVol   = localServer.hasArg("volume")      ? constrain(localServer.arg("volume").toInt(), 0, 100)     : savedVolume;

  bool weatherChanged = false;
  if (localServer.hasArg("city")) {
    String c = localServer.arg("city");
    c.trim();
    if (c.length() > 0 && !c.equals(String(savedCity))) {
      strncpy(savedCity, c.c_str(), sizeof(savedCity) - 1);
      savedCity[sizeof(savedCity) - 1] = '\0';
      geoCacheValid = false; // Forza nuovo geocoding Open-Meteo per la nuova città!
      weatherChanged = true;
    }
  }
  if (localServer.hasArg("clear_api")) {
    savedApiKey = "";
    weatherChanged = true;
  } else if (localServer.hasArg("api_key")) {
    String k = localServer.arg("api_key");
    k.trim();
    if (k == "-") {
      savedApiKey = "";
      weatherChanged = true;
    } else if (k.length() > 0 && k != savedApiKey) {
      savedApiKey = k;
      weatherChanged = true;
    }
  }

  bool hostChanged = false;
  if (localServer.hasArg("hostname")) {
    String rawH = localServer.arg("hostname");
    rawH.trim();
    rawH.toLowerCase();
    String cleanH;
    for (unsigned int i = 0; i < rawH.length() && cleanH.length() < 22; i++) {
      char c = rawH.charAt(i);
      if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-') cleanH += c;
    }
    if (cleanH.length() == 0) cleanH = "macplus";
    if (!cleanH.equals(String(savedHostname))) {
      strncpy(savedHostname, cleanH.c_str(), sizeof(savedHostname) - 1);
      savedHostname[sizeof(savedHostname) - 1] = '\0';
      hostChanged = true;
    }
  }
  socialEnabled = localServer.hasArg("soc_en");
  socialProximityOnly = localServer.hasArg("soc_prox");
  bool prevBleEnabled = bleEnabled;
  String prevBleEffectiveName = getEffectiveBleName();
  bleEnabled = localServer.hasArg("ble_en");
  blePresenceAuto = localServer.hasArg("ble_pres");
  bleOnlySmsWa = localServer.hasArg("ble_sms_wa");
  if (localServer.hasArg("ble_name")) {
    String rawBt = localServer.arg("ble_name");
    rawBt.trim();
    String cleanBt;
    for (unsigned int i = 0; i < rawBt.length() && cleanBt.length() < 20; i++) {
      char c = rawBt.charAt(i);
      if (c >= 32 && c <= 126) cleanBt += c;
    }
    cleanBt.trim();
    strncpy(bleCustomName, cleanBt.c_str(), sizeof(bleCustomName) - 1);
    bleCustomName[sizeof(bleCustomName) - 1] = '\0';
  }
  if (localServer.hasArg("ble_vip")) {
    String v = localServer.arg("ble_vip");
    v.trim();
    strncpy(bleVipContacts, v.c_str(), sizeof(bleVipContacts) - 1);
    bleVipContacts[sizeof(bleVipContacts) - 1] = '\0';
  }
  if (localServer.hasArg("soc_rssi")) {
    socialRssiMin = constrain(localServer.arg("soc_rssi").toInt(), -75, -35);
  }
  int prevSocInt = socialGameIntervalSec;
  if (localServer.hasArg("soc_int")) {
    int vInt = localServer.arg("soc_int").toInt();
    socialGameIntervalSec = (vInt <= 0) ? 0 : constrain(vInt, 15, 3600);
  }
  if (socialGameIntervalSec != prevSocInt) {
    lastSocialChatter = millis();
  }
  if (localServer.hasArg("desk_pos")) {
    myDeskPos = constrain(localServer.arg("desk_pos").toInt(), 0, 2);
  }

  nightModeEnabled = newNight;
  nightOledOff = newOledOff;
  nightStartMin = newStart;
  nightEndMin = newEnd;
  savedVolume = newVol;
  if (localServer.hasArg("talk_lvl")) {
    talkLevel = constrain(localServer.arg("talk_lvl").toInt(), 0, 4);
    lastChatterVoiceTime = millis();
    lastGagTime = millis();
  }
  gyInvertX = localServer.hasArg("gy_inv_x");
  gyInvertY = localServer.hasArg("gy_inv_y");
  hourlyChimeEnabled = localServer.hasArg("chime_en");
  bool prevJbAuto = jukeboxAutoEnabled;
  int prevJbMins = jukeboxAutoMins;
  jukeboxAutoEnabled = localServer.hasArg("jb_auto_en");
  if (localServer.hasArg("jb_auto_min")) {
    jukeboxAutoMins = constrain(localServer.arg("jb_auto_min").toInt(), 1, 180);
  }
  if (jukeboxAutoEnabled != prevJbAuto || jukeboxAutoMins != prevJbMins) {
    lastAutoJukeboxTime = millis();
  }
  int prevHolMins = holidayCameoMins;
  if (localServer.hasArg("hol_min")) {
    holidayCameoMins = constrain(localServer.arg("hol_min").toInt(), 0, 180);
  }
  if (holidayCameoMins != prevHolMins) {
    lastHolidayCameoTime = millis();
  }
  alarmEnabled = localServer.hasArg("alarm_en");
  alarmRepeatDaily = localServer.hasArg("alarm_rep");
  if (localServer.hasArg("alarm_time")) {
    int newAlarmMin = parseHHMM(localServer.arg("alarm_time"), alarmTimeMin);
    if (newAlarmMin != alarmTimeMin) {
      alarmTimeMin = newAlarmMin;
      lastAlarmDay = -1; // Consente di suonare anche oggi se cambi orario!
    }
  }
  if (localServer.hasArg("alarm_snd")) {
    alarmSoundMode = constrain(localServer.arg("alarm_snd").toInt(), 0, 6);
  }
  if (!alarmEnabled) {
    alarmSnoozeActive = false;
    if (alarmRinging) stopAlarm();
  }
  if (localServer.hasArg("gy_sens")) {
    gySensitivity = constrain(localServer.arg("gy_sens").toInt(), 1, 3);
  }
  if (localServer.hasArg("gy_axis_x")) {
    gyAxisX = constrain(localServer.arg("gy_axis_x").toInt(), 0, 2);
  }
  int prevOledType = oledType;
  if (localServer.hasArg("oled_type")) {
    oledType = constrain(localServer.arg("oled_type").toInt(), 0, 1);
  }
  dualTouchEnabled = localServer.hasArg("dual_touch");
  deskProEnabled = localServer.hasArg("desk_pro");
  apdsEnabled = localServer.hasArg("apds_en");
  apdsDarkSleep = localServer.hasArg("apds_dark");
  if (localServer.hasArg("apds_dth")) {
    apdsDarkThreshold = constrain(localServer.arg("apds_dth").toInt(), 1, 250);
  }
  if (localServer.hasArg("apds_rot")) {
    apdsRot = constrain(localServer.arg("apds_rot").toInt(), 0, 3);
  }

  preferences.begin("mac-pet", false);
  preferences.putBool("night_mode", nightModeEnabled);
  preferences.putBool("night_oled", nightOledOff);
  preferences.putInt("night_start", nightStartMin);
  preferences.putInt("night_end", nightEndMin);
  preferences.putInt("volume", savedVolume);
  preferences.putInt("talk_lvl", talkLevel);
  preferences.putBool("gy_inv_x", gyInvertX);
  preferences.putBool("gy_inv_y", gyInvertY);
  preferences.putInt("gy_sens", gySensitivity);
  preferences.putInt("gy_axis_x", gyAxisX);
  preferences.putString("hostname", savedHostname);
  preferences.putBool("soc_en", socialEnabled);
  preferences.putBool("soc_prox", socialProximityOnly);
  preferences.putBool("ble_en", bleEnabled);
  preferences.putBool("ble_pres", blePresenceAuto);
  preferences.putBool("ble_sms_wa", bleOnlySmsWa);
  preferences.putString("ble_name", bleCustomName);
  preferences.putString("ble_vip", bleVipContacts);
  preferences.putInt("soc_rssi", socialRssiMin);
  preferences.putInt("soc_int", socialGameIntervalSec);
  preferences.putInt("desk_pos", myDeskPos);
  preferences.putBool("chime_en", hourlyChimeEnabled);
  preferences.putBool("jb_auto_en", jukeboxAutoEnabled);
  preferences.putInt("jb_auto_min", jukeboxAutoMins);
  preferences.putInt("hol_min", holidayCameoMins);
  preferences.putBool("alarm_en", alarmEnabled);
  preferences.putInt("alarm_min", alarmTimeMin);
  preferences.putInt("alarm_snd", alarmSoundMode);
  preferences.putBool("alarm_rep", alarmRepeatDaily);
  preferences.putInt("oled_type", oledType);
  preferences.putBool("dual_touch", dualTouchEnabled);
  preferences.putBool("desk_pro", deskProEnabled);
  preferences.putBool("apds_en", apdsEnabled);
  preferences.putBool("apds_dark2", apdsDarkSleep);
  preferences.putInt("apds_dth", apdsDarkThreshold);
  preferences.putInt("apds_rot", apdsRot);
  preferences.putString("city", savedCity);
  if (savedApiKey.length() > 0) preferences.putString("api_key", savedApiKey);
  else                          preferences.remove("api_key");
  preferences.end();

  if (oledType != prevOledType && !oledIsOff) {
    applyOledDriverConfig();
  }

  bool bleNameChanged = !getEffectiveBleName().equals(prevBleEffectiveName);
  if (bleEnabled && !bleStackActive && !bleNameChanged) {
    setupBleAncs();
  } else if (bleStackActive && bleNameChanged) {
    applyBleAdvertisingData(getEffectiveBleName(), true);
  }
  (void)prevBleEnabled;

  if (socialGameIntervalSec != prevSocInt && peerOnline) {
    macNetSend(MN_SOCIAL_INT, 0, (int16_t)socialGameIntervalSec, 0);
  }

  if (hostChanged && WiFi.status() == WL_CONNECTED) {
    MDNS.end();
    if (MDNS.begin(savedHostname)) {
      MDNS.addService("http", "tcp", 80);
    }
  }

  // Se l'utente ha disattivato la notte o cambiato orari fuori fascia notturna, riaccendi OLED
  if (oledIsOff && (!nightModeEnabled || !isNightHours() || !nightOledOff) && !manualSleepOff) {
    setOledPower(true);
    forceMood(MOOD_HAPPY_MAC);
  }

  if (weatherChanged) {
    if (!weatherFetchInProgress) {
      lastWeatherFetch = millis();
      startAsyncWeatherFetch();
    } else {
      lastWeatherFetch = millis() - WEATHER_INTERVAL;
    }
  }

  localServer.sendHeader("Location", "/?saved=1", true);
  localServer.send(302, "text/plain", "");

  if (bleNameChanged && bleEnabled) {
    // Pulisce eventuali chiavi della vecchia identità e riavvia in 2s così iOS/Android vedono subito il nuovo nome BT!
#if defined(CONFIG_NIMBLE_ENABLED)
    if (bleStackActive) ble_store_clear();
#endif
    delay(280);
    ESP.restart();
  }
}

void handleWebAction() {
  String cmd = localServer.arg("cmd");
  unsigned long now = millis();
  String redir = "/";

  if (cmd == "toggle_oled") {
    if (oledIsOff) {
      setOledPower(true);
      lastInteractionTime = now;
      forceMood(MOOD_SURPRISED);
    } else {
      manualSleepOff = true;
      setOledPower(false);
    }
  } else if (cmd == "recalib") {
    requestMpuRecalibration(1500UL);
    redir = "/?recalib=1";
  } else {
    // Qualsiasi altra azione risveglia l'OLED se era spento
    if (oledIsOff) setOledPower(true);
    lastInteractionTime = now;

    if (cmd == "talk")            { petHappiness = min(100, petHappiness + 4); triggerRandomChatter(); }
    else if (cmd == "story")      { petHappiness = min(100, petHappiness + 5); startRandomMiniStory(now); }
    else if (cmd == "knock")      { forceMood(MOOD_KNOCK); }
    else if (cmd == "bttf")       { forceMood(MOOD_BTTF); }
    else if (cmd == "pet")        { petHappiness = min(100, petHappiness + 8); addPetXp(5, true); forceMood(MOOD_LOVE); }
    else if (cmd == "cure")       { petIsSick = false; petHappiness = min(100, petHappiness + 18); addPetXp(12, false); forceMood(MOOD_OVERJOYED); redir = "/?cured=1"; }
    else if (cmd == "music")      {
      petHappiness = min(100, petHappiness + 6);
      if (isSocialPeerReady()) { lastPartySyncTime = now; macNetSend(MN_PARTY, peerNodeId, 0, 0); }
      forceMood(MOOD_MUSIC);
    }
    else if (cmd == "magic")      { petHappiness = min(100, petHappiness + 6); forceMood(MOOD_MAGIC); }
    else if (cmd == "gaming")     { petHappiness = min(100, petHappiness + 5); forceMood(MOOD_GAMING); }
    else if (cmd == "arcade")     startArcadeGame();
    else if (cmd == "space")      startSpaceGame();
    else if (cmd == "breakout")   startBreakoutGame();
    else if (cmd == "catch")      startCatchGame();
    else if (cmd == "simon")      startSimonGame();
    else if (cmd == "8ball")      { eightBallIdx = (uint8_t)(esp_random() % 20); lastEightBallMs = now; forceMood(MOOD_EIGHTBALL); }
    else if (cmd == "about")      forceMood(MOOD_ABOUT_MAC);
    else if (cmd == "saver")      forceMood(MOOD_SCREENSAVER);
    else if (cmd == "soc_tug")    startTugOfWarAsInitiator();
    else if (cmd == "eat")        { petEnergy = min(100, petEnergy + 12); addPetXp(6, false); forceMood(MOOD_EAT); }
    else if (cmd == "rps")        {
      petHappiness = min(100, petHappiness + 6);
      if (isSocialPeerReady()) startRpsBattleAsInitiator();
      else forceMood(MOOD_RPS);
    }
    else if (cmd == "soc_hello")  {
      if (isSocialPeerReady()) {
        macNetSend(MN_HELLO, peerNodeId, 0, 0);
        forceMood(MOOD_LOVE);
      } else {
        forceMood(MOOD_WINK);
      }
    }
    else if (cmd == "soc_party")  {
      lastPartySyncTime = now;
      if (isSocialPeerReady()) macNetSend(MN_PARTY, peerNodeId, 0, 0);
      forceMood(MOOD_MUSIC);
    }
    else if (cmd == "soc_pong")   {
      startPong2xMatch(now);
    }
    else if (cmd == "soc_rps")    {
      startRpsBattleAsInitiator();
    }
    else if (cmd == "soc_dice")   {
      startDiceBattleAsInitiator();
    }
    else if (cmd == "soc_laser")  {
      startLaserDuelAsInitiator();
    }
    else if (cmd == "soc_bomb")   {
      startHotPotatoAsInitiator();
    }
    else if (cmd == "soc_copycat"){
      startCopycatAsInitiator();
    }
    else if (cmd == "soc_jukebox"){
      startJukeboxSync2x(-1);
    }
    else if (cmd == "dice")       {
      petHappiness = min(100, petHappiness + 5);
      if (isSocialPeerReady()) startDiceBattleAsInitiator();
      else forceMood(MOOD_DICE);
    }
    else if (cmd == "test_slam")  {
      testSlamCycle = (testSlamCycle % 4) + 1; // Cicla: 1=Dx, 2=Sx, 3=Su, 4=Giù
      triggerEyeSlam(testSlamCycle, 7.5f);
    }
    else if (cmd == "test_ble")   {
      triggerBleNotify(NICON_MSG, "WHATSAPP", "Ciao! Bluetooth iPhone connesso e pronto!", 0);
    }
    else if (cmd == "ble_unpair") {
      unpairBleDevice();
    }
    else if (cmd == "ams_play")   { sendAmsRemoteCommand(0x02); }
    else if (cmd == "ams_next")   { sendAmsRemoteCommand(0x03); }
    else if (cmd == "ams_prev")   { sendAmsRemoteCommand(0x04); }
    else if (cmd == "mac")        forceMood(MOOD_HAPPY_MAC);
    else if (cmd == "weather")    { weatherVariant = (weatherVariant + 1) % 2; forceMood(MOOD_WEATHER); }
    else if (cmd == "deskpro")    {
      if (!hourlyValid && WiFi.status() == WL_CONNECTED) startAsyncWeatherFetch();
      lastDeskProCameoTime = now;
      forceMood(MOOD_DESK_PRO);
    }
    else if (cmd == "toggle_deskpro") {
      deskProEnabled = !deskProEnabled;
      preferences.begin("mac-pet", false);
      preferences.putBool("desk_pro", deskProEnabled);
      preferences.end();
      if (deskProEnabled) {
        if (!hourlyValid && WiFi.status() == WL_CONNECTED) startAsyncWeatherFetch();
        lastDeskProCameoTime = now;
        forceMood(MOOD_DESK_PRO);
      } else {
        forceMood(MOOD_IDLE);
      }
    }
    else if (cmd == "clock")      forceMood(MOOD_CLOCK);
    else if (cmd == "starwars")   forceMood(MOOD_STARWARS);
    else if (cmd == "stranger")   forceMood(MOOD_STRANGER);
    else if (cmd == "matrix")     forceMood(MOOD_MATRIX);
    else if (cmd == "xmas")       { forcedHoliday = 9; forceMood(MOOD_HOLIDAY); }
    else if (cmd.startsWith("hol_")) {
      int hId = cmd.substring(4).toInt();
      if (hId >= 1 && hId <= 9) { forcedHoliday = (uint8_t)hId; forceMood(MOOD_HOLIDAY); }
    }
    else if (cmd == "cool")       forceMood(MOOD_COOL);
    else if (cmd == "pingpong")   forceMood(MOOD_PINGPONG);
    else if (cmd == "sound")      triggerSound(SND_MAC_CHIME, 900);
    else if (cmd == "stop_audio") { stopAudioStudio(); forceMood(MOOD_IDLE); }
    else if (cmd == "matrix_real") { stopAudioStudio(); forceMoodInstant(MOOD_MATRIX); }
    else if (cmd.startsWith("jb")) {
      int tid = cmd.substring(2).toInt();
      if (tid >= 0 && tid < JUKEBOX_COUNT) {
        if (isSocialPeerReady()) startJukeboxSync2x((int8_t)tid);
        else                     startJukeboxSong((int8_t)tid, 0);
      }
    }
    else if (cmd == "chime_test") {
      triggerSound(SND_HOURLY_CHIME, 1250);
      forceMood(MOOD_CLOCK);
    }
    else if (cmd == "test_alarm")   triggerAlarmRing(true);
    else if (cmd == "snooze_alarm") snoozeAlarm();
    else if (cmd == "stop_alarm")   stopAlarm();
    else if (cmd == "cal_c0")       learnApdsColor(0);
    else if (cmd == "cal_c1")       learnApdsColor(1);
    else if (cmd == "cal_c2")       learnApdsColor(2);
    else if (cmd == "cal_c3")       learnApdsColor(3);
    else if (cmd == "cal_c4")       learnApdsColor(4);
    else if (cmd == "cal_c5")       learnApdsColor(5);
    else if (cmd == "cal_reset")    resetApdsColors();
    else if (cmd == "theremin") {
      if (thereminActive || currentMood == MOOD_THEREMIN) exitThereminMode();
      else enterThereminMode();
    }
    else if (cmd == "refresh_weather") {
      lastWeatherFetch = now;
      startAsyncWeatherFetch();
      forceMood(MOOD_WEATHER);
    } else if (cmd == "pomo") {
      if (!pomodoroActive) {
        pomodoroActive = true;
        pomodoroBreak = false;
        pomodoroEndTime = now + POMODORO_WORK_MS;
        lastPomodoroCameo = now;
        forceMood(MOOD_POMODORO);
      } else {
        pomodoroActive = false;
        pomodoroBreak = false;
        forceMood(MOOD_HAPPY);
      }
    }
  }

  localServer.sendHeader("Location", redir, true);
  localServer.send(302, "text/plain", "");
}

void handleGyJson() {
  if (localServer.hasArg("reset")) {
    dbgPeakX = dbgPeakY = dbgPeakZ = 0.0f;
    recentDynPeak = 0.0f;
  }
  const char* dirNames[] = {"-", "DESTRA", "SINISTRA", "ALTO", "BASSO"};
  const char* dStr = (slamDir >= 1 && slamDir <= 4) ? dirNames[slamDir] : "-";
  char buf[460];
  snprintf(buf, sizeof(buf),
           "{\"ax\":%.2f,\"ay\":%.2f,\"az\":%.2f,"
           "\"bx\":%.2f,\"by\":%.2f,\"bz\":%.2f,"
           "\"dx\":%.2f,\"dy\":%.2f,\"dz\":%.2f,"
           "\"px\":%.2f,\"py\":%.2f,\"pz\":%.2f,"
           "\"pk\":%.2f,\"gy\":%.1f,\"dir\":\"%s\",\"cal\":%d,"
           "\"pon\":%d,\"prssi\":%d,\"pmin\":%d,"
           "\"apds\":%d,\"aprox\":%u,\"aclr\":%u,\"ar\":%u,\"ag\":%u,\"ab\":%u,\"agst\":\"%s\","
           "\"t1\":%d,\"t2\":%d}",
           dbgAx, dbgAy, dbgAz,
           baseAx, baseAy, baseAz,
           dbgDynX, dbgDynY, dbgDynZ,
           dbgPeakX, dbgPeakY, dbgPeakZ,
           recentDynPeak, dbgGyroMag, dStr, mpuCalibrated ? 1 : 0,
           peerOnline ? 1 : 0, (int)round(peerRssiSmooth), socialRssiMin,
           apdsConnected ? 1 : 0, (unsigned)apdsProx, (unsigned)apdsClear,
           (unsigned)apdsR, (unsigned)apdsG, (unsigned)apdsB, apdsLastGesture,
           digitalRead(TOUCH_PIN) == HIGH ? 1 : 0, digitalRead(TOUCH2_PIN) == HIGH ? 1 : 0);
  localServer.send(200, "application/json", buf);
}

void handleWebDebug() {
  String html;
  html.reserve(2800);
  html += F("<!DOCTYPE html><html lang='it'><head><meta charset='UTF-8'>"
            "<meta name='viewport' content='width=device-width,initial-scale=1'>"
            "<title>Debug GY-521 Live</title><style>"
            "body{margin:0;padding:14px;background:#cfcfcf;font-family:monospace;color:#111}"
            ".win{max-width:520px;margin:0 auto;background:#fff;border:2px solid #000;box-shadow:4px 4px 0 #000}"
            ".bar{padding:6px 10px;border-bottom:2px solid #000;font-weight:700;text-align:center}"
            ".body{padding:12px}.card{border:1.5px solid #000;padding:10px;margin-bottom:10px}"
            ".kv{display:flex;justify-content:space-between;padding:3px 0;font-size:14px}"
            ".btn{display:inline-block;padding:8px 12px;border:1.5px solid #000;background:#fff;color:#000;text-decoration:none;font-weight:700;cursor:pointer;margin-right:6px}"
            "</style></head><body><div class='win'><div class='bar'>DEBUG GY-521 &amp; ESP-NOW LIVE</div><div class='body'>"
            "<div class='card'><div class='kv'><span>Stato</span><b id='cal'>...</b></div>"
            "<div class='kv'><span>Base (X / Y / Z)</span><b id='base'>...</b></div>"
            "<div class='kv'><span>Live (X / Y / Z)</span><b id='live'>...</b></div>"
            "<div class='kv'><span>Dinamica (dX / dY / dZ)</span><b id='dyn'>...</b></div>"
            "<div class='kv'><span>PICCO MAX (X / Y / Z)</span><b id='pk3'>...</b></div>"
            "<div class='kv'><span>Giroscopio (Rotazione)</span><b id='gy'>...</b></div>"
            "<div class='kv'><span>Ultimo Schianto</span><b id='dir'>...</b></div>"
            "<div class='kv'><span>Amico ESP-NOW (RSSI)</span><b id='peer'>...</b></div>"
            "<div class='kv'><span>APDS-9960 (0x39)</span><b id='apds'>...</b></div>"
            "<div class='kv'><span>Touch SX (G3) / DX (G1)</span><b id='tch'>...</b></div></div>"
            "<p style='font-size:12px'>Fusione 6-DOF a 100 Hz: il giroscopio ruota la gravit&agrave; in tempo reale azzerando i falsi schianti!</p>"
            "<button class='btn' onclick='rst()'>Azzera Picchi</button>"
            "<a class='btn' href='/act?cmd=test_slam'>Test Impatto</a>"
            "<a class='btn' href='/'>Torna Indietro</a></div></div>"
            "<script>"
            "function upd(){fetch('/gy.json').then(r=>r.json()).then(d=>{"
            "document.getElementById('cal').innerText=d.cal?'CALIBRATO':'IN ATTESA';"
            "document.getElementById('base').innerText=d.bx+' / '+d.by+' / '+d.bz;"
            "document.getElementById('live').innerText=d.ax+' / '+d.ay+' / '+d.az;"
            "document.getElementById('dyn').innerText=d.dx+' / '+d.dy+' / '+d.dz;"
            "document.getElementById('pk3').innerText=d.px+' / '+d.py+' / '+d.pz;"
            "document.getElementById('gy').innerText=d.gy+' deg/s';"
            "document.getElementById('dir').innerText=d.dir+' ('+d.pk+' m/s2)';"
            "document.getElementById('peer').innerText=d.pon?('Online '+d.prssi+' dBm '+(d.prssi>=d.pmin?'(VICINO)':'(LONTANO)')):'Offline';"
            "document.getElementById('apds').innerText=d.apds?('OK | Gesto:'+d.agst+' Prox:'+d.aprox+' L:'+d.aclr+' RGB:'+d.ar+'/'+d.ag+'/'+d.ab):'Non montato';"
            "document.getElementById('tch').innerText=(d.t1?'ON':'off')+' / '+(d.t2?'ON':'off');"
            "}).catch(()=>{});}"
            "function rst(){fetch('/gy.json?reset=1').then(upd);}"
            "setInterval(upd,250);upd();"
            "</script></body></html>");
  localServer.send(200, "text/html", html);
}

void handleWebNotify() {
  String title = localServer.hasArg("title") ? localServer.arg("title") : "ANDROID";
  String msg   = localServer.hasArg("msg")   ? localServer.arg("msg")   : "";
  String type  = localServer.hasArg("type")  ? localServer.arg("type")  : "msg";
  type.toLowerCase();
  if (type == "mail" || type == "email") {
    localServer.send(200, "text/plain", "IGNORED_MAIL");
    return;
  }
  if (bleOnlySmsWa && type != "msg" && type != "sms" && type != "wa" && type != "whatsapp") {
    localServer.send(200, "text/plain", "IGNORED_FILTER");
    return;
  }
  uint8_t icon = NICON_MSG;
  uint8_t catId = 4;
  if (type == "call")       { icon = NICON_CALL;  catId = 1; }
  else if (type == "cal")   { icon = NICON_CAL;   catId = 5; }
  else if (type == "alarm") { icon = NICON_ALARM; catId = 0; }
  else if (type == "bell")  { icon = NICON_BELL;  catId = 0; }
  triggerBleNotify(icon, title.c_str(), msg.c_str(), (catId == 1 || icon == NICON_ALARM) ? 11000UL : 0UL, 0, 0, catId);
  localServer.send(200, "text/plain", "OK");
}

void handleWebMedia() {
  bool play = localServer.hasArg("play") && (localServer.arg("play") == "1" || localServer.arg("play") == "true");
  if (play) {
    String tr = localServer.hasArg("title")  ? localServer.arg("title")  : "";
    String ar = localServer.hasArg("artist") ? localServer.arg("artist") : "";
    portENTER_CRITICAL(&bleNotifyMux);
    strncpy(amsTitle, tr.c_str(), sizeof(amsTitle) - 1); amsTitle[sizeof(amsTitle) - 1] = '\0';
    strncpy(amsArtist, ar.c_str(), sizeof(amsArtist) - 1); amsArtist[sizeof(amsArtist) - 1] = '\0';
    portEXIT_CRITICAL(&bleNotifyMux);
    amsPlaying = true;
    amsTrackUpdated = true;
  } else {
    amsPlaying = false;
  }
  localServer.send(200, "text/plain", "OK");
}

void handleWebNote() {
  float hz = localServer.hasArg("f") ? localServer.arg("f").toFloat() : 523.25f;
  int d = localServer.hasArg("d") ? localServer.arg("d").toInt() : 320;
  playWebSynthNote(hz, (uint16_t)constrain(d, 80, 1200));
  localServer.send(200, "text/plain", "OK");
}

static File wavUploadFile;
static bool wavUploadError = false;
static String wavUploadErrMsg = "";
static String wavUploadPath = "";

void handleWavUploadData() {
  HTTPUpload &up = localServer.upload();
  if (up.status == UPLOAD_FILE_START) {
    wavUploadError = false;
    wavUploadErrMsg = "";
    if (!littleFsReady) {
      wavUploadError = true;
      wavUploadErrMsg = "LittleFS non pronto";
      return;
    }
    stopWavAndWait();
    String rawName = localServer.hasArg("name") ? localServer.arg("name") : up.filename;
    String safe = sanitizeWavFileName(rawName);
    wavUploadPath = "/wav/" + safe;
    // Se esiste già, rimuovilo prima così liberiamo subito i suoi blocchi!
    if (LittleFS.exists(wavUploadPath)) LittleFS.remove(wavUploadPath);
    size_t freeB = (LittleFS.totalBytes() > LittleFS.usedBytes()) ? (LittleFS.totalBytes() - LittleFS.usedBytes()) : 0;
    if (freeB < 12288UL) {
      wavUploadError = true;
      wavUploadErrMsg = "Flash piena! Elimina prima una clip.";
      return;
    }
    if (!LittleFS.exists("/wav")) LittleFS.mkdir("/wav");
    wavUploadFile = LittleFS.open(wavUploadPath, "w");
    if (!wavUploadFile) {
      wavUploadError = true;
      wavUploadErrMsg = "Impossibile creare file in Flash";
    }
  } else if (up.status == UPLOAD_FILE_WRITE) {
    if (!wavUploadError && wavUploadFile) {
      size_t freeB = (LittleFS.totalBytes() > LittleFS.usedBytes()) ? (LittleFS.totalBytes() - LittleFS.usedBytes()) : 0;
      if (freeB < (up.currentSize + 8192UL)) {
        wavUploadFile.close();
        LittleFS.remove(wavUploadPath);
        wavUploadError = true;
        wavUploadErrMsg = "Spazio Flash esaurito durante upload!";
      } else {
        size_t w = wavUploadFile.write(up.buf, up.currentSize);
        if (w != up.currentSize) {
          wavUploadFile.close();
          LittleFS.remove(wavUploadPath);
          wavUploadError = true;
          wavUploadErrMsg = "Errore scrittura Flash";
        }
      }
    }
  } else if (up.status == UPLOAD_FILE_END || up.status == UPLOAD_FILE_ABORTED) {
    if (wavUploadFile) wavUploadFile.close();
    if (up.status == UPLOAD_FILE_ABORTED && wavUploadPath.length() > 0) {
      LittleFS.remove(wavUploadPath);
      wavUploadError = true;
      wavUploadErrMsg = "Upload interrotto";
    }
  }
}

void handleWavUploadDone() {
  if (wavUploadError) {
    localServer.send(400, "text/plain", wavUploadErrMsg.length() ? wavUploadErrMsg : "Errore upload");
  } else {
    localServer.send(200, "text/plain", "OK");
  }
}

void handleWavPlay() {
  String fn = localServer.hasArg("f") ? localServer.arg("f") : "";
  int fx = savedWavFx;
  if (localServer.hasArg("fx")) {
    fx = constrain(localServer.arg("fx").toInt(), 0, 4);
    if (fx != savedWavFx) {
      savedWavFx = fx;
      preferences.begin("mac-pet", false);
      preferences.putInt("wav_fx", savedWavFx);
      preferences.end();
    }
  }
  if (fn.length() > 0 && startWavClip(fn, fx, false)) {
    localServer.send(200, "text/plain", "Play: " + fn + " [" + String(wavFxShortLabel((uint8_t)fx)) + " " + String(wavFxPitchPct((uint8_t)fx)) + "%]");
  } else {
    localServer.send(404, "text/plain", "Clip non trovata");
  }
}

void handleWavDelete() {
  if (littleFsReady && localServer.hasArg("f")) {
    stopWavAndWait();
    String safe = sanitizeWavFileName(localServer.arg("f"));
    String full = "/wav/" + safe;
    if (LittleFS.exists(full)) LittleFS.remove(full);
    if (alarmWavFile.equalsIgnoreCase(safe)) {
      alarmWavFile = "";
      preferences.begin("mac-pet", false);
      preferences.remove("alarm_wav");
      preferences.end();
    }
  }
  localServer.sendHeader("Location", "/?wavmsg=deleted");
  localServer.send(303);
}

void handleWavClear() {
  if (littleFsReady) {
    stopWavAndWait();
    File dir = LittleFS.open("/wav");
    if (dir && dir.isDirectory()) {
      File f = dir.openNextFile();
      while (f) {
        String p = String(f.name());
        if (!p.startsWith("/")) p = "/wav/" + p;
        f.close();
        LittleFS.remove(p);
        f = dir.openNextFile();
      }
      dir.close();
    }
    alarmWavFile = "";
    preferences.begin("mac-pet", false);
    preferences.remove("alarm_wav");
    preferences.end();
  }
  localServer.sendHeader("Location", "/?wavmsg=cleared");
  localServer.send(303);
}

void handleWavAlarm() {
  if (littleFsReady && localServer.hasArg("f")) {
    String safe = sanitizeWavFileName(localServer.arg("f"));
    if (LittleFS.exists("/wav/" + safe)) {
      alarmWavFile = safe;
      alarmSoundMode = 6;
      preferences.begin("mac-pet", false);
      preferences.putString("alarm_wav", alarmWavFile);
      preferences.putInt("alarm_snd", alarmSoundMode);
      preferences.end();
    }
  }
  localServer.sendHeader("Location", "/?wavmsg=alarm");
  localServer.send(303);
}

void setupLocalWebServer() {
  if (webServerRunning || WiFi.status() != WL_CONNECTED) return;
  localServer.on("/", HTTP_GET, handleWebRoot);
  localServer.on("/save", HTTP_POST, handleWebSave);
  localServer.on("/act", HTTP_GET, handleWebAction);
  localServer.on("/note", HTTP_GET, handleWebNote);
  localServer.on("/wav_upload", HTTP_POST, handleWavUploadDone, handleWavUploadData);
  localServer.on("/wav_play", HTTP_GET, handleWavPlay);
  localServer.on("/wav_del", HTTP_GET, handleWavDelete);
  localServer.on("/wav_clear", HTTP_GET, handleWavClear);
  localServer.on("/wav_alarm", HTTP_GET, handleWavAlarm);
  localServer.on("/notify", HTTP_ANY, handleWebNotify);
  localServer.on("/media", HTTP_ANY, handleWebMedia);
  localServer.on("/debug", HTTP_GET, handleWebDebug);
  localServer.on("/gy.json", HTTP_GET, handleGyJson);
  localServer.begin();
  webServerRunning = true;

  if (MDNS.begin(savedHostname)) {
    MDNS.addService("http", "tcp", 80);
    Serial.print(F("Web Dashboard attiva su: http://"));
    Serial.print(savedHostname);
    Serial.println(F(".local"));
  }
  Serial.print(F("Web Dashboard IP locale: http://"));
  Serial.println(WiFi.localIP());
}

// Algoritmo Gregoriano di Meeus/Jones/Butcher: calcola la data esatta di Pasqua per QUALSIASI anno!
static void calcGregorianEaster(int year, int &outMonth, int &outDay) {
  int a = year % 19;
  int b = year / 100;
  int c = year % 100;
  int d = b / 4;
  int e = b % 4;
  int f = (b + 8) / 25;
  int g = (b - f + 1) / 3;
  int h = (19 * a + b - d - g + 15) % 30;
  int i = c / 4;
  int k = c % 4;
  int l = (32 + 2 * e + 2 * i - h - k) % 7;
  int m = (a + 11 * h + 22 * l) / 451;
  outMonth = (h + l - 7 * m + 114) / 31;
  outDay   = ((h + l - 7 * m + 114) % 31) + 1;
}

static int dateToDayOfYear(int year, int month, int day) {
  static const int cumDays[12] = {0, 31, 59, 90, 120, 151, 181, 212, 243, 273, 304, 334};
  bool leap = ((year % 4 == 0) && (year % 100 != 0 || year % 400 == 0));
  int doy = cumDays[constrain(month, 1, 12) - 1] + day;
  if (leap && month > 2) doy++;
  return doy;
}

// Calendario Festività Automatico (via NTP + Pasqua/Carnevale calcolati da soli ogni anno!):
// 0=Nessuna, 1=Capodanno (1-3 Gen), 2=Befana (4-6 Gen), 3=Compleanno Mac 1984 (24 Gen),
// 4=San Valentino (12-15 Feb), 5=Carnevale (Pasqua -52..-47 gg), 6=Pasqua & Pasquetta (Pasqua -5..+1 gg),
// 7=Ferragosto/Estate (10-16 Ago), 8=Halloween (25-31 Ott), 9=Natale (1-31 Dic)
uint8_t getActiveHoliday() {
  struct tm ti;
  if (!getFastLocalTime(ti)) return 0;
  int y = ti.tm_year + 1900;
  int m = ti.tm_mon + 1;
  int d = ti.tm_mday;
  if (m == 1 && d >= 1 && d <= 3)   return 1; // Capodanno
  if (m == 1 && d >= 4 && d <= 6)   return 2; // Befana / Epifania
  if (m == 1 && d == 24)            return 3; // Compleanno Macintosh 1984
  if (m == 2 && d == 14)            return 4; // San Valentino (priorità il 14 Feb!)

  // Calcolo automatico festività mobili (Carnevale & Pasqua)
  int eM = 4, eD = 1;
  calcGregorianEaster(y, eM, eD);
  int doy = dateToDayOfYear(y, m, d);
  int easterDoy = dateToDayOfYear(y, eM, eD);
  if (doy >= (easterDoy - 52) && doy <= (easterDoy - 47)) return 5; // Carnevale (Giovedì -> Martedì Grasso)
  if (m == 2 && d >= 12 && d <= 15)                       return 4; // San Valentino
  if (doy >= (easterDoy - 5)  && doy <= (easterDoy + 1))  return 6; // Settimana di Pasqua & Pasquetta

  if (m == 8  && d >= 10 && d <= 16) return 7; // Ferragosto / Estate
  if (m == 10 && d >= 25 && d <= 31) return 8; // Settimana di Halloween
  if (m == 12 && d >= 1  && d <= 31) return 9; // Tutto Dicembre = Natale!
  return 0;
}

const char* getHolidayName(uint8_t hol) {
  switch (hol) {
    case 1: return "Capodanno (1-3 Gen)";
    case 2: return "Befana / Epifania (4-6 Gen)";
    case 3: return "Compleanno Mac 1984 (24 Gen)";
    case 4: return "San Valentino (12-15 Feb)";
    case 5: return "Carnevale (Auto)";
    case 6: return "Pasqua & Pasquetta (Auto)";
    case 7: return "Ferragosto / Estate (10-16 Ago)";
    case 8: return "Halloween (25-31 Ott)";
    case 9: return "Natale (Dicembre)";
    default: return "Nessuna (Calendario Auto)";
  }
}

bool isWeatherDaytime() {
  time_t nowEpoch;
  time(&nowEpoch);
  if (sunriseTime > 0 && sunsetTime > 0 && nowEpoch > 1000000000L) {
    return (nowEpoch >= sunriseTime && nowEpoch < sunsetTime);
  }
  struct tm timeinfo;
  if (getFastLocalTime(timeinfo)) {
    return (timeinfo.tm_hour >= 6 && timeinfo.tm_hour < 20);
  }
  return true;
}

// =========================================================================
// SETUP & CALIBRAZIONE SENSORI SU CANALI SEPARATI
// =========================================================================
static void recoverI2cBus(int sdaPin, int sclPin) {
  // Sblocca qualsiasi slave I2C (OLED o APDS-9960) rimasto a metà transazione durante un reset senza togliere corrente!
  pinMode(sdaPin, INPUT_PULLUP);
  pinMode(sclPin, OUTPUT);
  digitalWrite(sclPin, HIGH);
  delayMicroseconds(10);
  for (int i = 0; i < 9; i++) {
    digitalWrite(sclPin, LOW);
    delayMicroseconds(10);
    digitalWrite(sclPin, HIGH);
    delayMicroseconds(10);
  }
  // Genera condizione STOP pulita
  pinMode(sdaPin, OUTPUT);
  digitalWrite(sdaPin, LOW);
  delayMicroseconds(10);
  digitalWrite(sclPin, HIGH);
  delayMicroseconds(10);
  digitalWrite(sdaPin, HIGH);
  delayMicroseconds(10);
  pinMode(sdaPin, INPUT_PULLUP);
  pinMode(sclPin, INPUT_PULLUP);
}

// =========================================================================
// STATISTICHE TAMAGOTCHI (#5), MAGIC 8-BALL (#6), ARCADE (#7), SIMON (#8), TUG (#10)
// =========================================================================
const char* getPetRankTitle(uint32_t lv) {
  if (lv >= 20) return "LEGGENDA 84";
  if (lv >= 12) return "MAC PRO";
  if (lv >= 7)  return "MAC SE/30";
  if (lv >= 4)  return "MAC PLUS";
  if (lv >= 2)  return "MAC 512K";
  return "MAC 128K";
}

void savePetStatsNow() {
  petStatsDirtyCnt = 0;
  petStatsNeedSave = false;
  preferences.begin("mac-pet", false);
  preferences.putUInt("pet_xp", petXp);
  preferences.putUInt("pet_pets", petTotalPets);
  preferences.putUShort("pet_days", petDaysAlive);
  preferences.putShort("pet_yday", petLastYday);
  preferences.putUShort("hi_arc", arcadeHighScore);
  preferences.putUShort("hi_sim", simonHighScore);
  preferences.putUShort("hi_spc", spaceHighScore);
  preferences.putUShort("hi_brk", breakoutHighScore);
  preferences.putUShort("hi_cat", catchHighScore);
  preferences.end();
}

uint32_t getPetLevelInfo(uint32_t xp, uint32_t &outXpInLv, uint32_t &outXpNeed) {
  // Scala XP progressiva Tamagotchi: LV.1->2 = 300 XP, LV.2->3 = 450 XP, LV.3->4 = 600 XP (+150 XP per livello)
  uint32_t lv = 1;
  uint32_t rem = xp;
  uint32_t need = 300UL;
  while (rem >= need && lv < 99) {
    rem -= need;
    lv++;
    need = 150UL + lv * 150UL;
  }
  outXpInLv = rem;
  outXpNeed = need;
  return lv;
}

void losePetXp(uint16_t pts) {
  if (pts == 0 || petXp == 0) return;
  petXp = (petXp > pts) ? (petXp - pts) : 0;
  petStatsDirtyCnt++;
  if (petStatsDirtyCnt >= 4) {
    petStatsNeedSave = true; // Salvataggio Flash differito a quiete (zero freeze su OLED/audio!)
  }
}

void addPetXp(uint16_t pts, bool isPetAction) {
  uint32_t tmpIn = 0, tmpNeed = 300;
  uint32_t oldLv = getPetLevelInfo(petXp, tmpIn, tmpNeed);
  petXp += pts;
  if (isPetAction) petTotalPets++;
  uint32_t newLv = getPetLevelInfo(petXp, tmpIn, tmpNeed);
  petStatsDirtyCnt++;
  if (newLv > oldLv) {
    levelUpPending = true;
    levelUpNewLv = newLv;
    petStatsNeedSave = true; // Differito a quiete: zero freeze Flash durante animazioni/audio!
  } else if (petStatsDirtyCnt >= 6) {
    petStatsNeedSave = true;
  }
}

void startArcadeGame() {
  unsigned long now = millis();
  if (oledIsOff) setOledPower(true);
  stopAudioStudio();
  isPickedUp = false;
  pickupChillMode = false;
  isFallenSide = false;
  arcMacY = 46.0f;
  arcMacVy = 0.0f;
  arcJumpsLeft = 2;
  arcDashUntil = 0;
  arcObsX[0] = 132.0f; arcObsType[0] = 0; arcObsScored[0] = false;
  arcObsX[1] = 205.0f; arcObsType[1] = 1; arcObsScored[1] = false;
  arcScore = 0;
  arcGameOver = false;
  arcGameOverMs = 0;
  arcSpeed = 1.75f;
  display.invertDisplay(false);
  currentMood = MOOD_ARCADE_GAME;
  nextMood = MOOD_ARCADE_GAME;
  isTransitioning = false;
  lidClose = 0.0f;
  targetLidClose = 0.0f;
  stateStartTime = now;
  stateDuration = 120000UL;
  lastInteractionTime = now;
  lastGagTime = now;
  storyLen = 0; storyIdx = 0;
  triggerSound(SND_ARCADE, 900);
}

void startSpaceGame() {
  unsigned long now = millis();
  if (oledIsOff) setOledPower(true);
  stopAudioStudio();
  isPickedUp = false; pickupChillMode = false; isFallenSide = false;
  spcShipX = 64.0f;
  spcBulY = -10.0f;
  spcEnBulY = 80.0f;
  for (int i = 0; i < 10; i++) spcAliens[i] = true;
  spcAlienX = 14.0f; spcAlienY = 18.0f; spcAlienVx = 0.40f;
  spcScore = 0; spcWave = 1; spcLives = 3;
  spcGameOver = false; spcGameOverMs = 0; spcLastShotMs = now; spcHitFlashUntil = 0;
  gameTouchSteer = 0; gameTiltRoll = 0.0f;
  display.invertDisplay(false);
  currentMood = MOOD_SPACE_MAC; nextMood = MOOD_SPACE_MAC;
  isTransitioning = false; lidClose = 0.0f; targetLidClose = 0.0f;
  stateStartTime = now; stateDuration = 180000UL;
  lastInteractionTime = now; lastGagTime = now;
  storyLen = 0; storyIdx = 0;
  triggerSound(SND_ARCADE, 800);
}

void startBreakoutGame() {
  unsigned long now = millis();
  if (oledIsOff) setOledPower(true);
  stopAudioStudio();
  isPickedUp = false; pickupChillMode = false; isFallenSide = false;
  brkPadX = 64.0f;
  brkBallX = 64.0f; brkBallY = 48.0f;
  brkBallVx = (esp_random() % 2 == 0) ? 1.15f : -1.15f;
  brkBallVy = -1.30f;
  brkBricks[0] = 0xFF; brkBricks[1] = 0xFF; brkBricks[2] = 0xFF;
  brkScore = 0; brkLives = 3; brkLevel = 1;
  brkGameOver = false; brkGameOverMs = 0;
  gameTouchSteer = 0; gameTiltRoll = 0.0f;
  display.invertDisplay(false);
  currentMood = MOOD_BREAKOUT; nextMood = MOOD_BREAKOUT;
  isTransitioning = false; lidClose = 0.0f; targetLidClose = 0.0f;
  stateStartTime = now; stateDuration = 180000UL;
  lastInteractionTime = now; lastGagTime = now;
  storyLen = 0; storyIdx = 0;
  triggerSound(SND_ARCADE, 800);
}

void startCatchGame() {
  unsigned long now = millis();
  if (oledIsOff) setOledPower(true);
  stopAudioStudio();
  isPickedUp = false; pickupChillMode = false; isFallenSide = false;
  catX = 64.0f;
  for (int i = 0; i < 3; i++) {
    catItemX[i] = (float)random(12, 116);
    catItemY[i] = 16.0f - i * 20.0f;
    catItemVy[i] = 0.58f + (float)random(0, 26) * 0.01f;
    catItemType[i] = (i == 2) ? 2 : 0;
  }
  catScore = 0; catLives = 3;
  catGameOver = false; catGameOverMs = 0; catHitFlashUntil = 0;
  gameTouchSteer = 0; gameTiltRoll = 0.0f;
  display.invertDisplay(false);
  currentMood = MOOD_CATCH_GAME; nextMood = MOOD_CATCH_GAME;
  isTransitioning = false; lidClose = 0.0f; targetLidClose = 0.0f;
  stateStartTime = now; stateDuration = 180000UL;
  lastInteractionTime = now; lastGagTime = now;
  storyLen = 0; storyIdx = 0;
  triggerSound(SND_ARCADE, 800);
}

void startSimonGame() {
  unsigned long now = millis();
  if (oledIsOff) setOledPower(true);
  stopAudioStudio();
  isPickedUp = false;
  pickupChillMode = false;
  isFallenSide = false;
  simonLen = 1;
  simonStep = 0;
  simonSeq[0] = (uint8_t)(esp_random() % 5); // SOLO i 5 colori (0..4: Rosso/Verde/Blu/Giallo/Viola), MAI Mano!
  simonPhase = apdsConnected ? 0 : 4;
  simonPhaseMs = now;
  simonExpectedCol = (int8_t)simonSeq[0];
  simonGotCol = -1;
  apdsResetInspectReq = true;
  display.invertDisplay(false);
  currentMood = MOOD_SIMON;
  nextMood = MOOD_SIMON;
  isTransitioning = false;
  lidClose = 0.0f;
  targetLidClose = 0.0f;
  stateStartTime = now;
  stateDuration = apdsConnected ? 120000UL : 3200UL;
  lastInteractionTime = now;
  lastGagTime = now;
  storyLen = 0; storyIdx = 0;
  if (apdsConnected) triggerSound(SND_MAC_CHIME, 500);
  else               triggerSound(SND_HMM, 450);
}

void startTugOfWarAsInitiator() {
  unsigned long now = millis();
  if (oledIsOff) setOledPower(true);
  tugPos = 0;
  tugStartMs = now;
  tugNextAiPullMs = 0;
  tugFinished = false;
  tugWon = false;
  display.invertDisplay(false);
  currentMood = MOOD_TUG_OF_WAR;
  nextMood = MOOD_TUG_OF_WAR;
  isTransitioning = false;
  lidClose = 0.0f;
  targetLidClose = 0.0f;
  stateStartTime = now;
  stateDuration = 16000UL;
  lastInteractionTime = now;
  lastGagTime = now;
  storyLen = 0; storyIdx = 0;
  if (isSocialPeerReady()) {
    macNetSend(MN_TUG_START, peerNodeId, 0, 0);
  }
  triggerSound(SND_ARCADE, 650);
}

void handleTugPullLocal(unsigned long now) {
  if (currentMood != MOOD_TUG_OF_WAR || tugFinished) return;
  int8_t mySide = getEffectiveSide();
  int16_t delta = (mySide == 1) ? -14 : 14; // Sinistra tira verso -100, Destra tira verso +100
  tugPos = constrain((int16_t)(tugPos + delta), (int16_t)-100, (int16_t)100);
  lastInteractionTime = now;
  triggerSound(SND_PING, 65);
  if (isSocialPeerReady()) {
    macNetSend(MN_TUG_PULL, peerNodeId, delta, tugPos);
  }
  if ((mySide == 1 && tugPos <= -100) || (mySide == 2 && tugPos >= 100)) {
    tugFinished = true;
    tugWon = true;
    if (isSocialPeerReady()) macNetSend(MN_TUG_END, peerNodeId, mySide, 0);
    petHappiness = min(100, petHappiness + 12);
    addPetXp(20, false);
    forceMood(MOOD_OVERJOYED);
  }
}

void setup() {
  Serial.begin(115200);
  Serial.setTxTimeoutMs(0); // Non bloccare mai Serial.print su USB-CDC nativo ESP32-C3 dopo chiusura esptool!
  delay(400);
  pinMode(TOUCH_PIN, INPUT_PULLDOWN);  // Pull-down interno: zero falsi reset/tocchi su scheda nuda senza TTP223!
  pinMode(TOUCH2_PIN, INPUT_PULLDOWN); // Pull-down interno: zero falsi tocchi se GPIO 1 è scollegato sul pet standard!

  // Carica tipo OLED in anticipo così anche la schermata RESET WIFI / Happy Mac è subito perfetta su SH1106 1.3"!
  preferences.begin("mac-pet", true);
  oledType = constrain(preferences.getInt("oled_type", 0), 0, 1);
  preferences.end();

  // 1. Canale I2C Hardware (GPIO 8/9): Recovery bus anti-blocco post-reset + Display OLED (0x3C) + APDS-9960 (0x39)
  recoverI2cBus(OLED_SDA, OLED_SCL);
  Wire.setBufferSize(256); // Consente burst SH1106 da 128 byte per pagina in 1 sola transazione I2C!
  Wire.begin(OLED_SDA, OLED_SCL);
  Wire.setClock(100000);
  scanHwI2cBus();
  Wire.setClock(400000);
  bool oledOk = false;
  for (int attempt = 0; attempt < 3; attempt++) {
    if (display.begin(SSD1306_SWITCHCAPVCC, 0x3C)) {
      oledOk = true;
      break;
    }
    Serial.printf("ATTENZIONE: OLED tentativo %d/3 fallito, recovery I2C...\n", attempt + 1);
    Wire.end();
    recoverI2cBus(OLED_SDA, OLED_SCL);
    delay(120);
    Wire.setBufferSize(256);
    Wire.begin(OLED_SDA, OLED_SCL);
    Wire.setClock(100000);
  }
  Wire.setClock(400000);
  if (oledOk) {
    Serial.printf("OK: OLED inizializzato -> tipo=%d (%s)\n", oledType, oledType == 1 ? "SH1106 1.3\"" : "SSD1306 0.96\"");
    applyOledDriverConfig();
  } else {
    Serial.println(F("ERRORE: OLED non trovato su GPIO 8/9 (proseguo comunque senza blocco)!"));
  }
  initApds9960(); // Auto-rileva APDS-9960 su 0x39 (se non montato sul pet standard -> apdsConnected=false, zero overhead!)

  bool forcePortal = false;

  // Finestra di avvio (3,2 s) per Reset WiFi: dopo il boot i TTP223 si sono già autocalibrati,
  // quindi basta toccare UNO qualsiasi dei due tasti (SX o DX) oppure ENTRAMBI durante il countdown!
  {
    const unsigned long WIFI_RESET_WIN_MS = 3200;
    unsigned long winStart = millis();
    uint8_t touchHoldTicks = 0;
    unsigned long lastUiDraw = 0;

    while ((millis() - winStart) < WIFI_RESET_WIN_MS) {
      unsigned long nowW = millis();
      bool t1 = (digitalRead(TOUCH_PIN) == HIGH);
      bool t2 = (digitalRead(TOUCH2_PIN) == HIGH);

      if (t1 || t2) {
        if (touchHoldTicks < 10) touchHoldTicks++;
        if (touchHoldTicks >= 3) { // ~60 ms di debounce anti-disturbo
          forcePortal = true;
          break;
        }
      } else {
        touchHoldTicks = 0;
      }

      if (nowW - lastUiDraw >= 60) {
        lastUiDraw = nowW;
        unsigned long remMs = WIFI_RESET_WIN_MS - (nowW - winStart);
        int barW = (int)((remMs * 104UL) / WIFI_RESET_WIN_MS);

        display.clearDisplay();
        display.drawRect(3, 10, 122, 51, SSD1306_WHITE);
        display.setTextSize(1);
        display.setTextColor(SSD1306_WHITE);
        display.setCursor(17, 16);
        display.print("AVVIO MACPLUS...");
        display.setCursor(11, 30);
        display.print("TOCCA = RESET WIFI");
        display.drawRect(10, 46, 108, 7, SSD1306_WHITE);
        if (barW > 0) display.fillRect(12, 48, barW, 3, SSD1306_WHITE);
        flushOledDisplay();
      }
      delay(20);
    }
  }

  if (forcePortal) {
    display.clearDisplay();
    display.drawRect(3, 10, 122, 51, SSD1306_WHITE);
    display.setTextSize(1);
    display.setTextColor(SSD1306_WHITE);
    display.setCursor(25, 16);
    display.print("RESET WIFI!");
    display.setCursor(12, 30);
    display.print("AP: MacPlus-Pet");
    display.setCursor(12, 43);
    display.print("IP: 192.168.4.1");
    flushOledDisplay();

    // Avvia WIFI_STA prima di resettare così ESP32 cancella sempre le credenziali salvate in NVS!
    WiFi.mode(WIFI_STA);
    delay(80);
    wm.resetSettings();
    WiFi.disconnect(true, true);
    preferences.begin("mac-pet", false);
    preferences.remove("wifi_ssid");
    preferences.remove("wifi_pass");
    preferences.end();
    delay(1500);
  }

  preferences.begin("mac-pet", true);
  savedApiKey = preferences.getString("api_key", "");
  String c = preferences.getString("city", "Roma");
  strncpy(savedCity, c.c_str(), sizeof(savedCity) - 1);
  savedCity[sizeof(savedCity) - 1] = '\0';
  savedVolume = constrain(preferences.getInt("volume", 100), 0, 100);
  talkLevel = constrain(preferences.getInt("talk_lvl", 2), 0, 4);
  nightModeEnabled = preferences.getBool("night_mode", true);
  nightOledOff = preferences.getBool("night_oled", true);
  nightStartMin = constrain(preferences.getInt("night_start", 23 * 60), 0, 1439);
  nightEndMin   = constrain(preferences.getInt("night_end", 7 * 60 + 30), 0, 1439);
  gyInvertX = preferences.getBool("gy_inv_x", false);
  gyInvertY = preferences.getBool("gy_inv_y", false);
  gySensitivity = constrain(preferences.getInt("gy_sens", 2), 1, 3);
  gyAxisX = constrain(preferences.getInt("gy_axis_x", 0), 0, 2);
  String h = preferences.getString("hostname", "macplus");
  if (h.length() == 0) h = "macplus";
  strncpy(savedHostname, h.c_str(), sizeof(savedHostname) - 1);
  savedHostname[sizeof(savedHostname) - 1] = '\0';
  socialEnabled = preferences.getBool("soc_en", true);
  socialProximityOnly = preferences.getBool("soc_prox", false);
  bleEnabled = preferences.getBool("ble_en", true);
  blePresenceAuto = preferences.getBool("ble_pres", true);
  bleOnlySmsWa = preferences.getBool("ble_sms_wa", true);
  String btNameStr = preferences.getString("ble_name", "");
  btNameStr.trim();
  strncpy(bleCustomName, btNameStr.c_str(), sizeof(bleCustomName) - 1);
  bleCustomName[sizeof(bleCustomName) - 1] = '\0';
  String vipStr = preferences.getString("ble_vip", "");
  strncpy(bleVipContacts, vipStr.c_str(), sizeof(bleVipContacts) - 1);
  bleVipContacts[sizeof(bleVipContacts) - 1] = '\0';
  socialRssiMin = constrain(preferences.getInt("soc_rssi", -55), -75, -35);
  {
    int savedSocInt = preferences.getInt("soc_int", 65);
    socialGameIntervalSec = (savedSocInt <= 0) ? 0 : constrain(savedSocInt, 15, 3600);
  }
  myDeskPos = constrain(preferences.getInt("desk_pos", 0), 0, 2);
  hourlyChimeEnabled = preferences.getBool("chime_en", true);
  jukeboxAutoEnabled = preferences.getBool("jb_auto_en", true);
  jukeboxAutoMins = constrain(preferences.getInt("jb_auto_min", 20), 1, 180);
  holidayCameoMins = constrain(preferences.getInt("hol_min", 5), 0, 180);
  alarmEnabled = preferences.getBool("alarm_en", false);
  alarmTimeMin = constrain(preferences.getInt("alarm_min", 7 * 60 + 30), 0, 1439);
  alarmSoundMode = constrain(preferences.getInt("alarm_snd", 0), 0, 6);
  alarmWavFile = preferences.getString("alarm_wav", "");
  savedWavFx = constrain(preferences.getInt("wav_fx", 1), 0, 4);
  alarmRepeatDaily = preferences.getBool("alarm_rep", true);
  oledType = constrain(preferences.getInt("oled_type", 0), 0, 1);
  dualTouchEnabled = preferences.getBool("dual_touch", false);
  deskProEnabled = preferences.getBool("desk_pro", true);
  apdsEnabled = preferences.getBool("apds_en", true);
  apdsDarkSleep = preferences.getBool("apds_dark2", true);
  apdsDarkThreshold = constrain(preferences.getInt("apds_dth", 22), 1, 250);
  apdsRot = constrain(preferences.getInt("apds_rot", 1), 0, 3);
  savedWifiSsid = preferences.getString("wifi_ssid", "");
  savedWifiPass = preferences.getString("wifi_pass", "");
  petXp = preferences.getUInt("pet_xp", 0);
  petTotalPets = preferences.getUInt("pet_pets", 0);
  petDaysAlive = max<uint16_t>(1, preferences.getUShort("pet_days", 1));
  petLastYday = preferences.getShort("pet_yday", -1);
  arcadeHighScore = preferences.getUShort("hi_arc", 0);
  simonHighScore = preferences.getUShort("hi_sim", 0);
  spaceHighScore = preferences.getUShort("hi_spc", 0);
  breakoutHighScore = preferences.getUShort("hi_brk", 0);
  catchHighScore = preferences.getUShort("hi_cat", 0);
  preferences.end();
  loadApdsColors();

  // Inizializza memoria Flash Audio 1 MB (LittleFS) per clip WAV personalizzate + Voce Chipmunk
  littleFsReady = LittleFS.begin(true);
  if (littleFsReady) {
    if (!LittleFS.exists("/wav")) LittleFS.mkdir("/wav");
    Serial.printf("OK: LittleFS Audio attivo (%u / %u KB)\n",
                  (unsigned)(LittleFS.usedBytes() / 1024UL), (unsigned)(LittleFS.totalBytes() / 1024UL));
  } else {
    Serial.println(F("ATTENZIONE: LittleFS non montato."));
  }

  // 2. Canale I2C Software isolato (GPIO 7/10) dedicato SOLO al GY-521
  // La calibrazione dello zero è ritardata (5s dopo l'avvio + attesa fermo) per evitare errori mentre lo appoggi
  if (initMPUIsolated()) {
    mpuConnected = true;
    mpuCalibrated = false;
    Serial.println(F("OK: GY-521 isolato attivo su GPIO 7/10 (calibrazione ritardata da fermo)..."));
  } else {
    Serial.println(F("ATTENZIONE: GY-521 non risponde su GPIO 7/10."));
  }

  randomSeed(esp_random());
  for (int i = 0; i < 16; i++) matrixCols[i] = random(0, 64);
  for (int i = 0; i < 10; i++) {
    sporeX[i] = random(4, 124);
    sporeY[i] = random(18, 64);
  }
  for (int i = 0; i < 12; i++) {
    weatherDropX[i] = random(4, 124);
    weatherDropY[i] = random(0, 64);
  }

  currentMood = MOOD_HAPPY_MAC;
  applyMoodTargets(MOOD_HAPPY_MAC);
  renderFace(millis(), 0);

  WiFi.mode(WIFI_STA);
  WiFi.setSleep(false);
  WiFi.setAutoReconnect(true);
  WiFi.persistent(true);

  wm.setConnectTimeout(10);
  wm.setConfigPortalTimeout(forcePortal ? 120 : 60);
  wm.setSaveParamsCallback(saveWiFiParamsCallback);
  wm.setAPCallback(configModeCallback);
  if (savedApiKey.length() > 0) custom_api_key.setValue(savedApiKey.c_str(), 60);
  custom_city.setValue(savedCity, 40);
  char volBuf[4];
  snprintf(volBuf, sizeof(volBuf), "%d", savedVolume);
  custom_volume.setValue(volBuf, 4);
  custom_night.setValue(nightModeEnabled ? "1" : "0", 2);

  wm.addParameter(&custom_api_key);
  wm.addParameter(&custom_city);
  wm.addParameter(&custom_volume);
  wm.addParameter(&custom_night);

  bool wifiOk = false;
  if (forcePortal) {
    wm.setEnableConfigPortal(true);
    wifiOk = wm.startConfigPortal("MacPlus-Pet");
  } else if (wm.getWiFiIsSaved()) {
    wm.setEnableConfigPortal(false);
    wifiOk = wm.autoConnect("MacPlus-Pet");
  } else if (savedWifiSsid.length() > 0) {
    // Ripristino automatico dal backup Preferences se NVS WiFi si è azzerata!
    Serial.printf("WiFi: ripristino credenziali da backup Preferences (%s)...\n", savedWifiSsid.c_str());
    WiFi.begin(savedWifiSsid.c_str(), savedWifiPass.c_str());
    unsigned long t0 = millis();
    while (WiFi.status() != WL_CONNECTED && (millis() - t0) < 10000UL) {
      delay(100);
    }
    wifiOk = (WiFi.status() == WL_CONNECTED);
  } else {
    // Prima accensione (nessun WiFi salvato): apre AP MacPlus-Pet per 60s (192.168.4.1), poi parte comunque offline + ESP-NOW!
    wm.setEnableConfigPortal(true);
    wifiOk = wm.startConfigPortal("MacPlus-Pet");
  }

  wifi_config_t staConf = {};
  bool nvsHasSsid = (esp_wifi_get_config(WIFI_IF_STA, &staConf) == ESP_OK && staConf.sta.ssid[0] != 0);
  if (nvsHasSsid && savedWifiSsid.length() == 0) {
    savedWifiSsid = String((const char*)staConf.sta.ssid);
    savedWifiPass = String((const char*)staConf.sta.password);
  }
  wifiHasSavedCreds = wifiOk || wm.getWiFiIsSaved() || nvsHasSsid || (savedWifiSsid.length() > 0);

  if (wifiOk) {
    String curSsid = WiFi.SSID();
    String curPass = WiFi.psk();
    if (curSsid.length() > 0 && (curSsid != savedWifiSsid || curPass != savedWifiPass)) {
      savedWifiSsid = curSsid;
      savedWifiPass = curPass;
      preferences.begin("mac-pet", false);
      preferences.putString("wifi_ssid", savedWifiSsid);
      preferences.putString("wifi_pass", savedWifiPass);
      preferences.end();
    }
    configTime(0, 0, "pool.ntp.org", "time.google.com");
    setenv("TZ", "CET-1CEST,M3.5.0,M10.5.0/3", 1);
    tzset();
    ntpConfigured = true;
    wasWifiConnected = true;
    setupLocalWebServer();
    startAsyncWeatherFetch();
    lastWeatherFetch = millis();
    nextWeatherAttempt = lastWeatherFetch + WEATHER_RETRY_INTERVAL;
  } else if (wifiHasSavedCreds) {
    // Avviato con router/hotspot momentaneamente assente: programma subito il watchdog di riconnessione automatica!
    unsigned long bootNow = millis();
    nextWifiReconnectMs = bootNow + 4000UL;
    wifiReconnectingUntil = bootNow + 12000UL;
  }
  setupMacNet();  // Avvia ESP-NOW sia con WiFi connesso (stesso canale router) sia offline (canale 1)
  // Ri-semina random() DOPO avvio RF WiFi/ESP-NOW + myNodeId univoco (evita sequenze identiche tra due MacPlus!)
  randomSeed(esp_random() ^ ((uint32_t)myNodeId << 16) ^ micros());
  setupI2S();     // Avvia I2S + audioTask DOPO OLED e WiFi così l'avvio è sempre istantaneo e pulito
  setupBleAncs(); // Avvia Bluetooth BLE Apple ANCS ("MacPlus-Pet") per notifiche iPhone native
  lastInteractionTime = millis();
  lastChatterVoiceTime = millis();
  lastGagTime = millis();
  lastAutoJukeboxTime = millis();
  nextStoryTime = millis() + (unsigned long)random(300000, 600000); // Prima mini-storia dopo 5-10 min
  triggerSound(SND_MAC_CHIME, 1000);
  bootAboutPending = true;
  bootAboutShowAtMs = millis() + 8500UL; // Dopo Happy Mac, calibrazione e banner BLE iniziale!
  lastEmotionTick = millis();
  stateStartTime = millis();
  if (mpuConnected) {
    requestMpuRecalibration(MPU_BOOT_CALIB_DELAY_MS);
  }
}

// =========================================================================
// LETTURA SENSORI CON PERSONALITÀ PET (TTP223 & GY-521 ISOLATO)
// =========================================================================
void forceMood(enum Mood m) {
  storyLen = 0;
  storyIdx = 0;
  storyStepVoicePending = false;
  nextMood = m;
  isTransitioning = true;
  targetLidClose = 1.0f;
  lastInteractionTime = millis();
  calmMovesSinceGag = 0;
}

void enterPickedUpRage(unsigned long now) {
  if (oledIsOff) setOledPower(true);
  display.invertDisplay(false);
  isPickedUp = true;
  pickedUpStartTime = now;
  setDownImpulseTime = 0;
  deskRestSamples = 0;
  pendingTapCount = 0;
  holdStage = 0;
  petStreak = 0;
  wokeFromTouch = false;
  notifyHoldHandled = false;
  touchDownTime = now;
  touchWaitRelease = (digitalRead(TOUCH_PIN) == HIGH) || (dualTouchEnabled && digitalRead(TOUCH2_PIN) == HIGH);
  storyLen = 0;
  storyIdx = 0;
  storyStepVoicePending = false;
  currentMood = MOOD_PICKED_UP;
  nextMood = MOOD_PICKED_UP;
  isTransitioning = false;
  isBlinking = false;
  lidClose = 0.0f;
  targetLidClose = 0.0f;
  targetEyeW = 38;
  targetEyeH = 44;
  stateStartTime = now;
  stateDuration = 5000;
  lastInteractionTime = now;
  lastPickupRantTime = now;
  pickupRantStep = 0;
  pickupStage = 0;
  triggerSound(SND_CHATTER_CURIOUS, 420);
}

void triggerEyeSlam(int8_t dir, float peakAccel) {
  unsigned long now = millis();
  if (oledIsOff) setOledPower(true);
  display.invertDisplay(false);

  slamDir = dir; // 1=DESTRA, 2=SINISTRA, 3=ALTO, 4=BASSO
  slamPower = constrain(peakAccel / 6.0f, 0.7f, 1.4f);
  lastSlamPeak = peakAccel;
  slamBonkPlayed = false;
  slamHardCrack = (peakAccel > 7.8f);

  // Reazione ISTANTANEA senza blink di transizione!
  currentMood = MOOD_SLAM;
  nextMood = MOOD_SLAM;
  isTransitioning = false;
  isBlinking = false;
  lidClose = 0.0f;
  targetLidClose = 0.0f;
  stateStartTime = now;
  stateDuration = 1950;
  lastInteractionTime = now;
  if (lastSlamTriggerTime == 0 || (now - lastSlamTriggerTime > 900UL)) {
    petHappiness = max(5, petHappiness - 14);
    losePetXp(8);
  }
  lastSlamTriggerTime = now;
  calmMovesSinceGag = 0;

  // Effetto Domino ESP-NOW: propaga l'onda d'urto all'amico vicino (con anti-loop 3s)
  if (isSocialPeerReady() && (now - lastSlamSyncTime > 3000UL)) {
    int8_t mySide = getEffectiveSide();
    bool towardPeer = (mySide == 1 && dir == 1) || (mySide == 2 && dir == 2);
    if (towardPeer || peakAccel > 4.5f) {
      lastSlamSyncTime = now;
      macNetSend(MN_SLAM_WAVE, peerNodeId, (int16_t)dir, 0);
    }
  }
}

void checkSensors(unsigned long now) {
  bool touch1Now = (digitalRead(TOUCH_PIN) == HIGH);
  bool touch2Now = dualTouchEnabled && (digitalRead(TOUCH2_PIN) == HIGH);
  static bool prevTouch1Raw = false;

  // === CONTROLLI DIRETTI A ZERO LATENZA PER MINI-GIOCHI INTERATTIVI (Arcade, Space Mac, Breakout, Acchiappa, Simon, Tiro Fune) ===
  bool skipNormalTouch = false;
  if (isAnyInteractiveGameMood(currentMood)) {
    bool r1 = (touch1Now && !prevTouch1Raw);
    bool r2 = (touch2Now && !lastTouch2State);
    static unsigned long gameHoldStart = 0;
    static unsigned long gameBothHoldStart = 0;
    bool anyT = (touch1Now || touch2Now);
    if (anyT) {
      if (gameHoldStart == 0) gameHoldStart = now;
    } else {
      gameHoldStart = 0;
    }
    if (touch1Now && touch2Now) {
      if (gameBothHoldStart == 0) gameBothHoldStart = now;
    } else {
      gameBothHoldStart = 0;
    }

    if (currentMood == MOOD_ARCADE_GAME) {
      // Tasto SX (TOUCH_PIN) = Pulsante A (Salta / Doppio Salto) | Tasto DX (TOUCH2_PIN) = Pulsante B (Salto Alto + Dash!)
      if (gameHoldStart > 0 && (now - gameHoldStart >= 750UL)) {
        gameHoldStart = 0;
        touchWaitRelease = true;
        forceMood(MOOD_HAPPY);
      } else if (r1) {
        lastInteractionTime = now;
        if (arcGameOver) {
          if (now - arcGameOverMs >= 450UL) startArcadeGame();
        } else if (arcJumpsLeft > 0) {
          arcMacVy = -3.95f;
          arcJumpsLeft--;
          triggerSound(SND_PING, 65);
        }
      } else if (r2) {
        lastInteractionTime = now;
        if (arcGameOver) {
          if (now - arcGameOverMs >= 450UL) startArcadeGame();
        } else {
          arcMacVy = -4.75f;
          arcDashUntil = now + 400UL;
          if (arcJumpsLeft > 0) arcJumpsLeft--;
          triggerSound(SND_BOING, 130);
        }
      }
    } else if (currentMood == MOOD_SPACE_MAC || currentMood == MOOD_BREAKOUT || currentMood == MOOD_CATCH_GAME) {
      // Controllo fluido SX/DX (tieni premuto SX o DX per scorrere, oppure inclina il MacPlus!)
      // Uscita: 2 mani insieme (SX+DX >=350ms), oppure Touch Singolo Hold >=750ms, oppure a Game Over Hold >=600ms!
      bool curOver = (currentMood == MOOD_SPACE_MAC) ? spcGameOver : ((currentMood == MOOD_BREAKOUT) ? brkGameOver : catGameOver);
      unsigned long curOverMs = (currentMood == MOOD_SPACE_MAC) ? spcGameOverMs : ((currentMood == MOOD_BREAKOUT) ? brkGameOverMs : catGameOverMs);
      bool wantExit = (dualTouchEnabled && gameBothHoldStart > 0 && (now - gameBothHoldStart >= 350UL)) ||
                      (!dualTouchEnabled && gameHoldStart > 0 && (now - gameHoldStart >= 750UL)) ||
                      (curOver && gameHoldStart > 0 && (now - gameHoldStart >= 600UL));
      if (wantExit) {
        gameTouchSteer = 0;
        gameHoldStart = 0;
        gameBothHoldStart = 0;
        touchWaitRelease = true;
        forceMood(MOOD_HAPPY);
      } else if (curOver && (r1 || r2) && (now - curOverMs >= 450UL)) {
        if (currentMood == MOOD_SPACE_MAC) startSpaceGame();
        else if (currentMood == MOOD_BREAKOUT) startBreakoutGame();
        else startCatchGame();
      } else {
        if (touch1Now && !touch2Now)      gameTouchSteer = -1; // SX
        else if (touch2Now && !touch1Now) gameTouchSteer = 1;  // DX
        else                              gameTouchSteer = 0;
        if (gameTouchSteer != 0 || fabs(gameTiltRoll) > 0.05f) {
          lastInteractionTime = now;
        }
        if (r1 || r2) {
          lastInteractionTime = now;
          if (currentMood == MOOD_SPACE_MAC && spcBulY < 10.0f) {
            spcBulX = spcShipX;
            spcBulY = 53.0f;
            spcLastShotMs = now;
            triggerSound(SND_PING, 50);
          }
        }
      }
    } else if (currentMood == MOOD_TUG_OF_WAR) {
      // Ogni tap su SX o DX tira subito la corda verso di te!
      if (r1 || r2) {
        handleTugPullLocal(now);
      }
    } else if (currentMood == MOOD_SIMON) {
      // Un tap qualsiasi esce da Simon Says in qualsiasi momento!
      if ((r1 || r2) && (now - stateStartTime > 500UL)) {
        touchWaitRelease = true;
        forceMood(MOOD_IDLE);
      }
    }
    prevTouch1Raw = touch1Now;
    lastTouch2State = touch2Now;
    lastTouchState = anyT;
    pendingTapCount = 0;
    skipNormalTouch = true;
  } else {
    gameTouchSteer = 0;
  }

  if (!skipNormalTouch) {
  // Rilevamento direzione carezza SX <-> DX e Super Coccole a 2 mani (solo se Doppio Touch attivo!)
  if (dualTouchEnabled && !isPickedUp && !pickupChillMode && !isFallenSide && !isTiltedNow && !alarmRinging && !thereminActive &&
      (long)(now - touchCooldownUntil) >= 0) {
    bool rise1 = (touch1Now && !prevTouch1Raw);
    bool rise2 = (touch2Now && !lastTouch2State);
    if (touch1Now || touch2Now) {
      touchApdsQuietUntil = now + 250UL; // Silenzia APDS solo durante il tocco + 250 ms di rilascio (ripristino immediato!)
    }
    unsigned long swipeCooldownMs = (currentMood == MOOD_CLOCK || currentMood == MOOD_WEATHER || currentMood == MOOD_DESK_PRO) ? 380UL : 680UL;
    unsigned long swipeWinMs = (currentMood == MOOD_CLOCK || currentMood == MOOD_WEATHER || currentMood == MOOD_DESK_PRO) ? 460UL : 780UL;
    auto startBigCuddle = [&](int8_t dir, bool twoHands) {
      clockLauncherIdx = -1;
      dualSwipeDir = dir;
      if (twoHands) {
        cuddleLevel = 3;
        petIsSick = false;
        petHappiness = min(100, petHappiness + 16);
        addPetXp(6, false);
      } else {
        if (lastCuddleMs > 0 && (now - lastCuddleMs) < 4800UL) {
          cuddleLevel = min<uint8_t>(3, cuddleLevel + 1);
        } else {
          cuddleLevel = 1;
        }
        if (cuddleLevel >= 3) petIsSick = false;
        petHappiness = min(100, petHappiness + 11);
        addPetXp(3, false);
      }
      lastCuddleMs = now;
      petTotalPets++;
      if (currentMood == MOOD_CUDDLE) {
        stateStartTime = now;
        stateDuration = (cuddleLevel >= 3) ? 4400UL : 3600UL;
      } else {
        forceMoodInstant(MOOD_CUDDLE);
        stateDuration = (cuddleLevel >= 3) ? 4400UL : 3600UL;
      }
      targetX = (dir > 0) ? 7.0f : ((dir < 0) ? -7.0f : 0.0f);
      if (twoHands) {
        triggerSound(SND_CUDDLE_PURR, 1700);
      } else if (dir > 0) {
        triggerSound(SND_CUDDLE_COO, 1300);
      } else {
        triggerSound(SND_CUDDLE_PURR, 1500);
      }
      if (isSocialPeerReady()) macNetSend(MN_PETTING, peerNodeId, 0, 0);
    };
    if (rise1) {
      touch1LastRiseMs = now;
      if (touch2LastRiseMs > 0 && (now - touch2LastRiseMs) < swipeWinMs && (now - lastDualSwipeMs) > swipeCooldownMs) {
        lastDualSwipeMs = now;
        pendingTapCount = 0;
        pendingTapSide = 0;
        swipeConsumedTouch = true;
        if (oledIsOff) setOledPower(true);
        lastInteractionTime = now;
        if ((now - touch2LastRiseMs) < 55UL) {
          // Entrambi toccati insieme -> Super Coccole a 2 mani!
          startBigCuddle(0, true);
        } else if (currentMood == MOOD_CLOCK) {
          // Swipe DX -> SX su Orologio: scorre indietro il carosello 6 giochi!
          if (clockLauncherIdx < 0) clockLauncherIdx = 5;
          else clockLauncherIdx = (clockLauncherIdx + 5) % 6;
          stateStartTime = now;
          stateDuration = 12000;
          triggerSound(SND_PING, 95);
        } else if (currentMood == MOOD_WEATHER || currentMood == MOOD_DESK_PRO) {
          // Swipe DX -> SX su Meteo: scorre indietro tra Attuale / 6 Ore / Dettagli / 3 Giorni!
          if (currentMood == MOOD_DESK_PRO) {
            weatherPageIdx = 0;
            forceMoodInstant(MOOD_WEATHER);
          } else {
            weatherPageIdx = (weatherPageIdx + 3) % 4;
          }
          stateStartTime = now;
          stateDuration = 12000;
          triggerSound(SND_PING, 95);
        } else {
          // Carezza coccolosa da DESTRA verso SINISTRA (DX -> SX)!
          startBigCuddle(-1, false);
        }
        touch1LastRiseMs = 0;
        touch2LastRiseMs = 0;
      }
    }
    if (rise2) {
      touch2LastRiseMs = now;
      if (touch1LastRiseMs > 0 && (now - touch1LastRiseMs) < swipeWinMs && (now - lastDualSwipeMs) > swipeCooldownMs) {
        lastDualSwipeMs = now;
        pendingTapCount = 0;
        pendingTapSide = 0;
        swipeConsumedTouch = true;
        if (oledIsOff) setOledPower(true);
        lastInteractionTime = now;
        if ((now - touch1LastRiseMs) < 55UL) {
          // Entrambi toccati insieme -> Super Coccole a 2 mani!
          startBigCuddle(0, true);
        } else if (currentMood == MOOD_CLOCK) {
          // Swipe SX -> DX su Orologio: scorre avanti il carosello 6 giochi!
          if (clockLauncherIdx < 0) clockLauncherIdx = 0;
          else clockLauncherIdx = (clockLauncherIdx + 1) % 6;
          stateStartTime = now;
          stateDuration = 12000;
          triggerSound(SND_PING, 95);
        } else if (currentMood == MOOD_WEATHER || currentMood == MOOD_DESK_PRO) {
          // Swipe SX -> DX su Meteo: scorre avanti tra Attuale -> 6 Ore -> Dettagli -> 3 Giorni!
          if (currentMood == MOOD_DESK_PRO) {
            weatherPageIdx = 2;
            forceMoodInstant(MOOD_WEATHER);
          } else {
            weatherPageIdx = (weatherPageIdx + 1) % 4;
          }
          stateStartTime = now;
          stateDuration = 12000;
          triggerSound(SND_PING, 95);
        } else {
          // Carezza coccolosa da SINISTRA verso DESTRA (SX -> DX)!
          startBigCuddle(1, false);
        }
        touch1LastRiseMs = 0;
        touch2LastRiseMs = 0;
      }
    }
  }
  prevTouch1Raw = touch1Now;
  lastTouch2State = touch2Now;

  bool touchNow = touch1Now || touch2Now;

  if (petStreak > 0 && (now - lastPetTime > 6000)) {
    petStreak = 0;
  }

  // Finché il MacPlus è sollevato in aria (MOOD_PICKED_UP o pickupChillMode), caduto di lato,
  // oppure in attesa di rilascio pulito / cooldown post-appoggio, ignora il sensore touch!
  if (isPickedUp || pickupChillMode || isFallenSide) {
    pendingTapCount = 0;
    pendingTapSide = 0;
    activeTouchSide = 0;
    swipeConsumedTouch = false;
    holdStage = 0;
    petStreak = 0;
    touchDownTime = now;
    touchWaitRelease = touchNow;
    lastTouchState = touchNow;
  } else if (touchWaitRelease) {
    pendingTapCount = 0;
    pendingTapSide = 0;
    activeTouchSide = 0;
    swipeConsumedTouch = false;
    holdStage = 0;
    if (!touchNow) {
      touchWaitRelease = false;
      lastTouchState = false;
      touchCooldownUntil = now + 180UL;
    } else {
      lastTouchState = true;
    }
  } else if ((long)(now - touchCooldownUntil) < 0) {
    pendingTapCount = 0;
    pendingTapSide = 0;
    activeTouchSide = 0;
    swipeConsumedTouch = false;
    holdStage = 0;
    if (touchNow) touchWaitRelease = true;
    lastTouchState = touchNow;
  } else {
  // 1. Dito appena appoggiato sul tetto del Mac
  if (touchNow && !lastTouchState) {
    touchDownTime = now;
    holdStage = 0;
    if (!swipeConsumedTouch) {
      if (touch1Now && touch2Now) activeTouchSide = 3;
      else if (touch2Now)         activeTouchSide = 2; // Destra (TOUCH2_PIN)
      else                        activeTouchSide = 1; // Sinistra (TOUCH_PIN)
    }

    // Se l'OLED era spento di notte (o manualmente), risveglialo subito al tocco
    if (oledIsOff) {
      setOledPower(true);
      wokeFromTouch = true;
      pendingTapCount = 0;
      pendingTapSide = 0;
      petStreak = 0;
      forceMood(MOOD_SURPRISED);
    } else if (currentMood == MOOD_IDLE || currentMood == MOOD_LOOK || currentMood == MOOD_SLEEPY) {
      targetY = -7.0f;
      targetEyeW = 40.0f;
      targetEyeH = 45.0f;
    }
  }
  // 2. Dito mantenuto appoggiato -> Crescita di intensità su 3 livelli + protezione anti-blocco TTP223
  else if (touchNow) {
    if (touch1Now && touch2Now) activeTouchSide = 3;
    unsigned long holdDuration = now - touchDownTime;
    bool liftingOrTilting = isTiltedNow || (handHoldSamples >= 5) ||
                            (liftImpulseTime > 0 && (now - liftImpulseTime) < 1200UL);

    if (holdDuration > MAX_TOUCH_HOLD_MS) {
      if (holdStage >= 1) {
        const unsigned long remainMs = 2200;
        if (stateDuration > remainMs && now >= (stateDuration - remainMs)) {
          stateStartTime = now - (stateDuration - remainMs);
        } else {
          stateStartTime = now;
          stateDuration = remainMs;
        }
      }
      holdStage = 0;
      pendingTapCount = 0;
      pendingTapSide = 0;
      notifyHoldHandled = false;
      swipeConsumedTouch = false;
      wokeFromTouch = false;
      touchWaitRelease = true;
    }
    else if (!swipeConsumedTouch && holdStage == 0 && holdDuration > 550 && !liftingOrTilting) {
      if (alarmRinging || currentMood == MOOD_ALARM) {
        // Pressione lunga sulla sveglia -> SPEGNE LA SVEGLIA!
        notifyHoldHandled = true;
        pendingTapCount = 0;
        pendingTapSide = 0;
        petStreak = 0;
        stopAlarm();
      } else if (currentMood == MOOD_NOTIFY && !notifyHoldHandled) {
        // Pressione lunga su notifica iPhone: Rispondi a chiamata (Positive) oppure Cancella notifica da iPhone (Negative)!
        notifyHoldHandled = true;
        pendingTapCount = 0;
        pendingTapSide = 0;
        petStreak = 0;
        lastInteractionTime = now;
        if (notifyAncsUid != 0) {
          if (notifyAncsCat == 1) {
            sendAncsNotificationAction(notifyAncsUid, 0); // Rispondi su iPhone!
            triggerSound(SND_VOICE_GREET, 420);
          } else {
            sendAncsNotificationAction(notifyAncsUid, 1); // Cancella anche su iPhone!
            ancsUnreadRemove(notifyAncsUid);
            triggerSound(SND_PING, 120);
          }
        } else if (bleAndroidMode) {
          if (notifyAncsCat == 1) {
            sendAndroidBleTx("ACT|CALL_ACCEPT");
            triggerSound(SND_VOICE_GREET, 420);
          } else {
            sendAndroidBleTx("ACT|DISMISS");
            triggerSound(SND_PING, 120);
          }
        }
        notifyAncsUid = 0;
        forceMood(MOOD_WINK);
      } else if (currentMood == MOOD_CLOCK && clockLauncherIdx >= 0 && !notifyHoldHandled) {
        // Pressione lunga nel menu giochi dell'Orologio -> torna all'Orologio!
        notifyHoldHandled = true;
        pendingTapCount = 0;
        pendingTapSide = 0;
        clockLauncherIdx = -1;
        stateStartTime = now;
        stateDuration = 8000;
        triggerSound(SND_PING, 90);
      } else if (!notifyHoldHandled) {
        holdStage = 1;
        pendingTapCount = 0;
        pendingTapSide = 0;
        petStreak = 0;
        lastInteractionTime = now;
        petHappiness = min(100, petHappiness + 10);
        isTransitioning = false;
        isBlinking = false;
        lidClose = 0.0f;
        // Una carezza lunga cura il raffreddore virtuale (stile EMO)!
        if (dualTouchEnabled) {
          // Sul Big (Doppio Touch): mano appoggiata sulla testa = coccola progressiva MOOD_CUDDLE!
          if (petIsSick) {
            petIsSick = false;
            petHappiness = min(100, petHappiness + 15);
          }
          cuddleLevel = 1;
          lastCuddleMs = now;
          dualSwipeDir = (activeTouchSide == 2) ? 1 : ((activeTouchSide == 1) ? -1 : 0);
          currentMood = MOOD_CUDDLE;
          nextMood = MOOD_CUDDLE;
          applyMoodTargets(MOOD_CUDDLE);
          if (activeTouchSide == 2) triggerSound(SND_CUDDLE_COO, 1300);
          else                      triggerSound(SND_CUDDLE_PURR, 1450);
          if (isSocialPeerReady()) macNetSend(MN_PETTING, peerNodeId, 0, 0);
        } else if (petIsSick) {
          petIsSick = false;
          petHappiness = min(100, petHappiness + 15);
          currentMood = MOOD_OVERJOYED;
          nextMood = MOOD_OVERJOYED;
          applyMoodTargets(MOOD_OVERJOYED);
        } else {
          currentMood = MOOD_PURR;
          nextMood = MOOD_PURR;
          applyMoodTargets(MOOD_PURR);
          // Gelosia social: avvisa l'amico vicino che mi stanno coccolando!
          if (isSocialPeerReady()) {
            macNetSend(MN_PETTING, peerNodeId, 0, 0);
          }
        }
      }
    }
    else if (holdStage == 1 && holdDuration > 1600 && !liftingOrTilting) {
      holdStage = 2;
      if (dualTouchEnabled) {
        cuddleLevel = 2;
        lastCuddleMs = now;
        currentMood = MOOD_CUDDLE;
        nextMood = MOOD_CUDDLE;
        stateStartTime = now;
        stateDuration = 4000;
        triggerSound(SND_CUDDLE_COO, 1300);
      } else {
        Mood stage2Pool[] = {MOOD_LOVE, MOOD_STARSTRUCK, MOOD_OVERJOYED};
        currentMood = stage2Pool[random(3)];
        nextMood = currentMood;
        isTransitioning = false;
        isBlinking = false;
        lidClose = 0.0f;
        applyMoodTargets(currentMood);
      }
    }
    else if (holdStage == 2 && holdDuration > 2800 && !liftingOrTilting) {
      holdStage = 3;
      if (dualTouchEnabled) {
        cuddleLevel = 3;
        lastCuddleMs = now;
        petIsSick = false;
        petHappiness = min(100, petHappiness + 10);
        currentMood = MOOD_CUDDLE;
        nextMood = MOOD_CUDDLE;
        stateStartTime = now;
        stateDuration = 4600;
        triggerSound(SND_CUDDLE_PURR, 1650);
      } else {
        Mood stage3Pool[] = {MOOD_ELEVEN, MOOD_STARWARS, MOOD_LASER_EYES, MOOD_COOL};
        currentMood = stage3Pool[random(4)];
        nextMood = currentMood;
        isTransitioning = false;
        isBlinking = false;
        lidClose = 0.0f;
        applyMoodTargets(currentMood);
      }
    }

    if (holdStage >= 1) {
      stateStartTime = now;
      if (holdStage == 1 && activeSound == SND_NONE) {
        triggerSound(dualTouchEnabled ? SND_CUDDLE_PURR : SND_PURR, dualTouchEnabled ? 1300 : 600);
      }
    }
  }
  // 3. Dito sollevato
  else if (!touchNow && lastTouchState) {
    unsigned long pressDuration = now - touchDownTime;
    uint8_t releasedSide = activeTouchSide;
    activeTouchSide = 0;

    if (holdStage == 1) {
      holdStage = 0;
      forceMood(MOOD_HAPPY);
    }
    else if (holdStage == 2) {
      holdStage = 0;
      Mood endPetPool[] = {MOOD_WINK, MOOD_HAPPY, MOOD_SHY};
      forceMood(endPetPool[random(3)]);
    }
    else if (holdStage == 3) {
      holdStage = 0;
      const unsigned long remainMs = 2500;
      if (stateDuration > remainMs && now >= (stateDuration - remainMs)) {
        stateStartTime = now - (stateDuration - remainMs);
      } else {
        stateStartTime = now;
        stateDuration = remainMs;
      }
    }
    else if (wokeFromTouch || notifyHoldHandled || swipeConsumedTouch) {
      wokeFromTouch = false;
      notifyHoldHandled = false;
      swipeConsumedTouch = false;
    }
    else if (holdStage == 0 && pressDuration > 25 && pressDuration <= 550 &&
             ((releasedSide == 1 || releasedSide == 2) ||
              ((currentMood == MOOD_THEREMIN || thereminActive || alarmRinging || currentMood == MOOD_ALARM) && releasedSide == 3))) {
      bool anySideDouble = (currentMood == MOOD_THEREMIN || thereminActive || alarmRinging || currentMood == MOOD_ALARM);
      if (!anySideDouble && pendingTapCount > 0 && pendingTapSide != releasedSide) {
        pendingTapCount = 0;
      }
      pendingTapSide = releasedSide;
      pendingTapCount++;
      lastTapReleaseTime = now;

      // Doppio tap IMMEDIATO (triplo tap rimosso!): 0 ms di attesa extra!
      if (pendingTapCount >= 2) {
        uint8_t side = pendingTapSide;
        pendingTapCount = 0;
        pendingTapSide = 0;
        petStreak = 0;

        if (alarmRinging || currentMood == MOOD_ALARM) {
          // Doppio tap sulla sveglia -> SPEGNE LA SVEGLIA!
          stopAlarm();
        } else if (currentMood == MOOD_THEREMIN || thereminActive) {
          // Doppio tap in Theremin: esce subito
          exitThereminMode();
        } else if (currentMood == MOOD_MUSIC && jukeboxPlaying) {
          // Doppio tap durante Jukebox -> Brano successivo!
          startJukeboxSong(nextSeasonalJukeboxTrack(jukeboxCurrentId, +1));
        } else if (currentMood == MOOD_MUSIC && (bleAmsReady || bleAndroidMode) && amsPlaying) {
          // Doppio tap in DJ Mode musica iPhone/Android -> Brano successivo!
          sendAmsRemoteCommand(0x03);
          stateStartTime = now;
          stateDuration = 10000UL;
        } else if (dualTouchEnabled) {
          // DOPPIO TOUCH ATTIVO:
          // - Doppio tap a DESTRA (TOUCH2_PIN, GPIO 1) -> Meteo / Tempo!
          // - Doppio tap a SINISTRA (TOUCH_PIN, GPIO 3) -> Orologio (e da Orologio avvia/ferma Pomodoro)!
          if (side == 2) {
            if (currentMood == MOOD_WEATHER) {
              weatherPageIdx = (weatherPageIdx + 1) % 4;
              stateStartTime = now;
              stateDuration = 12000;
              triggerSound(SND_PING, 95);
            } else {
              weatherPageIdx = 0;
              weatherVariant = (weatherVariant + 1) % 2;
              forceMood(MOOD_WEATHER);
            }
          } else {
            if (currentMood == MOOD_CLOCK && clockLauncherIdx >= 0) {
              clockLauncherIdx = -1;
              stateStartTime = now;
              stateDuration = 8000;
              triggerSound(SND_PING, 90);
            } else if (currentMood == MOOD_CLOCK || currentMood == MOOD_POMODORO) {
              if (!pomodoroActive) {
                pomodoroActive = true;
                pomodoroBreak = false;
                pomodoroEndTime = now + POMODORO_WORK_MS;
                lastPomodoroCameo = now;
                forceMood(MOOD_POMODORO);
              } else {
                pomodoroActive = false;
                pomodoroBreak = false;
                forceMood(MOOD_HAPPY);
              }
            } else {
              forceMood(MOOD_CLOCK);
            }
          }
        } else {
          // TOUCH SINGOLO (Pet Standard 0.96"): doppio tap cicla Meteo -> Orologio -> Pomodoro
          if (currentMood == MOOD_WEATHER) {
            forceMood(MOOD_CLOCK);
          } else if (currentMood == MOOD_CLOCK || currentMood == MOOD_POMODORO) {
            if (!pomodoroActive) {
              pomodoroActive = true;
              pomodoroBreak = false;
              pomodoroEndTime = now + POMODORO_WORK_MS;
              lastPomodoroCameo = now;
              forceMood(MOOD_POMODORO);
            } else {
              pomodoroActive = false;
              pomodoroBreak = false;
              forceMood(MOOD_HAPPY);
            }
          } else {
            weatherVariant = (weatherVariant + 1) % 2;
            forceMood(MOOD_WEATHER);
          }
        }
      }
    }
  }
  lastTouchState = touchNow;

  // 4. Risoluzione tap singolo dopo la finestra di 340 ms (440 ms in Theremin così il doppio tap su entrambi i tasti è comodissimo!)
  unsigned long tapWindowMs = (currentMood == MOOD_THEREMIN || thereminActive) ? 440UL : 340UL;
  if (pendingTapCount == 1 && (now - lastTapReleaseTime >= tapWindowMs)) {
    uint8_t tapSide = pendingTapSide;
    pendingTapCount = 0;
    pendingTapSide = 0;

    // Tap singolo: su Orologio con carosello giochi attivo -> SELEZIONA GIOCO (priorità assoluta sulla carezza!);
    // su Sveglia -> Snooze 5 min; su Patata Bollente -> Lancia subito!; su Theremin -> Muto/Suona; su Jukebox -> Stop!
    if (currentMood == MOOD_CLOCK && clockLauncherIdx >= 0) {
      int8_t pick = clockLauncherIdx;
      clockLauncherIdx = -1;
      petStreak = 0;
      lastInteractionTime = now;
      if (pick == 0)      startArcadeGame();
      else if (pick == 1) startSpaceGame();
      else if (pick == 2) startBreakoutGame();
      else if (pick == 3) startCatchGame();
      else if (pick == 4) startSimonGame();
      else {
        eightBallIdx = (uint8_t)(esp_random() % 20);
        lastEightBallMs = now;
        forceMoodInstant(MOOD_EIGHTBALL);
      }
    } else if (alarmRinging || currentMood == MOOD_ALARM) {
      petStreak = 0;
      snoozeAlarm();
    } else if (currentMood == MOOD_HOT_POTATO && bombIsHere && !bombExploded) {
      petStreak = 0;
      tossHotPotatoToPeer(now);
    } else if (currentMood == MOOD_PINGPONG && ballIsHere) {
      petStreak = 0;
      pongSmashQueued = true;
      lastInteractionTime = now;
      triggerSound(SND_PING, 75);
    } else if (currentMood == MOOD_THEREMIN || thereminActive) {
      petStreak = 0;
      thereminMuted = !thereminMuted;
      lastInteractionTime = now;
    } else if (currentMood == MOOD_MUSIC && (jukeboxPlaying || wavPlaying)) {
      petStreak = 0;
      stopAudioStudio();
      forceMood(MOOD_WINK);
    } else if (currentMood == MOOD_NOTIFY) {
      petStreak = 0;
      if (notifyAncsUid != 0 && (notifyAncsCat == 1 || notifyIcon == NICON_ALARM)) {
        sendAncsNotificationAction(notifyAncsUid, 1); // Rifiuta chiamata / Ferma timer su iPhone
      } else if (bleAndroidMode && (notifyAncsCat == 1 || notifyIcon == NICON_ALARM)) {
        sendAndroidBleTx("ACT|CALL_REJECT");
      }
      notifyAncsUid = 0;
      forceMood(MOOD_HAPPY);
    } else if (currentMood == MOOD_MUSIC && (bleAmsReady || bleAndroidMode) && amsPlaying) {
      petStreak = 0;
      sendAmsRemoteCommand(0x02); // Play / Pausa su iPhone o Android!
      forceMood(MOOD_WINK);
    } else if (currentMood == MOOD_ASLEEP || currentMood == MOOD_SLEEPY) {
      petStreak = 0;
      apdsSleepingByDark = false;
      apdsDarkSinceMs = now;
      forceMood(MOOD_SURPRISED);
    } else {
      petStreak++;
      lastPetTime = now;
      petHappiness = min(100, petHappiness + 5);
      addPetXp(4, true);

      if (petStreak >= 5) {
        petHappiness = max(20, petHappiness - 6);
        losePetXp(4);
        Mood annoyedPool[] = {MOOD_EYEROLL, MOOD_SUSPICIOUS, MOOD_ANGRY, MOOD_GLITCH, MOOD_BOMB};
        forceMood(annoyedPool[random(5)]);
        if (petStreak >= 7) petStreak = 0;
      } else if (dualTouchEnabled && tapSide == 1) {
        // Big — 1 tap SOLO A SINISTRA: guarda a SX, giocoso/allegro con voce squillante distinta!
        forceMoodInstant((petStreak % 2 == 0) ? MOOD_WINK : MOOD_HAPPY);
        targetX = -9.0f;
        triggerSound((petStreak % 2 == 0) ? SND_GIGGLE : SND_VOICE_GREET, 560);
      } else if (dualTouchEnabled && tapSide == 2) {
        // Big — 1 tap SOLO A DESTRA: guarda a DX, curioso/birichino con fischietto/versetto distinto!
        forceMoodInstant((petStreak % 2 == 0) ? MOOD_STARSTRUCK : MOOD_SHY);
        targetX = 9.0f;
        triggerSound((petStreak % 2 == 0) ? SND_VOICE_WHISTLE : SND_CHATTER_CURIOUS, 580);
      } else if (petStreak >= 3) {
        Mood excitedPool[] = {MOOD_STARSTRUCK, MOOD_LOVE, MOOD_OVERJOYED, MOOD_SHY};
        forceMood(excitedPool[random(4)]);
      } else {
        Mood gentlePool[] = {MOOD_LOVE, MOOD_WINK, MOOD_HAPPY, MOOD_SHY};
        forceMood(gentlePool[random(4)]);
      }
    }
  }
  } // fine blocco touch (disattivo mentre isPickedUp == true)
  } // fine !skipNormalTouch

  // Lettura GY-521 (Accelerometro + Giroscopio) dal bus separato GPIO 7 / GPIO 10 ogni 10 ms (100 Hz)
  if (mpuConnected && (now - lastMpuReadTime >= 10)) {
    lastMpuReadTime = now;
    unsigned long nowUs = micros();
    float dt = (prevMpuSampleUs == 0) ? 0.010f : constrain((nowUs - prevMpuSampleUs) * 1e-6f, 0.004f, 0.06f);
    prevMpuSampleUs = nowUs;

    float ax, ay, az, gx, gy, gz;
    if (mpuReadAccelGyro(ax, ay, az, gx, gy, gz)) {
      float totalMag = sqrt(ax * ax + ay * ay + az * az);
      // Varianza campione-campione (100 Hz): immune a drift di base/gyro! Su scrivania ~0.04, in mano >0.4/2.5!
      static float prevRawAx = 0.0f, prevRawAy = 0.0f, prevRawAz = 0.0f;
      static float prevRawGx = 0.0f, prevRawGy = 0.0f, prevRawGz = 0.0f;
      static bool hasPrevRaw = false;
      float accJitter  = hasPrevRaw ? (fabs(ax - prevRawAx) + fabs(ay - prevRawAy) + fabs(az - prevRawAz)) : 0.0f;
      float gyroJitter = hasPrevRaw ? (fabs(gx - prevRawGx) + fabs(gy - prevRawGy) + fabs(gz - prevRawGz)) : 0.0f;
      prevRawAx = ax; prevRawAy = ay; prevRawAz = az;
      prevRawGx = gx; prevRawGy = gy; prevRawGz = gz;
      hasPrevRaw = true;

      // Calibrazione intelligente ritardata: attende MPU_BOOT_CALIB_DELAY_MS e che sia davvero fermo (accel + gyro!)
      if (!mpuCalibrated) {
        if ((long)(now - mpuCalibAllowTime) >= 0) {
          if (calibHasPrev) {
            float diff = fabs(ax - calibPrevX) + fabs(ay - calibPrevY) + fabs(az - calibPrevZ);
            if (diff < 0.45f && gyroJitter < 3.0f && totalMag > 6.5f && totalMag < 13.5f) {
              calibSumX += ax; calibSumY += ay; calibSumZ += az;
              calibSumGx += gx; calibSumGy += gy; calibSumGz += gz;
              calibCount++;
              if (calibCount >= MPU_CALIB_SAMPLES) {
                baseAx = calibSumX / calibCount;
                baseAy = calibSumY / calibCount;
                baseAz = calibSumZ / calibCount;
                baseGx = calibSumGx / calibCount;
                baseGy = calibSumGy / calibCount;
                baseGz = calibSumGz / calibCount;
                gravX = baseAx;
                gravY = baseAy;
                gravZ = baseAz;
                gyroEnv = 0.0f;
                wasTilted = false;
                isTiltedNow = false;
                mpuCalibrated = true;
                Serial.println(F("OK: GY-521 6-DOF (100 Hz) calibrato da fermo!"));
              }
            } else {
              // Ancora in movimento (lo stai appoggiando): azzera e riprova appena fermo
              calibCount = 0;
              calibSumX = calibSumY = calibSumZ = 0.0f;
              calibSumGx = calibSumGy = calibSumGz = 0.0f;
            }
          }
          calibPrevX = ax;
          calibPrevY = ay;
          calibPrevZ = az;
          calibHasPrev = true;
        }
        // Anche se la calibrazione iniziale 5s non è ancora finita, consente subito lo sterzo giroscopio nei giochi!
        if (isAnyInteractiveGameMood(currentMood)) {
          float gRoll = gyInvertX ? -az : az;
          if (fabs(gRoll) < 0.42f) gameTiltRoll = 0.0f;
          else gameTiltRoll = constrain(-((gRoll > 0.0f) ? (gRoll - 0.42f) : (gRoll + 0.42f)) / 3.2f, -1.0f, 1.0f);
        }
        return; // Non attivare reazioni finché lo zero non è calibrato
      }

      float baseMag = sqrt(baseAx * baseAx + baseAy * baseAy + baseAz * baseAz);
      if (baseMag < 1.0f) baseMag = 9.81f;
      float deltaMag = fabs(totalMag - baseMag);
      float dotGravity = (ax * baseAx + ay * baseAy + az * baseAz) / (baseMag * baseMag);

      // === FUSIONE SENSORIALE 6-DOF (ACCEL + GYRO) ===
      // 1. Ruota la stima della gravità grav(X,Y,Z) in tempo reale usando il giroscopio: d(g)/dt = -(omega x g)
      const float DEG2RAD = 0.0174532925f;
      float cGx = gx - baseGx;
      float cGy = gy - baseGy;
      float cGz = gz - baseGz;
      float gyroMag = sqrt(cGx * cGx + cGy * cGy + cGz * cGz);
      dbgGyroMag = gyroMag;
      gyroEnv = max(gyroMag, gyroEnv * 0.88f);

      float wx = cGx * DEG2RAD;
      float wy = cGy * DEG2RAD;
      float wz = cGz * DEG2RAD;
      float dgx = (wz * gravY - wy * gravZ) * dt;
      float dgy = (wx * gravZ - wz * gravX) * dt;
      float dgz = (wy * gravX - wx * gravY) * dt;
      gravX += dgx;
      gravY += dgy;
      gravZ += dgz;

      // 2. Correzione anti-drift verso l'accelerometro (lenta durante urti, stabile a riposo) + ri-normalizzazione a 1g
      float corrAlpha = (deltaMag < 1.2f) ? 0.03f : 0.008f;
      gravX = gravX * (1.0f - corrAlpha) + ax * corrAlpha;
      gravY = gravY * (1.0f - corrAlpha) + ay * corrAlpha;
      gravZ = gravZ * (1.0f - corrAlpha) + az * corrAlpha;
      float gLen = sqrt(gravX * gravX + gravY * gravY + gravZ * gravZ);
      if (gLen > 1.0f) {
        float gScale = baseMag / gLen;
        gravX *= gScale;
        gravY *= gScale;
        gravZ *= gScale;
      }

      // 3. Accelerazione LINEARE pura = accelerazione misurata - gravità ruotata dal giroscopio!
      float dynX = ax - gravX;
      float dynY = ay - gravY;
      float dynZ = az - gravZ;

      // Salva valori live + picco max sui 3 assi per la pagina /debug
      dbgAx = ax; dbgAy = ay; dbgAz = az;
      dbgDynX = dynX; dbgDynY = dynY; dbgDynZ = dynZ;
      if (fabs(dynX) > fabs(dbgPeakX)) dbgPeakX = dynX;
      if (fabs(dynY) > fabs(dbgPeakY)) dbgPeakY = dynY;
      if (fabs(dynZ) > fabs(dbgPeakZ)) dbgPeakZ = dynZ;

      // Proiezione dell'accelerazione lineare pura sui 2 assi dello schermo
      float ux = baseAx / baseMag, uy = baseAy / baseMag, uz = baseAz / baseMag;
      float rawDynY = dynX * ux + dynY * uy + dynZ * uz;
      float hx = dynX - rawDynY * ux;
      float hz = dynZ - rawDynY * uz;
      float rawDynX;
      if (gyAxisX == 1)      rawDynX = hx;
      else if (gyAxisX == 2) rawDynX = hz;
      else                   rawDynX = (fabs(baseAz) < 6.5f) ? hz : hx;

      // Inerzia F = -a (quando acceleri e poi freni bruscamente, -a schianta gli occhi nella direzione del moto)
      float inertiaX = gyInvertX ? rawDynX : -rawDynX; // + = schianto DESTRA, - = schianto SINISTRA
      float inertiaY = gyInvertY ? rawDynY : -rawDynY; // + = schianto ALTO,   - = schianto BASSO
      float accel2D = sqrt(inertiaX * inertiaX + inertiaY * inertiaY);
      // Soglia dinamica: resta bassa negli spostamenti dritti, sale durante rotazioni veloci per compensare l'effetto leva!
      float baseSlamTh = (gySensitivity == 1) ? 4.4f : ((gySensitivity == 3) ? 2.6f : 3.5f);
      float slamThreshold = baseSlamTh + (gyroEnv * 0.035f);

      if (accel2D > recentDynPeak || (now - recentDynPeakTime > 10000UL)) {
        recentDynPeak = accel2D;
        recentDynPeakTime = now;
      }

      // MODALITÀ THEREMIN 6-DOF (e AIR-THEREMIN 55 Hz se la mano è davanti all'APDS-9960!)
      if (currentMood == MOOD_THEREMIN || thereminActive) {
        bool handAirControl = (apdsConnected && apdsEnabled &&
                               (((int)apdsProx > (int)apdsThereminBase + 6) || (apdsThereminHandMs > 0 && (now - apdsThereminHandMs < 600UL))));
        if (!handAirControl) {
          float tRoll  = gyInvertX ? -(gravZ - baseAz) : (gravZ - baseAz);
          float tPitch = (fabs(baseAy) > fabs(baseAx)) ? (gravX - baseAx) : (gravY - baseAy);
          if (gyInvertY) tPitch = -tPitch;
          float normRoll = constrain((tRoll + 5.6f) / 11.2f, 0.0f, 0.999f);
          int idx = constrain((int)(normRoll * 10.0f), 0, 9);
          thereminNoteIdx = (int8_t)idx;
          thereminTargetHz = THEREMIN_SCALE_HZ[idx];
          float normPitch = constrain((tPitch + 5.5f) / 11.0f, 0.0f, 1.0f);
          thereminVibDepth = 0.004f + normPitch * 0.042f;
          thereminBright = 0.18f + normPitch * 0.78f;
          targetX = constrain(tRoll * 2.4f, -14.0f, 14.0f);
          targetY = constrain(tPitch * 1.6f, -8.0f, 8.0f);
        }
        stateStartTime = now;
        lastInteractionTime = now;
        return;
      }

      // Rilevamento SCUOTIMENTO INTENZIONALE MULTI-DIREZIONE -> MAGIC 8-BALL (#6, al posto degli occhi a spirale!)
      // Servono 3 vere inversioni di direzione consecutive (es. SX -> DX -> SX, max 450ms tra un picco e l'altro):
      // soglia equilibrata (5.0 m/s^2 / 160 dps, lockout breve 45ms per non perdere gli scuotimenti rapidi di polso),
      // immune a sollevamenti normali e a singoli colpi sul muro (MOOD_SLAM)!
      float shakeDynMag = sqrt(dynX * dynX + dynY * dynY + dynZ * dynZ);
      static unsigned long shakeWinStartMs = 0;
      static unsigned long lastShakePeakMs = 0;
      static uint8_t shakePeakCount = 0;
      static int8_t lastShakeSign = 0;
      // Appena il MacPlus si muove anche leggermente (sollevamento, mano davanti mentre lo afferri, inclinazione o scuotimento):
      // blocca immediatamente l'APDS-9960 per 850 ms e ne svuota il FIFO!
      if (gyroMag > 12.0f || shakeDynMag > 1.35f || deltaMag > 1.15f ||
          isTiltedNow || isPickedUp || pickupChillMode || isFallenSide ||
          handHoldSamples >= 1 || shakePeakCount > 0) {
        apdsMotionLockUntil = now + 850UL;
      }
      bool canShake8Ball = (!isAnyInteractiveGameMood(currentMood) && currentMood != MOOD_EIGHTBALL &&
                            currentMood != MOOD_THEREMIN && currentMood != MOOD_ALARM &&
                            (now - lastEightBallMs > 2800UL));
      if (canShake8Ball) {
        if (shakePeakCount > 0 && ((now - shakeWinStartMs > 950UL) || (now - lastShakePeakMs > 360UL))) {
          shakePeakCount = 0;
          shakeWinStartMs = 0;
          lastShakeSign = 0;
        }
        bool shakePulse = (shakeDynMag > 7.2f || deltaMag > 7.0f || gyroMag > 230.0f);
        if (shakePulse && (now - lastShakePeakMs >= 75UL)) {
          int8_t curSign;
          if (gyroMag > 230.0f && shakeDynMag <= 7.2f) {
            curSign = (fabs(cGx) >= fabs(cGy) && fabs(cGx) >= fabs(cGz)) ? (cGx >= 0 ? 4 : -4)
                    : ((fabs(cGy) >= fabs(cGz)) ? (cGy >= 0 ? 5 : -5) : (cGz >= 0 ? 6 : -6));
          } else {
            curSign = (fabs(dynX) >= fabs(dynY) && fabs(dynX) >= fabs(dynZ)) ? (dynX >= 0 ? 1 : -1)
                    : ((fabs(dynY) >= fabs(dynZ)) ? (dynY >= 0 ? 2 : -2) : (dynZ >= 0 ? 3 : -3));
          }
          if (shakePeakCount == 0) {
            shakeWinStartMs = now;
            shakePeakCount = 1;
            lastShakeSign = curSign;
            lastShakePeakMs = now;
          } else if (curSign != lastShakeSign) {
            shakePeakCount++;
            lastShakeSign = curSign;
            lastShakePeakMs = now;
          }
        }
        if (shakePeakCount >= 4 || deltaMag > 19.5f) {
          shakePeakCount = 0;
          shakeWinStartMs = 0;
          lastEightBallMs = now;
          apdsResetInspectReq = true;
          if (oledIsOff) setOledPower(true);
          isPickedUp = false;
          pickupChillMode = false;
          isFallenSide = false;
          handHoldSamples = 0;
          deskRestSamples = 0;
          pickupCooldownUntil = now + 3500UL;
          eightBallIdx = (uint8_t)(esp_random() % 20);
          addPetXp(6, false);
          forceMoodInstant(MOOD_EIGHTBALL);
          return;
        }
      }

      // Inibisce SLAM/SOLLEVAMENTO/CADUTA/INCLINAZIONE durante giochi interattivi e lettura risposta Magic 8-Ball!
      // Per Space Mac, Breakout e Acchiappa Floppy fornisce lo sterzo fluido tramite inclinazione Roll del GY-521!
      if (isAnyInteractiveGameMood(currentMood) || currentMood == MOOD_EIGHTBALL) {
        float gRoll = gyInvertX ? -(gravZ - baseAz) : (gravZ - baseAz);
        if (fabs(gRoll) < 0.42f) gameTiltRoll = 0.0f;
        else gameTiltRoll = constrain(-((gRoll > 0.0f) ? (gRoll - 0.42f) : (gRoll + 0.42f)) / 3.2f, -1.0f, 1.0f);
        return;
      }

      static unsigned long lastUpsideDownDropTime = 0;
      if (dotGravity < -0.65f) {
        if (currentMood != MOOD_SAD_MAC) {
          if (oledIsOff) setOledPower(true);
          if (isPickedUp) {
            isPickedUp = false;
            touchWaitRelease = (digitalRead(TOUCH_PIN) == HIGH);
            touchCooldownUntil = now + 800UL;
            pickupCooldownUntil = now + 1500UL;
          }
          pickupChillMode = false;
          handHoldSamples = 0;
          deskRestSamples = 0;
          petHappiness = max(5, petHappiness - 22);
          losePetXp(12);
          lastUpsideDownDropTime = now;
          forceMood(MOOD_SAD_MAC);
        } else if (now - lastUpsideDownDropTime >= 2000UL) {
          lastUpsideDownDropTime = now;
          petHappiness = max(5, petHappiness - 3);
        }
      }
      else if (!isPickedUp && gyroMag < 300.0f && (accel2D > slamThreshold)) {
        // Priorità assoluta: scatta subito anche se il polso ruota leggermente!
        unsigned long sinceSlam = now - lastSlamTriggerTime;
        bool canTriggerNew = (sinceSlam > 900);
        bool strongerStopPeak = (currentMood == MOOD_SLAM) && (sinceSlam < 85) && (accel2D > lastSlamPeak * 1.15f);
        if (canTriggerNew || strongerStopPeak) {
          int8_t dir;
          if (fabs(inertiaX) >= fabs(inertiaY)) {
            dir = (inertiaX > 0.0f) ? 1 : 2; // 1=DESTRA, 2=SINISTRA
          } else {
            dir = (inertiaY > 0.0f) ? 3 : 4; // 3=ALTO, 4=BASSO
          }
          triggerEyeSlam(dir, accel2D);
        }
      }
      else if (!isPickedUp && deltaMag > 1.4f && accel2D <= slamThreshold && (now - lastInteractionTime > 1800) &&
               currentMood != MOOD_HOLIDAY && !jukeboxPlaying && !isHolidayJingleActive()) {
        // Colpetto sulla scrivania o movimento leggero
        if (oledIsOff || currentMood == MOOD_ASLEEP || currentMood == MOOD_SLEEPY) {
          if (oledIsOff) setOledPower(true);
          forceMood(MOOD_SURPRISED);
        } else if (now - lastKnockTime > 120 && now - lastKnockTime < 650) {
          // Doppio colpetto sulla scrivania -> attira l'attenzione!
          lastKnockTime = 0;
          forceMood(MOOD_SURPRISED);
        } else {
          lastKnockTime = now;
          if (currentMood == MOOD_IDLE || currentMood == MOOD_LOOK) {
            targetX = 0;
            targetY = -6.0f;
            targetEyeW = 40.0f;
            targetEyeH = 44.0f;
            if (activeSound == SND_NONE) triggerSound(SND_CHATTER_CURIOUS, 320);
          }
        }
      }

      // Inclinazione 2D (Roll + Pitch) sul vettore gravità fuso: super reattiva e con ricentraggio immediato!
      float dRoll  = gyInvertX ? -(gravZ - baseAz) : (gravZ - baseAz);
      float dPitch = (fabs(baseAy) > fabs(baseAx)) ? (gravX - baseAx) : (gravY - baseAy);
      if (gyInvertY) dPitch = -dPitch;
      float dynMag = sqrt(dynX * dynX + dynY * dynY + dynZ * dynZ);
      float tiltMag = sqrt(dRoll * dRoll + dPitch * dPitch);
      bool strongTilt = (fabs(dRoll) > 1.35f || fabs(dPitch) > 1.35f);
      isTiltedNow = (fabs(dRoll) > 0.95f || fabs(dPitch) > 0.95f);

      // Rilevamento CADUTA DI LATO (DESTRA / SINISTRA, ~90°) tramite fusione 6-DOF accel+gyro!
      bool lyingOnSideNow = (dotGravity > -0.50f && dotGravity < 0.55f &&
                             fabs(dRoll) > 5.8f && fabs(dRoll) > fabs(dPitch) * 1.25f &&
                             gyroMag < 45.0f);
      if (!isFallenSide) {
        if (lyingOnSideNow && currentMood != MOOD_SAD_MAC && currentMood != MOOD_DIZZY) {
          sideFallSamples++;
          if (sideFallSamples >= 16) { // ~0,16s sdraiato su un fianco (reazione immediata!)
            isFallenSide = true;
            fallenSideDir = (dRoll > 0.0f) ? 1 : -1; // +1=DESTRA, -1=SINISTRA
            sideFallSamples = 0;
            sideUprightSamples = 0;
            isPickedUp = false;
            pickupChillMode = false;
            handHoldSamples = 0;
            deskRestSamples = 0;
            chillDeskSamples = 0;
            pendingTapCount = 0;
            holdStage = 0;
            storyLen = 0;
            storyIdx = 0;
            storyStepVoicePending = false;
            if (oledIsOff) setOledPower(true);
            display.invertDisplay(false);
            currentMood = MOOD_FALLEN_SIDE;
            nextMood = MOOD_FALLEN_SIDE;
            isTransitioning = false;
            isBlinking = false;
            lidClose = 0.0f;
            targetLidClose = 0.0f;
            stateStartTime = now;
            stateDuration = 5000;
            lastInteractionTime = now;
            lastFallenCryTime = now;
            petHappiness = max(5, petHappiness - 10);
            losePetXp(6);
            triggerSound(SND_SURPRISE, 360);
          }
        } else if (sideFallSamples > 0) {
          sideFallSamples = (sideFallSamples > 2) ? (sideFallSamples - 2) : 0;
        }
      } else {
        // Finché resta sdraiato di lato: mantiene MOOD_FALLEN_SIDE ("Aiuto! Rimettimi dritto!")
        currentMood = MOOD_FALLEN_SIDE;
        nextMood = MOOD_FALLEN_SIDE;
        isTransitioning = false;
        lidClose = 0.0f;
        targetLidClose = 0.0f;
        stateStartTime = now;
        stateDuration = 5000;
        lastInteractionTime = now;
        if (fabs(dRoll) > 5.0f) fallenSideDir = (dRoll > 0.0f) ? 1 : -1;

        if (dotGravity > 0.72f) {
          sideUprightSamples++;
          if (sideUprightSamples >= 14) { // Rimesso dritto (~0,14s)!
            isFallenSide = false;
            sideUprightSamples = 0;
            sideFallSamples = 0;
            touchWaitRelease = (digitalRead(TOUCH_PIN) == HIGH);
            touchCooldownUntil = now + 600UL;
            pickupCooldownUntil = now + 1500UL;
            if (dotGravity > 0.94f && gyroMag < 6.0f) {
              gravX = baseAx;
              gravY = baseAy;
              gravZ = baseAz;
            }
            petHappiness = min(100, petHappiness + 6); // Grazie per avermi rialzato!
            forceMood(MOOD_HAPPY);
            triggerSound(SND_VOICE_GREET, 620);
          }
        } else if (sideUprightSamples > 0) {
          sideUprightSamples--;
        }
      }

      // Rilevamento "fermo immobile su scrivania solida" (basato sul jitter, immune a bias gyro o calibrazione storta!)
      bool solidDeskStill = (dotGravity > 0.78f && totalMag > 8.2f && totalMag < 11.6f) &&
                            ((activeSound == SND_NONE)
                               ? (accJitter < 0.30f && gyroJitter < 1.6f)
                               : (accJitter < 0.90f && gyroJitter < 3.2f));
      static uint16_t solidStillSamples = 0;

      // Rilevamento SOLLEVATO DA TERRA: in base all'Umore (petHappiness) può restare tranquillo (occhi inclinabili)
      // oppure entrare nell'escalation a 3 fasi (Sorpreso -> Si altera -> Furibondo)!
      if (isFallenSide) {
        solidStillSamples = 0;
        // Sospende rilevamento sollevamento finché è sdraiato su un fianco
      } else if (!isPickedUp) {
        if (pickupChillMode) {
          // Modalità tranquilla in mano: occhi stabili che seguono l'inclinazione 2D finché non torna sul tavolo!
          if (dotGravity > 0.955f && gyroMag < 2.8f && dynMag < 0.35f) {
            chillDeskSamples++;
          } else if (chillDeskSamples > 0) {
            chillDeskSamples--;
          }
          if (solidDeskStill) {
            if (solidStillSamples < 200) solidStillSamples++;
          } else {
            solidStillSamples = (solidStillSamples > 3) ? (solidStillSamples - 3) : 0;
          }
          if (chillDeskSamples >= 35 || solidStillSamples >= 65) {
            if (solidStillSamples >= 65 && (dotGravity < 0.96f || gyroMag > 2.5f)) {
              // Auto-riallineamento silenzioso dello zero se era calibrato storto o con drift gyro!
              baseAx = ax; baseAy = ay; baseAz = az;
              baseGx = gx; baseGy = gy; baseGz = gz;
              gravX = ax; gravY = ay; gravZ = az;
            }
            pickupChillMode = false;
            chillDeskSamples = 0;
            solidStillSamples = 0;
            handHoldSamples = 0;
            liftImpulseTime = 0;
            touchWaitRelease = (digitalRead(TOUCH_PIN) == HIGH) || (dualTouchEnabled && digitalRead(TOUCH2_PIN) == HIGH);
            touchCooldownUntil = now + 500UL;
            pickupCooldownUntil = now + 800UL;
          }
        } else if ((long)(now - pickupCooldownUntil) >= 0 &&
            currentMood != MOOD_SLAM && currentMood != MOOD_SAD_MAC && currentMood != MOOD_DIZZY) {
          if (solidDeskStill && dotGravity > 0.85f) {
            if (solidStillSamples < 300) solidStillSamples++;
            if (solidStillSamples >= 120) {
              // Auto-correzione continua di eventuale bias giroscopio / base storta quando fermo sulla scrivania!
              baseGx = baseGx * 0.98f + gx * 0.02f;
              baseGy = baseGy * 0.98f + gy * 0.02f;
              baseGz = baseGz * 0.98f + gz * 0.02f;
              if (dotGravity < 0.97f) {
                baseAx = baseAx * 0.985f + ax * 0.015f;
                baseAy = baseAy * 0.985f + ay * 0.015f;
                baseAz = baseAz * 0.985f + az * 0.015f;
              }
            }
          } else {
            solidStillSamples = 0;
          }
          // 1. Impulso di sollevamento (anche dolce o diagonale!)
          if (rawDynY > 0.85f && fabs(rawDynY) > fabs(rawDynX) * 0.50f) {
            liftImpulseTime = now;
          }
          bool recentLift = (liftImpulseTime > 0 && (now - liftImpulseTime) > 80UL && (now - liftImpulseTime) < 1800UL);
          bool inHandMotion = (gyroMag > 3.0f || dynMag > 0.30f || tiltMag > 0.55f);
          bool sustainedHold = !solidDeskStill && (dotGravity > -0.65f) &&
                               (tiltMag > 1.25f ||
                                (tiltMag > 0.70f && (gyroMag > 2.5f || dynMag > 0.25f)) ||
                                gyroMag > 7.5f);

          bool triggeredPickup = false;
          if (recentLift && inHandMotion) {
            handHoldSamples++;
            if (handHoldSamples >= 10) triggeredPickup = true; // ~0.18s dopo sollevamento
          } else if (sustainedHold) {
            handHoldSamples++;
            if (handHoldSamples >= 35) triggeredPickup = true; // ~0.35s tenuto sollevato/inclinato in mano
          } else if (solidDeskStill || (dotGravity > 0.968f && gyroMag < 2.2f && dynMag < 0.30f)) {
            if (handHoldSamples > 0) handHoldSamples--;
            if (liftImpulseTime > 0 && (now - liftImpulseTime) > 1800UL) liftImpulseTime = 0;
            // Lento tracking anti-drift termico del bias giroscopio SOLO quando è fermo immobile sul tavolo
            baseGx = baseGx * 0.996f + gx * 0.004f;
            baseGy = baseGy * 0.996f + gy * 0.004f;
            baseGz = baseGz * 0.996f + gz * 0.004f;
          }

          if (triggeredPickup) {
            solidStillSamples = 0;
            // Probabilità di entrare nei 3 stati guidata dall'Umore:
            // Umore basso (<45): 85% | Umore medio (45..74): 50% | Umore alto (>=75, coccolato): 25%
            int rageChance = (petHappiness < 45) ? 85 : ((petHappiness < 75) ? 50 : 25);
            if ((int)(esp_random() % 100) < rageChance) {
              enterPickedUpRage(now);
            } else {
              // Oggi è di buon umore! Resta tranquillo in mano così puoi giocare a inclinare gli occhi in 2D!
              pickupChillMode = true;
              chillDeskSamples = 0;
              handHoldSamples = 0;
              liftImpulseTime = 0;
              if (oledIsOff) setOledPower(true);
              if (activeSound == SND_NONE) triggerSound(SND_CHATTER_HAPPY, 420);
            }
          }
        }
      } else {
        // Finché è sollevato: BLOCCATO esclusivamente in MOOD_PICKED_UP (niente gag, niente touch, niente APDS)!
        currentMood = MOOD_PICKED_UP;
        nextMood = MOOD_PICKED_UP;
        isTransitioning = false;
        lidClose = 0.0f;
        targetLidClose = 0.0f;
        lastInteractionTime = now;
        stateStartTime = now;
        stateDuration = 5000;
        // Rileva eventuale discesa/urto di appoggio sulla scrivania per uscita rapida (~0,30s)
        if (rawDynY < -0.75f || deltaMag > 1.1f) {
          setDownImpulseTime = now;
        }
        bool recentSetDown = (setDownImpulseTime > 0 && (now - setDownImpulseTime) < 1500UL);
        // 1) Appoggio normale rapido (~0,25–0,45s) se base & gyro sono allineati
        bool flatAndStillOnDesk;
        if (activeSound == SND_NONE) {
          flatAndStillOnDesk = (dotGravity > 0.945f && gyroMag < 3.5f && accJitter < 0.45f && deltaMag < 0.65f);
        } else {
          // Con speaker attivo in Fase 3 tollera la micro-vibrazione ma pretende base dritta sul tavolo
          flatAndStillOnDesk = (dotGravity > 0.92f && gyroMag < 7.0f && accJitter < 1.20f && deltaMag < 1.35f);
        }
        if (flatAndStillOnDesk) {
          deskRestSamples++;
        } else if (deskRestSamples > 0) {
          deskRestSamples = (deskRestSamples > 2) ? (deskRestSamples - 2) : 0;
        }
        // 2) Rilevamento scrivania solida a ZERO JITTER (~0,65s): esce SEMPRE anche se base/gyro si erano starati!
        if (solidDeskStill) {
          if (solidStillSamples < 200) solidStillSamples++;
        } else {
          solidStillSamples = (solidStillSamples > 3) ? (solidStillSamples - 3) : 0;
        }
        uint16_t restTarget = recentSetDown ? 25 : 45;
        bool solidAutoHeal  = (solidStillSamples >= 65);
        bool safetyTimeout  = (now - pickedUpStartTime > 20000UL);
        if (deskRestSamples >= restTarget || solidAutoHeal || safetyTimeout) {
          uint8_t reachedStage = pickupStage;
          isPickedUp = false;
          deskRestSamples = 0;
          solidStillSamples = 0;
          handHoldSamples = 0;
          liftImpulseTime = 0;
          setDownImpulseTime = 0;
          pickupStage = 0;
          touchWaitRelease = (digitalRead(TOUCH_PIN) == HIGH) || (dualTouchEnabled && digitalRead(TOUCH2_PIN) == HIGH);
          touchCooldownUntil = now + 800UL;
          pickupCooldownUntil = now + 1500UL;
          if (solidAutoHeal && (dotGravity < 0.96f || gyroMag > 2.5f)) {
            // Auto-riallineamento immediato dello zero su scrivania: impedisce qualsiasi loop infinito!
            baseAx = ax; baseAy = ay; baseAz = az;
            baseGx = gx; baseGy = gy; baseGz = gz;
            gravX = ax; gravY = ay; gravZ = az;
            Serial.println(F("MPU: auto-riallineamento zero su scrivania dopo appoggio!"));
          } else if (flatAndStillOnDesk) {
            gravX = baseAx;
            gravY = baseAy;
            gravZ = baseAz;
          }
          if (reachedStage >= 1) {
            forceMood(MOOD_EYEROLL);
            triggerSound(SND_SIGH, 780);
          } else {
            forceMood(MOOD_IDLE);
          }
        }
      }

      if (strongTilt && holdStage == 0 && !isPickedUp && !isFallenSide && !alarmRinging &&
          currentMood != MOOD_SLAM && currentMood != MOOD_SAD_MAC && currentMood != MOOD_DIZZY &&
          currentMood != MOOD_PICKED_UP && currentMood != MOOD_FALLEN_SIDE && currentMood != MOOD_ALARM) {
        if (oledIsOff) setOledPower(true);
        if (currentMood != MOOD_IDLE && currentMood != MOOD_LOOK) {
          display.invertDisplay(false);
          currentMood = MOOD_IDLE;
          nextMood = MOOD_IDLE;
          isTransitioning = false;
          isBlinking = false;
          lidClose = 0.0f;
          targetLidClose = 0.0f;
          targetEyeW = 36.0f;
          targetEyeH = 42.0f;
          stateDuration = 2800;
          calmMovesSinceGag = 0;
        }
        stateStartTime = now;
        lastIdleShiftTime = now;
        lastInteractionTime = now;
      }

      if (currentMood == MOOD_IDLE || currentMood == MOOD_LOOK) {
        if (isTiltedNow || pickupChillMode) {
          if (!wasTilted && strongTilt && activeSound == SND_NONE && (now - lastTiltVoiceTime > 3200UL)) {
            lastTiltVoiceTime = now;
            triggerSound(SND_CHATTER_CURIOUS, 340);
          }
          wasTilted = true;
          // Rampa continua senza scalino attorno alla zona morta + limiti anti-clipping sui bordi OLED!
          float rollEff  = (fabs(dRoll)  > 0.85f) ? (dRoll  - (dRoll  > 0.0f ? 0.85f : -0.85f)) : 0.0f;
          float pitchEff = (fabs(dPitch) > 0.85f) ? (dPitch - (dPitch > 0.0f ? 0.85f : -0.85f)) : 0.0f;
          targetX = constrain(rollEff  * 3.0f, -12.0f, 12.0f);
          targetY = constrain(pitchEff * 2.4f,  -7.0f,  7.0f);
          targetEyeW = 36.0f;
          targetEyeH = 42.0f;
          lastIdleShiftTime = now; // Finché inclinato o in mano gli occhi restano bloccati sull'inclinazione (zero salti!)
          stateStartTime = now;
        } else if (wasTilted) {
          // Appena lo raddrizzi: ricentra subito gli occhi senza restare "addormentato" sul lato!
          wasTilted = false;
          targetX = 0.0f;
          targetY = 0.0f;
          targetEyeW = 36.0f;
          targetEyeH = 42.0f;
          lastIdleShiftTime = now;
        }
      } else {
        wasTilted = false;
      }
    }
  }
}

// =========================================================================
// LOOP PRINCIPALE (60 FPS)
// =========================================================================
static unsigned long diagFreezeUntil = 0;

static void handleSerialDiag(unsigned long now) {
  if (!Serial.available()) return;
  char cmd = (char)Serial.read();
  if (cmd == '\r' || cmd == '\n' || cmd == ' ') return;

  if (cmd == 'T' || cmd == 't' || cmd == 'R' || cmd == 'r') {
    bool flip = (cmd == 'R' || cmd == 'r');
    oledSendCmd1(flip ? 0xC0 : 0xC8);
    display.clearDisplay();
    display.drawRect(0, 0, 128, 64, SSD1306_WHITE);
    display.fillRect(2, 2, 124, 13, SSD1306_WHITE);
    display.setTextSize(1);
    display.setTextColor(SSD1306_BLACK);
    display.setCursor(16, 5);
    display.print(flip ? "FLIP 180 (Y=0..15)" : "TOP Y=0..15 OK!");
    display.setTextColor(SSD1306_WHITE);
    display.drawFastHLine(0, 16, 128, SSD1306_WHITE);
    display.drawFastHLine(0, 32, 128, SSD1306_WHITE);
    display.drawFastHLine(0, 48, 128, SSD1306_WHITE);
    display.setCursor(18, 21); display.print("P2-3: Y=16..31");
    display.setCursor(18, 37); display.print("P4-5: Y=32..47");
    display.setCursor(18, 53); display.print("P6-7: Y=48..63");
    flushOledDisplay();
    diagFreezeUntil = now + 8000UL;
    Serial.printf("DIAG OLED %s attivo per 8s (oledType=%d)\n", flip ? "FLIP 180 (0xC0)" : "GRID 128x64 (0xC8)", oledType);
  } else if (cmd == 'F' || cmd == 'f') {
    display.fillRect(0, 0, 128, 64, SSD1306_WHITE);
    flushOledDisplay();
    diagFreezeUntil = now + 5000UL;
    Serial.printf("DIAG OLED FULL WHITE (0xFF su 128x64) per 5s (oledType=%d)\n", oledType);
  } else if (cmd == '0' || cmd == '1') {
    oledType = (cmd == '1') ? 1 : 0;
    oledSendCmd1(0xC8);
    applyOledDriverConfig();
    Serial.printf("DIAG OLED switch -> oledType=%d\n", oledType);
  } else if (cmd == 'C' || cmd == 'c') {
    const char* cn[6] = {"Rosso", "Verde", "Blu", "Giallo", "Viola", "Mano"};
    Serial.println(F("DIAG COLORS:"));
    for (int i = 0; i < 6; i++) {
      Serial.printf("  [%d] %-6s = (%d,%d,%d) custom=%d\n", i, cn[i], (int)apdsColors[i].r, (int)apdsColors[i].g, (int)apdsColors[i].b, apdsColors[i].custom ? 1 : 0);
    }
    if (apdsConnected) {
      apdsWriteReg(0x80, 0x03);
      apdsWriteReg(0x8F, 0x09); // 4x
      delay(140);
      uint8_t b4[8]; apdsReadBlock(0x94, b4, 8);
      uint16_t c4 = b4[0] | (b4[1] << 8), r4 = b4[2] | (b4[3] << 8), g4 = b4[4] | (b4[5] << 8), bl4 = b4[6] | (b4[7] << 8);
      apdsWriteReg(0x8F, 0x0A); // 16x
      delay(140);
      uint8_t b16[8]; apdsReadBlock(0x94, b16, 8);
      uint16_t c16 = b16[0] | (b16[1] << 8), r16 = b16[2] | (b16[3] << 8), g16 = b16[4] | (b16[5] << 8), bl16 = b16[6] | (b16[7] << 8);
      apdsWriteReg(0x8F, 0x09);
      apdsWriteReg(0x80, 0x47);
      Serial.printf("  LIVE 4x:  C=%u R=%u G=%u B=%u\n", (unsigned)c4, (unsigned)r4, (unsigned)g4, (unsigned)bl4);
      Serial.printf("  LIVE 16x: C=%u R=%u G=%u B=%u\n", (unsigned)c16, (unsigned)r16, (unsigned)g16, (unsigned)bl16);
    }
  } else if (cmd == 'M' || cmd == 'm') {
    Serial.printf("DIAG MPU: conn=%d cal=%d base=(%.2f,%.2f,%.2f) acc=(%.2f,%.2f,%.2f) gyro=%.1f picked=%d stage=%u mood=%d happ=%d\n",
                  mpuConnected ? 1 : 0, mpuCalibrated ? 1 : 0,
                  baseAx, baseAy, baseAz, dbgAx, dbgAy, dbgAz, dbgGyroMag,
                  isPickedUp ? 1 : 0, (unsigned)pickupStage, (int)currentMood, petHappiness);
  } else if (cmd == 'G' || cmd == 'g') {
    uint8_t id = 0, en = 0, st = 0, pd = 0, gs = 0, gf = 0;
    bool okId = apdsReadReg(0x92, id);
    apdsReadReg(0x80, en);
    apdsReadReg(0x93, st);
    apdsReadReg(0x9C, pd);
    apdsReadReg(0xAF, gs);
    apdsReadReg(0xAE, gf);
    Serial.printf("DIAG APDS: conn=%d en=%d ack=%d ID=0x%02X ENABLE=0x%02X STAT=0x%02X PROX=%u CLR=%u RGB=(%u,%u,%u) GSTAT=0x%02X GFLVL=%u last=%s\n",
                  apdsConnected ? 1 : 0, apdsEnabled ? 1 : 0, okId ? 1 : 0,
                  id, en, st, (unsigned)pd, (unsigned)apdsClear,
                  (unsigned)apdsR, (unsigned)apdsG, (unsigned)apdsB, gs, (unsigned)gf, apdsLastGesture);
  } else if (cmd == 'W' || cmd == 'w') {
    wifi_config_t sc = {};
    bool hasNvs = (esp_wifi_get_config(WIFI_IF_STA, &sc) == ESP_OK && sc.sta.ssid[0] != 0);
    Serial.printf("DIAG WIFI: status=%d ip=%s rssi=%d savedFlag=%d wmSaved=%d nvsSsid=\"%s\" bakSsid=\"%s\" retries=%u t1=%d t2=%d\n",
                  (int)WiFi.status(), WiFi.localIP().toString().c_str(), WiFi.RSSI(),
                  wifiHasSavedCreds ? 1 : 0, wm.getWiFiIsSaved() ? 1 : 0,
                  hasNvs ? (const char*)sc.sta.ssid : "", savedWifiSsid.c_str(),
                  (unsigned)wifiRetryCount,
                  digitalRead(TOUCH_PIN) == HIGH ? 1 : 0, digitalRead(TOUCH2_PIN) == HIGH ? 1 : 0);
  } else if (cmd == 'A' || cmd == 'a') {
    savedVolume = 100;
    playWebSynthNote(880.0f, 900);
    Serial.printf("DIAG AUDIO: ready=%d vol=%d%% night=%d activeSnd=%d -> Tone 880Hz 900ms inviato su BCLK=%d LRC=%d DIN=%d\n",
                  audioReady ? 1 : 0, savedVolume, cachedNightAudio ? 1 : 0, (int)activeSound,
                  I2S_BCLK, I2S_LRC, I2S_DIN);
  }
}

void loop() {
  unsigned long now = millis();
  handleSerialDiag(now);
  if (diagFreezeUntil != 0) {
    if ((long)(now - diagFreezeUntil) < 0) {
      delay(20);
      return;
    }
    diagFreezeUntil = 0;
    oledSendCmd1(0xC8); // Ripristina orientamento normale dopo eventuale test FLIP
  }

  cachedNightAudio = isNightHours();
  applyPendingWeatherIfReady();
  processPendingBleNotify(now);
  checkSensors(now);
  updateApds9960(now);
  updateMacNet(now);

  bool wifiNow = (WiFi.status() == WL_CONNECTED);
  if (wifiNow && !wasWifiConnected) {
    // WiFi / Tethering appena connesso (o riconnesso dopo caduta): riallinea NTP, Web Dashboard, mDNS, MacNet e Meteo!
    wasWifiConnected = true;
    wifiHasSavedCreds = true;
    wifiRetryCount = 0;
    String curSsid = WiFi.SSID();
    String curPass = WiFi.psk();
    if (curSsid.length() > 0 && (curSsid != savedWifiSsid || curPass != savedWifiPass)) {
      savedWifiSsid = curSsid;
      savedWifiPass = curPass;
      preferences.begin("mac-pet", false);
      preferences.putString("wifi_ssid", savedWifiSsid);
      preferences.putString("wifi_pass", savedWifiPass);
      preferences.end();
    }
    Serial.print(F("OK: WiFi connesso -> IP "));
    Serial.println(WiFi.localIP());
    if (!ntpConfigured) {
      configTime(0, 0, "pool.ntp.org", "time.google.com");
      setenv("TZ", "CET-1CEST,M3.5.0,M10.5.0/3", 1);
      tzset();
      ntpConfigured = true;
    }
    if (!webServerRunning) {
      setupLocalWebServer();
    } else {
      MDNS.end();
      if (MDNS.begin(savedHostname)) {
        MDNS.addService("http", "tcp", 80);
      }
    }
    setupMacNet(); // Riallinea ESP-NOW al canale WiFi attivo
    nextWeatherAttempt = now + 2500UL; // Lascia 2,5s al tethering/DNS poi scarica subito il meteo!
  } else if (!wifiNow && wasWifiConnected) {
    wasWifiConnected = false;
    wifiRetryCount = 0;
    nextWifiReconnectMs = now + 3000UL;
    wifiReconnectingUntil = now + 12000UL; // Protegge la radio da ESP-NOW per 12s durante la riconnessione!
    Serial.println(F("WiFi disconnesso -> avvio watchdog riconnessione automatica..."));
  } else if (!wifiNow && wifiHasSavedCreds && (long)(now - nextWifiReconnectMs) >= 0) {
    // Watchdog riconnessione WiFi non bloccante (ogni 15s, con finestra radio pulita da 9s!)
    wifiRetryCount++;
    wifiReconnectingUntil = now + 9000UL;
    nextWifiReconnectMs = now + 15000UL;
    WiFi.mode(WIFI_STA);
    WiFi.setSleep(false);
    WiFi.setAutoReconnect(true);
    if ((wifiRetryCount % 3) == 0) {
      // Ogni 3 tentativi resetta pulito lo stato STA e riscansiona tutti i canali!
      Serial.printf("WiFi watchdog #%u: reset STA + WiFi.begin(%s)...\n", (unsigned)wifiRetryCount, savedWifiSsid.c_str());
      WiFi.disconnect(false, false);
      delay(40);
      if (savedWifiSsid.length() > 0) WiFi.begin(savedWifiSsid.c_str(), savedWifiPass.c_str());
      else                            WiFi.begin();
    } else {
      Serial.printf("WiFi watchdog #%u: riconnessione (%s)...\n", (unsigned)wifiRetryCount, savedWifiSsid.c_str());
      if (savedWifiSsid.length() > 0) WiFi.begin(savedWifiSsid.c_str(), savedWifiPass.c_str());
      else                            esp_wifi_connect();
    }
  }

  if (webServerRunning) {
    localServer.handleClient();
  } else if (wifiNow) {
    setupLocalWebServer();
  }

  if (wifiNow && !weatherFetchInProgress) {
    bool dueNormal = weatherValid && (now - lastWeatherFetch >= WEATHER_INTERVAL);
    bool dueRetry  = !weatherValid && ((long)(now - nextWeatherAttempt) >= 0);
    if (dueNormal || dueRetry) {
      lastWeatherFetch = now;
      nextWeatherAttempt = now + WEATHER_RETRY_INTERVAL;
      startAsyncWeatherFetch();
    }
  }

  // Tick Motore Emotivo stile EMO (ogni 60 secondi) + contatore giorni di vita NTP (#5)
  if (now - lastEmotionTick >= 60000UL) {
    lastEmotionTick = now;
    struct tm dti;
    if (getFastLocalTime(dti)) {
      if (petLastYday < 0) {
        petLastYday = (int16_t)dti.tm_yday;
        savePetStatsNow();
      } else if (petLastYday != (int16_t)dti.tm_yday) {
        petLastYday = (int16_t)dti.tm_yday;
        petDaysAlive++;
        savePetStatsNow();
      }
    }
    if (oledIsOff || currentMood == MOOD_ASLEEP) {
      petEnergy = min(100, petEnergy + 3);
    } else {
      petEnergy = max(15, petEnergy - 1);
      if ((now - lastPetTime > 300000UL) && (now - lastInteractionTime > 300000UL)) { // 5 min senza carezze/interazione
        petHappiness = max(20, petHappiness - 1);
      }
      // Perdita XP Tamagotchi se trascurato (umore <30%) o raffreddore non curato!
      if (petIsSick) {
        losePetXp(2);
      } else if (petHappiness < 30) {
        losePetXp(1);
      }
      // Piccola probabilità di raffreddore virtuale con freddo (<10°C) o pioggia/neve
      if (!petIsSick && weatherValid &&
          (weatherTemp < 10.0f || (weatherCode >= 300 && weatherCode < 700)) &&
          random(100) < 2) {
        petIsSick = true;
      }
    }
  }

  // Controllo SVEGLIA Classic Mac (eseguito PRIMA del check oledIsOff così riaccende lo schermo anche di notte!)
  static unsigned long lastAlarmCheckMs = 0;
  if (!alarmRinging && (alarmEnabled || alarmSnoozeActive) && (now - lastAlarmCheckMs >= 1000UL)) {
    lastAlarmCheckMs = now;
    if (alarmSnoozeActive && (long)(now - alarmSnoozeEndMs) >= 0) {
      triggerAlarmRing(true);
    } else if (alarmEnabled) {
      struct tm ti;
      if (getFastLocalTime(ti)) {
        int curMin = ti.tm_hour * 60 + ti.tm_min;
        if (curMin == alarmTimeMin && ti.tm_sec < 5 && ti.tm_yday != lastAlarmDay) {
          triggerAlarmRing(false);
        }
      }
    }
  }

  // Gestione spegnimento / riaccensione automatica OLED (Notte + Presenza Automatica iPhone)
  if (oledIsOff) {
    if (!manualSleepOff && !oledAutoAway && (!nightModeEnabled || !isNightHours() || !nightOledOff || pomodoroActive)) {
      setOledPower(true);
      startMorningWakeStory(now); // Risveglio mattutino: sbadiglio -> Happy Mac -> caffè!
    } else {
      return; // Schermo spento: risparmio OLED e nessuna animazione
    }
  } else if (nightModeEnabled && nightOledOff && isNightHours() && !pomodoroActive &&
             holdStage == 0 && (now - lastInteractionTime > 45000UL)) {
    setOledPower(false);
    return;
  } else if (bleEnabled && blePresenceAuto && bleEverConnected && !bleIphoneConnected &&
             !pomodoroActive && holdStage == 0 &&
             bleDisconnectedAt > 0 && (now - bleDisconnectedAt > 180000UL) &&
             (now - lastInteractionTime > 180000UL)) {
    oledAutoAway = true;
    setOledPower(false);
    return;
  }

  // Controllo scadenza timer Pomodoro
  if (pomodoroActive && (long)(now - pomodoroEndTime) >= 0) {
    if (!pomodoroBreak) {
      pomodoroBreak = true;
      pomodoroEndTime = now + POMODORO_BREAK_MS;
      lastPomodoroCameo = now;
      lastInteractionTime = now;
      triggerSound(SND_POMODORO_DONE, 1100);
      forceMood(MOOD_POMODORO);
    } else {
      pomodoroActive = false;
      pomodoroBreak = false;
      lastInteractionTime = now;
      triggerSound(SND_POMODORO_DONE, 900);
      forceMood(MOOD_OVERJOYED);
    }
  }

  // Rintocco Carillon Orario automatico (allo scoccare di ogni ora esatta, solo di giorno con OLED acceso)
  static unsigned long lastChimeCheckMs = 0;
  if (hourlyChimeEnabled && !oledIsOff && !cachedNightAudio && !apdsSleepingByDark &&
      !thereminActive && !jukeboxPlaying && !wavPlaying && !amsPlaying && !isPickedUp && !isFallenSide &&
      currentMood != MOOD_NOTIFY && currentMood != MOOD_SLAM &&
      !isAnyInteractiveGameMood(currentMood) && currentMood != MOOD_EIGHTBALL &&
      currentMood != MOOD_HOLIDAY && !isHolidayJingleActive() &&
      (now - lastChimeCheckMs >= 1000UL)) {
    lastChimeCheckMs = now;
    struct tm ti;
    if (getFastLocalTime(ti)) {
      if (ti.tm_min == 0 && ti.tm_sec < 4 && ti.tm_hour != lastChimeHour) {
        lastChimeHour = ti.tm_hour;
        lastInteractionTime = now;
        triggerSound(SND_HOURLY_CHIME, 1250);
        forceMood(MOOD_CLOCK);
      }
    }
  }

  // Jukebox Automatico Periodico (ogni N minuti configurabili da Dashboard, solo di giorno e se non occupato)
  if (jukeboxAutoEnabled && jukeboxAutoMins > 0 && savedVolume > 0 && talkLevel > 0 &&
      !oledIsOff && !cachedNightAudio && !apdsSleepingByDark && !amsPlaying && !jukeboxPlaying && !wavPlaying && !thereminActive &&
      !alarmRinging && !isPickedUp && !isFallenSide && holdStage == 0 &&
      (currentMood == MOOD_IDLE || currentMood == MOOD_LOOK)) {
    unsigned long jbPeriodMs = (unsigned long)jukeboxAutoMins * 60000UL;
    if (now - lastAutoJukeboxTime >= jbPeriodMs) {
      // Sceglie un brano dal pool stagionale (6 classici + brani dedicati della festività attiva; se peer vicino -> Orchestra 4+4!)
      int8_t pick = pickSeasonalJukeboxTrack(lastAutoJukeboxTrack);
      lastAutoJukeboxTrack = pick;
      if (isSocialPeerReady() && myNodeId < peerNodeId) startJukeboxSync2x(pick);
      else                                              startJukeboxSong(pick, 0);
    }
  }

  // Salvataggio Flash NVS differito statistiche Tamagotchi SOLO quando silenzioso e fermo (zero scatti OLED/I2S!)
  if (petStatsNeedSave && activeSound == SND_NONE && !jukeboxPlaying && !wavPlaying && !thereminActive &&
      (currentMood == MOOD_IDLE || currentMood == MOOD_LOOK) && (now - lastInteractionTime > 4000UL)) {
    savePetStatsNow();
  }

  now = millis(); // Rileggi millis() DOPO checkSensors() e handleClient() per evitare underflow su elapsed!
  if (now - lastFrameTime < 16) return;
  unsigned long frameDtMs = now - lastFrameTime;
  lastFrameTime = now;
  frameDtScale = constrain((float)frameDtMs / 22.0f, 0.5f, 3.0f);

  unsigned long elapsed = (now >= stateStartTime) ? (now - stateStartTime) : 0;

  // Mostra automaticamente "ABOUT MACPLUS" dopo il boot completo (con delay 8,5s così non viene coperto da Happy Mac / BLE!)
  if (bootAboutPending && (long)(now - bootAboutShowAtMs) >= 0 &&
      !alarmRinging && !isPickedUp && !isFallenSide && !oledIsOff && !apdsSleepingByDark &&
      !isAnyInteractiveGameMood(currentMood) && currentMood != MOOD_NOTIFY &&
      currentMood != MOOD_HAPPY_MAC && currentMood != MOOD_LEVEL_UP) {
    bootAboutPending = false;
    forceMoodInstant(MOOD_ABOUT_MAC);
    elapsed = 0;
  }

  // Celebrazione automatica LEVEL UP con animazione + fanfara appena fuori da giochi/allarmi!
  if (levelUpPending && !alarmRinging && !isPickedUp && !isFallenSide && !oledIsOff &&
      !isAnyInteractiveGameMood(currentMood) && currentMood != MOOD_NOTIFY &&
      currentMood != MOOD_LEVEL_UP) {
    levelUpPending = false;
    forceMoodInstant(MOOD_LEVEL_UP);
    elapsed = 0;
  }

  bool audioLocked = (currentMood == MOOD_MUSIC && (jukeboxPlaying || wavPlaying)) ||
                     (currentMood == MOOD_HOLIDAY && isHolidayJingleActive()) ||
                     (currentMood == MOOD_LEVEL_UP && activeSound == SND_LEVEL_UP);
  if (!isTransitioning && (holdStage == 0) && !audioLocked && (elapsed >= stateDuration)) {
    scheduleNextMood();
    if (nextMood != currentMood) {
      isTransitioning = true;
      targetLidClose = 1.0f;
    } else {
      stateStartTime = now;
      elapsed = 0;
    }
  }

  if (isTransitioning && lidClose > 0.85f) {
    currentMood = nextMood;
    applyMoodTargets(currentMood);
    if (storyStepVoicePending) {
      storyStepVoicePending = false;
      if (pendingStoryMoodDur > 0) stateDuration = pendingStoryMoodDur;
      if (pendingStoryVoiceSnd != SND_NONE) {
        triggerSound((SoundEffect)pendingStoryVoiceSnd, pendingStoryVoiceDur);
      }
    }
    isTransitioning = false;
    elapsed = 0;
  }

  if (!isTransitioning) {
    updateMoodDynamics(now, elapsed);
  }

  if (!isTransitioning && (currentMood == MOOD_IDLE || currentMood == MOOD_LOOK)) {
    if (!isBlinking && (now - lastBlinkTime >= nextBlinkInterval)) {
      isBlinking = true;
      targetLidClose = 1.0f;
      lastBlinkTime = now;
    } else if (isBlinking && lidClose > 0.85f) {
      isBlinking = false;
      targetLidClose = 0.0f;
      lastBlinkTime = now;
      nextBlinkInterval = (random(100) < 28) ? 180 : random(1900, 4400);
    }
  }

  float lookLerp = (isTiltedNow || pickupChillMode) ? 0.30f : 0.24f;
  lookX += (targetX - lookX) * lookLerp;
  lookY += (targetY - lookY) * lookLerp;
  eyeW  += (targetEyeW - eyeW) * 0.25f;
  eyeH  += (targetEyeH - eyeH) * 0.25f;
  lidClose += (targetLidClose - lidClose) * 0.35f;

  renderFace(now, elapsed);
}

// =========================================================================
// MOTORE PERSONALITÀ: 8 MINI-STORIE LOGORROICHE + RISVEGLIO + RITMO CALMO
// =========================================================================
static void queueNextStoryStep() {
  if (storyIdx < storyLen) {
    StoryStep &st = activeStory[storyIdx++];
    allowAutoSoundWindow = true;
    nextMood = (Mood)st.mood;
    pendingStoryVoiceSnd = st.voiceSnd;
    pendingStoryVoiceDur = st.voiceDurMs;
    pendingStoryMoodDur  = st.moodDurMs;
    storyStepVoicePending = true;
    isTransitioning = true;
    targetLidClose = 1.0f;
  }
}

void startMorningWakeStory(unsigned long now) {
  storyLen = 3;
  storyIdx = 0;
  activeStory[0] = {(uint8_t)MOOD_YAWN,      (uint8_t)SND_YAWN,      1300, 3200};
  activeStory[1] = {(uint8_t)MOOD_HAPPY_MAC, (uint8_t)SND_MAC_CHIME, 1000, 3200};
  activeStory[2] = {(uint8_t)MOOD_EAT,       (uint8_t)SND_VOICE_GREET, 680, 4200};
  lastGagTime = now;
  nextStoryTime = now + (unsigned long)random(300000, 600000);
  queueNextStoryStep();
}

void startRandomMiniStory(unsigned long now) {
  // Memoria umore & noia guidano la scelta tra le 8 mini-storie coerenti!
  uint8_t pick;
  if (petHappiness < 40 && random(100) < 55) {
    pick = (random(2) == 0) ? 7 : 5; // Borbottio/coccole o crisi Mac 1984
  } else if ((now - lastInteractionTime > 600000UL) && random(100) < 40) {
    pick = 7; // Richiesta coccole se ignorato >10 min
  } else if (petHappiness >= 75 && random(100) < 45) {
    uint8_t happyStories[] = {0, 1, 2, 4};
    pick = happyStories[esp_random() % 4];
  } else {
    pick = (uint8_t)(esp_random() % 8);
  }
  if (pick == lastStoryPicked) pick = (pick + 1) % 8;
  lastStoryPicked = pick;

  storyIdx = 0;
  switch (pick) {
    case 0: // "Ti devo raccontare una cosa!" (discorso logorroico)
      storyLen = 3;
      activeStory[0] = {(uint8_t)MOOD_SURPRISED, (uint8_t)SND_VOICE_GREET,  620, 1700};
      activeStory[1] = {(uint8_t)MOOD_HAPPY,     (uint8_t)SND_VOICE_BABBLE, 1150, 3000};
      activeStory[2] = {(uint8_t)MOOD_WINK,      (uint8_t)SND_GIGGLE,       680, 2200};
      break;
    case 1: // "Ho un'idea geniale!"
      storyLen = 3;
      activeStory[0] = {(uint8_t)MOOD_SUSPICIOUS, (uint8_t)SND_VOICE_THINK,   820, 2400};
      activeStory[1] = {(uint8_t)MOOD_STARSTRUCK, (uint8_t)SND_VOICE_EXCITED, 760, 2400};
      activeStory[2] = {(uint8_t)MOOD_MAGIC,      (uint8_t)SND_NONE,          0,   4200};
      break;
    case 2: // "Canticchia di nascosto e arrossisce!"
      storyLen = 3;
      activeStory[0] = {(uint8_t)MOOD_LOOK,  (uint8_t)SND_VOICE_WHISTLE,   680, 2000};
      activeStory[1] = {(uint8_t)MOOD_HAPPY, (uint8_t)SND_VOICE_SING,      1180, 3000};
      activeStory[2] = {(uint8_t)MOOD_SHY,   (uint8_t)SND_VOICE_AFFECTION, 740, 2700};
      break;
    case 3: // "Pausa caffè / carica!"
      storyLen = 3;
      activeStory[0] = {(uint8_t)MOOD_YAWN,     (uint8_t)SND_NONE,          0,   3200};
      activeStory[1] = {(uint8_t)MOOD_EAT,      (uint8_t)SND_NONE,          0,   3800};
      activeStory[2] = {(uint8_t)MOOD_CAFFEINE, (uint8_t)SND_VOICE_EXCITED, 750, 2800};
      break;
    case 4: { // "Momento Star del Cinema!"
      Mood cinema[] = {MOOD_STARWARS, MOOD_VADER, MOOD_INDY, MOOD_JAWS, MOOD_STRANGER, MOOD_BTTF};
      Mood cPick = cinema[esp_random() % 6];
      storyLen = 3;
      activeStory[0] = {(uint8_t)MOOD_SUSPICIOUS, (uint8_t)SND_HMM,           650, 1900};
      activeStory[1] = {(uint8_t)cPick,           (uint8_t)SND_NONE,          0,   4800};
      activeStory[2] = {(uint8_t)MOOD_COOL,       (uint8_t)SND_VOICE_WHISTLE, 650, 2800};
      break;
    }
    case 5: // "Crisi comica da vecchio Mac 1984!"
      storyLen = 3;
      activeStory[0] = {(uint8_t)MOOD_GLITCH,    (uint8_t)SND_NONE,      0,    2400};
      activeStory[1] = {(uint8_t)MOOD_BOMB,      (uint8_t)SND_NONE,      0,    3400};
      activeStory[2] = {(uint8_t)MOOD_HAPPY_MAC, (uint8_t)SND_MAC_CHIME, 1000, 3200};
      break;
    case 6: // "Caccia alla mosca!"
      storyLen = 3;
      activeStory[0] = {(uint8_t)MOOD_SURPRISED, (uint8_t)SND_CHATTER_CURIOUS, 440, 1600};
      activeStory[1] = {(uint8_t)MOOD_FLY,       (uint8_t)SND_NONE,            0,   4000};
      activeStory[2] = {(uint8_t)((esp_random() % 2 == 0) ? MOOD_DERP : MOOD_SNEEZE), (uint8_t)SND_NONE, 0, 3000};
      break;
    default: // 7: "Toc-toc! Ci sei? Borbottio & Richiesta coccole"
      storyLen = 3;
      activeStory[0] = {(uint8_t)MOOD_KNOCK, (uint8_t)SND_NONE,            0,   4200};
      activeStory[1] = {(uint8_t)MOOD_BORED, (uint8_t)SND_VOICE_GRUMBLE,   860, 2600};
      activeStory[2] = {(uint8_t)MOOD_SHY,   (uint8_t)SND_VOICE_AFFECTION, 760, 3000};
      break;
  }

  lastGagTime = now;
  nextStoryTime = now + (unsigned long)random(300000, 600000); // Prossima mini-storia tra 5 e 10 minuti!
  queueNextStoryStep();
}

void scheduleNextMood() {
  unsigned long now = millis();

  if (currentMood == MOOD_MUSIC && amsPlaying) {
    lastAmsDjCameoTime = now; // Pausa ~10s di espressioni tra un giro di cuffie DJ e il successivo
  }

  // Se era in corso una Mini-Storia (2-3 scene attaccate), esegue subito lo step successivo!
  if (storyIdx < storyLen) {
    StoryStep &st = activeStory[storyIdx++];
    allowAutoSoundWindow = true;
    nextMood = (Mood)st.mood;
    pendingStoryVoiceSnd = st.voiceSnd;
    pendingStoryVoiceDur = st.voiceDurMs;
    pendingStoryMoodDur  = st.moodDurMs;
    storyStepVoicePending = true;
    return;
  } else if (storyLen > 0) {
    // Mini-storia appena conclusa: torna subito tranquillo alla normalità!
    storyLen = 0;
    storyIdx = 0;
    allowAutoSoundWindow = false;
    lastGagTime = now;
    nextMood = (random(100) < 60) ? MOOD_LOOK : MOOD_IDLE;
    return;
  }

  // Se sta uscendo da una gag sonora (non IDLE/LOOK/WEATHER_REACT), azzera la finestra audio e riparte l'attesa calma!
  if (allowAutoSoundWindow) {
    allowAutoSoundWindow = false;
    lastGagTime = now;
  }

  // 1. Modalità Notte automatica (23:00 - 07:30 dopo 45s di quiete) oppure Buio stanza rilevato da APDS-9960!
  if ((apdsSleepingByDark && !pomodoroActive) ||
      (nightModeEnabled && isNightHours() && !pomodoroActive && (now - lastInteractionTime > 45000UL))) {
    nextMood = (currentMood == MOOD_ASLEEP && random(100) < 12) ? MOOD_YAWN : MOOD_ASLEEP;
    return;
  }

  // 2. Promemoria Pomodoro ogni 60 secondi quando il timer è attivo
  if (pomodoroActive && (now - lastPomodoroCameo >= 60000UL) && currentMood != MOOD_POMODORO) {
    lastPomodoroCameo = now;
    nextMood = MOOD_POMODORO;
    return;
  }

  // 2B. DJ Mode ricorrente finché la musica iPhone (AMS) è attiva (~9s cuffie+titolo / ~10s espressioni)
  if (amsPlaying && currentMood != MOOD_MUSIC && (now - lastAmsDjCameoTime >= 10000UL)) {
    lastAmsDjCameoTime = now;
    nextMood = MOOD_MUSIC;
    return;
  }

  // 3. Easter Egg Festività (intervallo configurabile da Dashboard `hol_min`, default ogni 5 minuti!)
  if (holidayCameoMins > 0 && getActiveHoliday() > 0 &&
      (lastHolidayCameoTime == 0 || (now - lastHolidayCameoTime >= (unsigned long)holidayCameoMins * 60000UL)) &&
      currentMood != MOOD_HOLIDAY && (currentMood == MOOD_IDLE || currentMood == MOOD_LOOK)) {
    lastHolidayCameoTime = now;
    allowAutoSoundWindow = true;
    nextMood = MOOD_HOLIDAY;
    return;
  }

  // 4. Scatto di Personalità: Mini-Storia Logorroica (2-3 animazioni attaccate) ogni 2-5 minuti!
  if (!amsPlaying && (currentMood == MOOD_IDLE || currentMood == MOOD_LOOK) &&
      (long)(now - nextStoryTime) >= 0) {
    startRandomMiniStory(now);
    return;
  }

  // 5. Gag Sonora schedulata ogni intervallo scelto in Personalità (es. 30s Loquace, 90s Introverso, 15s, 7s)!
  unsigned long gagInterval = (talkLevel == 0) ? 30000UL : getTalkIntervalMs();
  if ((currentMood == MOOD_IDLE || currentMood == MOOD_LOOK) && (now - lastGagTime >= gagInterval)) {
    lastGagTime = now;
    allowAutoSoundWindow = true; // Questa singola gag ha diritto al suo suono completo!

    if (petIsSick && random(100) < 28) {
      nextMood = MOOD_SICK;
      return;
    }

    // Mazzo Mescolato ("Shuffle Bag" Fisher-Yates con TRNG hardware esp_random()):
    // tutte le 40 animazioni escono almeno una volta prima che qualsiasi animazione si ripeta!
    static Mood gagDeck[] = {
      MOOD_HAPPY, MOOD_WINK, MOOD_SUSPICIOUS, MOOD_EYEROLL, MOOD_FLY,
      MOOD_LOVE, MOOD_SHIVER, MOOD_SNEEZE, MOOD_DERP, MOOD_MATRIX,
      MOOD_CYCLOPS, MOOD_PINGPONG, MOOD_COOL, MOOD_STARSTRUCK, MOOD_CAFFEINE,
      MOOD_YAWN, MOOD_GLITCH, MOOD_STARWARS, MOOD_VADER, MOOD_INDY,
      MOOD_BOULDER, MOOD_JAWS, MOOD_BTTF, MOOD_CRACKED, MOOD_CRT_OFF, MOOD_STRANGER, MOOD_ELEVEN,
      MOOD_HAPPY_MAC, MOOD_BOMB, MOOD_SLEEPY, MOOD_SURPRISED, MOOD_KNOCK,
      MOOD_OVERJOYED, MOOD_LASER_EYES,
      MOOD_MUSIC, MOOD_GAMING, MOOD_MAGIC, MOOD_EAT, MOOD_SHY, MOOD_BORED, MOOD_SCREENSAVER
    };
    static const int deckSize = (int)(sizeof(gagDeck) / sizeof(gagDeck[0]));
    static int deckIdx = deckSize;
    static Mood lastPickedDeckMood = MOOD_IDLE;

    if (deckIdx >= deckSize) {
      for (int i = deckSize - 1; i > 0; i--) {
        int j = (int)(esp_random() % (uint32_t)(i + 1));
        Mood tmp = gagDeck[i];
        gagDeck[i] = gagDeck[j];
        gagDeck[j] = tmp;
      }
      if (gagDeck[0] == lastPickedDeckMood || gagDeck[0] == currentMood) {
        Mood tmp = gagDeck[0];
        gagDeck[0] = gagDeck[deckSize - 1];
        gagDeck[deckSize - 1] = tmp;
      }
      deckIdx = 0;
    }

    nextMood = gagDeck[deckIdx++];
    // Se l'amico MacNet è online, lascia gestire Tennis 2x e Bomba 2x al mazzo equo socialBag[] (evita che dominino le gag!)
    if (isSocialPeerReady() && (nextMood == MOOD_PINGPONG || nextMood == MOOD_BOMB)) {
      if (deckIdx < deckSize) nextMood = gagDeck[deckIdx++];
      else                    nextMood = MOOD_HAPPY;
    }
    lastPickedDeckMood = nextMood;
    return;
  }

  // 6. Fase calma silenziosa: si guarda intorno (IDLE/LOOK) + Scrivania Pro (Previsioni Ore) + Meteo o Pre-nanna!
  allowAutoSoundWindow = false;
  if (deskProEnabled && hourlyValid && (now - lastDeskProCameoTime >= DESK_PRO_CAMEO_INTERVAL) &&
      currentMood != MOOD_DESK_PRO && (currentMood == MOOD_IDLE || currentMood == MOOD_LOOK)) {
    lastDeskProCameoTime = now;
    nextMood = MOOD_DESK_PRO; // Micro-widget Scrivania Pro (previsioni prossime ore & ombrellino!)
    return;
  }
  if (weatherValid && (now - lastWeatherCameoTime >= WEATHER_CAMEO_INTERVAL) &&
      currentMood != MOOD_WEATHER_REACT && (currentMood == MOOD_IDLE || currentMood == MOOD_LOOK)) {
    lastWeatherCameoTime = now;
    weatherVariant = (weatherVariant + 1) % 2;
    nextMood = MOOD_WEATHER_REACT; // Meteo silenzioso durante la fase calma!
    return;
  }
  if (isPreBedtime() && currentMood != MOOD_SLEEPY && random(100) < 22) {
    nextMood = MOOD_SLEEPY; // Si fa assonnato silenziosamente 30 min prima della notte!
    return;
  }

  nextMood = (random(100) < 65) ? MOOD_LOOK : MOOD_IDLE;
}

uint8_t pickNextHolidayVariant(uint8_t hol) {
  if (hol != 9) {
    uint8_t v = (holidayLastAlt2 > 1) ? (uint8_t)(esp_random() & 1U) : (uint8_t)(1U - holidayLastAlt2);
    holidayLastAlt2 = v;
    return v;
  }
  // Natale: Fisher-Yates Shuffle Bag con TRNG hardware esp_random() separato per 3 jingle e 5 animazioni (mai stesso ordine al boot!)
  if (holidayJinglePos >= 3) {
    for (int i = 0; i < 3; i++) holidayJingleBag[i] = (uint8_t)i;
    for (int i = 2; i > 0; i--) {
      int j = (int)(esp_random() % (uint32_t)(i + 1));
      uint8_t tmp = holidayJingleBag[i]; holidayJingleBag[i] = holidayJingleBag[j]; holidayJingleBag[j] = tmp;
    }
    if (holidayJingleBag[0] == holidayLastJingle) {
      uint8_t tmp = holidayJingleBag[0]; holidayJingleBag[0] = holidayJingleBag[2]; holidayJingleBag[2] = tmp;
    }
    holidayJinglePos = 0;
  }
  uint8_t jPick = holidayJingleBag[holidayJinglePos++];
  holidayLastJingle = jPick;

  if (holidayScenePos >= 5) {
    for (int i = 0; i < 5; i++) holidaySceneBag[i] = (uint8_t)i;
    for (int i = 4; i > 0; i--) {
      int j = (int)(esp_random() % (uint32_t)(i + 1));
      uint8_t tmp = holidaySceneBag[i]; holidaySceneBag[i] = holidaySceneBag[j]; holidaySceneBag[j] = tmp;
    }
    if (holidaySceneBag[0] == holidayLastScene) {
      uint8_t tmp = holidaySceneBag[0]; holidaySceneBag[0] = holidaySceneBag[4]; holidaySceneBag[4] = tmp;
    }
    holidayScenePos = 0;
  }
  uint8_t sPick = holidaySceneBag[holidayScenePos++];
  holidayLastScene = sPick;
  return (uint8_t)(sPick + jPick * 5);
}

void applyMoodTargets(enum Mood m) {
  display.invertDisplay(false); // Reset sicurezza contro inversione bloccata dopo temporale
  if (m != MOOD_RPS) {
    rpsBattleActive = false;
    rpsPeerChoice = -1;
    rpsOutcomeScheduled = false;
  }
  if (m != MOOD_DICE) {
    diceBattleActive = false;
    dicePeerValue = -1;
    diceOutcomeScheduled = false;
  }
  if (m != MOOD_HOLIDAY) forcedHoliday = 0;
  if (m != MOOD_CLOCK) clockLauncherIdx = -1;
  if (m != MOOD_WEATHER) weatherPageIdx = 0;
  stateStartTime = millis();
  targetLidClose = 0.0f;
  targetEyeW = 36;
  targetEyeH = 42;
  targetX = 0;
  targetY = 0;

  switch (m) {
    case MOOD_IDLE:
      targetX = random(-7, 8);
      targetY = random(-5, 6);
      lastIdleShiftTime = millis();
      nextIdleShiftInterval = random(900, 1800);
      stateDuration = random(2800, 4800);
      break;
    case MOOD_LOOK: {
      int dirsX[] = {-13, -9, -4, 0, 4, 9, 13};
      int dirsY[] = {-9, -5, 0, 5, 9};
      targetX = dirsX[random(7)];
      targetY = dirsY[random(5)];
      if (targetX == 0 && targetY == 0) {
        targetX = (random(2) == 0) ? -10 : 10;
      }
      targetEyeH = (random(100) < 25) ? 37 : 42;
      stateDuration = random(1500, 2800);
      break;
    }
    case MOOD_HAPPY: {
      targetEyeW = 38; targetEyeH = 38; stateDuration = 2500;
      SoundEffect hSnd[] = {SND_VOICE_GREET, SND_VOICE_SING, SND_CHATTER_HAPPY, SND_VOICE_BABBLE, SND_HAPPY_TRILL};
      triggerSound(hSnd[random(5)], random(560, 950));
      break;
    }
    case MOOD_PURR:       targetEyeW = 40; targetEyeH = 36; stateDuration = 2500; triggerSound(SND_PURR, 650); break;
    case MOOD_CUDDLE:     targetEyeW = 40; targetEyeH = 34; stateDuration = 3600; break;
    case MOOD_OVERJOYED:  stateDuration = 3000; triggerSound((random(2) == 0) ? SND_VOICE_EXCITED : SND_GIGGLE, 740); break;
    case MOOD_LASER_EYES: targetEyeW = 34; targetEyeH = 30; stateDuration = 3800; triggerSound(SND_LASER_SABER, 1200); break;
    case MOOD_WINK:       stateDuration = 1850; triggerSound((random(2) == 0) ? SND_VOICE_WHISTLE : SND_VOICE_GREET, 560); break;
    case MOOD_SURPRISED:  targetY = -2; targetEyeW = 40; targetEyeH = 46; stateDuration = 2400; triggerSound(SND_SURPRISE, 320); break;
    case MOOD_SLEEPY:     targetY = 5; targetEyeH = 26; targetLidClose = 0.45f; stateDuration = 4000; triggerSound(SND_SIGH, 750); break;
    case MOOD_ASLEEP:     targetY = 4; targetEyeW = 36; targetEyeH = 36; targetLidClose = 0.0f; stateDuration = 8000; break;
    case MOOD_SUSPICIOUS: targetEyeW = 38; targetEyeH = 14; stateDuration = 3600; triggerSound((random(2) == 0) ? SND_HMM : SND_VOICE_THINK, 760); break;
    case MOOD_EYEROLL:    targetEyeH = 38; stateDuration = 3000; triggerSound((random(2) == 0) ? SND_VOICE_GRUMBLE : SND_SIGH, 720); break;
    case MOOD_LOVE:       stateDuration = 3500; triggerSound((random(2) == 0) ? SND_VOICE_AFFECTION : SND_GIGGLE, 720); break;
    case MOOD_DIZZY:      stateDuration = 3600; triggerSound(SND_DIZZY, 900); break;
    case MOOD_SHIVER:     targetEyeW = 34; targetEyeH = 30; stateDuration = 3300; triggerSound(SND_SHIVER, 900); break;
    case MOOD_FLY:        flyPassedAway = false; flyAngle = random(0, 628) / 100.0f; stateDuration = 4800; triggerSound(SND_BUZZ, 2200); break;
    case MOOD_SNEEZE:     stateDuration = 3500; break;
    case MOOD_DERP:       stateDuration = 3200; triggerSound(SND_BOING, 650); break;
    case MOOD_MATRIX:     stateDuration = 9700; triggerSound(SND_MATRIX, 9450); break;
    case MOOD_CYCLOPS:    targetEyeW = 48; targetEyeH = 46; stateDuration = 4000; triggerSound(SND_SCAN, 1800); break;
    case MOOD_PINGPONG:
      pongMatchStartMs = millis();
      pongMyScore = 0; pongPeerScore = 0; pongRally = 0;
      pongPadY = 38.0f; pongPointBannerUntil = 0; pongSmashQueued = false;
      ballIsHere = true; ballAwaySince = 0; ballX = 64.0f; ballY = 38.0f;
      ballVX = (getEffectiveSide() == 1) ? 3.4f : -3.4f;
      ballVY = (random(2) == 0) ? 1.9f : -1.9f;
      targetEyeW = 30; targetEyeH = 32; stateDuration = 7500;
      break;
    case MOOD_COOL:       glassesY = -26.0f; stateDuration = 4200; triggerSound((random(2) == 0) ? SND_VOICE_WHISTLE : SND_MAC_CHIME, 650); break;
    case MOOD_STARSTRUCK: stateDuration = 3500; triggerSound((random(2) == 0) ? SND_VOICE_EXCITED : SND_GIGGLE, 700); break;
    case MOOD_CAFFEINE:   targetEyeW = 40; targetEyeH = 44; stateDuration = 3200; triggerSound(SND_HYPER, 1400); break;
    case MOOD_YAWN:
      stateDuration = 4200;
      triggerSound(SND_YAWN, 1400);
      if (isSocialPeerReady() && (millis() - lastYawnSyncTime > 8000UL)) {
        lastYawnSyncTime = millis();
        macNetSend(MN_YAWN, peerNodeId, 0, 0);
      }
      break;
    case MOOD_GLITCH:     stateDuration = 2900; triggerSound(SND_GLITCH, 700); break;
    case MOOD_STARWARS:   targetEyeW = 34; targetEyeH = 34; stateDuration = 4500; triggerSound(SND_LASER_SABER, 1400); break;
    case MOOD_VADER:      stateDuration = 4500; triggerSound(SND_VADER_BREATH, 3000); break;
    case MOOD_INDY:       targetEyeW = 34; targetEyeH = 34; stateDuration = 4000; triggerSound(SND_WHIP, 850); break;
    case MOOD_BOULDER:    targetEyeW = 38; targetEyeH = 42; stateDuration = 4000; triggerSound(SND_RUMBLE, 2400); break;
    case MOOD_JAWS:       targetEyeW = 34; targetEyeH = 26; targetY = -9; stateDuration = 5000; triggerSound(SND_JAWS, 3600); break;
    case MOOD_CRACKED:    targetEyeW = 38; targetEyeH = 42; stateDuration = 4800; break;
    case MOOD_CRT_OFF:    stateDuration = 4000; triggerSound(SND_CRT_OFF, 900); break;
    case MOOD_STRANGER:   targetEyeW = 34; targetEyeH = 34; targetY = 5; stateDuration = 5200; triggerSound(SND_STRANGER, 2600); break;
    case MOOD_ELEVEN:     targetEyeW = 34; targetEyeH = 30; stateDuration = 4500; triggerSound(SND_LASER_SABER, 1200); break;
    case MOOD_HAPPY_MAC:  stateDuration = 3800; triggerSound(SND_MAC_CHIME, 1100); break;
    case MOOD_SAD_MAC:    stateDuration = 4200; triggerSound(SND_SAD_MAC, 1200); break;
    case MOOD_BOMB:       stateDuration = 4000; break;
    case MOOD_CLOCK:      clockLauncherIdx = -1; stateDuration = 8000; triggerSound(SND_MAC_CHIME, 450); break;
    case MOOD_POMODORO:
      stateDuration = 5500;
      if (activeSound != SND_POMODORO_DONE) triggerSound(SND_MAC_CHIME, 450);
      break;
    case MOOD_HOLIDAY: {
      stateDuration = 7500;
      lastGagTime = millis();
      lastHolidayCameoTime = millis();
      allowAutoSoundWindow = true;
      for (int i = 0; i < 12; i++) {
        weatherDropX[i] = random(4, 124);
        weatherDropY[i] = random(10, 62);
      }
      uint8_t holNow = (forcedHoliday > 0) ? forcedHoliday : getActiveHoliday();
      if (holNow == 0) holNow = 9;
      if (holidaySyncedVariantPending) {
        holidaySyncedVariantPending = false;
      } else {
        holidayVariant = pickNextHolidayVariant(holNow);
      }
      // #11: Sincronizza la stessa festività anche sull'altro MacPlus via MacNet (anti-loop 10s)!
      if (isSocialPeerReady() && (millis() - lastHolidaySyncTime > 10000UL)) {
        lastHolidaySyncTime = millis();
        macNetSend(MN_HOLIDAY_SYNC, peerNodeId, (int16_t)holNow, (int16_t)holidayVariant);
      }
      switch (holNow) {
        case 1: triggerSound(SND_HOL_NEWYEAR,   6200); break; // Capodanno (Auld Lang Syne)
        case 2: triggerSound(SND_HOL_BEFANA,    6000); break; // Befana (Marcetta fiabesca)
        case 3: triggerSound(SND_HOL_BDAY,      6400); break; // Compleanno Mac 1984 (Tanti Auguri completo)
        case 4: triggerSound(SND_HOL_VALENTINE, 6200); break; // San Valentino (Valzer carillon)
        case 5: triggerSound(SND_HOL_CARNIVAL,  5800); break; // Carnevale (Circo & Tarantella)
        case 6: triggerSound(SND_HOL_EASTER,    6200); break; // Pasqua (Campane di Primavera / Inno alla Gioia)
        case 7: triggerSound(SND_HOL_SUMMER,    5800); break; // Estate / Ferragosto (Marimba tropicale)
        case 8: triggerSound(SND_HOL_HALLOWEEN, 6400); break; // Halloween (Toccata in Re minore organo gotico!)
        default: {
          // Natale: estrazione casuale Shuffle Bag tra i 3 jingle completi (Jingle Bells, We Wish You, Deck the Halls)!
          uint8_t jPick = (holidayVariant / 5) % 3;
          if (jPick == 0)      triggerSound(SND_XMAS_JINGLE, 5600);
          else if (jPick == 1) triggerSound(SND_XMAS_BELLS,  6000);
          else                 triggerSound(SND_XMAS_DECK,   5300);
          break;
        }
      }
      break;
    }
    case MOOD_WEATHER:
      stateDuration = 8000;
      // Inizializza subito le gocce dentro il riquadro meteo (40x36)
      for (int i = 0; i < 9; i++) {
        weatherDropX[i] = 9.0f + (i * 3.8f);
        weatherDropY[i] = 27.0f + random(0, 20);
      }
      if (weatherCode >= 200 && weatherCode < 300) triggerSound(SND_BOMB_EXPLODE, 450);
      else if (weatherCode >= 300 && weatherCode < 600) triggerSound(SND_GLITCH, 350);
      else triggerSound(SND_MAC_CHIME, 650);
      break;
    case MOOD_WEATHER_REACT:
      stateDuration = 5500;
      glassesY = -26.0f;
      for (int i = 0; i < 12; i++) {
        weatherDropX[i] = random(4, 124);
        weatherDropY[i] = random(0, 64);
      }
      if (weatherCode >= 200 && weatherCode < 300) {
        targetEyeW = 40; targetEyeH = 44;
        triggerSound(SND_BOMB_EXPLODE, 500);
      } else if (weatherCode >= 300 && weatherCode < 600) {
        targetEyeW = 34; targetEyeH = 34; targetY = 5;
        triggerSound(SND_SIGH, 650);
      } else if (weatherCode >= 600 && weatherCode < 700) {
        targetEyeW = 34; targetEyeH = 30;
        triggerSound(SND_SHIVER, 750);
      } else if (weatherCode == 800 && isWeatherDaytime()) {
        triggerSound(SND_CHATTER_HAPPY, 550);
      } else {
        triggerSound(SND_CHATTER_CURIOUS, 450);
      }
      break;
    // --- Personalità, Attività & Mini-Giochi stile EMO ---
    case MOOD_MUSIC:
      targetEyeW = 34; targetEyeH = 34;
      stateDuration = amsPlaying ? 9000 : 5000;
      if (amsPlaying) lastAmsDjCameoTime = millis();
      else triggerSound(SND_EMO_BEAT, 2600);
      if (isSocialPeerReady() && (millis() - lastPartySyncTime > 8000UL)) {
        lastPartySyncTime = millis();
        macNetSend(MN_PARTY, peerNodeId, 0, 0);
      }
      break;
    case MOOD_GAMING:
      targetEyeW = 34; targetEyeH = 30; targetY = -4; stateDuration = 4600;
      triggerSound(SND_ARCADE, 1200);
      break;
    case MOOD_MAGIC:
      targetEyeW = 34; targetEyeH = 36; stateDuration = 4600;
      triggerSound(SND_MAGIC, 1300);
      break;
    case MOOD_EAT:
      targetEyeW = 34; targetEyeH = 32; targetY = -5; stateDuration = 4600;
      triggerSound(SND_MUNCH, 1400);
      break;
    case MOOD_ANGRY:
      targetEyeW = 36; targetEyeH = 26; stateDuration = 3600;
      triggerSound(SND_ANGRY, 850);
      break;
    case MOOD_SHY:
      targetEyeW = 36; targetEyeH = 38; targetX = 8; targetY = 5; stateDuration = 3800;
      triggerSound((random(2) == 0) ? SND_VOICE_AFFECTION : SND_SHY, 640);
      break;
    case MOOD_BORED:
      targetEyeW = 36; targetEyeH = 28; targetLidClose = 0.45f; stateDuration = 4500;
      triggerSound((random(2) == 0) ? SND_VOICE_GRUMBLE : SND_SIGH, 850);
      break;
    case MOOD_SICK:
      targetEyeW = 34; targetEyeH = 26; targetY = 4; targetLidClose = 0.40f; stateDuration = 4500;
      triggerSound(SND_SHIVER, 700);
      break;
    case MOOD_RPS:
      rpsChoice = (uint8_t)(esp_random() % 3U); // 0=Sasso, 1=Carta, 2=Forbice
      stateDuration = 5000;
      triggerSound(SND_DICE_ROLL, 1400);
      break;
    case MOOD_DICE:
      diceValue = (uint8_t)(1U + (esp_random() % 6U)); // 1..6
      stateDuration = 4800;
      triggerSound(SND_DICE_ROLL, 1400);
      break;
    case MOOD_SLAM:
      stateDuration = 1950;
      break;
    case MOOD_NOTIFY:
      stateDuration = notifyDurMs;
      break;
    case MOOD_PICKED_UP:
      targetEyeW = 36; targetEyeH = 26; stateDuration = 5000;
      break;
    case MOOD_KNOCK:
      targetEyeW = 40; targetEyeH = 44; targetY = -3; stateDuration = 4500;
      break;
    case MOOD_BTTF:
      targetEyeW = 30; targetEyeH = 34; stateDuration = 5400;
      triggerSound(SND_BTTF, 3400);
      break;
    case MOOD_FALLEN_SIDE:
      targetEyeW = 34; targetEyeH = 36; stateDuration = 5000;
      break;
    case MOOD_THEREMIN:
      targetEyeW = 32; targetEyeH = 30; targetY = -5; stateDuration = 60000;
      break;
    case MOOD_ALARM:
      stateDuration = ALARM_MAX_RING_MS;
      break;
    case MOOD_LASER_DUEL:
      stateDuration = 4800;
      break;
    case MOOD_HOT_POTATO:
      stateDuration = 14000;
      break;
    case MOOD_ABOUT_MAC:
      bootAboutPending = false;
      stateDuration = 8800;
      triggerSound(SND_MAC_CHIME, 650);
      break;
    case MOOD_EIGHTBALL:
      stateDuration = 6800;
      triggerSound(SND_DICE_ROLL, 1450);
      break;
    case MOOD_ARCADE_GAME:
      stateDuration = 120000;
      break;
    case MOOD_SIMON:
      stateDuration = apdsConnected ? 120000 : 3200;
      break;
    case MOOD_SCREENSAVER:
      saverVariant = (saverVariant + 1) % 2;
      stateDuration = 9500;
      for (int i = 0; i < 4; i++) {
        toastX[i] = 30.0f + i * 32.0f + random(0, 12);
        toastY[i] = 10.0f + (i % 2) * 20.0f;
      }
      for (int i = 0; i < 20; i++) {
        starX[i] = (float)random(-60, 61);
        starY[i] = (float)random(-26, 27);
        starZ[i] = (float)random(6, 48);
      }
      break;
    case MOOD_TUG_OF_WAR:
      stateDuration = 16000;
      break;
    case MOOD_LEVEL_UP:
      stateDuration = 5400;
      triggerSound(SND_LEVEL_UP, 2500);
      break;
    case MOOD_DESK_PRO:
      stateDuration = (hourlyValid && rainInHours > 0) ? 7600 : 6200;
      if (hourlyValid && rainInHours > 0 && rainInHours <= 3 && !cachedNightAudio &&
          (millis() - lastRainAlertSoundTime > 1800000UL || lastRainAlertSoundTime == 0)) {
        lastRainAlertSoundTime = millis();
        triggerSound(SND_CHATTER_CURIOUS, 480);
      }
      break;
    case MOOD_SPACE_MAC:
    case MOOD_BREAKOUT:
    case MOOD_CATCH_GAME:
      stateDuration = 180000;
      break;
  }
}

void updateMoodDynamics(unsigned long now, unsigned long elapsed) {
  static uint8_t knockSoundStage = 0;
  if (currentMood != MOOD_KNOCK) knockSoundStage = 0;
  if (currentMood != MOOD_MUSIC && currentMood != MOOD_ALARM && jukeboxPlaying) {
    jukeboxStopReq = true;
  }
  if (currentMood != MOOD_MUSIC && currentMood != MOOD_ALARM && wavPlaying) {
    wavStopReq = true;
  }
  if (currentMood != MOOD_THEREMIN && thereminActive) {
    thereminActive = false;
  }
  switch (currentMood) {
    case MOOD_ALARM:
      if (alarmRinging) {
        lastInteractionTime = now;
        // Failsafe 3 minuti: spegne da sola se nessuno è in stanza
        if (now - alarmStartMs >= ALARM_MAX_RING_MS) {
          stopAlarm();
          break;
        }
        // Riavvia la suoneria scelta finché l'utente non fa Snooze (1x) o Stop (Hold/2x)!
        if (alarmSoundMode >= 1 && alarmSoundMode <= 4) {
          if (!jukeboxPlaying && (now - alarmLastSoundMs >= 1500UL)) {
            startAlarmSoundBurst(now);
          }
        } else if (alarmSoundMode == 6) {
          if (!wavPlaying && activeSound == SND_NONE && (now - alarmLastSoundMs >= 1500UL)) {
            startAlarmSoundBurst(now);
          }
        } else {
          if (activeSound == SND_NONE && (now - alarmLastSoundMs >= 1450UL)) {
            startAlarmSoundBurst(now);
          }
        }
      }
      break;
    case MOOD_THEREMIN:
      stateStartTime = now; // Resta attivo finché non esci con 2x/3x tap o da Dashboard
      break;
    case MOOD_LASER_DUEL: {
      // Gestisce invio raggio cross-screen, parata con scudo + contrattacco e colpo KO!
      if (laserRole == 1 && !laserPacketSent && elapsed >= 820) {
        laserPacketSent = true;
        if (isSocialPeerReady()) {
          macNetSend(MN_LASER_FIRE, peerNodeId, (int16_t)laserVolley, 0);
          laserRole = 4; // Osserva verso l'amico in attesa di contrattacco o KO!
          stateStartTime = now;
          stateDuration = 4400;
        }
      } else if (laserRole == 2) {
        if (!laserImpactDone && elapsed >= 420) {
          laserImpactDone = true;
          triggerSound(SND_PING, 110); // Scudo deflettore attivato!
        }
        if (!laserPacketSent && elapsed >= 1150) {
          laserPacketSent = true;
          triggerSound(SND_LASER_SABER, 500);
          if (isSocialPeerReady()) {
            macNetSend(MN_LASER_FIRE, peerNodeId, (int16_t)laserVolley, 0);
            laserRole = 4;
            stateStartTime = now;
            stateDuration = 4400;
          }
        }
      } else if (laserRole == 3) {
        if (!laserImpactDone && elapsed >= 400) {
          laserImpactDone = true;
          triggerSound(SND_BONK, 380);
          if (isSocialPeerReady()) macNetSend(MN_LASER_HIT, peerNodeId, 0, 0);
        }
        if (elapsed >= 1650) {
          display.invertDisplay(false);
          laserRole = 0;
          forceMood(MOOD_DIZZY);
        }
      }
      break;
    }
    case MOOD_HOT_POTATO: {
      if (bombExploded) {
        if (elapsed >= 1950) {
          display.invertDisplay(false);
          bombExploded = false;
          forceMood(MOOD_BOMB);
        }
      } else if (bombIsHere) {
        unsigned long dt = now - bombLastTickMs;
        bombLastTickMs = now;
        if (dt > 500) dt = 500;
        bombFuseMs = (int16_t)max<long>(0, (long)bombFuseMs - (long)dt);
        // Bip che accelera man mano che la miccia si accorcia!
        unsigned long beepGap = (unsigned long)constrain(bombFuseMs / 8, 95, 520);
        if (now - bombLastBeepMs >= beepGap) {
          bombLastBeepMs = now;
          triggerSound((bombFuseMs < 2000) ? SND_PONG : SND_PING, 55);
        }
        if (bombFuseMs <= 0) {
          // BOOM!! Esplosa in mano!
          bombIsHere = false;
          bombExploded = true;
          stateStartTime = now;
          stateDuration = 2100;
          triggerSound(SND_BOMB_EXPLODE, 950);
          if (isSocialPeerReady()) macNetSend(MN_BOMB_BOOM, peerNodeId, 0, 0);
        } else if (isSocialPeerReady() && bombFuseMs > 420 && now >= bombAutoTossAt) {
          tossHotPotatoToPeer(now);
        }
      } else {
        // Bomba dall'amico: controlla timeout sicurezza
        if (bombTossingAnim && (now - bombTossAnimStart > 280UL)) {
          bombTossingAnim = false;
        }
        if (now - bombWaitingSince > 11000UL) {
          forceMood(MOOD_IDLE);
        }
      }
      break;
    }
    case MOOD_HAPPY:
      // Rimbalzo allegro e dondolio morbido (mai statico dopo le carezze!)
      targetX = sin(now / 260.0f) * 4.5f;
      targetY = -fabs(sin(now / 210.0f)) * 4.0f;
      break;
    case MOOD_WINK:
      // Leggero dondolio complice durante l'occhiolino
      targetX = sin(now / 320.0f) * 3.0f;
      targetY = -fabs(sin(now / 260.0f)) * 2.5f;
      break;
    case MOOD_FALLEN_SIDE:
      // Ogni ~2,6s prova a divincolarsi e lancia un versetto lamentoso chiedendo aiuto!
      targetX = (fallenSideDir > 0) ? -5.0f : 5.0f; // Guarda verso l'alto reale (lato opposto al tavolo)
      targetY = sin(now / 350.0f) * 3.0f;
      if (activeSound == SND_NONE && (now - lastFallenCryTime >= 2600UL)) {
        lastFallenCryTime = now;
        static uint8_t cryIdx = 0;
        SoundEffect crySeq[3] = {SND_VOICE_AFFECTION, SND_SIGH, SND_SHY};
        triggerSound(crySeq[cryIdx % 3], 640);
        cryIdx++;
      }
      break;
    case MOOD_KNOCK:
      // 3 colpetti ritmati sul vetro (650 / 1250 / 1850 ms) + sbirciata curiosa verso l'esterno!
      if (knockSoundStage == 0 && elapsed >= 620) {
        knockSoundStage = 1;
        triggerSound(SND_KNOCK, 150);
      } else if (knockSoundStage == 1 && elapsed >= 1220) {
        knockSoundStage = 2;
        triggerSound(SND_KNOCK, 150);
      } else if (knockSoundStage == 2 && elapsed >= 1820) {
        knockSoundStage = 3;
        triggerSound(SND_KNOCK, 150);
      } else if (knockSoundStage == 3 && elapsed >= 2550 && activeSound == SND_NONE) {
        knockSoundStage = 4;
        triggerSound(SND_CHATTER_CURIOUS, 440);
      }
      if (elapsed < 2300) {
        targetX = 0.0f;
        targetY = -2.0f;
      } else if (elapsed < 3300) {
        targetX = -8.0f;
        targetY = -3.0f;
      } else {
        targetX = 8.0f;
        targetY = -3.0f;
      }
      break;
    case MOOD_BTTF:
      if (elapsed < 1850) {
        targetX = 0.0f;
        targetY = 0.0f;
      } else {
        targetX = sin(now / 180.0f) * 3.0f;
        targetY = -3.0f;
      }
      break;
    case MOOD_PICKED_UP: {
      unsigned long airMs = (now >= pickedUpStartTime) ? (now - pickedUpStartTime) : 0;
      bool settlingOnDesk = (deskRestSamples >= 4); // Appena appoggiato sul tavolo congela subito l'escalation!

      if (!settlingOnDesk) {
        if (pickupStage == 0 && airMs >= 2500UL) pickupStage = 1;
        else if (pickupStage == 1 && airMs >= 5000UL) pickupStage = 2;
      }

      if (pickupStage == 0) {
        // Fase 1 (0..2,5s): Sorpreso/spaesato, guarda in basso e intorno senza arrabbiarsi ancora!
        int lookStep = (airMs / 550) % 3;
        targetX = (lookStep == 0) ? -7.0f : ((lookStep == 1) ? 7.0f : 0.0f);
        targetY = 6.0f;
      } else if (pickupStage == 1) {
        // Fase 2 (2,5..5,0s): Inizia ad alterarsi e borbotta irritato!
        int dart = (now / 400) % 4;
        targetX = (dart == 0) ? -8.0f : ((dart == 2) ? 8.0f : 0.0f);
        targetY = 1.0f;
        if (!settlingOnDesk) {
          if (pickupRantStep == 0 && activeSound == SND_NONE) {
            pickupRantStep = 1;
            lastPickupRantTime = now;
            triggerSound(SND_VOICE_GRUMBLE, 760);
          } else if (pickupRantStep == 1 && airMs >= 3900UL && activeSound == SND_NONE) {
            pickupRantStep = 2;
            lastPickupRantTime = now;
            triggerSound(SND_HMM, 680);
          }
        }
      } else {
        // Fase 3 (>5,0s): Furibondo! Sguardo nervoso + raffica continua di litigi finché non torna giù!
        int dart = (now / 260) % 4;
        targetX = (dart == 0) ? -10.0f : ((dart == 2) ? 10.0f : 0.0f);
        targetY = ((now / 190) % 2 == 0) ? -3.0f : 2.0f;
        if (!settlingOnDesk) {
          if (pickupRantStep <= 2) {
            pickupRantStep = 3;
            lastPickupRantTime = now;
            petHappiness = max(5, petHappiness - 12);
            triggerSound(SND_ANGRY, 820);
          } else if (activeSound == SND_NONE && (now - lastPickupRantTime >= 220UL)) {
            lastPickupRantTime = now;
            static const SoundEffect rantSeq[6] = {
              SND_VOICE_BABBLE, SND_ANGRY, SND_VOICE_GRUMBLE,
              SND_VOICE_EXCITED, SND_ANGRY, SND_GLITCH
            };
            static const uint16_t rantDur[6] = {920, 780, 740, 680, 760, 440};
            uint8_t idx = (pickupRantStep - 3) % 6;
            pickupRantStep++;
            triggerSound(rantSeq[idx], rantDur[idx]);
          }
        }
      }
      break;
    }
    case MOOD_SLAM:
      // Scatta il BONK esattamente all'istante dell'impatto contro la cornice (85 ms)
      if (!slamBonkPlayed && elapsed >= 85) {
        slamBonkPlayed = true;
        triggerSound(SND_BONK, 380);
      }
      targetX = 0;
      targetY = 0;
      break;
    case MOOD_IDLE:
      if (now - lastIdleShiftTime >= nextIdleShiftInterval) {
        lastIdleShiftTime = now;
        nextIdleShiftInterval = random(950, 1900);
        int idleX[] = {-9, -5, 0, 0, 5, 9};
        int idleY[] = {-6, -3, 0, 0, 3, 6};
        targetX = idleX[random(6)];
        targetY = idleY[random(6)];
        // Micro-espressione curiosa: ogni tanto spalanca gli occhi un attimo come se sentisse un rumore!
        if (random(100) < 18) {
          targetEyeW = 40.0f;
          targetEyeH = 46.0f;
          targetY = -4.0f;
        } else {
          targetEyeW = 36.0f;
          targetEyeH = 42.0f;
        }
      }
      break;
    case MOOD_LOOK:
      if (elapsed > 1100 && elapsed < 1140 && random(100) < 50) {
        targetX = constrain(targetX + random(-5, 6), -13.0f, 13.0f);
        targetY = constrain(targetY + random(-4, 5), -9.0f, 9.0f);
      }
      break;
    case MOOD_MUSIC:
      targetX = sin(now / 180.0f) * 6.0f;
      targetY = -fabs(sin(now / 180.0f)) * 5.0f;
      break;
    case MOOD_GAMING:
      targetX = sin(now / 210.0f) * 8.0f;
      targetY = -4.0f;
      break;
    case MOOD_SHY:
      targetX = ((elapsed / 1400) % 2 == 0) ? 8.0f : -8.0f;
      targetY = 5.0f;
      break;
    case MOOD_BORED:
      targetX = sin(now / 950.0f) * 10.0f;
      targetY = 2.0f;
      break;
    case MOOD_SICK:
      if (elapsed >= 2200 && elapsed < 2240 && activeSound == SND_NONE) {
        triggerSound(SND_SNEEZE, 380);
        if (isSocialPeerReady()) macNetSend(MN_SNEEZE, peerNodeId, 0, 0);
      }
      break;
    case MOOD_SLEEPY:
      targetY = 5.0f + sin(now / 700.0f) * 2.0f;
      targetLidClose = 0.48f + sin(now / 900.0f) * 0.14f;
      break;
    case MOOD_ASLEEP:
      targetX = 0.0f;
      targetY = 4.0f + sin(now / 1100.0f) * 2.2f;
      break;
    case MOOD_PURR:
      targetX = sin(now / 260.0f) * 4.0f;
      targetY = -2.0f + cos(now / 180.0f) * 2.0f;
      break;
    case MOOD_CUDDLE: {
      // Si strofina morbidamente nella direzione della carezza (dondolio fluido senza strappi!)
      float biasX = (float)dualSwipeDir * 4.0f;
      targetX = biasX + sin(now / 520.0f) * (2.2f + cuddleLevel * 0.5f);
      targetY = 0.0f;
      break;
    }
    case MOOD_OVERJOYED:
      targetY = sin(now / 140.0f) * 3.0f;
      break;
    case MOOD_LASER_EYES:
      targetX = sin(now / 120.0f) * 6.0f;
      targetY = -2.0f;
      break;
    case MOOD_SUSPICIOUS:
      if (elapsed < 1350)      targetX = 12;
      else if (elapsed < 2700) targetX = -12;
      else                     targetX = 0;
      break;
    case MOOD_EYEROLL: {
      float t = min(1.0f, elapsed / 1800.0f) * PI;
      targetX = -cos(t) * 10.0f;
      targetY = -sin(t) * 8.0f;
      break;
    }
    case MOOD_FLY: {
      if (!flyPassedAway) {
        flyAngle += 0.10f;
        flyX = 64.0f + sin(flyAngle) * 48.0f;
        flyY = 32.0f + sin(flyAngle * 2.1f) * 20.0f;
        targetX = (flyX - 64.0f) * 0.28f;
        targetY = (flyY - 32.0f) * 0.28f;
        if (isSocialPeerReady() && elapsed > 2600) {
          int8_t mySide = getEffectiveSide();
          if ((mySide == 1 && flyX > 108.0f) || (mySide == 2 && flyX < 20.0f)) {
            flyPassedAway = true;
            macNetSend(MN_FLY_PASS, peerNodeId, (int16_t)(flyY * 10.0f), 0);
          }
        }
      } else {
        targetX = (getEffectiveSide() == 1) ? 14.0f : -14.0f;
        targetY = 0.0f;
      }
      break;
    }
    case MOOD_SNEEZE:
      if (elapsed >= 1950 && elapsed < 1990 && activeSound == SND_NONE) {
        triggerSound(SND_SNEEZE, 420);
        if (isSocialPeerReady()) macNetSend(MN_SNEEZE, peerNodeId, 0, 0);
      }
      if (elapsed < 1950) {
        float p = elapsed / 1950.0f;
        targetY = -6.0f * p;
        targetLidClose = 0.75f * p;
      } else if (elapsed < 2475) {
        targetY = 4.0f;
        targetLidClose = 1.0f;
      } else {
        targetY = 0.0f;
        targetLidClose = 0.2f;
      }
      break;
    case MOOD_CYCLOPS:
      if (elapsed < 1350)      targetX = -10;
      else if (elapsed < 2850) targetX = 10;
      else                     targetX = 0;
      break;
    case MOOD_PINGPONG: {
      bool hasPeer = isSocialPeerReady();
      int8_t mySide = getEffectiveSide();
      if (pongMatchStartMs > 0 && (now - pongMatchStartMs >= PONG_2X_MAX_MS)) {
        // Fine tempo (28s): vince chi ha fatto più punti!
        finishPongMatch(now, hasPeer ? (pongMyScore > pongPeerScore) : true,
                        hasPeer ? (pongMyScore == pongPeerScore) : false);
        break;
      }
      // Breve pausa celebrazione punto (900ms) prima del prossimo servizio
      if (pongPointBannerUntil > 0 && (long)(now - pongPointBannerUntil) < 0) {
        targetX = 0.0f;
        targetY = pongLastPointMine ? -4.0f : 5.0f;
        break;
      }
      if (pongPointBannerUntil > 0) pongPointBannerUntil = 0;

      if (ballIsHere) {
        // Inseguimento racchetta con inerzia realistica: può sbagliare sui tiri veloci/angolati!
        float padTarget = constrain(ballY, 22.0f, 54.0f);
        if (pongSmashQueued) {
          pongPadY = padTarget; // Tap sul tetto = SMASH perfetto garantito!
        } else {
          float maxStep = max(1.30f, 2.55f - (float)pongRally * 0.16f) * frameDtScale;
          float diff = padTarget - pongPadY;
          if (diff > maxStep) diff = maxStep;
          else if (diff < -maxStep) diff = -maxStep;
          pongPadY = constrain(pongPadY + diff, 22.0f, 54.0f);
        }

        ballX += ballVX * frameDtScale;
        ballY += ballVY * frameDtScale;
        unsigned long remMatch = (pongMatchStartMs > 0 && (now - pongMatchStartMs < PONG_2X_MAX_MS))
                                   ? (PONG_2X_MAX_MS - (now - pongMatchStartMs)) : 0;
        if (ballX <= 11) {
          if (hasPeer && mySide == 2 && ballVX < 0 && remMatch > 600) {
            // La pallina esce a SINISTRA verso lo schermo dell'amico!
            macNetSend(MN_BALL_PASS, peerNodeId, (int16_t)(ballY * 10.0f), (int16_t)(ballVY * 10.0f));
            ballIsHere = false;
            ballAwaySince = now;
            unsigned long wantDur = elapsed + min<unsigned long>(4500UL, remMatch + 250UL);
            if (stateDuration < wantDur) stateDuration = wantDur;
          } else if (hasPeer && mySide == 1 && !pongSmashQueued && fabs(ballY - pongPadY) > 10.5f) {
            // MANCATA sul lato Sinistro -> PUNTO ALL'AMICO!
            pongPeerScore++;
            pongRally = 0;
            pongLastPointMine = false;
            pongPointBannerUntil = now + 950UL;
            macNetSend(MN_PONG_POINT, peerNodeId, (int16_t)pongPeerScore, (int16_t)pongMyScore);
            triggerSound(SND_BONK, 220);
            if (pongPeerScore >= 3) {
              finishPongMatch(now, false, false);
              break;
            }
            ballX = 64.0f; ballY = (float)random(24, 52);
            ballVX = 3.4f; ballVY = (random(2) == 0) ? 2.0f : -2.0f;
          } else {
            // RIBATTUTA!
            ballX = 11.0f;
            pongRally++;
            float spd = pongSmashQueued ? 5.3f : min(5.4f, 3.3f + (float)pongRally * 0.28f);
            ballVX = spd;
            ballVY = constrain(ballVY + (ballY - pongPadY) * 0.14f + (float)random(-7, 8) * 0.10f, -3.2f, 3.2f);
            if (fabs(ballVY) < 1.2f) ballVY = (ballVY >= 0) ? 1.5f : -1.5f;
            pongSmashQueued = false;
            triggerSound(SND_PING, 65);
          }
        } else if (ballX >= 117) {
          if (hasPeer && mySide == 1 && ballVX > 0 && remMatch > 600) {
            // La pallina esce a DESTRA verso lo schermo dell'amico!
            macNetSend(MN_BALL_PASS, peerNodeId, (int16_t)(ballY * 10.0f), (int16_t)(ballVY * 10.0f));
            ballIsHere = false;
            ballAwaySince = now;
            unsigned long wantDur = elapsed + min<unsigned long>(4500UL, remMatch + 250UL);
            if (stateDuration < wantDur) stateDuration = wantDur;
          } else if (hasPeer && mySide == 2 && !pongSmashQueued && fabs(ballY - pongPadY) > 10.5f) {
            // MANCATA sul lato Destro -> PUNTO ALL'AMICO!
            pongPeerScore++;
            pongRally = 0;
            pongLastPointMine = false;
            pongPointBannerUntil = now + 950UL;
            macNetSend(MN_PONG_POINT, peerNodeId, (int16_t)pongPeerScore, (int16_t)pongMyScore);
            triggerSound(SND_BONK, 220);
            if (pongPeerScore >= 3) {
              finishPongMatch(now, false, false);
              break;
            }
            ballX = 64.0f; ballY = (float)random(24, 52);
            ballVX = -3.4f; ballVY = (random(2) == 0) ? 2.0f : -2.0f;
          } else {
            // RIBATTUTA!
            ballX = 117.0f;
            pongRally++;
            float spd = pongSmashQueued ? 5.3f : min(5.4f, 3.3f + (float)pongRally * 0.28f);
            ballVX = -spd;
            ballVY = constrain(ballVY + (ballY - pongPadY) * 0.14f + (float)random(-7, 8) * 0.10f, -3.2f, 3.2f);
            if (fabs(ballVY) < 1.2f) ballVY = (ballVY >= 0) ? 1.5f : -1.5f;
            pongSmashQueued = false;
            triggerSound(SND_PONG, 65);
          }
        }
        if (ballY <= 19) {
          ballY = 19;
          ballVY = fabs(ballVY);
        } else if (ballY >= 59) {
          ballY = 59;
          ballVY = -fabs(ballVY);
        }
        targetX = (ballX - 64.0f) * 0.22f;
        targetY = (ballY - 38.0f) * 0.18f;
      } else {
        // In attesa che l'amico ribatta la pallina: gli occhi fissano il bordo verso l'amico!
        targetX = (mySide == 1) ? 14.0f : -14.0f;
        targetY = 0.0f;
        if (now - ballAwaySince > 3500UL) {
          // Fallback: se l'amico non rimanda entro 3,5s la pallina rientra da sola
          ballIsHere = true;
          ballX = (mySide == 1) ? 114.0f : 14.0f;
          ballVX = (mySide == 1) ? -3.4f : 3.4f;
        }
      }
      break;
    }
    case MOOD_HOLIDAY:
      for (int i = 0; i < 12; i++) {
        weatherDropY[i] += 0.75f;
        weatherDropX[i] += sin((now / 280.0f) + i) * 0.45f;
        if (weatherDropY[i] > 63) {
          weatherDropY[i] = 0;
          weatherDropX[i] = random(4, 124);
        }
      }
      break;
    case MOOD_COOL:
      if (glassesY < 22.0f) glassesY += (23.0f - glassesY) * 0.13f;
      break;
    case MOOD_YAWN:
      if (elapsed < 2700) {
        float p = elapsed / 2700.0f;
        targetLidClose = 0.65f * p;
        targetY = -3.0f * p;
      } else {
        targetLidClose = 0.25f;
        targetY = 2.0f;
      }
      break;
    case MOOD_BOULDER:
      if (elapsed < 1950) {
        targetX = -12 + (elapsed / 1950.0f) * 24.0f;
        targetY = -6;
        targetLidClose = 0.0f;
      } else if (elapsed < 3000) {
        targetY = 12;
        targetLidClose = 0.85f;
      } else {
        targetX = 0; targetY = 0; targetLidClose = 0.0f;
      }
      break;
    case MOOD_JAWS: {
      float sharkProgress = min(1.0f, elapsed / 3900.0f);
      targetX = -12.0f + sharkProgress * 24.0f;
      targetY = 4.0f;
      if (elapsed > 3900 && elapsed < 4350) targetY = -6.0f;
      break;
    }
    case MOOD_CRACKED:
      if (elapsed >= 900 && elapsed < 930 && activeSound == SND_NONE) triggerSound(SND_GLASS_CRACK, 650);
      if (elapsed > 900) {
        targetX = (elapsed % 1400 < 700) ? 4 : -4;
        targetY = -2;
      }
      break;
    case MOOD_BOMB:
      if (elapsed >= 2350 && elapsed < 2380 && activeSound == SND_NONE) triggerSound(SND_BOMB_EXPLODE, 850);
      break;
    case MOOD_STRANGER: {
      int activeBulb = (elapsed / 360) % 7;
      targetX = -12.0f + activeBulb * 4.0f;
      targetY = -8.0f;
      for (int i = 0; i < 10; i++) {
        sporeY[i] -= 0.42f;
        sporeX[i] += sin((now / 260.0f) + i) * 0.4f;
        if (sporeY[i] < 18) { sporeY[i] = 63; sporeX[i] = random(4, 124); }
      }
      break;
    }
    case MOOD_WEATHER: {
      float speedY = (weatherCode >= 600 && weatherCode < 700) ? 0.45f : 1.75f;
      float driftX = (weatherCode >= 600 && weatherCode < 700) ? 0.0f : -0.45f;
      for (int i = 0; i < 9; i++) {
        weatherDropY[i] += speedY;
        weatherDropX[i] += driftX;
        if (weatherCode >= 600 && weatherCode < 700) {
          weatherDropX[i] += sin((now / 280.0f) + i) * 0.35f;
        }
        if (weatherDropY[i] > 50.0f || weatherDropX[i] < 6.0f) {
          weatherDropY[i] = 27.0f + random(0, 5);
          weatherDropX[i] = 9.0f + (i * 3.8f);
        }
      }
      break;
    }
    case MOOD_WEATHER_REACT: {
      if (weatherCode == 800 && isWeatherDaytime()) {
        if (weatherVariant == 0) {
          if (elapsed < 1200) {
            targetLidClose = 0.55f;
            targetX = 8; targetY = -5;
          } else {
            targetLidClose = 0.0f;
            targetX = 0; targetY = 0;
            if (glassesY < 24.0f) glassesY += (25.0f - glassesY) * 0.16f;
          }
        } else {
          targetLidClose = 0.38f;
          targetX = -5; targetY = 4;
        }
      } else if (weatherCode == 800 && !isWeatherDaytime()) {
        if (weatherVariant == 0) {
          targetX = 7; targetY = -4;
          targetLidClose = (elapsed > 2800) ? 0.45f : 0.1f;
        } else {
          float p = (elapsed % 2600) / 2600.0f;
          targetX = 12.0f - p * 24.0f;
          targetY = -6.0f;
        }
      } else if (weatherCode >= 300 && weatherCode < 600) {
        if (weatherVariant == 0) {
          targetY = 6;
          targetX = (int)(sin(now / 500.0f) * 4.0f);
        } else {
          targetX = (int)(sin(now / 320.0f) * 12.0f);
          targetY = -3;
        }
        for (int i = 0; i < 12; i++) {
          weatherDropY[i] += 2.3f;
          weatherDropX[i] -= 0.5f;
          if (weatherVariant == 0) {
            float dx = weatherDropX[i] - 64.0f;
            float dy = weatherDropY[i] - 22.0f;
            if (dy < 0 && (dx * dx + dy * dy) < (42.0f * 42.0f)) {
              weatherDropY[i] = 0;
              weatherDropX[i] = random(15, 118);
            }
          }
          if (weatherDropY[i] > 63 || weatherDropX[i] < 2) {
            weatherDropY[i] = 0;
            weatherDropX[i] = random(10, 125);
          }
        }
      } else if (weatherCode >= 200 && weatherCode < 300) {
        targetY = -4;
        targetX = ((now / 900) % 2 == 0) ? -6 : 6;
        for (int i = 0; i < 12; i++) {
          weatherDropY[i] += 2.8f;
          weatherDropX[i] -= 0.7f;
          if (weatherDropY[i] > 63 || weatherDropX[i] < 2) {
            weatherDropY[i] = 0;
            weatherDropX[i] = random(10, 125);
          }
        }
      } else if (weatherCode >= 600 && weatherCode < 700) {
        targetX = (int)(sin(now / 600.0f) * 6.0f);
        targetY = 2;
        for (int i = 0; i < 12; i++) {
          weatherDropY[i] += 0.65f;
          weatherDropX[i] += sin((now / 260.0f) + i) * 0.45f;
          if (weatherDropY[i] > 63) {
            weatherDropY[i] = 0;
            weatherDropX[i] = random(4, 124);
          }
        }
      } else {
        targetLidClose = (weatherCode >= 700 && weatherCode < 800) ? 0.55f : 0.15f;
        targetX = (int)(sin(now / 700.0f) * 8.0f);
      }
      break;
    }
    case MOOD_EIGHTBALL:
      // Allo scoccare di 1,65s emerge il triangolo con suono magico!
      if (elapsed >= 1650 && elapsed < 1700 && activeSound == SND_NONE) {
        triggerSound(SND_MAGIC, 950);
      }
      break;
    case MOOD_ARCADE_GAME: {
      if (arcGameOver) {
        if (now - arcGameOverMs > 5500UL) {
          forceMood(MOOD_HAPPY);
        }
        break;
      }
      float dtS = frameDtScale;
      // Gravità e salto fluido del mini-Mac (pavimento a y=46 -> piedi a y=58)
      arcMacVy += 0.29f * dtS;
      arcMacY += arcMacVy * dtS;
      if (arcMacY >= 46.0f) {
        arcMacY = 46.0f;
        arcMacVy = 0.0f;
        arcJumpsLeft = 2;
      } else if (arcMacY < 13.0f) {
        arcMacY = 13.0f;
        if (arcMacVy < 0.0f) arcMacVy = 0.0f;
      }
      bool dashing = ((long)(arcDashUntil - now) > 0);
      float curSpd = (arcSpeed + (dashing ? 1.05f : 0.0f)) * dtS;
      for (int i = 0; i < 2; i++) {
        arcObsX[i] -= curSpd;
        if (!arcObsScored[i] && arcObsX[i] < 14.0f) {
          arcObsScored[i] = true;
          arcScore++;
          arcSpeed = min(3.4f, 1.75f + (float)arcScore * 0.055f);
          if (arcScore % 5 == 0) triggerSound(SND_HAPPY_TRILL, 360);
        }
        if (arcObsX[i] < -14.0f) {
          float otherX = arcObsX[1 - i];
          arcObsX[i] = max(132.0f, otherX + 66.0f + (float)random(0, 34));
          arcObsType[i] = (uint8_t)random(0, 3); // 0=Floppy, 1=Bomba, 2=Nuvola aria
          arcObsScored[i] = false;
        }
        // Controllo collisione (Dash con tasto B dona invulnerabilità breve!)
        if (!dashing) {
          float ox = arcObsX[i];
          float oy = (arcObsType[i] == 2) ? 26.0f : 48.0f;
          float oh = (arcObsType[i] == 2) ? 9.0f  : 10.0f;
          if (ox < 27.0f && (ox + 9.0f) > 17.0f && (arcMacY + 11.0f) > oy && arcMacY < (oy + oh)) {
            arcGameOver = true;
            arcGameOverMs = now;
            if (arcScore > arcadeHighScore) {
              arcadeHighScore = arcScore;
              savePetStatsNow();
            }
            addPetXp(min<uint16_t>(40, 4 + arcScore * 2), false);
            petHappiness = min(100, petHappiness + 8);
            triggerSound(SND_BONK, 420);
            break;
          }
        }
      }
      stateStartTime = now;
      break;
    }
    case MOOD_SIMON: {
      if (!apdsConnected) break;
      static const float SIMON_NOTES[5] = {523.25f, 659.25f, 783.99f, 880.00f, 1046.50f}; // Do5, Mi5, Sol5, La5, Do6
      unsigned long pEl = now - simonPhaseMs;
      if (simonPhase == 0) {
        // Fase MOSTRA SEQUENZA: 900 ms per colore (650 ms acceso + 250 ms pausa)
        uint8_t showIdx = (uint8_t)(pEl / 920UL);
        static int8_t lastShownStep = -1;
        if (pEl < 60UL) lastShownStep = -1;
        if (showIdx < simonLen) {
          if ((int8_t)showIdx != lastShownStep) {
            lastShownStep = (int8_t)showIdx;
            simonExpectedCol = (int8_t)simonSeq[showIdx];
            playWebSynthNote(SIMON_NOTES[simonSeq[showIdx]], 420);
          }
        } else {
          lastShownStep = -1;
          simonPhase = 1; // Tocca al giocatore mostrare i colori!
          simonStep = 0;
          simonGotCol = -1;
          simonExpectedCol = (int8_t)simonSeq[0];
          simonPhaseMs = now;
          apdsResetInspectReq = true;
        }
      } else if (simonPhase == 1) {
        // Fase ASCOLTA: guarda la porta floppy in attesa del colore (0..4, Mano ignorata!)
        if (simonGotCol >= 0) {
          if (simonGotCol == (int8_t)simonSeq[simonStep]) {
            playWebSynthNote(SIMON_NOTES[simonGotCol], 360);
            simonPhase = 2; // Attende allontanamento card prima del passo successivo!
            simonPhaseMs = now;
            simonGotCol = -1;
          } else {
            // Colore sbagliato -> GAME OVER!
            simonPhase = 4;
            simonPhaseMs = now;
            uint16_t score = (simonLen > 1) ? (simonLen - 1) : 0;
            if (score > simonHighScore) {
              simonHighScore = score;
              savePetStatsNow();
            }
            addPetXp(5 + score * 5, false);
            triggerSound(SND_SAD_MAC, 950);
          }
        } else if (pEl > 11000UL) {
          // Timeout 11 secondi senza mostrare un colore -> fine partita
          simonPhase = 4;
          simonPhaseMs = now;
          uint16_t score = (simonLen > 1) ? (simonLen - 1) : 0;
          if (score > simonHighScore) {
            simonHighScore = score;
            savePetStatsNow();
          }
          triggerSound(SND_SAD_MAC, 850);
        }
      } else if (simonPhase == 2) {
        // Attende che tu tolga la card (o 1,4s) prima di leggere il colore successivo!
        if ((apdsProx < apdsBaseProx + 25 && pEl >= 420UL) || pEl >= 1450UL) {
          simonStep++;
          apdsResetInspectReq = true;
          if (simonStep >= simonLen) {
            // Round completato!
            if (simonLen > simonHighScore) {
              simonHighScore = simonLen;
              savePetStatsNow();
            }
            addPetXp(10, false);
            petHappiness = min(100, petHappiness + 6);
            simonPhase = 3;
            simonPhaseMs = now;
            triggerSound(SND_HAPPY_TRILL, 600);
          } else {
            simonExpectedCol = (int8_t)simonSeq[simonStep];
            simonGotCol = -1;
            simonPhase = 1;
            simonPhaseMs = now;
          }
        }
      } else if (simonPhase == 3) {
        // Breve festa "BRAVO!" poi aggiunge un nuovo colore alla sequenza!
        if (pEl >= 1200UL) {
          if (simonLen < 12) {
            simonSeq[simonLen] = (uint8_t)(esp_random() % 5);
            simonLen++;
          }
          simonStep = 0;
          simonPhase = 0;
          simonPhaseMs = now;
        }
      } else if (simonPhase == 4) {
        if (pEl >= 3200UL) {
          forceMood(MOOD_IDLE);
        }
      }
      stateStartTime = now;
      break;
    }
    case MOOD_SCREENSAVER: {
      float dtS = frameDtScale;
      if (saverVariant == 0) {
        // Flying Toasters: planano in diagonale dall'alto-destra al basso-sinistra!
        for (int i = 0; i < 4; i++) {
          toastX[i] -= (1.15f + (i % 2) * 0.35f) * dtS;
          toastY[i] += (0.52f + (i % 2) * 0.16f) * dtS;
          if (toastX[i] < -20.0f || toastY[i] > 68.0f) {
            toastX[i] = 118.0f + random(0, 32);
            toastY[i] = 8.0f + random(0, 22);
          }
        }
      } else {
        // Starfield 3D Warp!
        for (int i = 0; i < 20; i++) {
          starZ[i] -= 1.25f * dtS;
          if (starZ[i] <= 2.0f) {
            starX[i] = (float)random(-60, 61);
            starY[i] = (float)random(-26, 27);
            starZ[i] = 48.0f;
          }
        }
      }
      break;
    }
    case MOOD_TUG_OF_WAR: {
      if (!tugFinished) {
        // AI autonoma: i 2 Mac tirano da soli a strattoni casuali se nessuno tocca il tetto!
        if (tugNextAiPullMs == 0) tugNextAiPullMs = now + random(600, 1200);
        if ((long)(now - tugNextAiPullMs) >= 0) {
          tugNextAiPullMs = now + random(520, 1180);
          handleTugPullLocal(now);
          if (tugFinished) break;
        }
      }
      if (!tugFinished && (now - tugStartMs >= 13500UL)) {
        // Fine tempo (13,5s): vince chi ha tirato di più dalla sua parte!
        tugFinished = true;
        int8_t mySide = getEffectiveSide();
        bool iWin = (mySide == 1) ? (tugPos <= 0) : (tugPos >= 0);
        if (iWin) {
          petHappiness = min(100, petHappiness + 10);
          addPetXp(15, false);
          forceMood(MOOD_OVERJOYED);
        } else {
          forceMood(MOOD_DIZZY);
        }
      }
      break;
    }
    case MOOD_SPACE_MAC: {
      if (spcGameOver) {
        if (now - spcGameOverMs > 5500UL) forceMood(MOOD_HAPPY);
        break;
      }
      float dtS = frameDtScale;
      float tAbs = fabs(gameTiltRoll);
      float spcGyroSteer = (gameTiltRoll * 3.1f) + (gameTiltRoll * tAbs * 2.8f);
      float steer = (gameTouchSteer != 0) ? ((float)gameTouchSteer * 2.2f) : spcGyroSteer;
      spcShipX = constrain(spcShipX + steer * dtS, 10.0f, 118.0f);
      // Auto-fuoco laser rapido ogni 360 ms
      if (spcBulY < 10.0f && (now - spcLastShotMs >= 360UL)) {
        spcBulX = spcShipX;
        spcBulY = 53.0f;
        spcLastShotMs = now;
        triggerSound(SND_PING, 45);
      }
      if (spcBulY >= 10.0f) {
        spcBulY -= 3.1f * dtS;
        if (spcBulY < 16.0f) spcBulY = -10.0f;
      }
      // Movimento formazione alieni (2 righe x 5 colonne)
      int aliveCnt = 0;
      float minAX = 128.0f, maxAX = 0.0f, maxAY = 0.0f;
      for (int i = 0; i < 10; i++) {
        if (!spcAliens[i]) continue;
        aliveCnt++;
        int c = i % 5, r = i / 5;
        float ax = spcAlienX + c * 18.0f;
        float ay = spcAlienY + r * 10.0f;
        if (ax < minAX) minAX = ax;
        if (ax + 10.0f > maxAX) maxAX = ax + 10.0f;
        if (ay + 6.0f > maxAY) maxAY = ay + 6.0f;
        // Collisione laser giocatore -> alieno
        if (spcBulY >= 16.0f && spcBulX >= ax - 2.0f && spcBulX <= ax + 11.0f &&
            spcBulY >= ay - 2.0f && spcBulY <= ay + 8.0f) {
          spcAliens[i] = false;
          spcBulY = -10.0f;
          spcScore += 10;
          addPetXp(1, false);
          if (spcScore > spaceHighScore) { spaceHighScore = spcScore; savePetStatsNow(); }
          triggerSound(SND_PONG, 70);
          aliveCnt--;
        }
      }
      if (aliveCnt <= 0) {
        // Ondata completata!
        spcWave++;
        spcScore += 25;
        addPetXp(10, false);
        if (spcScore > spaceHighScore) { spaceHighScore = spcScore; savePetStatsNow(); }
        for (int i = 0; i < 10; i++) spcAliens[i] = true;
        spcAlienX = 14.0f;
        spcAlienY = 18.0f;
        spcAlienVx = 0.40f + min(0.85f, (float)(spcWave - 1) * 0.11f);
        triggerSound(SND_HAPPY_TRILL, 520);
      } else {
        spcAlienX += spcAlienVx * dtS;
        if ((spcAlienVx > 0 && maxAX >= 123.0f) || (spcAlienVx < 0 && minAX <= 5.0f)) {
          spcAlienVx = -spcAlienVx;
          spcAlienY += 3.0f;
        }
        // Fuoco alieno occasionale
        if (spcEnBulY > 64.0f && random(100) < (2 + spcWave)) {
          int pick = random(10);
          for (int k = 0; k < 10; k++) {
            int idx = (pick + k) % 10;
            if (spcAliens[idx]) {
              spcEnBulX = spcAlienX + (idx % 5) * 18.0f + 5.0f;
              spcEnBulY = spcAlienY + (idx / 5) * 10.0f + 6.0f;
              break;
            }
          }
        }
        if (spcEnBulY <= 64.0f) {
          spcEnBulY += (1.15f + min(0.75f, spcWave * 0.09f)) * dtS;
          if (spcEnBulY >= 54.0f && spcEnBulY <= 61.0f && fabs(spcEnBulX - spcShipX) < 8.5f) {
            spcEnBulY = 80.0f;
            spcHitFlashUntil = now + 260UL;
            if (spcLives > 1) {
              spcLives--;
              triggerSound(SND_BONK, 220);
            } else {
              spcLives = 0;
              spcGameOver = true;
              spcGameOverMs = now;
              savePetStatsNow();
              triggerSound(SND_SAD_MAC, 850);
            }
          }
        }
        if (maxAY >= 52.0f) {
          spcGameOver = true;
          spcGameOverMs = now;
          savePetStatsNow();
          triggerSound(SND_SAD_MAC, 850);
        }
      }
      stateStartTime = now;
      break;
    }
    case MOOD_BREAKOUT: {
      if (brkGameOver) {
        if (now - brkGameOverMs > 5500UL) forceMood(MOOD_HAPPY);
        break;
      }
      float dtS = frameDtScale;
      float tAbs = fabs(gameTiltRoll);
      // Curva progressiva solo per Breakout: preciso a piccole inclinazioni, scatto rapido fino a 7,2 px/frame se inclini di più!
      float brkGyroSteer = (gameTiltRoll * 2.8f) + (gameTiltRoll * tAbs * 4.4f);
      float steer = (gameTouchSteer != 0) ? ((float)gameTouchSteer * 2.8f) : brkGyroSteer;
      brkPadX = constrain(brkPadX + steer * dtS, 14.0f, 114.0f);

      brkBallX += brkBallVx * dtS;
      brkBallY += brkBallVy * dtS;
      // Rimbalzo pareti sinistra/destra/soffitto
      if (brkBallX <= 4.0f) { brkBallX = 4.0f; brkBallVx = fabs(brkBallVx); triggerSound(SND_PING, 35); }
      else if (brkBallX >= 123.0f) { brkBallX = 123.0f; brkBallVx = -fabs(brkBallVx); triggerSound(SND_PING, 35); }
      if (brkBallY <= 17.0f) { brkBallY = 17.0f; brkBallVy = fabs(brkBallVy); triggerSound(SND_PING, 35); }

      // Rimbalzo racchetta (y=58, larghezza 24px -> +-12)
      if (brkBallVy > 0.0f && brkBallY >= 56.0f && brkBallY <= 60.0f && fabs(brkBallX - brkPadX) <= 13.5f) {
        brkBallY = 55.5f;
        float rel = (brkBallX - brkPadX) / 12.0f;
        float spd = min(2.15f, 1.38f + (brkLevel - 1) * 0.14f);
        brkBallVx = constrain(rel * 1.75f, -1.85f, 1.85f);
        if (fabs(brkBallVx) < 0.35f) brkBallVx = (rel >= 0.0f) ? 0.45f : -0.45f;
        brkBallVy = -spd;
        triggerSound(SND_PONG, 55);
      }

      // Collisione mattoncini (3 righe x 8 colonne, x=4+c*15 w=13, y=18+r*5 h=3)
      bool hitAny = false;
      int bricksLeft = 0;
      for (int r = 0; r < 3; r++) {
        for (int c = 0; c < 8; c++) {
          if (!(brkBricks[r] & (1 << c))) continue;
          bricksLeft++;
          float bx = 4.0f + c * 15.0f;
          float by = 18.0f + r * 5.0f;
          if (!hitAny && brkBallX >= bx - 2.0f && brkBallX <= bx + 14.0f &&
              brkBallY >= by - 2.0f && brkBallY <= by + 4.5f) {
            brkBricks[r] &= ~(1 << c);
            brkBallVy = -brkBallVy;
            brkScore++;
            addPetXp(1, false);
            if (brkScore > breakoutHighScore) { breakoutHighScore = brkScore; savePetStatsNow(); }
            triggerSound(SND_PING, 55);
            hitAny = true;
            bricksLeft--;
          }
        }
      }
      if (bricksLeft == 0) {
        brkLevel++;
        brkBricks[0] = 0xFF; brkBricks[1] = 0xFF; brkBricks[2] = 0xFF;
        brkBallX = brkPadX; brkBallY = 48.0f;
        brkBallVy = -min(2.05f, 1.38f + (brkLevel - 1) * 0.14f);
        addPetXp(15, false);
        triggerSound(SND_HAPPY_TRILL, 520);
      }
      // Pallina persa in fondo
      if (brkBallY > 63.5f) {
        if (brkLives > 1) {
          brkLives--;
          brkBallX = brkPadX; brkBallY = 48.0f;
          brkBallVx = (esp_random() % 2 == 0) ? 1.15f : -1.15f;
          brkBallVy = -1.30f;
          triggerSound(SND_BONK, 220);
        } else {
          brkLives = 0;
          brkGameOver = true;
          brkGameOverMs = now;
          savePetStatsNow();
          triggerSound(SND_SAD_MAC, 850);
        }
      }
      stateStartTime = now;
      break;
    }
    case MOOD_CATCH_GAME: {
      if (catGameOver) {
        if (now - catGameOverMs > 5500UL) forceMood(MOOD_HAPPY);
        break;
      }
      float dtS = frameDtScale;
      float tAbs = fabs(gameTiltRoll);
      float catGyroSteer = (gameTiltRoll * 3.5f) + (gameTiltRoll * tAbs * 3.2f);
      float steer = (gameTouchSteer != 0) ? ((float)gameTouchSteer * 2.8f) : catGyroSteer;
      catX = constrain(catX + steer * dtS, 14.0f, 114.0f);

      float spdBoost = min(0.90f, (float)catScore * 0.015f);
      for (int i = 0; i < 3; i++) {
        catItemY[i] += (catItemVy[i] + spdBoost) * dtS;
        // Presa dal cestino (y=54..61, +-12 px)
        if (catItemY[i] >= 51.0f && catItemY[i] <= 61.0f && fabs(catItemX[i] - catX) <= 13.0f) {
          if (catItemType[i] == 2) {
            // Bomba presa! (-1 vita e -4 XP!)
            catHitFlashUntil = now + 260UL;
            losePetXp(4);
            if (catLives > 1) {
              catLives--;
              triggerSound(SND_BOMB_EXPLODE, 360);
            } else {
              catLives = 0;
              catGameOver = true;
              catGameOverMs = now;
              savePetStatsNow();
              triggerSound(SND_SAD_MAC, 850);
            }
          } else if (catItemType[i] == 1) {
            // Cuore bonus (+3 pt, +3 XP!)
            catScore += 3;
            addPetXp(3, false);
            if (catScore > catchHighScore) { catchHighScore = catScore; savePetStatsNow(); }
            triggerSound(SND_HAPPY_TRILL, 360);
          } else {
            // Floppy (+1 pt, +1 XP!)
            catScore++;
            addPetXp(1, false);
            if (catScore > catchHighScore) { catchHighScore = catScore; savePetStatsNow(); }
            triggerSound(SND_PING, 65);
          }
          // Respawn oggetto in alto
          catItemX[i] = (float)random(12, 116);
          catItemY[i] = 16.0f - (float)random(6, 20);
          catItemVy[i] = 0.58f + (float)random(0, 28) * 0.01f;
          int roll = random(100);
          catItemType[i] = (roll < 30) ? 2 : ((roll < 45) ? 1 : 0);
        } else if (catItemY[i] > 64.0f) {
          // Oggetto sceso oltre il fondo
          catItemX[i] = (float)random(12, 116);
          catItemY[i] = 16.0f - (float)random(4, 16);
          catItemVy[i] = 0.58f + (float)random(0, 28) * 0.01f;
          int roll = random(100);
          catItemType[i] = (roll < 30) ? 2 : ((roll < 45) ? 1 : 0);
        }
      }
      stateStartTime = now;
      break;
    }
    default: break;
  }
}

// --- Helper Grafici ---
void drawMiniWeatherIcon(int cx, int cy, int code, unsigned long now) {
  if (code == 800) {
    display.fillCircle(cx, cy, 3, SSD1306_WHITE);
    display.drawFastHLine(cx - 6, cy, 2, SSD1306_WHITE);
    display.drawFastHLine(cx + 5, cy, 2, SSD1306_WHITE);
    display.drawFastVLine(cx, cy - 6, 2, SSD1306_WHITE);
    display.drawFastVLine(cx, cy + 5, 2, SSD1306_WHITE);
    if ((now / 360) % 2 == 0) {
      display.drawPixel(cx - 4, cy - 4, SSD1306_WHITE);
      display.drawPixel(cx + 4, cy - 4, SSD1306_WHITE);
      display.drawPixel(cx - 4, cy + 4, SSD1306_WHITE);
      display.drawPixel(cx + 4, cy + 4, SSD1306_WHITE);
    }
  } else if (code == 801 || code == 802) {
    display.fillCircle(cx + 4, cy - 3, 2, SSD1306_WHITE);
    display.fillCircle(cx - 3, cy + 1, 3, SSD1306_WHITE);
    display.fillCircle(cx + 1, cy, 3, SSD1306_WHITE);
    display.fillRect(cx - 3, cy + 1, 7, 4, SSD1306_WHITE);
  } else if (code >= 700 && code < 800) {
    display.drawFastHLine(cx - 6, cy - 3, 12, SSD1306_WHITE);
    display.drawFastHLine(cx - 4, cy,     10, SSD1306_WHITE);
    display.drawFastHLine(cx - 6, cy + 3, 11, SSD1306_WHITE);
  } else if (code >= 200 && code < 300) {
    display.fillCircle(cx - 3, cy - 2, 3, SSD1306_WHITE);
    display.fillCircle(cx + 2, cy - 2, 3, SSD1306_WHITE);
    display.fillRect(cx - 3, cy - 2, 6, 4, SSD1306_WHITE);
    if ((now / 240) % 2 == 0) {
      display.drawLine(cx + 1, cy + 2, cx - 2, cy + 5, SSD1306_WHITE);
      display.drawFastHLine(cx - 2, cy + 5, 4, SSD1306_WHITE);
      display.drawLine(cx + 1, cy + 5, cx - 1, cy + 8, SSD1306_WHITE);
    }
  } else if (code >= 300 && code < 600) {
    display.fillCircle(cx - 3, cy - 2, 3, SSD1306_WHITE);
    display.fillCircle(cx + 2, cy - 2, 3, SSD1306_WHITE);
    display.fillRect(cx - 3, cy - 2, 6, 4, SSD1306_WHITE);
    int dropOff = (int)((now / 150) % 3);
    display.drawLine(cx - 4, cy + 3 + dropOff, cx - 5, cy + 5 + dropOff, SSD1306_WHITE);
    display.drawLine(cx,     cy + 4 + ((dropOff + 1) % 3), cx - 1, cy + 6 + ((dropOff + 1) % 3), SSD1306_WHITE);
    display.drawLine(cx + 4, cy + 3 + ((dropOff + 2) % 3), cx + 3, cy + 5 + ((dropOff + 2) % 3), SSD1306_WHITE);
  } else if (code >= 600 && code < 700) {
    display.fillCircle(cx - 3, cy - 2, 3, SSD1306_WHITE);
    display.fillCircle(cx + 2, cy - 2, 3, SSD1306_WHITE);
    display.fillRect(cx - 3, cy - 2, 6, 4, SSD1306_WHITE);
    int flk = (int)((now / 260) % 3);
    display.drawPixel(cx - 4 + (flk % 2), cy + 4 + flk, SSD1306_WHITE);
    display.drawPixel(cx + 1 - (flk % 2), cy + 5 + ((flk + 1) % 3), SSD1306_WHITE);
    display.drawPixel(cx + 4,             cy + 3 + ((flk + 2) % 3), SSD1306_WHITE);
  } else {
    display.fillCircle(cx - 4, cy + 1, 3, SSD1306_WHITE);
    display.fillCircle(cx,     cy - 1, 4, SSD1306_WHITE);
    display.fillCircle(cx + 4, cy + 1, 3, SSD1306_WHITE);
    display.fillRect(cx - 4, cy + 1, 9, 4, SSD1306_WHITE);
  }
}

void drawHeart(int cx, int cy, int r) {
  int d = r / 2;
  display.fillCircle(cx - d, cy - d / 2, d, SSD1306_WHITE);
  display.fillCircle(cx + d, cy - d / 2, d, SSD1306_WHITE);
  display.fillTriangle(cx - r, cy, cx + r, cy, cx, cy + r + 2, SSD1306_WHITE);
}

void drawMusicNote(int x, int y) {
  display.fillCircle(x, y, 2, SSD1306_WHITE);
  display.drawFastVLine(x + 2, y - 6, 7, SSD1306_WHITE);
  display.drawLine(x + 2, y - 6, x + 5, y - 4, SSD1306_WHITE);
}

void drawSpiral(int cx, int cy, int maxR, float phase) {
  float prevX = cx, prevY = cy;
  for (float a = 0; a < 4.5f * PI; a += 0.35f) {
    float r = (a / (4.5f * PI)) * maxR;
    float x = cx + cos(a + phase) * r;
    float y = cy + sin(a + phase) * r;
    display.drawLine((int)prevX, (int)prevY, (int)x, (int)y, SSD1306_WHITE);
    prevX = x; prevY = y;
  }
}

void drawStar(int cx, int cy, int rOuter, int rInner, float angleOffset) {
  int vx[10], vy[10];
  for (int i = 0; i < 10; i++) {
    float r = (i % 2 == 0) ? rOuter : rInner;
    float a = angleOffset + (i * PI / 5.0f) - (PI / 2.0f);
    vx[i] = cx + (int)(cos(a) * r);
    vy[i] = cy + (int)(sin(a) * r);
  }
  for (int i = 0; i < 10; i++) {
    int next = (i + 1) % 10;
    display.fillTriangle(cx, cy, vx[i], vy[i], vx[next], vy[next], SSD1306_WHITE);
  }
}

void drawCrackBranch(int x0, int y0, int x1, int y1, int x2, int y2) {
  display.drawLine(x0, y0, x1, y1, SSD1306_BLACK);
  display.drawLine(x1, y1, x2, y2, SSD1306_BLACK);
  display.drawLine(x0 + 1, y0, x1 + 1, y1, SSD1306_WHITE);
  display.drawLine(x1 + 1, y1, x2 + 1, y2, SSD1306_WHITE);
}

void drawCloudShape(int cx, int cy) {
  display.fillCircle(cx - 7, cy + 1, 5, SSD1306_WHITE);
  display.fillCircle(cx - 1, cy - 2, 7, SSD1306_WHITE);
  display.fillCircle(cx + 6, cy, 5, SSD1306_WHITE);
  display.fillRect(cx - 8, cy + 1, 15, 5, SSD1306_WHITE);
}

// =========================================================================
// ANIMAZIONI METEO PERSONALIZZATE NELLA FINESTRA MAC OS (2 VARIANTI PER METEO)
// =========================================================================
void drawCustomWeatherScene(int cx, int cy, int code, bool daytime, uint8_t variant, unsigned long now) {
  // 1. CIELO SERENO (800)
  if (code == 800) {
    if (daytime) {
      if (variant == 0) {
        float rot = now / 500.0f;
        int pulse = (int)(sin(now / 220.0f) * 2.0f);
        for (int i = 0; i < 10; i++) {
          float a = rot + i * (2.0f * PI / 10.0f);
          int rEnd = ((i % 2 == 0) ? 15 : 13) + pulse;
          display.drawLine(cx + cos(a) * 10, cy + sin(a) * 10, cx + cos(a) * rEnd, cy + sin(a) * rEnd, SSD1306_WHITE);
        }
        display.fillCircle(cx, cy, 8, SSD1306_WHITE);
        display.drawFastHLine(cx - 7, cy - 2, 14, SSD1306_BLACK);
        display.fillRect(cx - 6, cy - 2, 5, 3, SSD1306_BLACK);
        display.fillRect(cx + 1, cy - 2, 5, 3, SSD1306_BLACK);
        display.drawFastHLine(cx - 3, cy + 3, 6, SSD1306_BLACK);
      } else {
        display.fillCircle(cx, cy - 3, 8, SSD1306_WHITE);
        display.drawPixel(cx - 3, cy - 5, SSD1306_BLACK);
        display.drawPixel(cx + 3, cy - 5, SSD1306_BLACK);
        display.drawFastHLine(cx - 3, cy - 1, 6, SSD1306_BLACK);
        int wave = (int)(sin(now / 240.0f) * 2.0f);
        display.drawFastHLine(cx - 10 + wave, cy + 9, 20, SSD1306_WHITE);
        display.drawFastHLine(cx - 8 - wave, cy + 13, 16, SSD1306_WHITE);
      }
    } else {
      if (variant == 0) {
        int sway = (int)(sin(now / 650.0f) * 2.0f);
        display.fillCircle(cx - 2, cy + sway, 9, SSD1306_WHITE);
        display.fillCircle(cx + 3, cy - 2 + sway, 8, SSD1306_BLACK);
        int phase = (now / 250) % 3;
        if (phase != 0) display.drawPixel(cx + 11, cy - 8, SSD1306_WHITE);
        else { display.drawFastHLine(cx + 9, cy - 8, 5, SSD1306_WHITE); display.drawFastVLine(cx + 11, cy - 10, 5, SSD1306_WHITE); }
        if (phase != 1) display.drawPixel(cx + 13, cy + 3, SSD1306_WHITE);
        else { display.drawFastHLine(cx + 11, cy + 3, 5, SSD1306_WHITE); display.drawFastVLine(cx + 13, cy + 1, 5, SSD1306_WHITE); }
      } else {
        display.fillCircle(cx - 5, cy + 4, 7, SSD1306_WHITE);
        display.fillCircle(cx - 2, cy + 2, 6, SSD1306_BLACK);
        int shoot = (now / 70) % 24;
        int sx = cx + 14 - shoot;
        int sy = cy - 12 + (shoot / 2);
        display.fillCircle(sx, sy, 1, SSD1306_WHITE);
        display.drawLine(sx, sy, sx + 7, sy - 4, SSD1306_WHITE);
      }
    }
  }
  // 2. POCO NUVOLOSO (801-802)
  else if (code == 801 || code == 802) {
    int cloudShift = (int)(sin(now / 550.0f) * 4.0f);
    if (daytime) {
      display.fillCircle(cx - 5, cy - 5, 6, SSD1306_WHITE);
      float rot = now / 700.0f;
      for (int i = 0; i < 6; i++) {
        float a = rot + i * (PI / 3.0f);
        display.drawLine(cx - 5 + cos(a) * 8, cy - 5 + sin(a) * 8, cx - 5 + cos(a) * 11, cy - 5 + sin(a) * 11, SSD1306_WHITE);
      }
    } else {
      display.fillCircle(cx - 5, cy - 5, 6, SSD1306_WHITE);
      display.fillCircle(cx - 2, cy - 7, 5, SSD1306_BLACK);
    }
    display.fillCircle(cx + cloudShift, cy + 1, 8, SSD1306_BLACK);
    drawCloudShape(cx + 1 + cloudShift, cy + 2);
    if (variant == 1) {
      drawCloudShape(cx + 7 - cloudShift, cy - 9);
    }
  }
  // 3. NUVOLOSO / COPERTO (803-804)
  else if (code == 803 || code == 804) {
    int shiftBack = (int)(cos(now / 700.0f) * 3.0f);
    int shiftFront = (int)(sin(now / 500.0f) * 4.0f);
    drawCloudShape(cx - 3 + shiftBack, cy - 4);
    display.fillRect(cx - 8 + shiftFront, cy, 18, 8, SSD1306_BLACK);
    drawCloudShape(cx + 2 + shiftFront, cy + 3);
    if (variant == 1) {
      int windX = ((now / 60) % 20) - 10;
      display.drawFastHLine(cx - 8 + windX, cy + 12, 12, SSD1306_WHITE);
    }
  }
  // 4. TEMPORALE (200-299)
  else if (code >= 200 && code < 300) {
    int shake = ((now / 70) % 2 == 0) ? -1 : 1;
    drawCloudShape(cx + shake, cy - 7);
    for (int i = 0; i < 9; i += 2) {
      int dx = (int)weatherDropX[i], dy = (int)weatherDropY[i];
      display.drawLine(dx, dy, dx - 2, dy + 3, SSD1306_WHITE);
    }
    if (variant == 0) {
      if ((now % 1100) < 320) {
        display.drawLine(cx + 1, cy - 1, cx - 4, cy + 7, SSD1306_WHITE);
        display.drawLine(cx - 4, cy + 7, cx + 2, cy + 7, SSD1306_WHITE);
        display.drawLine(cx + 2, cy + 7, cx - 2, cy + 16, SSD1306_WHITE);
      }
    } else {
      if ((now % 800) < 200) {
        display.drawLine(cx - 6, cy, cx - 9, cy + 8, SSD1306_WHITE);
        display.drawLine(cx - 9, cy + 8, cx - 5, cy + 15, SSD1306_WHITE);
      } else if ((now % 800) > 400 && (now % 800) < 600) {
        display.drawLine(cx + 6, cy, cx + 3, cy + 8, SSD1306_WHITE);
        display.drawLine(cx + 3, cy + 8, cx + 8, cy + 15, SSD1306_WHITE);
      }
    }
  }
  // 5. PIOGGIA / PIOGGERELLA (300-599)
  else if (code >= 300 && code < 600) {
    if (variant == 0) {
      drawCloudShape(cx, cy - 7);
      for (int i = 0; i < 9; i++) {
        int dx = (int)weatherDropX[i], dy = (int)weatherDropY[i];
        display.drawLine(dx, dy, dx - 2, dy + 3, SSD1306_WHITE);
        if (dy > 47) {
          display.drawPixel(dx - 3, 49, SSD1306_WHITE);
          display.drawPixel(dx + 1, 49, SSD1306_WHITE);
        }
      }
    } else {
      display.fillCircle(cx, cy + 4, 11, SSD1306_WHITE);
      display.fillRect(cx - 12, cy + 3, 24, 12, SSD1306_BLACK);
      display.drawFastVLine(cx, cy + 3, 10, SSD1306_WHITE);
      display.drawFastHLine(cx - 2, cy + 13, 3, SSD1306_WHITE);
      for (int i = 0; i < 9; i += 2) {
        int dx = (int)weatherDropX[i], dy = (int)weatherDropY[i];
        if (dy < cy + 1) display.drawLine(dx, dy, dx - 1, dy + 3, SSD1306_WHITE);
      }
    }
  }
  // 6. NEVE (600-699)
  else if (code >= 600 && code < 700) {
    if (variant == 0) {
      drawCloudShape(cx, cy - 7);
      for (int i = 0; i < 9; i++) {
        int sx = (int)weatherDropX[i], sy = (int)weatherDropY[i];
        display.drawPixel(sx, sy, SSD1306_WHITE);
        display.drawPixel(sx - 1, sy, SSD1306_WHITE);
        display.drawPixel(sx + 1, sy, SSD1306_WHITE);
        display.drawPixel(sx, sy - 1, SSD1306_WHITE);
        display.drawPixel(sx, sy + 1, SSD1306_WHITE);
      }
    } else {
      display.fillCircle(cx, cy + 8, 6, SSD1306_WHITE);
      display.fillCircle(cx, cy - 1, 4, SSD1306_WHITE);
      display.drawPixel(cx - 1, cy - 2, SSD1306_BLACK);
      display.drawPixel(cx + 1, cy - 2, SSD1306_BLACK);
      display.drawFastHLine(cx - 5, cy - 5, 10, SSD1306_WHITE);
      display.fillRect(cx - 3, cy - 9, 6, 4, SSD1306_WHITE);
    }
  }
  // 7. NEBBIA / FOSCHIA (700-799)
  else {
    for (int row = 0; row < 4; row++) {
      int yLine = cy - 9 + row * 6;
      int offset = (int)(sin((now / 550.0f) + row * 1.4f) * 5.0f);
      display.drawFastHLine(cx - 11 + offset, yLine, 22, SSD1306_WHITE);
      if (variant == 1) {
        display.drawFastHLine(cx - 9 - offset, yLine + 2, 18, SSD1306_WHITE);
      }
    }
  }
}

void drawMacWindowFrame(const char *title) {
  display.drawRect(0, 0, 128, 64, SSD1306_WHITE);
  display.drawFastHLine(0, 12, 128, SSD1306_WHITE);
  // Tipiche righe orizzontali Classic Mac OS sulla barra del titolo
  for (int y = 2; y <= 10; y += 2) {
    display.drawFastHLine(2, y, 124, SSD1306_WHITE);
  }
  // Quadratino di chiusura a sinistra
  display.fillRect(4, 2, 9, 9, SSD1306_BLACK);
  display.drawRect(5, 3, 7, 7, SSD1306_WHITE);
  // Titolo centrato con sfondo nero sopra le righe
  int titleLen = strlen(title);
  int titleW = titleLen * 6 + 6;
  int titleX = (128 - titleW) / 2;
  display.fillRect(titleX, 1, titleW, 10, SSD1306_BLACK);
  display.setTextSize(1);
  display.setTextColor(SSD1306_WHITE);
  display.setCursor(titleX + 3, 3);
  display.print(title);
}

void renderFace(unsigned long now, unsigned long elapsed) {
  display.clearDisplay();

  int w = (int)round(eyeW);
  int h = (int)round(eyeH * (1.0f - lidClose * 0.88f));
  if (h < 4) h = 4;

  int jitterX = 0, jitterY = 0;
  if (currentMood == MOOD_SHIVER || currentMood == MOOD_SICK ||
      (currentMood == MOOD_WEATHER_REACT && weatherCode >= 600 && weatherCode < 700)) {
    jitterX = ((now / 35) % 2 == 0) ? -2 : 2;
    jitterY = ((now / 50) % 2 == 0) ? -1 : 1;
  } else if (currentMood == MOOD_CAFFEINE || currentMood == MOOD_LASER_EYES) {
    jitterX = random(-2, 3); jitterY = random(-2, 3);
  } else if (currentMood == MOOD_ANGRY) {
    jitterX = ((now / 45) % 2 == 0) ? -1 : 1;
  } else if (currentMood == MOOD_CRACKED && elapsed >= 900 && elapsed < 1180) {
    jitterX = random(-4, 5); jitterY = random(-4, 5);
  } else if (currentMood == MOOD_ELEVEN) {
    jitterX = ((now / 40) % 2 == 0) ? -1 : 1;
  } else if (currentMood == MOOD_WEATHER_REACT && weatherCode >= 200 && weatherCode < 300 && (now % 900) < 220) {
    jitterX = random(-3, 4); jitterY = random(-2, 3);
  }

  int baseCenterY = 35 + (int)round(lookY) + jitterY;
  int eyeY = baseCenterY - (h / 2);
  int leftX  = 38 - (w / 2) + (int)round(lookX) + jitterX;
  int rightX = 90 - (w / 2) + (int)round(lookX) + jitterX;

  switch (currentMood) {
    case MOOD_IDLE:
    case MOOD_LOOK:
    case MOOD_FLY: {
      int browY = max(2, eyeY - 7);
      display.fillRoundRect(leftX + 4, browY, w - 8, 3, 1, SSD1306_WHITE);
      display.fillRoundRect(rightX + 4, browY, w - 8, 3, 1, SSD1306_WHITE);

      int radius = min(10, h / 2);
      display.fillRoundRect(leftX, eyeY, w, h, radius, SSD1306_WHITE);
      display.fillRoundRect(rightX, eyeY, w, h, radius, SSD1306_WHITE);

      if (lidClose < 0.45f) {
        int px = (int)round(lookX * 0.65f);
        int py = (int)round(lookY * 0.70f);
        display.fillCircle(leftX + (w / 2) + px, baseCenterY + py, 5, SSD1306_BLACK);
        display.fillCircle(rightX + (w / 2) + px, baseCenterY + py, 5, SSD1306_BLACK);
        display.fillCircle(leftX + (w / 2) + px - 2, baseCenterY + py - 2, 1, SSD1306_WHITE);
        display.fillCircle(rightX + (w / 2) + px - 2, baseCenterY + py - 2, 1, SSD1306_WHITE);
      }

      if (currentMood == MOOD_FLY && !flyPassedAway) {
        int fx = (int)flyX, fy = (int)flyY;
        display.fillCircle(fx, fy, 2, SSD1306_BLACK);
        display.drawPixel(fx, fy, SSD1306_WHITE);
        if ((now / 40) % 2 == 0) display.drawLine(fx - 3, fy - 2, fx + 3, fy - 2, SSD1306_WHITE);
      }
      break;
    }

    case MOOD_HAPPY: {
      int bounce = (int)round(lookY * 0.5f);
      display.fillCircle(leftX + (w / 2), baseCenterY + 4 + bounce, 18, SSD1306_WHITE);
      display.fillCircle(leftX + (w / 2), baseCenterY + 12 + bounce, 17, SSD1306_BLACK);
      display.fillCircle(rightX + (w / 2), baseCenterY + 4 + bounce, 18, SSD1306_WHITE);
      display.fillCircle(rightX + (w / 2), baseCenterY + 12 + bounce, 17, SSD1306_BLACK);
      // Piccole stelline felici che lampeggiano ai lati!
      if ((now / 220) % 2 == 0) {
        display.drawFastHLine(10, 14, 5, SSD1306_WHITE); display.drawFastVLine(12, 12, 5, SSD1306_WHITE);
        display.drawFastHLine(113, 18, 5, SSD1306_WHITE); display.drawFastVLine(115, 16, 5, SSD1306_WHITE);
      } else {
        display.drawPixel(12, 14, SSD1306_WHITE);
        display.drawPixel(115, 18, SSD1306_WHITE);
      }
      break;
    }

    case MOOD_PURR: {
      int sway = (int)round(lookX);
      display.fillCircle(38 + sway, baseCenterY + 4, 18, SSD1306_WHITE);
      display.fillCircle(38 + sway, baseCenterY + 12, 17, SSD1306_BLACK);
      display.fillCircle(90 + sway, baseCenterY + 4, 18, SSD1306_WHITE);
      display.fillCircle(90 + sway, baseCenterY + 12, 17, SSD1306_BLACK);
      int floatY = (now / 60) % 14;
      drawMusicNote(14, 24 - floatY);
      drawMusicNote(110, 28 - ((floatY + 7) % 14));
      drawHeart(64, 14 - (floatY / 2), 4);
      break;
    }

    case MOOD_CUDDLE: {
      // Animazione super coccolosa fluida anti-tearing su SH1106 1.3" (occhietti sopra y=31, bocca/guance sotto y=35!)
      int leanX = constrain((int)round(lookX), -7, 7);
      int bobY  = (int)round(sinf(now / 460.0f) * 1.2f);
      int exL = 40 + leanX;
      int exR = 88 + leanX;
      int ey  = 30 + bobY;

      // 1. Occhietti chiusi beati e morbidi ("⌒ ⌒" interamente nelle pagine 1..3, MAI spezzati!)
      int rOut = (cuddleLevel >= 3) ? 16 : 15;
      display.fillCircle(exL, ey, rOut, SSD1306_WHITE);
      display.fillCircle(exR, ey, rOut, SSD1306_WHITE);
      display.fillCircle(exL, ey + 6, rOut - 1, SSD1306_BLACK);
      display.fillCircle(exR, ey + 6, rOut - 1, SSD1306_BLACK);
      display.drawPixel(exL - rOut, ey + 1, SSD1306_WHITE);
      display.drawPixel(exR + rOut, ey + 1, SSD1306_WHITE);

      // 2. Guanciotte arrossite ("///") stabili e morbide (y = 38..43)
      int by = 38 + bobY;
      for (int k = 0; k < 3; k++) {
        int bxL = exL - 15 + k * 4;
        int bxR = exR + 7 + k * 4;
        display.drawLine(bxL, by + 4, bxL + 2, by, SSD1306_WHITE);
        display.drawLine(bxR, by + 4, bxR + 2, by, SSD1306_WHITE);
      }

      // 3. Boccuccia tenera a gattino ("w" che fa le fusa in sync con l'audio, y = 41..47)
      int mx = 64 + leanX;
      int my = 42 + bobY;
      bool mouthPurr = (audioVizLevel > 20);
      display.drawCircle(mx - 4, my, 4, SSD1306_WHITE);
      display.drawCircle(mx + 4, my, 4, SSD1306_WHITE);
      display.fillRect(mx - 9, my - 5, 19, 6, SSD1306_BLACK);
      if (mouthPurr && cuddleLevel >= 2) {
        display.fillCircle(mx, my + 4, 2, SSD1306_WHITE);
      }

      // 4. Ondine morbide di fusa ("~") ai lati del visino
      int purrWave = (now / 220) % 2;
      for (int s = -1; s <= 1; s += 2) {
        int wx = (s < 0) ? (9 - purrWave) : (117 + purrWave);
        int wy = 27 + bobY;
        display.drawLine(wx, wy, wx + 2 * s, wy - 3, SSD1306_WHITE);
        display.drawLine(wx + 2 * s, wy - 3, wx, wy - 6, SSD1306_WHITE);
        if (cuddleLevel >= 2) {
          display.drawLine(wx + 3 * s, wy + 5, wx + 5 * s, wy + 2, SSD1306_WHITE);
          display.drawLine(wx + 5 * s, wy + 2, wx + 3 * s, wy - 1, SSD1306_WHITE);
        }
      }

      // 5. Cuoricini fluttuanti fluidi e scintilline (1..3 livelli progressivi)
      int rise1 = (now / 65) % 32;
      int rise2 = ((now / 65) + 16) % 32;
      int heartPulse = ((now / 300) % 2 == 0) ? 4 : 5;
      drawHeart(64 + leanX / 2, 15, heartPulse);
      drawHeart(16, 52 - rise1, 3 + (cuddleLevel >= 3 ? 1 : 0));
      drawHeart(112, 54 - rise2, 3 + (cuddleLevel >= 2 ? 1 : 0));

      if (cuddleLevel >= 2) {
        bool spOn = ((now / 240) % 2 == 0);
        int sx1 = spOn ? 22 : 106;
        int sy1 = spOn ? 14 : 16;
        display.drawFastHLine(sx1 - 2, sy1, 5, SSD1306_WHITE);
        display.drawFastVLine(sx1, sy1 - 2, 5, SSD1306_WHITE);
      }
      if (cuddleLevel >= 3) {
        int rise3 = ((now / 52) + 8) % 34;
        drawHeart(32, 55 - rise3, 3);
        drawHeart(96, 55 - ((rise3 + 17) % 34), 3);
        int sx2 = 64 - leanX;
        display.drawFastHLine(sx2 - 3, 56, 7, SSD1306_WHITE);
        display.drawFastVLine(sx2, 53, 7, SSD1306_WHITE);
      }
      break;
    }

    case MOOD_OVERJOYED: {
      float pulse = sin((now % 450) / 450.0f * PI);
      int r = 14 + (int)(pulse * 5.0f);
      drawHeart(38, baseCenterY, r);
      drawStar(90, baseCenterY, 18 + (int)(pulse * 4.0f), 8, now / 220.0f);
      int spY = (now / 35) % 24;
      drawHeart(64, 54 - spY, 4);
      display.drawPixel(14, 48 - spY, SSD1306_WHITE);
      display.drawPixel(114, 42 - ((spY + 12) % 24), SSD1306_WHITE);
      break;
    }

    case MOOD_LASER_EYES: {
      display.drawLine(leftX + 2, eyeY - 6, leftX + w, eyeY - 2, SSD1306_WHITE);
      display.drawLine(rightX, eyeY - 2, rightX + w - 2, eyeY - 6, SSD1306_WHITE);
      display.fillRoundRect(leftX, eyeY, w, h, 7, SSD1306_WHITE);
      display.fillRoundRect(rightX, eyeY, w, h, 7, SSD1306_WHITE);
      int lx = leftX + (w / 2);
      int rx = rightX + (w / 2);
      display.fillCircle(lx, baseCenterY, 4, SSD1306_BLACK);
      display.fillCircle(rx, baseCenterY, 4, SSD1306_BLACK);
      int beamW = ((now / 40) % 2 == 0) ? 3 : 5;
      int targetOff = (int)(lookX * 2.5f);
      for (int b = -beamW / 2; b <= beamW / 2; b++) {
        display.drawLine(lx + b, baseCenterY, lx + b + targetOff - 8, 63, SSD1306_WHITE);
        display.drawLine(rx + b, baseCenterY, rx + b + targetOff + 8, 63, SSD1306_WHITE);
      }
      break;
    }

    case MOOD_WINK: {
      int radius = min(10, h / 2);
      display.fillRoundRect(leftX + 4, max(2, eyeY - 9), w - 8, 3, 1, SSD1306_WHITE);
      display.fillRoundRect(leftX, eyeY, w, h, radius, SSD1306_WHITE);
      if (lidClose < 0.45f) display.fillCircle(leftX + 12, baseCenterY - 6, 5, SSD1306_BLACK);
      display.fillRoundRect(rightX, baseCenterY - 2, w, 6, 3, SSD1306_WHITE);
      display.fillTriangle(rightX + 6, baseCenterY - 2, rightX + w - 6, baseCenterY - 9, rightX + w - 6, baseCenterY - 2, SSD1306_WHITE);
      break;
    }

    case MOOD_SUSPICIOUS: {
      display.drawLine(leftX + 2, eyeY - 4, leftX + w - 2, eyeY - 2, SSD1306_WHITE);
      display.drawLine(rightX + 2, eyeY - 7, rightX + w - 2, eyeY - 10, SSD1306_WHITE);
      display.fillRoundRect(leftX, eyeY, w, h, 4, SSD1306_WHITE);
      display.fillRoundRect(rightX, eyeY, w, h, 4, SSD1306_WHITE);
      int px = (int)round(lookX * 0.5f);
      display.fillCircle(leftX + (w / 2) + px, baseCenterY, 4, SSD1306_BLACK);
      display.fillCircle(rightX + (w / 2) + px, baseCenterY, 4, SSD1306_BLACK);
      break;
    }

    case MOOD_EYEROLL: {
      display.fillRoundRect(leftX, eyeY, w, h, 10, SSD1306_WHITE);
      display.fillRoundRect(rightX, eyeY, w, h, 10, SSD1306_WHITE);
      display.fillRect(leftX, eyeY, w, 10, SSD1306_BLACK);
      display.fillRect(rightX, eyeY, w, 10, SSD1306_BLACK);
      int px = (int)round(lookX * 0.6f);
      int py = (int)round(lookY * 0.7f);
      display.fillCircle(leftX + (w / 2) + px, baseCenterY - 2 + py, 5, SSD1306_BLACK);
      display.fillCircle(rightX + (w / 2) + px, baseCenterY - 2 + py, 5, SSD1306_BLACK);
      break;
    }

    case MOOD_LOVE: {
      float pulse = sin((now % 650) / 650.0f * PI);
      int r = 13 + (int)(pulse * 4.0f);
      drawHeart(38, 34, r);
      drawHeart(90, 34, r);
      break;
    }

    case MOOD_DIZZY: {
      float phase = -(now / 90.0f);
      drawSpiral(38, 34, 18, phase);
      drawSpiral(90, 34, 18, phase);
      break;
    }

    case MOOD_SHIVER:
      display.drawLine(leftX, eyeY - 3, leftX + w, eyeY - 8, SSD1306_WHITE);
      display.drawLine(rightX, eyeY - 8, rightX + w, eyeY - 3, SSD1306_WHITE);
      display.fillRoundRect(leftX, eyeY, w, h, 7, SSD1306_WHITE);
      display.fillRoundRect(rightX, eyeY, w, h, 7, SSD1306_WHITE);
      display.fillCircle(leftX + (w / 2), baseCenterY, 4, SSD1306_BLACK);
      display.fillCircle(rightX + (w / 2), baseCenterY, 4, SSD1306_BLACK);
      break;

    case MOOD_SNEEZE:
      if (elapsed >= 1950 && elapsed < 2475) {
        display.drawLine(24, 24, 46, 34, SSD1306_WHITE);
        display.drawLine(24, 44, 46, 34, SSD1306_WHITE);
        display.drawLine(104, 24, 82, 34, SSD1306_WHITE);
        display.drawLine(104, 44, 82, 34, SSD1306_WHITE);
        display.drawCircle(64, 52, (elapsed - 1950) / 40, SSD1306_WHITE);
      } else {
        int radius = min(10, h / 2);
        display.fillRoundRect(leftX, eyeY, w, h, radius, SSD1306_WHITE);
        display.fillRoundRect(rightX, eyeY, w, h, radius, SSD1306_WHITE);
      }
      break;

    case MOOD_DERP:
      display.fillCircle(38, 34, 20, SSD1306_WHITE);
      display.fillCircle(46, 31, 6, SSD1306_BLACK);
      display.fillCircle(90, 36, 13, SSD1306_WHITE);
      display.fillCircle(84, 39, 4, SSD1306_BLACK);
      break;

    case MOOD_MATRIX: {
      // Pioggia digitale Matrix a tutto schermo (senza occhi, area sicura y=10..62 per 0,96" e 1,3"!)
      static const char mGlyphs[] = "0123456789ABCDEFZXY#$+*";
      static const uint8_t mGlyphCnt = sizeof(mGlyphs) - 1;
      display.setTextSize(1);
      display.setTextWrap(false);
      for (int c = 0; c < 16; c++) {
        int x = c * 8 + 1;
        uint8_t spd = 1 + (c % 3); // Velocità diverse per colonna -> vero effetto cascata!
        int headY = 10 + (int)(((uint32_t)matrixCols[c] + (now / (uint32_t)(52 - spd * 10))) % 76U);
        for (int k = 0; k < 4; k++) {
          int gy = headY - k * 9;
          if (gy < 10 || gy > 56) continue;
          char ch = mGlyphs[((uint32_t)c * 7U + (uint32_t)k * 5U + (now / (110UL + (uint32_t)k * 45UL))) % mGlyphCnt];
          if (k == 0) {
            // Carattere di testa luminoso (piccolo rettangolo invertito stile cursore Matrix!)
            display.fillRect(x - 1, gy, 7, 8, SSD1306_WHITE);
            display.setTextColor(SSD1306_BLACK);
          } else {
            display.setTextColor(SSD1306_WHITE);
          }
          display.setCursor(x, gy);
          display.print(ch);
        }
      }
      display.setTextColor(SSD1306_WHITE);
      break;
    }

    case MOOD_CYCLOPS: {
      int cx = 64 + (int)round(lookX);
      display.fillRoundRect(cx - 22, eyeY - 8, 44, 4, 2, SSD1306_WHITE);
      display.fillCircle(cx, baseCenterY + 2, 22, SSD1306_WHITE);
      display.fillCircle(cx + (int)(lookX * 0.5f), baseCenterY + 2, 8, SSD1306_BLACK);
      break;
    }

    case MOOD_PINGPONG: {
      bool hasPeer = isSocialPeerReady();
      int8_t mySide = getEffectiveSide();
      int padY = constrain((int)round(pongPadY) - 7, 18, 48);
      // In modalità 2x MacPlus nasconde la racchetta centrale così i 2 OLED formano un solo tavolo!
      if (!hasPeer || mySide == 1) display.fillRect(4, padY, 3, 14, SSD1306_WHITE);
      if (!hasPeer || mySide == 2) display.fillRect(121, padY, 3, 14, SSD1306_WHITE);
      // Segnapunti in alto (y=10..17, visibile sia su 0,96" che su 1,3" SH1106!)
      if (hasPeer) {
        display.setTextSize(1);
        display.setTextColor(SSD1306_WHITE);
        if (pongPointBannerUntil > 0 && (long)(now - pongPointBannerUntil) < 0) {
          display.setCursor(pongLastPointMine ? 36 : 44, 10);
          display.print(pongLastPointMine ? F("PUNTO! ") : F("OUT! "));
          display.printf("%u-%u", (unsigned)pongMyScore, (unsigned)pongPeerScore);
        } else {
          display.setCursor(32, 10);
          display.printf("TU:%u  AM:%u", (unsigned)pongMyScore, (unsigned)pongPeerScore);
        }
      }
      display.fillRoundRect(leftX, eyeY + 4, w, h - 4, 8, SSD1306_WHITE);
      display.fillRoundRect(rightX, eyeY + 4, w, h - 4, 8, SSD1306_WHITE);
      int px = (int)round(lookX * 0.6f), py = (int)round(lookY * 0.5f);
      display.fillCircle(leftX + (w / 2) + px, baseCenterY + 4 + py, 4, SSD1306_BLACK);
      display.fillCircle(rightX + (w / 2) + px, baseCenterY + 4 + py, 4, SSD1306_BLACK);
      if (ballIsHere && (pongPointBannerUntil == 0 || (long)(now - pongPointBannerUntil) >= 0)) {
        display.fillCircle((int)ballX, (int)ballY, 4, SSD1306_BLACK);
        display.fillCircle((int)ballX, (int)ballY, 2, SSD1306_WHITE);
      }
      break;
    }

    case MOOD_COOL: {
      display.fillRoundRect(leftX, eyeY + 2, w, h - 4, 8, SSD1306_WHITE);
      display.fillRoundRect(rightX, eyeY + 2, w, h - 4, 8, SSD1306_WHITE);
      int gy = (int)round(glassesY);
      display.fillRect(14, gy - 2, 100, 22, SSD1306_BLACK);
      display.fillRect(10, gy + 2, 108, 4, SSD1306_WHITE);
      display.drawRect(18, gy, 40, 18, SSD1306_WHITE);
      display.drawRect(70, gy, 40, 18, SSD1306_WHITE);
      display.drawLine(23, gy + 14, 33, gy + 4, SSD1306_WHITE);
      display.drawLine(75, gy + 14, 85, gy + 4, SSD1306_WHITE);
      break;
    }

    case MOOD_STARSTRUCK: {
      float rot = now / 350.0f;
      int pulse = (int)(sin(now / 150.0f) * 2.0f);
      drawStar(38, 34, 19 + pulse, 8 + (pulse / 2), rot);
      drawStar(90, 34, 19 + pulse, 8 + (pulse / 2), -rot);
      break;
    }

    case MOOD_CAFFEINE:
      display.fillCircle(38 + jitterX, 34 + jitterY, 21, SSD1306_WHITE);
      display.fillCircle(38 + jitterX, 34 + jitterY, 3, SSD1306_BLACK);
      display.fillCircle(90 - jitterX, 34 - jitterY, 21, SSD1306_WHITE);
      display.fillCircle(90 - jitterX, 34 - jitterY, 3, SSD1306_BLACK);
      break;

    case MOOD_YAWN: {
      int radius = min(8, h / 2);
      display.fillRoundRect(leftX, eyeY - 4, w, h, radius, SSD1306_WHITE);
      display.fillRoundRect(rightX, eyeY - 4, w, h, radius, SSD1306_WHITE);
      float mouthOpen = sin(min(1.0f, elapsed / 3600.0f) * PI);
      int mrX = 4 + (int)(mouthOpen * 7.0f), mrY = 2 + (int)(mouthOpen * 9.0f);
      display.fillEllipse(64, 51, mrX, mrY, SSD1306_WHITE);
      if (mrX > 5 && mrY > 4) display.fillEllipse(64, 51, mrX - 2, mrY - 2, SSD1306_BLACK);
      break;
    }

    case MOOD_GLITCH:
      if ((now / 90) % 2 == 0) {
        display.drawLine(24, 20, 52, 48, SSD1306_WHITE);
        display.drawLine(52, 20, 24, 48, SSD1306_WHITE);
        display.drawLine(76, 20, 104, 48, SSD1306_WHITE);
        display.drawLine(104, 20, 76, 48, SSD1306_WHITE);
      }
      for (int i = 0; i < 5; i++) display.fillRect(random(0, 90), random(0, 62), random(15, 45), 2, SSD1306_WHITE);
      display.setTextSize(1); display.setTextColor(SSD1306_WHITE);
      display.setCursor(38, 2); display.print("ERR: MAC_404");
      break;

    case MOOD_STARWARS: {
      display.drawPixel(14, 10, SSD1306_WHITE);
      display.drawPixel(114, 14, SSD1306_WHITE);
      display.drawPixel(22, 52, SSD1306_WHITE);
      display.drawPixel(106, 48, SSD1306_WHITE);

      display.drawLine(leftX + 2, eyeY - 6, leftX + w, eyeY - 1, SSD1306_WHITE);
      display.drawLine(leftX + 2, eyeY - 5, leftX + w, eyeY, SSD1306_WHITE);
      display.drawLine(rightX, eyeY - 1, rightX + w - 2, eyeY - 6, SSD1306_WHITE);
      display.drawLine(rightX, eyeY, rightX + w - 2, eyeY - 5, SSD1306_WHITE);

      display.fillRoundRect(leftX - 3, eyeY, w, h, 8, SSD1306_WHITE);
      display.fillRoundRect(rightX + 3, eyeY, w, h, 8, SSD1306_WHITE);
      display.fillCircle(leftX + w - 11, baseCenterY, 4, SSD1306_BLACK);
      display.fillCircle(rightX + 11, baseCenterY, 4, SSD1306_BLACK);

      int bladeLen = min(48, (int)(elapsed / 12));
      int flicker = ((now / 40) % 2 == 0) ? 0 : 1;
      display.fillRect(61, 51, 7, 13, SSD1306_WHITE);
      display.drawFastHLine(60, 51, 9, SSD1306_WHITE);
      display.drawFastHLine(61, 55, 7, SSD1306_BLACK);
      display.drawFastHLine(61, 59, 7, SSD1306_BLACK);
      if (bladeLen > 0) {
        display.fillRoundRect(63 - flicker, 50 - bladeLen, 3 + (flicker * 2), bladeLen, 1, SSD1306_WHITE);
        display.drawPixel(60 - flicker, 49, SSD1306_WHITE);
        display.drawPixel(68 + flicker, 47, SSD1306_WHITE);
      }
      break;
    }

    case MOOD_VADER: {
      display.drawCircle(64, 34, 31, SSD1306_WHITE);
      display.fillRect(28, 48, 72, 16, SSD1306_BLACK);
      display.drawLine(33, 34, 24, 56, SSD1306_WHITE);
      display.drawLine(95, 34, 104, 56, SSD1306_WHITE);

      display.fillTriangle(26, 26, 56, 31, 29, 46, SSD1306_WHITE);
      display.fillTriangle(56, 31, 54, 46, 29, 46, SSD1306_WHITE);
      display.fillTriangle(102, 26, 72, 31, 99, 46, SSD1306_WHITE);
      display.fillTriangle(72, 31, 74, 46, 99, 46, SSD1306_WHITE);

      int breath = (int)(sin(now / 340.0f) * 1.5f);
      display.drawTriangle(52, 60 + breath, 76, 60 + breath, 64, 48 + breath, SSD1306_WHITE);
      display.drawFastVLine(60, 53 + breath, 7, SSD1306_WHITE);
      display.drawFastVLine(64, 49 + breath, 11, SSD1306_WHITE);
      display.drawFastVLine(68, 53 + breath, 7, SSD1306_WHITE);
      break;
    }

    case MOOD_INDY: {
      display.fillRoundRect(leftX, eyeY, w, h, 8, SSD1306_WHITE);
      display.fillRoundRect(rightX, eyeY + 4, w, h - 8, 6, SSD1306_WHITE);
      display.fillCircle(leftX + (w / 2), baseCenterY, 4, SSD1306_BLACK);
      display.fillCircle(rightX + (w / 2), baseCenterY + 2, 4, SSD1306_BLACK);
      float whipPhase = (elapsed % 1600) / 1600.0f;
      if (whipPhase < 0.65f) {
        int endX = 10 + (int)(whipPhase * 165.0f), endY = 58 - (int)(whipPhase * 75.0f);
        int ctrlY = 48 + (int)(sin(whipPhase * PI * 3.0f) * 12.0f);
        display.drawLine(4, 60, 64, ctrlY, SSD1306_WHITE);
        display.drawLine(64, ctrlY, endX, endY, SSD1306_WHITE);
      }
      break;
    }

    case MOOD_BOULDER: {
      display.fillRoundRect(leftX, eyeY, w, h, 10, SSD1306_WHITE);
      display.fillRoundRect(rightX, eyeY, w, h, 10, SSD1306_WHITE);
      if (elapsed < 3150) {
        int bx = -24 + (int)((elapsed / 3150.0f) * 180.0f);
        int by = 24 + (int)(fabs(sin(elapsed / 210.0f)) * 6.0f);
        display.fillCircle(bx, by, 22, SSD1306_BLACK);
        display.drawCircle(bx, by, 21, SSD1306_WHITE);
      }
      break;
    }

    case MOOD_JAWS: {
      display.fillRoundRect(leftX, eyeY, w, h, 7, SSD1306_WHITE);
      display.fillRoundRect(rightX, eyeY, w, h, 7, SSD1306_WHITE);
      int px = (int)round(lookX * 0.6f);
      display.fillCircle(leftX + (w / 2) + px, baseCenterY + 2, 4, SSD1306_BLACK);
      display.fillCircle(rightX + (w / 2) + px, baseCenterY + 2, 4, SSD1306_BLACK);
      int wShift = (now / 120) % 8;
      for (int wx = -wShift; wx < 128; wx += 8) {
        display.drawLine(wx, 56, wx + 4, 56, SSD1306_WHITE);
        display.drawPixel(wx + 5, 57, SSD1306_WHITE);
      }
      if (elapsed < 4050) {
        int sx = -10 + (int)((elapsed / 4050.0f) * 145.0f);
        // Pinna dorsale curva orientata verso DESTRA disegnata SOLO in bianco (zero pixel neri sugli occhi!)
        display.fillTriangle(sx - 2, 43, sx + 4, 48, sx - 1, 50, SSD1306_WHITE);
        display.fillTriangle(sx - 1, 50, sx + 4, 48, sx + 8, 55, SSD1306_WHITE);
        display.fillTriangle(sx - 1, 50, sx + 8, 55, sx - 5, 55, SSD1306_WHITE);
        // Piccola scia d'acqua dietro la pinna
        display.drawFastHLine(sx - 13, 55, 5, SSD1306_WHITE);
        display.drawPixel(sx - 16, 54, SSD1306_WHITE);
      }
      break;
    }

    case MOOD_CRACKED: {
      display.fillRoundRect(leftX, eyeY, w, h, 10, SSD1306_WHITE);
      display.fillRoundRect(rightX, eyeY, w, h, 10, SSD1306_WHITE);
      if (elapsed >= 900) {
        int ix = 64, iy = 32;
        display.fillCircle(ix, iy, 3, SSD1306_WHITE);
        drawCrackBranch(ix, iy, 42, 22, 18, 10);
        drawCrackBranch(ix, iy, 36, 40, 14, 54);
        drawCrackBranch(ix, iy, 86, 20, 112, 8);
        drawCrackBranch(ix, iy, 92, 42, 116, 56);
      }
      break;
    }

    case MOOD_CRT_OFF: {
      if (elapsed < 1050) {
        float p = elapsed / 1050.0f;
        int crtH = max(2, (int)(42 * (1.0f - p)));
        int crtW = 36 + (int)(p * 26);
        display.fillRoundRect(38 - crtW / 2, 32 - crtH / 2, crtW, crtH, 2, SSD1306_WHITE);
        display.fillRoundRect(90 - crtW / 2, 32 - crtH / 2, crtW, crtH, 2, SSD1306_WHITE);
      } else if (elapsed < 1950) {
        float p = (elapsed - 1050) / 900.0f;
        int lineHalfW = max(1, (int)(62 * (1.0f - p)));
        display.drawFastHLine(64 - lineHalfW, 32, lineHalfW * 2, SSD1306_WHITE);
      } else if (elapsed < 3300) {
        display.drawPixel(64, 32, SSD1306_WHITE);
      } else {
        float p = min(1.0f, (elapsed - 3300) / 600.0f);
        int hOpen = max(2, (int)(42 * p));
        display.fillRoundRect(20, 32 - hOpen / 2, 36, hOpen, 6, SSD1306_WHITE);
        display.fillRoundRect(72, 32 - hOpen / 2, 36, hOpen, 6, SSD1306_WHITE);
      }
      break;
    }

    case MOOD_STRANGER: {
      int activeBulb = (elapsed / 360) % 7;
      for (int x = 0; x < 127; x++) {
        int y1 = 6 + (int)(sin(x / 18.0f) * 3.0f);
        int y2 = 6 + (int)(sin((x + 1) / 18.0f) * 3.0f);
        display.drawLine(x, y1, x + 1, y2, SSD1306_WHITE);
      }
      for (int b = 0; b < 7; b++) {
        int bx = 10 + b * 18;
        int by = 6 + (int)(sin(bx / 18.0f) * 3.0f);
        display.fillRect(bx - 1, by, 3, 3, SSD1306_WHITE);
        if (b == activeBulb) {
          display.fillCircle(bx, by + 6, 4, SSD1306_WHITE);
          display.drawPixel(bx - 6, by + 6, SSD1306_WHITE);
          display.drawPixel(bx + 6, by + 6, SSD1306_WHITE);
        } else {
          display.drawCircle(bx, by + 5, 2, SSD1306_WHITE);
        }
      }

      int riftPulse = (int)(sin(now / 180.0f) * 2.0f);
      display.drawLine(64, 24 - riftPulse, 61, 34, SSD1306_WHITE);
      display.drawLine(61, 34, 66, 43, SSD1306_WHITE);
      display.drawLine(66, 43, 63, 52 + riftPulse, SSD1306_WHITE);

      display.fillRoundRect(leftX, eyeY + 5, w, h - 2, 8, SSD1306_WHITE);
      display.fillRoundRect(rightX, eyeY + 5, w, h - 2, 8, SSD1306_WHITE);
      int px = (int)round(lookX * 0.55f);
      display.fillCircle(leftX + (w / 2) + px, baseCenterY + 3, 4, SSD1306_BLACK);
      display.fillCircle(rightX + (w / 2) + px, baseCenterY + 3, 4, SSD1306_BLACK);
      for (int i = 0; i < 10; i++) {
        display.fillCircle((int)sporeX[i], (int)sporeY[i], (i % 3 == 0) ? 1 : 0, SSD1306_WHITE);
      }
      break;
    }

    case MOOD_ELEVEN: {
      display.drawLine(leftX + 2, eyeY - 4, leftX + w, eyeY, SSD1306_WHITE);
      display.drawLine(rightX, eyeY, rightX + w - 2, eyeY - 4, SSD1306_WHITE);
      display.fillRoundRect(leftX, eyeY, w, h, 7, SSD1306_WHITE);
      display.fillRoundRect(rightX, eyeY, w, h, 7, SSD1306_WHITE);
      display.fillCircle(leftX + (w / 2), baseCenterY, 5, SSD1306_BLACK);
      display.fillCircle(rightX + (w / 2), baseCenterY, 5, SSD1306_BLACK);

      int waveR = (now / 45) % 18;
      display.drawCircle(12, 32, waveR, SSD1306_WHITE);
      display.drawCircle(116, 32, waveR, SSD1306_WHITE);

      int floatOff = (int)(sin(now / 150.0f) * 3.0f);
      display.fillRect(8, 14 + floatOff, 3, 3, SSD1306_WHITE);
      display.fillRect(117, 46 - floatOff, 3, 2, SSD1306_WHITE);
      display.fillCircle(64, 10 - floatOff, 2, SSD1306_WHITE);

      int dropLen = min(11, (int)(elapsed / 320));
      display.drawFastVLine(63, 47, dropLen, SSD1306_WHITE);
      display.drawFastVLine(64, 49, max(0, dropLen - 2), SSD1306_WHITE);
      break;
    }

    case MOOD_HAPPY_MAC: {
      display.drawRoundRect(34, 4, 60, 56, 6, SSD1306_WHITE);
      display.drawRoundRect(35, 5, 58, 54, 5, SSD1306_WHITE);
      display.drawRoundRect(41, 10, 46, 34, 3, SSD1306_WHITE);
      display.fillRect(52, 17, 3, 5, SSD1306_WHITE);
      display.fillRect(73, 17, 3, 5, SSD1306_WHITE);
      display.drawFastVLine(64, 18, 11, SSD1306_WHITE);
      display.drawFastHLine(61, 29, 5, SSD1306_WHITE);
      display.drawFastHLine(54, 36, 20, SSD1306_WHITE);
      display.drawPixel(53, 35, SSD1306_WHITE);
      display.drawPixel(74, 35, SSD1306_WHITE);
      display.drawFastHLine(64, 50, 22, SSD1306_WHITE);
      display.drawFastHLine(72, 51, 6, SSD1306_WHITE);
      display.drawRect(42, 49, 4, 4, SSD1306_WHITE);
      break;
    }

    case MOOD_SAD_MAC: {
      display.drawRoundRect(36, 2, 56, 48, 6, SSD1306_WHITE);
      display.drawRoundRect(42, 7, 44, 30, 3, SSD1306_WHITE);
      display.drawLine(51, 13, 57, 19, SSD1306_WHITE);
      display.drawLine(57, 13, 51, 19, SSD1306_WHITE);
      display.drawLine(71, 13, 77, 19, SSD1306_WHITE);
      display.drawLine(77, 13, 71, 19, SSD1306_WHITE);
      display.drawFastHLine(54, 29, 20, SSD1306_WHITE);
      display.drawPixel(53, 30, SSD1306_WHITE);
      display.drawPixel(74, 30, SSD1306_WHITE);
      display.drawFastHLine(64, 42, 20, SSD1306_WHITE);
      display.setTextSize(1); display.setTextColor(SSD1306_WHITE);
      display.setCursor(46, 54); display.print("0F0003");
      break;
    }

    case MOOD_BOMB: {
      if (elapsed < 2350) {
        display.fillCircle(58, 39, 16, SSD1306_WHITE);
        display.drawCircle(53, 34, 5, SSD1306_BLACK);
        display.fillRect(54, 19, 8, 5, SSD1306_WHITE);
        int fuseEnd = 78 - (elapsed / 180);
        display.drawLine(58, 19, 66, 12, SSD1306_WHITE);
        display.drawLine(66, 12, max(67, fuseEnd), 14, SSD1306_WHITE);
        int sx = max(67, fuseEnd);
        display.drawLine(sx - 3, 11, sx + 3, 17, SSD1306_WHITE);
        display.drawLine(sx - 3, 17, sx + 3, 11, SSD1306_WHITE);
      } else if (elapsed < 2750) {
        int r = (elapsed - 2350) / 8;
        for (int a = 0; a < 12; a++) {
          float ang = a * (PI / 6.0f);
          display.drawLine(64, 32, 64 + cos(ang) * r, 32 + sin(ang) * r, SSD1306_WHITE);
        }
      } else {
        display.drawRect(14, 18, 100, 28, SSD1306_WHITE);
        display.setTextSize(1); display.setTextColor(SSD1306_WHITE);
        display.setCursor(28, 28); display.print("SYSTEM ERROR");
      }
      break;
    }

    // --- REAZIONI METEO SUGLI OCCHI DEL PET (2 VARIANTI PER CONDIZIONE) ---
    case MOOD_WEATHER_REACT: {
      bool daytime = isWeatherDaytime();
      int radius = min(10, h / 2);
      int px = (int)round(lookX * 0.55f);
      int py = (int)round(lookY * 0.55f);

      display.fillRoundRect(leftX, eyeY, w, h, radius, SSD1306_WHITE);
      display.fillRoundRect(rightX, eyeY, w, h, radius, SSD1306_WHITE);
      if (lidClose < 0.45f) {
        display.fillCircle(leftX + (w / 2) + px, baseCenterY + py, 5, SSD1306_BLACK);
        display.fillCircle(rightX + (w / 2) + px, baseCenterY + py, 5, SSD1306_BLACK);
      }

      if (weatherCode == 800 && daytime) {
        display.fillCircle(116, 10, 6, SSD1306_WHITE);
        float rot = now / 500.0f;
        for (int i = 0; i < 8; i++) {
          float a = rot + i * (PI / 4.0f);
          display.drawLine(116 + cos(a) * 8, 10 + sin(a) * 8, 116 + cos(a) * 11, 10 + sin(a) * 11, SSD1306_WHITE);
        }
        if (weatherVariant == 0) {
          if (elapsed >= 1200) {
            int gy = (int)round(glassesY);
            display.fillRect(14, gy - 2, 100, 22, SSD1306_BLACK);
            display.fillRect(10, gy + 2, 108, 4, SSD1306_WHITE);
            display.drawRect(18, gy, 40, 18, SSD1306_WHITE);
            display.drawRect(70, gy, 40, 18, SSD1306_WHITE);
            display.drawLine(23, gy + 14, 33, gy + 4, SSD1306_WHITE);
            display.drawLine(75, gy + 14, 85, gy + 4, SSD1306_WHITE);
          }
        } else {
          int sweatY = 18 + ((now / 70) % 24);
          display.fillCircle(14, sweatY, 2, SSD1306_WHITE);
          display.drawPixel(14, sweatY - 3, SSD1306_WHITE);
        }
      } else if (weatherCode == 800 && !daytime) {
        display.fillCircle(112, 12, 8, SSD1306_WHITE);
        display.fillCircle(116, 10, 7, SSD1306_BLACK);
        if (weatherVariant == 0) {
          if ((now / 300) % 2 == 0) {
            display.drawFastHLine(12, 10, 5, SSD1306_WHITE); display.drawFastVLine(14, 8, 5, SSD1306_WHITE);
          } else {
            display.drawFastHLine(62, 8, 5, SSD1306_WHITE); display.drawFastVLine(64, 6, 5, SSD1306_WHITE);
          }
        } else {
          int shoot = (now / 40) % 110;
          int sx = 120 - shoot;
          int sy = 4 + (shoot / 8);
          display.fillCircle(sx, sy, 1, SSD1306_WHITE);
          display.drawLine(sx, sy, sx + 12, sy - 2, SSD1306_WHITE);
        }
      } else if (weatherCode >= 300 && weatherCode < 600) {
        if (weatherVariant == 0) {
          display.fillCircle(64, 22, 42, SSD1306_WHITE);
          display.fillRect(20, 17, 88, 47, SSD1306_BLACK);
          display.fillRoundRect(leftX, eyeY + 5, w, h - 4, radius, SSD1306_WHITE);
          display.fillRoundRect(rightX, eyeY + 5, w, h - 4, radius, SSD1306_WHITE);
          display.fillCircle(leftX + (w / 2) + px, baseCenterY + 3 + py, 5, SSD1306_BLACK);
          display.fillCircle(rightX + (w / 2) + px, baseCenterY + 3 + py, 5, SSD1306_BLACK);
          display.drawFastVLine(64, 17, 36, SSD1306_WHITE);
          display.drawFastHLine(60, 53, 5, SSD1306_WHITE);
          display.drawFastVLine(60, 50, 4, SSD1306_WHITE);
        } else {
          float wiperAng = -0.8f + sin(now / 320.0f) * 0.8f;
          int wx = 64 + (int)(sin(wiperAng) * 52.0f);
          int wy = 62 - (int)(cos(wiperAng) * 52.0f);
          display.drawLine(64, 62, wx, wy, SSD1306_BLACK);
          display.drawLine(65, 62, wx + 1, wy, SSD1306_WHITE);
        }
        for (int i = 0; i < 12; i++) {
          int dx = (int)weatherDropX[i], dy = (int)weatherDropY[i];
          display.drawLine(dx, dy, dx - 2, dy + 4, SSD1306_WHITE);
        }
      } else if (weatherCode >= 200 && weatherCode < 300) {
        drawCloudShape(24, 7);
        drawCloudShape(104, 7);
        for (int i = 0; i < 12; i++) {
          int dx = (int)weatherDropX[i], dy = (int)weatherDropY[i];
          display.drawLine(dx, dy, dx - 2, dy + 4, SSD1306_WHITE);
        }
        if ((now % 900) < 220) {
          display.drawLine(64, 4, 58, 28, SSD1306_WHITE);
          display.drawLine(58, 28, 68, 28, SSD1306_WHITE);
          display.drawLine(68, 28, 61, 56, SSD1306_WHITE);
          if (weatherVariant == 1) display.invertDisplay(true);
        } else {
          display.invertDisplay(false);
        }
      } else if (weatherCode >= 600 && weatherCode < 700) {
        for (int i = 0; i < 12; i++) {
          int sx = (int)weatherDropX[i], sy = (int)weatherDropY[i];
          display.fillCircle(sx, sy, 1, SSD1306_WHITE);
        }
        if (weatherVariant == 1) {
          display.fillCircle(64, 54, 6, SSD1306_WHITE);
          display.fillCircle(64, 45, 4, SSD1306_WHITE);
          display.drawPixel(63, 44, SSD1306_BLACK);
          display.drawPixel(65, 44, SSD1306_BLACK);
        }
      } else {
        int shift = (int)(sin(now / 600.0f) * 14.0f);
        drawCloudShape(34 + shift, 8);
        drawCloudShape(94 - shift, 8);
        if ((weatherCode >= 700 && weatherCode < 800) || weatherVariant == 1) {
          display.drawFastHLine(10 + shift, 30, 108, SSD1306_BLACK);
          display.drawFastHLine(16 - shift, 40, 96, SSD1306_BLACK);
        }
      }
      break;
    }

    // --- FINESTRA METEO MAC OS PRO (4 PAGINE SWIPE SX<->DX: Attuale / 6 Ore / Dettagli / 3 Giorni!) ---
    case MOOD_WEATHER: {
      display.invertDisplay(false);
      if (weatherPageIdx == 1) {
        // PAGINA 2/4: PREVISIONI PROSSIME 6 ORE (+1h, +3h, +5h & Avviso Ombrellino!)
        display.drawRect(3, 10, 122, 52, SSD1306_WHITE);
        display.fillRect(4, 11, 120, 9, SSD1306_WHITE);
        display.setTextSize(1);
        display.setTextColor(SSD1306_BLACK);
        display.setCursor(6, 12);
        display.print("PROSSIME 6 ORE");
        display.setCursor(104, 12);
        display.print("2/4");
        if (!hourlyValid) {
          display.setTextColor(SSD1306_WHITE);
          display.setCursor(14, 34);
          display.print("ATTESA OPEN-METEO");
        } else {
          int slots[3] = {0, 2, 4};
          if (rainInHours == 2) slots[1] = 1;
          else if (rainInHours == 4) slots[1] = 3;
          else if (rainInHours == 6) slots[2] = 5;
          static const int colCx[3] = {23, 64, 104};
          display.drawFastVLine(43, 20, 32, SSD1306_WHITE);
          display.drawFastVLine(84, 20, 32, SSD1306_WHITE);
          display.setTextColor(SSD1306_WHITE);
          for (int c = 0; c < 3; c++) {
            int idx = slots[c];
            int cx = colCx[c];
            char hb[6], tb[8];
            snprintf(hb, sizeof(hb), "%02dh", (int)hourlyHour[idx]);
            display.setCursor(cx - 9, 21);
            display.print(hb);
            drawMiniWeatherIcon(cx, 34, hourlyCode[idx], now);
            snprintf(tb, sizeof(tb), "%dC", (int)hourlyTemp[idx]);
            int tw = (int)strlen(tb) * 6;
            display.setCursor(cx - tw / 2, 44);
            display.print(tb);
          }
          display.drawFastHLine(4, 52, 120, SSD1306_WHITE);
          char footBuf[22];
          if (rainInHours > 0) snprintf(footBuf, sizeof(footBuf), "PIOGGIA %dH %u%%", (int)rainInHours, (unsigned)rainAlertProb);
          else                 snprintf(footBuf, sizeof(footBuf), "6H ASCIUTTO OK");
          display.setCursor(6, 54);
          display.print(footBuf);
          for (int p = 0; p < 4; p++) {
            int px = 98 + p * 6;
            if (p == 1) display.fillCircle(px, 57, 2, SSD1306_WHITE);
            else        display.drawCircle(px, 57, 1, SSD1306_WHITE);
          }
        }
        break;
      } else if (weatherPageIdx == 2) {
        // PAGINA 3/4: DETTAGLI LIVE (Percepita, Vento, Pressione, UV, Min/Max, Alba/Tramonto!)
        display.drawRect(3, 10, 122, 52, SSD1306_WHITE);
        display.fillRect(4, 11, 120, 9, SSD1306_WHITE);
        display.setTextSize(1);
        display.setTextColor(SSD1306_BLACK);
        display.setCursor(6, 12);
        display.print("DETTAGLI METEO");
        display.setCursor(104, 12);
        display.print("3/4");
        display.setTextColor(SSD1306_WHITE);
        if (!weatherValid) {
          display.setCursor(14, 34);
          display.print("ATTESA DATI METEO");
        } else {
          char b1[22], b2[22], b3[22], b4[22];
          snprintf(b1, sizeof(b1), "PERC:%dC  UV:%.1f", (int)lroundf(weatherFeelsLike), weatherUvMax);
          snprintf(b2, sizeof(b2), "VENTO:%dkm/h %dhP", (int)lroundf(weatherWindKmh), (int)weatherPressure);
          snprintf(b3, sizeof(b3), "OGGI:%d..%dC U:%d%%", (int)todayTempMin, (int)todayTempMax, weatherHum);
          if (sunriseTime > 0 && sunsetTime > 0) {
            struct tm srTm, ssTm;
            localtime_r(&sunriseTime, &srTm);
            localtime_r(&sunsetTime, &ssTm);
            snprintf(b4, sizeof(b4), "AL %02d:%02d TR %02d:%02d", srTm.tm_hour, srTm.tm_min, ssTm.tm_hour, ssTm.tm_min);
          } else {
            snprintf(b4, sizeof(b4), "< SWIPE PAGINE >");
          }
          display.setCursor(6, 22); display.print(b1);
          display.setCursor(6, 31); display.print(b2);
          display.setCursor(6, 40); display.print(b3);
          display.setCursor(6, 49); display.print(b4);
          for (int p = 0; p < 4; p++) {
            int px = 98 + p * 6;
            if (p == 2) display.fillCircle(px, 58, 2, SSD1306_WHITE);
            else        display.drawCircle(px, 58, 1, SSD1306_WHITE);
          }
        }
        break;
      } else if (weatherPageIdx == 3) {
        // PAGINA 4/4: PROSSIMI 3 GIORNI (Giorno, Icona, Min/Max °C, % Pioggia!)
        display.drawRect(3, 10, 122, 52, SSD1306_WHITE);
        display.fillRect(4, 11, 120, 9, SSD1306_WHITE);
        display.setTextSize(1);
        display.setTextColor(SSD1306_BLACK);
        display.setCursor(6, 12);
        display.print("PROSSIMI 3 GG");
        display.setCursor(104, 12);
        display.print("4/4");
        display.setTextColor(SSD1306_WHITE);
        if (!dailyValid) {
          display.setCursor(14, 34);
          display.print("ATTESA OPEN-METEO");
        } else {
          static const char* gIT[7] = {"DOM", "LUN", "MAR", "MER", "GIO", "VEN", "SAB"};
          static const int colCx[3] = {23, 64, 104};
          display.drawFastVLine(43, 20, 32, SSD1306_WHITE);
          display.drawFastVLine(84, 20, 32, SSD1306_WHITE);
          for (int c = 0; c < 3; c++) {
            int cx = colCx[c];
            display.setCursor(cx - 9, 21);
            display.print(gIT[dailyWday[c] % 7]);
            drawMiniWeatherIcon(cx, 34, dailyCode[c], now);
            char tb[10];
            snprintf(tb, sizeof(tb), "%d/%d", (int)dailyMin[c], (int)dailyMax[c]);
            int tw = (int)strlen(tb) * 6;
            display.setCursor(cx - tw / 2, 44);
            display.print(tb);
          }
          display.drawFastHLine(4, 52, 120, SSD1306_WHITE);
          char pb[22];
          snprintf(pb, sizeof(pb), "P:%u%% %u%% %u%%", (unsigned)dailyProb[0], (unsigned)dailyProb[1], (unsigned)dailyProb[2]);
          display.setCursor(6, 54);
          display.print(pb);
          for (int p = 0; p < 4; p++) {
            int px = 98 + p * 6;
            if (p == 3) display.fillCircle(px, 57, 2, SSD1306_WHITE);
            else        display.drawCircle(px, 57, 1, SSD1306_WHITE);
          }
        }
        break;
      }

      // PAGINA 1/4: METEO ATTUALE CLASSIC MAC OS (con 4 pallini pagina in basso a destra)
      int winShakeX = (weatherValid && weatherCode >= 200 && weatherCode < 300 && (now % 1100) < 180) ? random(-1, 2) : 0;

      display.drawRect(winShakeX, 0, 128, 64, SSD1306_WHITE);
      display.fillRect(winShakeX, 0, 128, 12, SSD1306_WHITE);
      display.fillRect(3 + winShakeX, 3, 6, 6, SSD1306_BLACK);

      display.setTextSize(1);
      display.setTextColor(SSD1306_BLACK);
      String cityUpper = String(savedCity);
      cityUpper.toUpperCase();
      display.setCursor(14 + winShakeX, 2);
      display.print(cityUpper);

      display.setTextColor(SSD1306_WHITE);

      if (!weatherValid) {
        display.setCursor(14, 24);
        display.print(WiFi.status() == WL_CONNECTED ? weatherDesc : "WIFI OFFLINE");
        display.setCursor(14, 38);
        display.print("AP: MacPlus-Pet");
      } else {
        display.drawRect(4 + winShakeX, 15, 40, 36, SSD1306_WHITE);
        drawCustomWeatherScene(24 + winShakeX, 33, weatherCode, isWeatherDaytime(), weatherVariant, now);

        display.setTextSize(2);
        display.setCursor(49 + winShakeX, 17);
        display.print(String(weatherTemp, 1));
        display.setTextSize(1);
        display.print("C");

        display.setCursor(49 + winShakeX, 36);
        display.print(weatherDesc);
        display.setCursor(49 + winShakeX, 46);
        display.print("UMID: " + String(weatherHum) + "%");
      }

      struct tm timeinfo;
      if (getFastLocalTime(timeinfo)) {
        char timeBuf[6];
        strftime(timeBuf, sizeof(timeBuf), "%H:%M", &timeinfo);
        display.setTextSize(1);
        display.setCursor(9 + winShakeX, 53);
        display.print(timeBuf);
      }
      for (int p = 0; p < 4; p++) {
        int px = 98 + p * 6;
        if (p == 0) display.fillCircle(px, 57, 2, SSD1306_WHITE);
        else        display.drawCircle(px, 57, 1, SSD1306_WHITE);
      }
      break;
    }

    // --- OCCHI SORPRESI (sveglia, doppio colpetto, gag) ---
    case MOOD_SURPRISED: {
      int radius = min(12, h / 2);
      // Sopracciglia alte inarcate
      display.drawFastHLine(leftX + 6, max(1, eyeY - 7), w - 12, SSD1306_WHITE);
      display.drawFastHLine(leftX + 4, max(2, eyeY - 6), w - 8, SSD1306_WHITE);
      display.drawFastHLine(rightX + 6, max(1, eyeY - 7), w - 12, SSD1306_WHITE);
      display.drawFastHLine(rightX + 4, max(2, eyeY - 6), w - 8, SSD1306_WHITE);
      // Occhi spalancati
      display.fillRoundRect(leftX, eyeY, w, h, radius, SSD1306_WHITE);
      display.fillRoundRect(rightX, eyeY, w, h, radius, SSD1306_WHITE);
      // Pupille piccolissime da spavento/stupore
      display.fillCircle(leftX + (w / 2), baseCenterY, 3, SSD1306_BLACK);
      display.fillCircle(rightX + (w / 2), baseCenterY, 3, SSD1306_BLACK);
      display.drawPixel(leftX + (w / 2) - 1, baseCenterY - 1, SSD1306_WHITE);
      display.drawPixel(rightX + (w / 2) - 1, baseCenterY - 1, SSD1306_WHITE);
      // Linee di stupore negli angoli durante il primo istante
      if (elapsed < 750) {
        display.drawLine(3, 8, 12, 14, SSD1306_WHITE);
        display.drawLine(124, 8, 115, 14, SSD1306_WHITE);
        display.drawLine(3, 24, 10, 26, SSD1306_WHITE);
        display.drawLine(124, 24, 117, 26, SSD1306_WHITE);
      }
      break;
    }

    // --- OCCHI ASSONNATI CON ZZZ ---
    case MOOD_SLEEPY: {
      int radius = min(8, h / 2);
      display.fillRoundRect(leftX, eyeY + 3, w, h, radius, SSD1306_WHITE);
      display.fillRoundRect(rightX, eyeY + 3, w, h, radius, SSD1306_WHITE);
      // Palpebre pesanti inclinate
      display.fillRect(leftX - 1, eyeY, w + 2, 5, SSD1306_BLACK);
      display.fillRect(rightX - 1, eyeY, w + 2, 5, SSD1306_BLACK);
      display.drawFastHLine(leftX + 1, eyeY + 5, w - 2, SSD1306_WHITE);
      display.drawFastHLine(rightX + 1, eyeY + 5, w - 2, SSD1306_WHITE);
      if (h > 8) {
        display.fillCircle(leftX + (w / 2), baseCenterY + 3, 4, SSD1306_BLACK);
        display.fillCircle(rightX + (w / 2), baseCenterY + 3, 4, SSD1306_BLACK);
      }
      // Zzz fluttuanti in alto a destra
      int zOff = (now / 90) % 16;
      display.setTextSize(1);
      display.setTextColor(SSD1306_WHITE);
      display.setCursor(108 + (int)(sin(now / 350.0f) * 2.0f), 18 - zOff);
      display.print("z");
      display.setCursor(116, 12 - ((zOff + 8) % 16));
      display.print("Z");
      break;
    }

    // --- SONNO PROFONDO NOTTURNO (occhi chiusi rilassati + respiro + Zzz) ---
    case MOOD_ASLEEP: {
      int breathY = (int)round(lookY);
      // Archi chiusi verso il basso (palpebre addormentate U  U)
      display.fillCircle(38, 34 + breathY, 15, SSD1306_WHITE);
      display.fillCircle(38, 28 + breathY, 15, SSD1306_BLACK);
      display.fillCircle(90, 34 + breathY, 15, SSD1306_WHITE);
      display.fillCircle(90, 28 + breathY, 15, SSD1306_BLACK);

      // Piccola falce di luna in alto a sinistra
      display.fillCircle(12, 11, 6, SSD1306_WHITE);
      display.fillCircle(15, 9, 5, SSD1306_BLACK);

      // Tre Zzz che salgono dolcemente
      display.setTextSize(1);
      display.setTextColor(SSD1306_WHITE);
      int z1 = (now / 110) % 24;
      int z2 = ((now / 110) + 12) % 24;
      display.setCursor(106 + (int)(sin(now / 420.0f) * 3.0f), 28 - z1);
      display.print("z");
      display.setCursor(115 - (int)(sin(now / 420.0f) * 2.0f), 26 - z2);
      display.print("Z");
      break;
    }

    // --- OROLOGIO CLASSIC MAC OS (Doppio tap SX) + CAROSELLO GIOCHI CON SWIPE SX<->DX! ---
    case MOOD_CLOCK: {
      if (clockLauncherIdx >= 0) {
        // MINI-LAUNCHER GIOCHI CLASSIC MAC (y = 10..62): 0=Arcade A/B, 1=Simon Colori, 2=Magic 8-Ball
        display.drawRect(3, 10, 122, 52, SSD1306_WHITE);
        display.fillRect(4, 11, 120, 9, SSD1306_WHITE);
        display.setTextSize(1);
        display.setTextColor(SSD1306_BLACK);
        display.setCursor(6, 12);
        display.print("GIOCHI");
        struct tm lti;
        if (getFastLocalTime(lti)) {
          char lhh[8];
          snprintf(lhh, sizeof(lhh), "%02d:%02d", lti.tm_hour, lti.tm_min);
          display.setCursor(92, 12);
          display.print(lhh);
        }

        // Frecce animate < > ai lati per indicare swipe SX <-> DX
        int chv = ((now / 320) % 2 == 0) ? 0 : 1;
        display.setTextColor(SSD1306_WHITE);
        display.setCursor(7 - chv, 31);
        display.print("<");
        display.setCursor(115 + chv, 31);
        display.print(">");

        // Icona + nome gioco centrati (6 giochi: 0=Arcade, 1=Space Mac, 2=Breakout, 3=Acchiappa, 4=Simon, 5=Magic 8-Ball)
        if (clockLauncherIdx == 0) {
          // 0: Arcade A/B (mini Mac che salta un floppy!)
          int hop = ((now / 260) % 2 == 0) ? 0 : 2;
          display.drawRoundRect(46, 23 - hop, 13, 14, 2, SSD1306_WHITE);
          display.drawRect(49, 25 - hop, 7, 5, SSD1306_WHITE);
          display.drawFastHLine(50, 34 - hop, 5, SSD1306_WHITE);
          display.drawRect(71, 29, 9, 9, SSD1306_WHITE);
          display.fillRect(73, 29, 5, 3, SSD1306_WHITE);
          display.drawFastHLine(42, 38, 44, SSD1306_WHITE);
          display.setCursor(34, 41);
          display.print("ARCADE A/B");
        } else if (clockLauncherIdx == 1) {
          // 1: Space Mac (navicella + alieno + raggio laser!)
          int ax = 59 + (((now / 320) % 2 == 0) ? -2 : 2);
          display.fillRect(ax, 23, 10, 4, SSD1306_WHITE);
          display.drawPixel(ax + 2, 22, SSD1306_WHITE);
          display.drawPixel(ax + 7, 22, SSD1306_WHITE);
          display.drawPixel(ax + 2, 24, SSD1306_BLACK);
          display.drawPixel(ax + 7, 24, SSD1306_BLACK);
          display.drawFastVLine(64, 29, 3, SSD1306_WHITE);
          display.fillTriangle(64, 33, 57, 38, 71, 38, SSD1306_WHITE);
          display.setCursor(37, 41);
          display.print("SPACE MAC");
        } else if (clockLauncherIdx == 2) {
          // 2: Breakout Mac (mattoncini + pallina + racchetta!)
          for (int c = 0; c < 4; c++) {
            display.fillRect(45 + c * 10, 23, 8, 3, SSD1306_WHITE);
            if (c != 1) display.drawRect(45 + c * 10, 27, 8, 3, SSD1306_WHITE);
          }
          int bx = 60 + (((now / 240) % 2 == 0) ? -3 : 3);
          display.fillRect(bx, 32, 3, 3, SSD1306_WHITE);
          display.fillRect(54, 37, 20, 2, SSD1306_WHITE);
          display.setCursor(28, 41);
          display.print("BREAKOUT MAC");
        } else if (clockLauncherIdx == 3) {
          // 3: Acchiappa Floppy (floppy che cade nel cestino!)
          int fy = 22 + (int)((now / 180) % 6);
          display.drawRect(60, fy, 8, 8, SSD1306_WHITE);
          display.fillRect(62, fy, 4, 3, SSD1306_WHITE);
          display.drawFastHLine(54, 38, 20, SSD1306_WHITE);
          display.drawFastVLine(54, 34, 5, SSD1306_WHITE);
          display.drawFastVLine(73, 34, 5, SSD1306_WHITE);
          display.setCursor(34, 41);
          display.print("ACCHIAPPA!");
        } else if (clockLauncherIdx == 4) {
          // 4: Simon 5 Colori (anello a 4 quadranti lampeggiante)
          int q = (int)((now / 280) % 4);
          display.drawCircle(64, 30, 8, SSD1306_WHITE);
          display.drawFastHLine(56, 30, 17, SSD1306_WHITE);
          display.drawFastVLine(64, 22, 17, SSD1306_WHITE);
          if (q == 0)      display.fillRect(58, 24, 5, 5, SSD1306_WHITE);
          else if (q == 1) display.fillRect(66, 24, 5, 5, SSD1306_WHITE);
          else if (q == 2) display.fillRect(66, 32, 5, 5, SSD1306_WHITE);
          else             display.fillRect(58, 32, 5, 5, SSD1306_WHITE);
          display.setCursor(28, 41);
          display.print("SIMON COLORI");
        } else {
          // 5: Magic 8-Ball
          display.drawCircle(64, 30, 9, SSD1306_WHITE);
          display.fillCircle(64, 30, 5, SSD1306_WHITE);
          display.setTextColor(SSD1306_BLACK);
          display.setCursor(62, 27);
          display.print("8");
          display.setTextColor(SSD1306_WHITE);
          display.setCursor(28, 41);
          display.print("MAGIC 8-BALL");
        }

        // Barra inferiore con istruzione "1xTAP:GIOCA" + 6 pallini pagina
        display.drawFastHLine(4, 51, 120, SSD1306_WHITE);
        display.setCursor(7, 53);
        display.print("1xTAP:GIOCA");
        for (int p = 0; p < 6; p++) {
          int px = 86 + p * 6;
          if (p == clockLauncherIdx) display.fillCircle(px, 56, 2, SSD1306_WHITE);
          else                       display.drawCircle(px, 56, 1, SSD1306_WHITE);
        }
        break;
      }

      drawMacWindowFrame("OROLOGIO");
      struct tm ti;
      if (!getFastLocalTime(ti)) {
        display.setTextSize(1);
        display.setCursor(18, 28);
        display.print("ATTESA ORA NTP");
        display.setCursor(22, 42);
        display.print(WiFi.status() == WL_CONNECTED ? "SYNC IN CORSO..." : "WIFI OFFLINE");
      } else {
        static const char* giorniIT[] = {"DOM", "LUN", "MAR", "MER", "GIO", "VEN", "SAB"};
        static const char* mesiIT[]   = {"GEN", "FEB", "MAR", "APR", "MAG", "GIU",
                                         "LUG", "AGO", "SET", "OTT", "NOV", "DIC"};
        char hhBuf[3], mmBuf[3];
        snprintf(hhBuf, sizeof(hhBuf), "%02d", ti.tm_hour);
        snprintf(mmBuf, sizeof(mmBuf), "%02d", ti.tm_min);

        display.setTextSize(3);
        display.setCursor(19, 17);
        display.print(hhBuf);
        display.print(((now / 500) % 2 == 0) ? ":" : " ");
        display.print(mmBuf);

        // Data in italiano + stato Pomodoro o temperatura
        display.setTextSize(1);
        char dateBuf[16];
        snprintf(dateBuf, sizeof(dateBuf), "%s %02d %s",
                 giorniIT[ti.tm_wday % 7], ti.tm_mday, mesiIT[ti.tm_mon % 12]);
        display.setCursor(8, 44);
        display.print(dateBuf);

        if (weatherValid) {
          display.setCursor(82, 44);
          display.print(String(weatherTemp, 1) + "C");
        }
        // Alterna in basso IP locale, hint Giochi (con Doppio Touch), stato Sveglia e Pomodoro
        display.setCursor(8, 54);
        int rotMax = (alarmEnabled || alarmSnoozeActive) ? 3 : 2;
        if (dualTouchEnabled) rotMax++;
        int rotSlot = (int)((now / 2200) % rotMax);
        if (rotSlot == 0 && WiFi.status() == WL_CONNECTED) {
          display.print(WiFi.localIP().toString());
        } else if (dualTouchEnabled && rotSlot == (rotMax - 1)) {
          display.print("SWIPE: GIOCHI!");
        } else if (rotSlot == 2 && (alarmEnabled || alarmSnoozeActive)) {
          if (alarmSnoozeActive) {
            display.print("SNOOZE 5m ATTIVO");
          } else {
            display.print("SVEGLIA ");
            display.print(formatHHMM(alarmTimeMin));
          }
        } else {
          display.print(pomodoroActive ? "2xTAP: STOP POMO" : "2xTAP: POMODORO");
        }
      }
      break;
    }

    // --- TIMER POMODORO STILE MAC OS (25m / 5m) ---
    case MOOD_POMODORO: {
      drawMacWindowFrame(pomodoroBreak ? "PAUSA!" : "POMODORO");
      unsigned long remMs = 0;
      if (pomodoroActive && (long)(pomodoroEndTime - now) > 0) {
        remMs = pomodoroEndTime - now;
      }
      unsigned long remSec = remMs / 1000UL;
      int mins = remSec / 60;
      int secs = remSec % 60;
      char timerBuf[8];
      snprintf(timerBuf, sizeof(timerBuf), "%02d:%02d", mins, secs);

      // Piccola icona pomodoro a sinistra
      display.fillCircle(20, 33, 9, SSD1306_WHITE);
      display.fillCircle(20, 33, 6, SSD1306_BLACK);
      display.fillCircle(20, 33, 3, SSD1306_WHITE);
      display.drawLine(20, 23, 20, 19, SSD1306_WHITE);
      display.drawLine(17, 22, 23, 22, SSD1306_WHITE);

      display.setTextSize(2);
      display.setCursor(38, 24);
      display.print(timerBuf);

      // Barra di avanzamento Classic Mac OS
      unsigned long totalDur = pomodoroBreak ? POMODORO_BREAK_MS : POMODORO_WORK_MS;
      float pct = 1.0f - ((float)remMs / (float)totalDur);
      pct = constrain(pct, 0.0f, 1.0f);
      display.drawRect(10, 48, 108, 9, SSD1306_WHITE);
      int fillW = (int)(pct * 104.0f);
      if (fillW > 0) display.fillRect(12, 50, fillW, 5, SSD1306_WHITE);
      break;
    }

    // --- FESTIVITÀ AUTOMATICHE (Calendario NTP + Pasqua/Carnevale auto-calcolati — tutte in y=10..62!) ---
    case MOOD_HOLIDAY: {
      uint8_t hol = (forcedHoliday > 0) ? forcedHoliday : getActiveHoliday();
      if (hol == 0) hol = 9; // Fallback natalizio se lanciato manualmente senza NTP
      uint8_t v2 = holidayVariant % 2;

      if (hol == 1) {
        // 1. CAPODANNO (1-3 Gennaio): Fuochi d'artificio OPPURE Calici che brindano!
        if (v2 == 0) {
          int r1 = 3 + ((now / 38) % 16);
          int r2 = 3 + (((now / 38) + 8) % 16);
          int r3 = 2 + (((now / 45) + 5) % 12);
          for (int a = 0; a < 8; a++) {
            float ang = a * (PI / 4.0f);
            display.drawLine(28, 26, 28 + (int)(cos(ang) * r1), 26 + (int)(sin(ang) * r1), SSD1306_WHITE);
            display.drawLine(100, 25, 100 + (int)(cos(ang) * r2), 25 + (int)(sin(ang) * r2), SSD1306_WHITE);
            display.drawPixel(64 + (int)(cos(ang) * r3), 20 + (int)(sin(ang) * r3), SSD1306_WHITE);
          }
          display.setTextSize(1);
          display.setTextColor(SSD1306_WHITE);
          display.setCursor(34, 49);
          display.print("BUON ANNO!");
        } else {
          // Calici che brindano ("CIN CIN!") + bollicine!
          int clink = (int)(fabs(sin(now / 260.0f)) * 5.0f);
          int gxL = 44 + clink, gxR = 76 - clink;
          display.drawRect(gxL, 22, 10, 14, SSD1306_WHITE);
          display.fillRect(gxL + 2, 27, 6, 8, SSD1306_WHITE);
          display.drawFastVLine(gxL + 5, 36, 10, SSD1306_WHITE);
          display.drawFastHLine(gxL + 1, 46, 9, SSD1306_WHITE);
          display.drawRect(gxR, 22, 10, 14, SSD1306_WHITE);
          display.fillRect(gxR + 2, 27, 6, 8, SSD1306_WHITE);
          display.drawFastVLine(gxR + 5, 36, 10, SSD1306_WHITE);
          display.drawFastHLine(gxR + 1, 46, 9, SSD1306_WHITE);
          if (clink >= 3) drawStar(64, 18, 6, 2, now / 160.0f);
          for (int i = 0; i < 6; i++) {
            int by = 44 - ((now / 45 + i * 7) % 30);
            display.drawPixel(24 + i * 16, by, SSD1306_WHITE);
          }
          display.setTextSize(1);
          display.setTextColor(SSD1306_WHITE);
          display.setCursor(40, 52);
          display.print("CIN CIN!!");
        }
      } else if (hol == 2) {
        // 2. BEFANA / EPIFANIA (4-6 Gennaio): Befana in volo sulla scopa OPPURE Calza piena di dolcetti!
        if (v2 == 0) {
          // Befana che vola sulla scopa sotto la luna e le stelle!
          int bx = -30 + (int)((elapsed * 175UL) / max(1UL, stateDuration));
          int by = 26 + (int)(sin(now / 230.0f) * 4.0f);
          // Luna crescente a destra + stelline
          display.fillCircle(108, 19, 7, SSD1306_WHITE);
          display.fillCircle(111, 17, 6, SSD1306_BLACK);
          for (int i = 0; i < 6; i++) {
            if (((now / 200) + i) % 2 == 0) display.drawPixel(10 + i * 18, 13 + (i % 2) * 5, SSD1306_WHITE);
          }
          // Scopa (manico + paglia dietro)
          display.drawLine(bx, by + 8, bx + 28, by + 5, SSD1306_WHITE);
          display.drawLine(bx, by + 9, bx + 28, by + 6, SSD1306_WHITE);
          display.fillTriangle(bx, by + 8, bx - 9, by + 4, bx - 9, by + 13, SSD1306_WHITE);
          // Scia magica di stelline dietro la scopa!
          for (int s = 1; s <= 4; s++) {
            int sx = bx - 10 - s * 6;
            if (sx > 2 && sx < 126) display.drawPixel(sx, by + 8 + ((s % 2 == 0) ? -2 : 2), SSD1306_WHITE);
          }
          // Befana con mantello, sacco regali e cappello a punta!
          display.fillCircle(bx + 9, by + 3, 4, SSD1306_WHITE);  // Sacco regali/caramelle
          display.fillTriangle(bx + 12, by + 7, bx + 21, by + 7, bx + 16, by - 1, SSD1306_WHITE); // Mantello
          display.fillCircle(bx + 18, by - 3, 3, SSD1306_WHITE); // Testa
          display.fillTriangle(bx + 13, by - 5, bx + 23, by - 5, bx + 16, by - 13, SSD1306_WHITE); // Cappello a punta
          // Tetti e camini in basso (y=50..62)
          display.drawFastHLine(0, 62, 128, SSD1306_WHITE);
          for (int tx = 10; tx < 118; tx += 34) {
            display.drawRect(tx, 54, 18, 8, SSD1306_WHITE);
            display.drawTriangle(tx - 2, 54, tx + 20, 54, tx + 9, 48, SSD1306_WHITE);
            display.fillRect(tx + 14, 47, 3, 5, SSD1306_WHITE); // Camino!
          }
        } else {
          // Calza della Befana dondolante piena di caramelle & stelline!
          int sw = (int)(sin(now / 260.0f) * 3.0f);
          int cx = 38 + sw;
          // Bordo bianco + gamba della calza + piede
          display.fillRoundRect(cx - 2, 16, 20, 6, 2, SSD1306_WHITE);
          display.drawRoundRect(cx, 22, 16, 20, 2, SSD1306_WHITE);
          display.fillRoundRect(cx, 38, 26, 13, 6, SSD1306_WHITE);
          display.fillCircle(cx + 22, 44, 3, SSD1306_BLACK); // Punta decorativa
          // Caramelle e bastoncino che sbucano da sopra la calza!
          display.drawCircle(cx + 4, 13, 3, SSD1306_WHITE);
          display.drawCircle(cx + 13, 12, 3, SSD1306_WHITE);
          drawStar(20, 24, 5, 2, now / 200.0f);
          drawStar(108, 22, 5, 2, -now / 200.0f);
          display.setTextSize(1);
          display.setTextColor(SSD1306_WHITE);
          display.setCursor(70, 24); display.print("EVVIVA");
          display.setCursor(70, 36); display.print("LA");
          display.setCursor(66, 48); display.print("BEFANA!");
        }
      } else if (hol == 3) {
        // 3. COMPLEANNO MACINTOSH 1984 (24 Gennaio — inquadrato in y=10..62!)
        display.drawRoundRect(44, 18, 40, 32, 4, SSD1306_WHITE);
        display.drawRoundRect(49, 22, 30, 18, 2, SSD1306_WHITE);
        display.fillRect(56, 26, 2, 4, SSD1306_WHITE);
        display.fillRect(70, 26, 2, 4, SSD1306_WHITE);
        display.drawFastHLine(58, 35, 12, SSD1306_WHITE);
        // 3 candeline accese sopra il Mac (y=10..18)
        int flame = ((now / 120) % 2 == 0) ? 1 : 0;
        for (int c = 0; c < 3; c++) {
          int kx = 54 + c * 10;
          display.drawFastVLine(kx, 13, 5, SSD1306_WHITE);
          display.fillCircle(kx + ((c % 2 == 0) ? flame : -flame), 11, 1, SSD1306_WHITE);
        }
        drawStar(22, 26, 5, 2, now / 220.0f);
        drawStar(106, 26, 5, 2, -now / 220.0f);
        display.setTextSize(1);
        display.setTextColor(SSD1306_WHITE);
        display.setCursor(22, 53);
        display.print("HAPPY MAC 1984!");
      } else if (hol == 4) {
        // 4. SAN VALENTINO (12-15 Febbraio): Occhi a cuore OPPURE Freccia di Cupido!
        if (v2 == 0) {
          float pulse = sin((now % 650) / 650.0f * PI);
          int r = 12 + (int)(pulse * 3.0f);
          drawHeart(38, 36, r);
          drawHeart(90, 36, r);
          for (int i = 0; i < 6; i++) {
            int hy = max(12, (int)weatherDropY[i]);
            drawHeart((int)weatherDropX[i], hy, 3);
          }
        } else {
          // Grande cuore al centro colpito dalla freccia di Cupido + "TI AMO!"
          int hit = (elapsed > 1400) ? 1 : 0;
          int pulse = hit ? (((now / 220) % 2 == 0) ? 2 : 0) : 0;
          drawHeart(64, 34, 13 + pulse);
          int ax = hit ? 64 : (-10 + (int)((elapsed * 74UL) / 1400UL));
          display.drawLine(ax - 24, 24, ax + 22, 40, SSD1306_WHITE);
          display.drawLine(ax - 24, 25, ax + 22, 41, SSD1306_WHITE);
          display.fillTriangle(ax + 24, 41, ax + 17, 36, ax + 19, 44, SSD1306_WHITE); // Punta freccia
          display.drawLine(ax - 24, 24, ax - 29, 21, SSD1306_WHITE); // Piume
          display.drawLine(ax - 24, 24, ax - 28, 29, SSD1306_WHITE);
          display.setTextSize(1);
          display.setTextColor(SSD1306_WHITE);
          display.setCursor(43, 52);
          display.print("TI AMO!");
        }
      } else if (hol == 5) {
        // 5. CARNEVALE (Auto-calcolato da Pasqua!): Maschera Veneziana OPPURE Cappello da Giullare!
        if (v2 == 0) {
          // Maschera veneziana festosa sugli occhi + pioggia di coriandoli!
          int bob = (int)(sin(now / 210.0f) * 2.0f);
          display.fillRoundRect(16, 20 + bob, 96, 26, 12, SSD1306_WHITE);
          display.fillTriangle(16, 24 + bob, 8, 15 + bob, 26, 20 + bob, SSD1306_WHITE);
          display.fillTriangle(112, 24 + bob, 120, 15 + bob, 102, 20 + bob, SSD1306_WHITE);
          display.fillCircle(64, 48 + bob, 9, SSD1306_BLACK); // Taglio naso
          // Fori occhi con pupille felici che guardano intorno
          display.fillRoundRect(26, 26 + bob, 28, 14, 6, SSD1306_BLACK);
          display.fillRoundRect(74, 26 + bob, 28, 14, 6, SSD1306_BLACK);
          int px = (int)(sin(now / 320.0f) * 4.0f);
          display.fillCircle(40 + px, 33 + bob, 3, SSD1306_WHITE);
          display.fillCircle(88 + px, 33 + bob, 3, SSD1306_WHITE);
          for (int i = 0; i < 12; i++) {
            int cy = max(11, (int)weatherDropY[i]);
            display.fillRect((int)weatherDropX[i], cy, 2, 2, SSD1306_WHITE);
          }
          display.setTextSize(1);
          display.setTextColor(SSD1306_WHITE);
          display.setCursor(34, 52);
          display.print("CARNEVALE!");
        } else {
          // Cappello da Giullare a 3 punte con campanellini dondolanti + occhi allegri!
          int sw = (int)(sin(now / 180.0f) * 4.0f);
          display.fillTriangle(44, 28, 64, 28, 28 + sw, 14, SSD1306_WHITE);
          display.fillTriangle(52, 28, 76, 28, 64, 11, SSD1306_WHITE);
          display.fillTriangle(64, 28, 84, 28, 100 - sw, 14, SSD1306_WHITE);
          display.fillCircle(28 + sw, 14, 3, SSD1306_WHITE);
          display.fillCircle(64, 11, 3, SSD1306_WHITE);
          display.fillCircle(100 - sw, 14, 3, SSD1306_WHITE);
          // Occhi felici sotto il cappello
          display.fillCircle(44, 42, 10, SSD1306_WHITE);
          display.fillCircle(44, 46, 9, SSD1306_BLACK);
          display.fillCircle(84, 42, 10, SSD1306_WHITE);
          display.fillCircle(84, 46, 9, SSD1306_BLACK);
          for (int i = 0; i < 10; i++) {
            display.fillRect((int)weatherDropX[i], max(11, (int)weatherDropY[i]), 2, 2, SSD1306_WHITE);
          }
          display.setTextSize(1);
          display.setTextColor(SSD1306_WHITE);
          display.setCursor(28, 53);
          display.print("EVVIVA FESTA!");
        }
      } else if (hol == 6) {
        // 6. PASQUA & PASQUETTA (Auto-calcolata ogni anno!): Coniglietto Pasquale OPPURE Uovo che si schiude con pulcino!
        if (v2 == 0) {
          // Coniglietto Pasquale che salta allegro + "BUONA PASQUA!"
          int hop = (int)(fabs(sin(now / 220.0f)) * 7.0f);
          int cy = 40 - hop;
          // Orecchie lunghe
          display.fillRoundRect(25, cy - 22, 6, 16, 3, SSD1306_WHITE);
          display.drawFastVLine(28, cy - 19, 10, SSD1306_BLACK);
          display.fillRoundRect(37, cy - 22, 6, 16, 3, SSD1306_WHITE);
          display.drawFastVLine(40, cy - 19, 10, SSD1306_BLACK);
          // Testa + corpicino + codina
          display.fillCircle(34, cy - 3, 9, SSD1306_WHITE);
          display.fillCircle(34, cy + 10, 10, SSD1306_WHITE);
          display.fillCircle(23, cy + 12, 3, SSD1306_WHITE);
          display.fillCircle(31, cy - 5, 1, SSD1306_BLACK);
          display.fillCircle(37, cy - 5, 1, SSD1306_BLACK);
          display.drawPixel(34, cy - 2, SSD1306_BLACK);
          // Uovo decorato accanto al coniglietto
          display.drawRoundRect(58, 42, 12, 16, 5, SSD1306_WHITE);
          display.drawLine(59, 50, 64, 47, SSD1306_WHITE);
          display.drawLine(64, 47, 69, 50, SSD1306_WHITE);
          // Scritta festosa
          display.setTextSize(1);
          display.setTextColor(SSD1306_WHITE);
          display.setCursor(76, 22); display.print("BUONA");
          display.setCursor(74, 34); display.print("PASQUA!");
          drawStar(96, 50, 5, 2, now / 220.0f);
        } else {
          // Uovo di Pasqua decorato che trema -> si schiude e spunta il PULCINO!
          if (elapsed < 2200) {
            int sh = ((now / 75) % 2 == 0) ? -2 : 2;
            int ex = 64 + sh;
            display.drawCircle(ex, 40, 16, SSD1306_WHITE);
            display.drawCircle(ex, 35, 13, SSD1306_WHITE);
            // Decorazione a zig-zag dell'uovo
            display.drawLine(ex - 13, 38, ex - 6, 33, SSD1306_WHITE);
            display.drawLine(ex - 6, 33, ex, 38, SSD1306_WHITE);
            display.drawLine(ex, 38, ex + 6, 33, SSD1306_WHITE);
            display.drawLine(ex + 6, 33, ex + 13, 38, SSD1306_WHITE);
          } else {
            // Guscio aperto in basso + pulcino che spunta e sbatte le alette!
            float pop = min(1.0f, (elapsed - 2200) / 500.0f);
            int py = 36 - (int)(pop * 10.0f);
            int wing = ((now / 150) % 2 == 0) ? -3 : 2;
            display.fillCircle(64, py, 9, SSD1306_WHITE); // Testa pulcino
            display.drawPixel(61, py - 2, SSD1306_BLACK);
            display.drawPixel(67, py - 2, SSD1306_BLACK);
            display.fillTriangle(62, py + 1, 66, py + 1, 64, py + 4, SSD1306_BLACK); // Becco
            display.drawLine(55, py + 3, 47, py + wing, SSD1306_WHITE); // Aletta SX
            display.drawLine(73, py + 3, 81, py + wing, SSD1306_WHITE); // Aletta DX
            // Guscio spezzato sotto
            display.fillRoundRect(48, 41, 32, 16, 7, SSD1306_WHITE);
            display.fillTriangle(48, 41, 56, 46, 64, 41, SSD1306_BLACK);
            display.fillTriangle(64, 41, 72, 46, 80, 41, SSD1306_BLACK);
            drawStar(24, 24, 5, 2, now / 200.0f);
            drawStar(104, 24, 5, 2, -now / 200.0f);
            display.setTextSize(1);
            display.setTextColor(SSD1306_WHITE);
            display.setCursor(44, 54);
            display.print("PIO PIO!");
          }
        }
      } else if (hol == 7) {
        // 7. FERRAGOSTO / ESTATE (10-16 Agosto): Sole con occhiali da sole + onde del mare!
        float rot = now / 380.0f;
        int sx = 34, sy = 28;
        display.fillCircle(sx, sy, 10, SSD1306_WHITE);
        for (int r = 0; r < 8; r++) {
          float ang = rot + r * (PI / 4.0f);
          display.drawLine(sx + (int)(cos(ang) * 12), sy + (int)(sin(ang) * 12),
                           sx + (int)(cos(ang) * 16), sy + (int)(sin(ang) * 16), SSD1306_WHITE);
        }
        // Occhiali da sole fighi sul sole!
        display.fillRect(sx - 7, sy - 3, 6, 4, SSD1306_BLACK);
        display.fillRect(sx + 1, sy - 3, 6, 4, SSD1306_BLACK);
        display.drawFastHLine(sx - 1, sy - 2, 2, SSD1306_BLACK);
        display.drawFastHLine(sx - 3, sy + 4, 6, SSD1306_BLACK);
        // Onde del mare animate in basso (y=48..60)
        for (int x = 4; x < 124; x += 2) {
          int wy1 = 51 + (int)(sin((x / 9.0f) + (now / 220.0f)) * 2.5f);
          int wy2 = 57 + (int)(sin((x / 9.0f) - (now / 260.0f)) * 2.5f);
          display.drawPixel(x, wy1, SSD1306_WHITE);
          display.drawPixel(x, wy2, SSD1306_WHITE);
        }
        display.setTextSize(1);
        display.setTextColor(SSD1306_WHITE);
        display.setCursor(66, 20); display.print("BUONA");
        display.setCursor(64, 32); display.print("ESTATE!");
      } else if (hol == 8) {
        // 8. HALLOWEEN (25-31 Ottobre): Zucca Jack-o'-Lantern + pipistrelli OPPURE Fantasmino "BOO!!"
        if (v2 == 0) {
          int flick = ((now / 110) % 3 == 0) ? 1 : 0;
          display.drawCircle(64, 39, 19, SSD1306_WHITE);
          display.drawCircle(56, 39, 16, SSD1306_WHITE);
          display.drawCircle(72, 39, 16, SSD1306_WHITE);
          display.fillRect(62, 15, 5, 6, SSD1306_WHITE); // Picciolo
          if (!flick) {
            display.fillTriangle(50, 35, 58, 35, 54, 28, SSD1306_WHITE);
            display.fillTriangle(70, 35, 78, 35, 74, 28, SSD1306_WHITE);
          } else {
            display.drawTriangle(50, 35, 58, 35, 54, 28, SSD1306_WHITE);
            display.drawTriangle(70, 35, 78, 35, 74, 28, SSD1306_WHITE);
          }
          display.drawLine(50, 45, 57, 50, SSD1306_WHITE);
          display.drawLine(57, 50, 64, 45, SSD1306_WHITE);
          display.drawLine(64, 45, 71, 50, SSD1306_WHITE);
          display.drawLine(71, 50, 78, 45, SSD1306_WHITE);
          int batX = (now / 22) % 128;
          int wing = ((now / 85) % 2 == 0) ? -4 : 4;
          display.drawLine(batX - 7, 15 + wing, batX, 15, SSD1306_WHITE);
          display.drawLine(batX, 15, batX + 7, 15 + wing, SSD1306_WHITE);
        } else {
          // Fantasmino buffo fluttuante + "BOO!!"
          int gx = 38 + (int)(sin(now / 340.0f) * 8.0f);
          int gy = 26 + (int)(sin(now / 210.0f) * 4.0f);
          display.fillCircle(gx, gy, 13, SSD1306_WHITE);
          display.fillRect(gx - 13, gy, 27, 16, SSD1306_WHITE);
          // Fondo ondulato del lenzuolino
          for (int wv = 0; wv < 3; wv++) {
            display.fillCircle(gx - 9 + wv * 9, gy + 16, 4, SSD1306_BLACK);
          }
          // Occhi spettrali & boccuccia a O
          display.fillCircle(gx - 5, gy - 2, 3, SSD1306_BLACK);
          display.fillCircle(gx + 5, gy - 2, 3, SSD1306_BLACK);
          display.fillCircle(gx, gy + 6, 3, SSD1306_BLACK);
          display.setTextSize(2);
          display.setTextColor(SSD1306_WHITE);
          display.setCursor(68, 25 + (((now / 180) % 2 == 0) ? -2 : 2));
          display.print("BOO!");
        }
      } else {
        // 9. DICEMBRE / NATALE: 5 animazioni natalizie ricche a rotazione (tutte in y=10..62 per massima nitidezza!)
        uint8_t xmasVariant = holidayVariant % 5;
        if (xmasVariant == 0) {
          // 1. BABBO NATALE CON CAPPELLO & NEVE CHE SCENDE
          int bob = (int)(sin(now / 260.0f) * 2.0f);
          // Occhi felici in basso sotto il cappello
          display.fillRoundRect(leftX, 30, w, 28, 8, SSD1306_WHITE);
          display.fillRoundRect(rightX, 30, w, 28, 8, SSD1306_WHITE);
          int px = (int)(sin(now / 420.0f) * 3.0f);
          display.fillCircle(leftX + (w / 2) + px, 45, 5, SSD1306_BLACK);
          display.fillCircle(rightX + (w / 2) + px, 45, 5, SSD1306_BLACK);
          display.drawPixel(leftX + (w / 2) + px - 2, 43, SSD1306_WHITE);
          display.drawPixel(rightX + (w / 2) + px - 2, 43, SSD1306_WHITE);
          // Cappello di Babbo Natale ben visibile (y=10..27) con pompon dondolante!
          display.fillTriangle(42, 23, 86, 23, 66 + bob, 10, SSD1306_WHITE);
          display.fillRoundRect(36, 22, 56, 6, 3, SSD1306_WHITE);
          display.fillCircle(74 + bob * 2, 13, 4, SSD1306_WHITE);
          for (int i = 0; i < 12; i++) {
            display.fillCircle((int)weatherDropX[i], (int)weatherDropY[i], (i % 3 == 0) ? 1 : 0, SSD1306_WHITE);
          }
        } else if (xmasVariant == 1) {
          // 2. ALBERO DI NATALE CON STELLA ROTANTE, LUCI LAMPEGGIANTI & REGALI!
          // Stella lucente in cima (y=14)
          drawStar(64, 14, 6, 2, now / 260.0f);
          // 3 piani dell'abete (y=19..52)
          display.fillTriangle(64, 19, 49, 32, 79, 32, SSD1306_WHITE);
          display.fillTriangle(64, 27, 43, 42, 85, 42, SSD1306_WHITE);
          display.fillTriangle(64, 36, 37, 52, 91, 52, SSD1306_WHITE);
          // Tronco
          display.fillRect(60, 52, 8, 9, SSD1306_WHITE);
          // Luci natalizie alternate che lampeggiano sui rami!
          bool blinkA = ((now / 260) % 2 == 0);
          display.fillCircle(59, 28, 2, blinkA ? SSD1306_BLACK : SSD1306_WHITE);
          display.fillCircle(69, 30, 2, blinkA ? SSD1306_WHITE : SSD1306_BLACK);
          display.fillCircle(53, 38, 2, blinkA ? SSD1306_WHITE : SSD1306_BLACK);
          display.fillCircle(64, 37, 2, blinkA ? SSD1306_BLACK : SSD1306_WHITE);
          display.fillCircle(75, 39, 2, blinkA ? SSD1306_BLACK : SSD1306_WHITE);
          display.fillCircle(47, 48, 2, blinkA ? SSD1306_BLACK : SSD1306_WHITE);
          display.fillCircle(60, 47, 2, blinkA ? SSD1306_WHITE : SSD1306_BLACK);
          display.fillCircle(72, 48, 2, blinkA ? SSD1306_BLACK : SSD1306_WHITE);
          display.fillCircle(81, 49, 2, blinkA ? SSD1306_WHITE : SSD1306_BLACK);
          // 2 pacchetti regalo sotto l'albero
          display.drawRect(38, 54, 12, 8, SSD1306_WHITE);
          display.drawFastVLine(44, 54, 8, SSD1306_WHITE);
          display.drawFastHLine(38, 58, 12, SSD1306_WHITE);
          display.drawRect(78, 55, 11, 7, SSD1306_WHITE);
          display.drawFastVLine(83, 55, 7, SSD1306_WHITE);
          display.drawFastHLine(78, 58, 11, SSD1306_WHITE);
          // Neve ai lati
          for (int i = 0; i < 10; i++) {
            int sx = (int)weatherDropX[i];
            if (sx < 34 || sx > 94) display.fillCircle(sx, (int)weatherDropY[i], 1, SSD1306_WHITE);
          }
        } else if (xmasVariant == 2) {
          // 3. PUPAZZO DI NEVE CHE SALUTA + "BUON NATALE!"
          int wave = (int)(sin(now / 170.0f) * 6.0f);
          // Cappellino cilindro
          display.fillRect(28, 13, 12, 7, SSD1306_WHITE);
          display.fillRect(24, 19, 20, 2, SSD1306_WHITE);
          // Testa + corpo + base
          display.fillCircle(34, 27, 7, SSD1306_WHITE);
          display.fillCircle(34, 40, 10, SSD1306_WHITE);
          display.fillCircle(34, 54, 12, SSD1306_WHITE);
          // Occhietti + naso carota + bottoni
          display.drawPixel(31, 25, SSD1306_BLACK);
          display.drawPixel(37, 25, SSD1306_BLACK);
          display.drawFastHLine(34, 28, 5, SSD1306_BLACK);
          display.drawPixel(34, 38, SSD1306_BLACK);
          display.drawPixel(34, 43, SSD1306_BLACK);
          // Braccia rametti che salutano allegramente!
          display.drawLine(24, 39, 13, 32 - wave, SSD1306_WHITE);
          display.drawLine(44, 39, 55, 32 + wave, SSD1306_WHITE);
          // Scritta festosa a destra
          display.setTextSize(1);
          display.setTextColor(SSD1306_WHITE);
          display.setCursor(66, 22); display.print("BUON");
          display.setCursor(60, 34); display.print("NATALE!");
          drawStar(86, 50, 5, 2, now / 220.0f);
          for (int i = 0; i < 8; i++) {
            display.drawPixel((int)weatherDropX[i], (int)weatherDropY[i], SSD1306_WHITE);
          }
        } else if (xmasVariant == 3) {
          // 4. SLITTA DI BABBO NATALE & RENNA RUDOLPH NEL CIELO STELLATO!
          int sx = -38 + (int)((elapsed * 185UL) / max(1UL, stateDuration));
          int sy = 25 + (int)(sin(now / 260.0f) * 3.0f);
          // Scia di polvere di stelle dietro la slitta
          for (int t = 1; t <= 4; t++) {
            int tx = sx - t * 8;
            int ty = sy + 2 + ((t % 2 == 0) ? -2 : 2);
            if (tx >= 2 && tx < 126) display.drawPixel(tx, ty, SSD1306_WHITE);
          }
          // Slitta con pattino ricurvo + sacco regali + Babbo
          display.drawFastHLine(sx, sy + 10, 22, SSD1306_WHITE);
          display.drawPixel(sx + 22, sy + 9, SSD1306_WHITE);
          display.drawPixel(sx + 23, sy + 7, SSD1306_WHITE);
          display.fillRoundRect(sx + 2, sy + 3, 18, 6, 2, SSD1306_WHITE);
          display.fillCircle(sx + 7, sy + 1, 4, SSD1306_WHITE);  // Sacco regali
          display.fillCircle(sx + 15, sy, 3, SSD1306_WHITE);     // Testa Babbo
          // Redini
          display.drawLine(sx + 20, sy + 4, sx + 32, sy + 3, SSD1306_WHITE);
          // Renna Rudolph con corna & naso lampeggiante!
          int rx = sx + 34;
          int gallop = ((now / 120) % 2 == 0) ? 2 : -2;
          display.fillRoundRect(rx, sy + 2, 11, 5, 2, SSD1306_WHITE);
          display.fillCircle(rx + 11, sy, 3, SSD1306_WHITE);
          display.drawLine(rx + 10, sy - 3, rx + 8, sy - 7, SSD1306_WHITE);
          display.drawLine(rx + 11, sy - 3, rx + 13, sy - 7, SSD1306_WHITE);
          display.drawLine(rx + 2, sy + 7, rx + 1 - gallop, sy + 11, SSD1306_WHITE);
          display.drawLine(rx + 9, sy + 7, rx + 10 + gallop, sy + 11, SSD1306_WHITE);
          if ((now / 150) % 2 == 0) display.fillCircle(rx + 15, sy, 1, SSD1306_WHITE); // Naso Rudolph!
          // Tetti innevati e abeti in basso (y=50..63)
          display.drawFastHLine(0, 62, 128, SSD1306_WHITE);
          for (int bx = 6; bx < 122; bx += 28) {
            display.drawRect(bx, 54, 14, 8, SSD1306_WHITE);
            display.drawTriangle(bx - 2, 54, bx + 16, 54, bx + 7, 48, SSD1306_WHITE);
          }
          display.fillTriangle(26, 62, 34, 62, 30, 50, SSD1306_WHITE);
          display.fillTriangle(82, 62, 90, 62, 86, 50, SSD1306_WHITE);
          // Stelline nel cielo
          for (int i = 0; i < 6; i++) {
            if (((now / 220) + i) % 2 == 0) display.drawPixel(12 + i * 21, 13 + (i % 2) * 5, SSD1306_WHITE);
          }
        } else {
          // 5. PACCO REGALO CHE TREMA -> SI APRE A SORPRESA CON CUORE & "AUGURI!"
          if (elapsed < 2200) {
            int sh = ((now / 70) % 2 == 0) ? -2 : 2;
            int bx = 46 + sh;
            display.drawRect(bx, 28, 36, 30, SSD1306_WHITE);
            display.fillRect(bx - 2, 24, 40, 5, SSD1306_WHITE);
            display.fillRect(bx + 16, 24, 4, 34, SSD1306_WHITE);
            display.fillRect(bx, 41, 36, 4, SSD1306_WHITE);
            // Fiocco in cima
            display.drawCircle(bx + 14, 20, 4, SSD1306_WHITE);
            display.drawCircle(bx + 22, 20, 4, SSD1306_WHITE);
            drawStar(24, 24, 5, 2, now / 180.0f);
            drawStar(104, 24, 5, 2, -now / 180.0f);
          } else {
            float pop = min(1.0f, (elapsed - 2200) / 500.0f);
            int lidLift = (int)(pop * 14.0f);
            // Scatola aperta in basso
            display.drawRect(46, 38, 36, 22, SSD1306_WHITE);
            display.fillRect(62, 38, 4, 22, SSD1306_WHITE);
            // Coperchio saltato in aria di lato!
            display.fillRect(72, 24 - lidLift / 2, 34, 4, SSD1306_WHITE);
            // Cuore + stelle che esplodono fuori dal regalo!
            drawHeart(64, 34 - lidLift, 7 + ((now / 200) % 2));
            drawStar(26, 22, 6, 2, now / 180.0f);
            drawStar(104, 22, 6, 2, -now / 180.0f);
            display.setTextSize(1);
            display.setTextColor(SSD1306_WHITE);
            display.setCursor(43, 47);
            display.print("AUGURI!");
          }
        }
      }
      break;
    }

    // --- EMO MUSICA / DJ / VOCE WAV CON CUFFIE, BEAT & EQUALIZZATORE LIVE ---
    case MOOD_MUSIC: {
      int beat = (jukeboxPlaying || wavPlaying) ? (int)((audioVizLevel * 5) / 100) : (int)(fabs(sin(now / 180.0f)) * 4.0f);
      // Archetto cuffie stile EMO ben visibile in alto + padiglioni laterali
      display.drawCircle(64, 56 - beat / 2, 54, SSD1306_WHITE);
      display.drawCircle(64, 57 - beat / 2, 54, SSD1306_WHITE);
      display.fillRect(0, 30, 128, 34, SSD1306_BLACK);
      display.fillRoundRect(9, 25 - beat / 2, 9, 24, 3, SSD1306_WHITE);
      display.fillRoundRect(110, 25 - beat / 2, 9, 24, 3, SSD1306_WHITE);
      // Occhi felici che rimbalzano a ritmo
      int cxL = 42 + (int)(lookX * 0.4f);
      int cxR = 86 + (int)(lookX * 0.4f);
      int cy = 36 - beat;
      display.fillCircle(cxL, cy, 13, SSD1306_WHITE);
      display.fillCircle(cxL, cy + 7, 12, SSD1306_BLACK);
      display.fillCircle(cxR, cy, 13, SSD1306_WHITE);
      display.fillCircle(cxR, cy + 7, 12, SSD1306_BLACK);
      // Note musicali fluttuanti + barra Now Playing (iPhone/Android AMS, Jukebox o WAV!) + equalizzatore reale!
      int nOff = (now / 55) % 16;
      drawMusicNote(22, 22 - nOff);
      drawMusicNote(101, 24 - ((nOff + 8) % 16));
      if (jukeboxPlaying || wavPlaying) {
        // Equalizzatore live 7 barre guidato dall'ampiezza reale del segnale I2S!
        for (int b = 0; b < 7; b++) {
          int barH = 2 + (audioVizBands[b] * 9) / 100;
          display.fillRect(36 + b * 8, 50 - barH, 5, barH, SSD1306_WHITE);
        }
        // Titolo brano Jukebox (con tag [SOLO]/[BAND] in Concerto 2x 4+4!) o Clip WAV in basso
        char jbTitleBuf[24];
        if (wavPlaying) {
          strncpy(jbTitleBuf, wavDisplayTitle, sizeof(jbTitleBuf) - 1);
          jbTitleBuf[sizeof(jbTitleBuf) - 1] = '\0';
        } else if (jukeboxActiveRole == 1) {
          snprintf(jbTitleBuf, sizeof(jbTitleBuf), "SOLO:%s", jukeboxTracks[jukeboxCurrentId].title);
        } else if (jukeboxActiveRole == 2) {
          snprintf(jbTitleBuf, sizeof(jbTitleBuf), "BAND:%s", jukeboxTracks[jukeboxCurrentId].title);
        } else {
          strncpy(jbTitleBuf, jukeboxTracks[jukeboxCurrentId].title, sizeof(jbTitleBuf) - 1);
          jbTitleBuf[sizeof(jbTitleBuf) - 1] = '\0';
        }
        jbTitleBuf[20] = '\0'; // Entra sempre in 120 px (20 * 6px)
        const char *jbName = jbTitleBuf;
        display.fillRect(4, 53, 120, 9, SSD1306_WHITE);
        display.setTextSize(1);
        display.setTextColor(SSD1306_BLACK);
        int tx = max(6, (128 - (int)strlen(jbName) * 6) / 2);
        display.setCursor(tx, 54);
        display.print(jbName);
      } else if (amsPlaying && amsNowPlayingDisp[0] != '\0') {
        // Barra Now Playing scorrevole pulita in basso (rispetta il margine 4px del guscio 3D)
        display.fillRect(4, 52, 120, 10, SSD1306_WHITE);
        display.setTextSize(1);
        display.setTextColor(SSD1306_BLACK);
        display.setTextWrap(false);
        int tLen = strlen(amsNowPlayingDisp);
        int textW = tLen * 6;
        int innerW = 114;
        int sx;
        if (textW <= innerW) {
          sx = 7 + (innerW - textW) / 2;
        } else {
          int maxS = textW - innerW + 10;
          unsigned long scrollMs = (unsigned long)(maxS * 38UL);
          unsigned long cyc = 900UL + scrollMs + 700UL;
          unsigned long tc = now % cyc;
          int sh = 0;
          if (tc > 900UL) sh = (tc < 900UL + scrollMs) ? (int)(((tc - 900UL) * (unsigned long)maxS) / scrollMs) : maxS;
          sx = 7 - sh;
        }
        display.setCursor(sx, 53);
        display.print(amsNowPlayingDisp);
        display.setTextWrap(true);
        display.fillRect(0, 51, 4, 12, SSD1306_BLACK);
        display.fillRect(124, 51, 4, 12, SSD1306_BLACK);
      } else {
        for (int b = 0; b < 7; b++) {
          int barH = (audioVizLevel > 5) ? (2 + (audioVizBands[b] * 10) / 100) : (3 + ((now / 90 + b * 3) % 9));
          display.fillRect(36 + b * 8, 63 - barH, 5, barH, SSD1306_WHITE);
        }
      }
      break;
    }

    // --- EMO GAMING (Occhi concentrati + mini arcade) ---
    case MOOD_GAMING: {
      int radius = min(8, h / 2);
      // Sopracciglia da concentrazione
      display.drawLine(leftX + 2, eyeY - 4, leftX + w - 2, eyeY - 1, SSD1306_WHITE);
      display.drawLine(rightX + 2, eyeY - 1, rightX + w - 2, eyeY - 4, SSD1306_WHITE);
      display.fillRoundRect(leftX, eyeY - 2, w, h, radius, SSD1306_WHITE);
      display.fillRoundRect(rightX, eyeY - 2, w, h, radius, SSD1306_WHITE);
      int px = (int)round(lookX * 0.5f);
      display.fillCircle(leftX + (w / 2) + px, baseCenterY - 2, 4, SSD1306_BLACK);
      display.fillCircle(rightX + (w / 2) + px, baseCenterY - 2, 4, SSD1306_BLACK);
      // Mini controller pixel in basso + LED/spari animati
      display.drawRoundRect(34, 48, 60, 14, 5, SSD1306_WHITE);
      // Croce direzionale a sinistra
      display.drawFastHLine(41, 55, 7, SSD1306_WHITE);
      display.drawFastVLine(44, 52, 7, SSD1306_WHITE);
      // Pulsanti A/B che lampeggiano a destra
      bool pressA = ((now / 130) % 2 == 0);
      if (pressA) display.fillCircle(78, 56, 2, SSD1306_WHITE);
      else        display.drawCircle(78, 56, 2, SSD1306_WHITE);
      if (!pressA) display.fillCircle(85, 53, 2, SSD1306_WHITE);
      else         display.drawCircle(85, 53, 2, SSD1306_WHITE);
      break;
    }

    // --- EMO MAGIA (Cilindro rovesciato 180° + Bacchetta che fa tap-tap-tap sul bordo + Coniglio che esce dall'apertura!) ---
    case MOOD_MAGIC: {
      // Rimbalzo leggerissimo del cilindro quando la bacchetta tocca il bordo (3 tap da 600ms!)
      int hatJiggle = 0;
      if (elapsed < 1800) {
        unsigned long cyc = elapsed % 600;
        if (cyc >= 320 && cyc < 410) hatJiggle = 1;
      }
      int rimY = 40 + hatJiggle; // Bordo aperto del cilindro IN ALTO (girato di 180°!)

      // Fase 2 (dopo i 3 tap): il coniglio emerge DA DENTRO l'apertura superiore del cilindro!
      if (elapsed >= 1800) {
        float pop = min(1.0f, (elapsed - 1800) / 550.0f);
        // Alzata elastica fluida: testa da sotto il bordo fino a y=26, punte orecchie fino a y=11 (ben visibili su entrambi gli OLED!)
        int headY = rimY + 6 - (int)(pop * 17.0f);
        int earWig = (pop >= 0.95f) ? (int)(sin(now / 180.0f) * 2.0f) : 0;

        // Orecchie lunghe da coniglio (con interno scuro!)
        display.fillRoundRect(55 + earWig, headY - 15, 6, 14, 3, SSD1306_WHITE);
        display.drawFastVLine(58 + earWig, headY - 12, 8, SSD1306_BLACK);
        display.fillRoundRect(67 - earWig, headY - 15, 6, 14, 3, SSD1306_WHITE);
        display.drawFastVLine(70 - earWig, headY - 12, 8, SSD1306_BLACK);

        // Testolina tonda del coniglio
        display.fillCircle(64, headY + 2, 9, SSD1306_WHITE);
        // Occhietti + nasino + baffetti
        display.fillCircle(60, headY + 1, 1, SSD1306_BLACK);
        display.fillCircle(68, headY + 1, 1, SSD1306_BLACK);
        display.drawPixel(64, headY + 4, SSD1306_BLACK);
        display.drawFastHLine(52, headY + 4, 3, SSD1306_WHITE);
        display.drawFastHLine(73, headY + 4, 3, SSD1306_WHITE);

        // Scintille magiche che esplodono ai lati all'uscita!
        int burst = min(14, (int)((elapsed - 1800) / 40));
        drawStar(max(16, 44 - burst), max(16, 30 - burst / 2), 6, 2, now / 200.0f);
        drawStar(min(112, 84 + burst), max(16, 30 - burst / 2), 6, 2, -now / 200.0f);
        if ((now / 180) % 2 == 0) {
          display.drawPixel(36, 16, SSD1306_WHITE);
          display.drawPixel(92, 16, SSD1306_WHITE);
        }
      }

      // CILINDRO DA MAGO ROVESCIATO DI 180° (disegnato SOPRA la base del coniglio così esce davvero da dentro!)
      // 1) Corpo del cilindro appoggiato a testa in giù in basso (y = rimY+4 .. rimY+21)
      display.fillRoundRect(48, rimY + 3, 32, 19, 2, SSD1306_WHITE);
      // Fascia nera del cilindro (vicino al bordo superiore capovolto)
      display.fillRect(48, rimY + 6, 32, 3, SSD1306_BLACK);
      // 2) Tesa / bordo largo IN ALTO (y = rimY .. rimY+3) con imboccatura nera aperta!
      display.fillRoundRect(39, rimY, 50, 4, 2, SSD1306_WHITE);
      display.drawFastHLine(49, rimY, 30, SSD1306_BLACK);
      // 3) Zampine del coniglio appoggiate sul bordo del cilindro quando è uscito!
      if (elapsed >= 2050) {
        display.fillCircle(53, rimY - 1, 2, SSD1306_WHITE);
        display.fillCircle(75, rimY - 1, 2, SSD1306_WHITE);
        display.drawPixel(53, rimY, SSD1306_BLACK);
        display.drawPixel(75, rimY, SSD1306_BLACK);
      }

      // FASE 1 (0..1800ms): BACCHETTA MAGICA che fa 3 chiari movimenti di TAP-TAP-TAP sul bordo superiore del cappello!
      if (elapsed < 1800) {
        unsigned long cyc = elapsed % 600;
        // Movimento netto su -> giù a colpire il bordo (rimY - 1) -> rimbalzo su!
        float downFrac;
        if (cyc < 220) {
          downFrac = 0.0f; // Alzata pronta in alto
        } else if (cyc < 340) {
          downFrac = (float)(cyc - 220) / 120.0f; // Scende velocemente a battere sul bordo!
        } else if (cyc < 430) {
          downFrac = 1.0f; // Contatto netto sul bordo del cilindro!
        } else {
          downFrac = 1.0f - (float)(cyc - 430) / 170.0f; // Risale per il tap successivo
        }
        int tipX = 82 - (int)(downFrac * 5.0f);
        int tipY = 16 + (int)(downFrac * (float)(rimY - 17)); // Da y=16 scende fino a toccare y=rimY-1!
        int hndX = 117;
        int hndY = 23 + (int)(downFrac * 5.0f);

        // Bacchetta spessa (manico + collarino nero + punta magica bianca luminosa!)
        display.drawLine(tipX, tipY, hndX, hndY, SSD1306_WHITE);
        display.drawLine(tipX, tipY + 1, hndX, hndY + 1, SSD1306_WHITE);
        display.drawLine(tipX, tipY + 2, hndX, hndY + 2, SSD1306_WHITE);
        // Segno scuro che separa la punta bianca dal manico della bacchetta
        int sepX = tipX + (hndX - tipX) / 5;
        int sepY = tipY + (hndY - tipY) / 5;
        display.fillCircle(sepX, sepY + 1, 2, SSD1306_BLACK);
        // Punta luminosa evidenziata
        display.fillCircle(tipX, tipY + 1, 2, SSD1306_WHITE);

        // Esplosione di scintille sul bordo ESATTAMENTE a ogni tap della bacchetta!
        if (cyc >= 320 && cyc < 500) {
          int sr = 3 + (int)((cyc - 320) / 30);
          display.drawLine(tipX - sr, tipY - sr, tipX + sr, tipY + sr, SSD1306_WHITE);
          display.drawLine(tipX - sr, tipY + sr, tipX + sr, tipY - sr, SSD1306_WHITE);
          display.drawFastHLine(tipX - sr - 2, tipY, sr * 2 + 5, SSD1306_WHITE);
          display.drawFastVLine(tipX, tipY - sr - 2, sr * 2 + 5, SSD1306_WHITE);
          // Piccole stelline che salgono dal cappello!
          display.drawPixel(64, rimY - 4 - sr, SSD1306_WHITE);
          display.drawPixel(56, rimY - 2 - sr / 2, SSD1306_WHITE);
        }
        // Stellina decorativa sinistra
        drawStar(24, 24 + ((now / 160) % 2) * 3, 5, 2, now / 220.0f);
      }
      break;
    }

    // --- EMO CAFFE' (Mattina) / SNACK BISCOTTO (Giorno) ---
    case MOOD_EAT: {
      struct tm ti;
      bool isMorning = (!getFastLocalTime(ti) || ti.tm_hour < 12);
      // Occhi felici in alto
      display.fillCircle(42, 22, 12, SSD1306_WHITE);
      display.fillCircle(42, 27, 11, SSD1306_BLACK);
      display.fillCircle(86, 22, 12, SSD1306_WHITE);
      display.fillCircle(86, 27, 11, SSD1306_BLACK);
      if (isMorning) {
        // Tazzina di caffè fumante
        display.fillRoundRect(50, 42, 26, 17, 4, SSD1306_WHITE);
        display.drawCircle(78, 49, 5, SSD1306_WHITE);
        display.drawFastHLine(44, 60, 40, SSD1306_WHITE);
        // Vapore che sale ondeggiando
        int st = (now / 120) % 8;
        int w1 = (int)(sin(now / 220.0f) * 2.0f);
        display.drawLine(56 + w1, 39 - st / 2, 56 - w1, 32 - st / 2, SSD1306_WHITE);
        display.drawLine(63 - w1, 38 - st / 2, 63 + w1, 31 - st / 2, SSD1306_WHITE);
        display.drawLine(70 + w1, 39 - st / 2, 70 - w1, 32 - st / 2, SSD1306_WHITE);
      } else {
        // Biscotto pixel che viene sgranocchiato in 3 morsi!
        int bites = min(3, (int)(elapsed / 1200));
        display.fillCircle(64, 48, 12, SSD1306_WHITE);
        display.drawPixel(60, 45, SSD1306_BLACK);
        display.drawPixel(67, 49, SSD1306_BLACK);
        display.drawPixel(62, 53, SSD1306_BLACK);
        if (bites >= 1) display.fillCircle(74, 43, 6, SSD1306_BLACK);
        if (bites >= 2) display.fillCircle(72, 52, 7, SSD1306_BLACK);
        if (bites >= 3) display.fillCircle(58, 44, 7, SSD1306_BLACK);
        // Briciole che saltano durante la masticazione
        if ((now / 150) % 2 == 0) {
          display.drawPixel(80, 42, SSD1306_WHITE);
          display.drawPixel(48, 46, SSD1306_WHITE);
        }
      }
      break;
    }

    // --- EMO ARRABBIATO / OFFESO ---
    case MOOD_ANGRY: {
      display.fillRoundRect(leftX, eyeY + 4, w, h, 5, SSD1306_WHITE);
      display.fillRoundRect(rightX, eyeY + 4, w, h, 5, SSD1306_WHITE);
      // Taglio obliquo a V per sopracciglia furiose
      display.fillTriangle(leftX - 2, eyeY, leftX + w + 2, eyeY, leftX + w + 2, eyeY + 15, SSD1306_BLACK);
      display.fillTriangle(rightX - 2, eyeY, rightX + w + 2, eyeY, rightX - 2, eyeY + 15, SSD1306_BLACK);
      display.drawLine(leftX, eyeY + 1, leftX + w, eyeY + 14, SSD1306_WHITE);
      display.drawLine(rightX + w, eyeY + 1, rightX, eyeY + 14, SSD1306_WHITE);
      // Sbuffi di vapore laterali animati
      int puff = (now / 80) % 10;
      display.drawCircle(12 - puff / 2, 22 - puff, 3, SSD1306_WHITE);
      display.drawCircle(116 + puff / 2, 22 - puff, 3, SSD1306_WHITE);
      break;
    }

    // --- EMO TIMIDO / IMBARAZZATO ---
    case MOOD_SHY: {
      int radius = min(10, h / 2);
      display.fillRoundRect(leftX, eyeY, w, h, radius, SSD1306_WHITE);
      display.fillRoundRect(rightX, eyeY, w, h, radius, SSD1306_WHITE);
      int px = (int)round(lookX * 0.6f);
      int py = (int)round(lookY * 0.6f);
      display.fillCircle(leftX + (w / 2) + px, baseCenterY + py, 5, SSD1306_BLACK);
      display.fillCircle(rightX + (w / 2) + px, baseCenterY + py, 5, SSD1306_BLACK);
      display.fillCircle(leftX + (w / 2) + px - 2, baseCenterY + py - 2, 2, SSD1306_WHITE);
      display.fillCircle(rightX + (w / 2) + px - 2, baseCenterY + py - 2, 2, SSD1306_WHITE);
      // Guancette arrossite tratteggiate /// sotto gli occhi
      for (int i = 0; i < 3; i++) {
        display.drawLine(14 + i * 5, 58, 17 + i * 5, 53, SSD1306_WHITE);
        display.drawLine(100 + i * 5, 58, 103 + i * 5, 53, SSD1306_WHITE);
      }
      break;
    }

    // --- EMO ANNOIATO ---
    case MOOD_BORED: {
      int radius = min(8, h / 2);
      display.fillRoundRect(leftX, eyeY + 4, w, h, radius, SSD1306_WHITE);
      display.fillRoundRect(rightX, eyeY + 4, w, h, radius, SSD1306_WHITE);
      // Palpebre perfettamente piatte
      display.fillRect(leftX - 2, eyeY, w + 4, 8, SSD1306_BLACK);
      display.fillRect(rightX - 2, eyeY, w + 4, 8, SSD1306_BLACK);
      display.drawFastHLine(leftX, eyeY + 8, w, SSD1306_WHITE);
      display.drawFastHLine(rightX, eyeY + 8, w, SSD1306_WHITE);
      int px = (int)round(lookX * 0.55f);
      display.fillCircle(leftX + (w / 2) + px, baseCenterY + 5, 4, SSD1306_BLACK);
      display.fillCircle(rightX + (w / 2) + px, baseCenterY + 5, 4, SSD1306_BLACK);
      // Nuvoletta di sospiro che esce piano in basso
      int sOff = (now / 100) % 18;
      display.drawCircle(64 + sOff, 56 - sOff / 3, 2 + (sOff / 8), SSD1306_WHITE);
      break;
    }

    // --- EMO RAFFREDDATO (Cura con carezza lunga o da Web!) ---
    case MOOD_SICK: {
      int radius = min(8, h / 2);
      // Occhi stanchi con sopracciglia tristi verso l'esterno
      display.drawLine(leftX, eyeY + 2, leftX + w, eyeY - 4, SSD1306_WHITE);
      display.drawLine(rightX, eyeY - 4, rightX + w, eyeY + 2, SSD1306_WHITE);
      display.fillRoundRect(leftX, eyeY + 4, w, h, radius, SSD1306_WHITE);
      display.fillRoundRect(rightX, eyeY + 4, w, h, radius, SSD1306_WHITE);
      display.fillCircle(leftX + (w / 2), baseCenterY + 4, 4, SSD1306_BLACK);
      display.fillCircle(rightX + (w / 2), baseCenterY + 4, 4, SSD1306_BLACK);
      // Termometro animato a destra dello schermo
      display.drawRoundRect(114, 10, 8, 36, 3, SSD1306_WHITE);
      display.fillCircle(118, 48, 5, SSD1306_WHITE);
      int fever = 10 + (int)(fabs(sin(now / 350.0f)) * 18.0f);
      display.fillRect(116, 44 - fever, 4, fever, SSD1306_WHITE);
      // Scritta discreta in basso
      display.setTextSize(1);
      display.setTextColor(SSD1306_WHITE);
      display.setCursor(22, 55);
      display.print("ETCIU! COCCOLAMI");
      break;
    }

    // --- MINI-GIOCO EMO: SASSO / CARTA / FORBICE ---
    case MOOD_RPS: {
      drawMacWindowFrame("MORRA CINESE");
      if (elapsed < 1650) {
        int count = 3 - (int)(elapsed / 550);
        display.setTextSize(3);
        display.setCursor(56, 25);
        display.print(count);
      } else {
        display.setTextSize(1);
        if (rpsChoice == 0) {
          // SASSO (Pugno chiuso pixel)
          display.fillRoundRect(46, 20, 36, 28, 10, SSD1306_WHITE);
          display.drawFastVLine(56, 20, 12, SSD1306_BLACK);
          display.drawFastVLine(64, 20, 12, SSD1306_BLACK);
          display.drawFastVLine(72, 20, 12, SSD1306_BLACK);
          display.setCursor(49, 52);
          display.print("SASSO!");
        } else if (rpsChoice == 1) {
          // CARTA (Foglio con piega)
          display.fillRect(48, 17, 32, 32, SSD1306_WHITE);
          display.fillTriangle(72, 17, 80, 17, 80, 25, SSD1306_BLACK);
          display.drawFastHLine(52, 26, 18, SSD1306_BLACK);
          display.drawFastHLine(52, 32, 22, SSD1306_BLACK);
          display.drawFastHLine(52, 38, 22, SSD1306_BLACK);
          display.setCursor(49, 52);
          display.print("CARTA!");
        } else {
          // FORBICE (Due lame a V + anelli)
          display.drawLine(46, 20, 74, 42, SSD1306_WHITE);
          display.drawLine(47, 20, 75, 42, SSD1306_WHITE);
          display.drawLine(82, 20, 54, 42, SSD1306_WHITE);
          display.drawLine(81, 20, 53, 42, SSD1306_WHITE);
          display.drawCircle(52, 44, 5, SSD1306_WHITE);
          display.drawCircle(76, 44, 5, SSD1306_WHITE);
          display.setCursor(43, 52);
          display.print("FORBICE!");
        }
      }
      break;
    }

    // --- MINI-GIOCO EMO: LANCIO DADO 1..6 (ANCHE SFIDA 2X MACNET!) ---
    case MOOD_DICE: {
      drawMacWindowFrame(diceBattleActive ? "SFIDA DADI 2X" : "LANCIO DADO");
      uint8_t showVal = (elapsed < 1350) ? (uint8_t)(((now / 70) % 6) + 1) : diceValue;
      int bounce = (elapsed < 1350) ? (int)(sin(now / 50.0f) * 3.0f) : 0;
      int dSize = diceBattleActive ? 34 : 40;
      int dx = (128 - dSize) / 2 + bounce;
      int dy = (diceBattleActive ? 16 : 18) - abs(bounce);
      display.drawRoundRect(dx, dy, dSize, dSize, 6, SSD1306_WHITE);
      display.drawRoundRect(dx + 1, dy + 1, dSize - 2, dSize - 2, 5, SSD1306_WHITE);
      // Coordinate puntini (pips) 3x3 dentro il dado
      int pOff = diceBattleActive ? 9 : 11;
      int pMid = dSize / 2;
      int lx = dx + pOff, cx = dx + pMid, rx = dx + dSize - pOff;
      int ty = dy + pOff, my = dy + pMid, by = dy + dSize - pOff;
      int pRad = diceBattleActive ? 2 : 3;
      if (showVal == 1 || showVal == 3 || showVal == 5) display.fillCircle(cx, my, pRad, SSD1306_WHITE);
      if (showVal >= 2) { display.fillCircle(lx, ty, pRad, SSD1306_WHITE); display.fillCircle(rx, by, pRad, SSD1306_WHITE); }
      if (showVal >= 4) { display.fillCircle(rx, ty, pRad, SSD1306_WHITE); display.fillCircle(lx, by, pRad, SSD1306_WHITE); }
      if (showVal == 6) { display.fillCircle(lx, my, pRad, SSD1306_WHITE); display.fillCircle(rx, my, pRad, SSD1306_WHITE); }
      if (diceBattleActive && elapsed >= 1350 && dicePeerValue > 0) {
        char sc[22];
        snprintf(sc, sizeof(sc), "TU:%u  VS  AMICO:%d", (unsigned)diceValue, (int)dicePeerValue);
        display.setTextSize(1);
        display.setTextColor(SSD1306_WHITE);
        display.setCursor(10, 53);
        display.print(sc);
      }
      break;
    }

    // --- SCHIANTO CARTOON AD ALTO IMPATTO SULLA CORNICE (FLASH + ONDE D'URTO + STELLE + SPLAT) ---
    case MOOD_SLAM: {
      // Flash negativo secco di 75 ms esattamente all'istante dell'impatto (85..160 ms)
      display.invertDisplay(elapsed >= 85 && elapsed < 160);

      // Posizioni di partenza (centro) e di schianto contro la cornice (con margine 4px per il guscio 3D)
      float xL0 = 38, yL0 = 32, wL0 = 36, hL0 = 42;
      float xR0 = 90, yR0 = 32, wR0 = 36, hR0 = 42;
      float xL1 = 38, yL1 = 32, wL1 = 36, hL1 = 42;
      float xR1 = 90, yR1 = 32, wR1 = 36, hR1 = 42;

      if (slamDir == 1) {
        // SCHIANTO A DESTRA: entrambi gli occhi schiacciati sul lato destro (visibili dentro il bezel)
        xR1 = 114; yR1 = 30; wR1 = 18; hR1 = 52;
        xL1 = 87;  yL1 = 30; wL1 = 26; hL1 = 44;
      } else if (slamDir == 2) {
        // SCHIANTO A SINISTRA: entrambi gli occhi schiacciati sul lato sinistro
        xL1 = 14;  yL1 = 30; wL1 = 18; hL1 = 52;
        xR1 = 41;  yR1 = 30; wR1 = 26; hR1 = 44;
      } else if (slamDir == 3) {
        // SCHIANTO IN ALTO: schiacciati piatti sul tetto (y=4..19)
        xL1 = 37; yL1 = 11; wL1 = 48; hL1 = 14;
        xR1 = 91; yR1 = 11; wR1 = 48; hR1 = 14;
      } else {
        // SCHIANTO IN BASSO: schiacciati piatti sul fondo (y=45..60)
        xL1 = 37; yL1 = 52; wL1 = 48; hL1 = 14;
        xR1 = 91; yR1 = 52; wR1 = 48; hR1 = 14;
      }

      float cxL, cyL, wL, hL, cxR, cyR, wR, hR;
      int shakeX = 0, shakeY = 0;

      if (elapsed < 85) {
        // FASE 1 (0..85 ms): Volo istantaneo verso la cornice con lunghe scie di velocità
        float p = elapsed / 85.0f;
        float e = p * p;
        cxL = xL0 + (xL1 - xL0) * e; cyL = yL0 + (yL1 - yL0) * e;
        cxR = xR0 + (xR1 - xR0) * e; cyR = yR0 + (yR1 - yR0) * e;
        if (slamDir == 1 || slamDir == 2) {
          wL = wR = 42; hL = hR = 26;
          int sxStart = (slamDir == 1) ? 4 : 76;
          for (int i = 0; i < 5; i++) {
            display.drawFastHLine(sxStart + (i % 2) * 8, 10 + i * 11, 38, SSD1306_WHITE);
          }
        } else {
          wL = wR = 26; hL = hR = 44;
          int syStart = (slamDir == 4) ? 4 : 34;
          for (int i = 0; i < 5; i++) {
            display.drawFastVLine(16 + i * 24, syStart + (i % 2) * 4, 24, SSD1306_WHITE);
          }
        }
      } else if (elapsed < 1200) {
        // FASE 2 (85..1200 ms = 1,12s): SCHIANTO EVIDENTE + ONDE D'URTO + STELLE + SCIVOLATA!
        float splatP = (elapsed - 85) / 1115.0f;
        if (elapsed < 310) {
          shakeX = random(-3, 4);
          shakeY = random(-3, 4);
        }
        float slideP = max(0.0f, (splatP - 0.20f) / 0.80f);
        float slideY = (slamDir == 1 || slamDir == 2) ? (slideP * 7.0f) : ((slamDir == 3) ? (slideP * 4.0f) : 0.0f);
        cxL = xL1 + shakeX; cyL = yL1 + slideY + shakeY; wL = wL1; hL = hL1;
        cxR = xR1 + shakeX; cyR = yR1 + slideY + shakeY; wR = wR1; hR = hR1;

        // 1) Onda d'urto circolare che si espande nello spazio NERO davanti all'impatto (85..545 ms)
        if (elapsed < 545) {
          int waveR = 14 + (int)(((elapsed - 85) / 460.0f) * 65.0f);
          if (slamDir == 1)      { display.drawCircle(124, 32, waveR, SSD1306_WHITE); display.drawCircle(124, 32, max(2, waveR - 7), SSD1306_WHITE); }
          else if (slamDir == 2) { display.drawCircle(4,   32, waveR, SSD1306_WHITE); display.drawCircle(4,   32, max(2, waveR - 7), SSD1306_WHITE); }
          else if (slamDir == 3) { display.drawCircle(64,  4,  waveR, SSD1306_WHITE); display.drawCircle(64,  4,  max(2, waveR - 7), SSD1306_WHITE); }
          else                   { display.drawCircle(64,  60, waveR, SSD1306_WHITE); display.drawCircle(64,  60, max(2, waveR - 7), SSD1306_WHITE); }
        }

        // 2) Stelline cartoon che schizzano fuori nello spazio nero libero!
        float starT = min(1.0f, (elapsed - 85) / 800.0f);
        float rot = now / 180.0f;
        if (slamDir == 1) {
          drawStar(64 - (int)(starT * 42), 14 + (int)(sin(starT * PI) * 8), 6, 2, rot);
          drawStar(58 - (int)(starT * 34), 48 - (int)(sin(starT * PI) * 8), 5, 2, -rot);
          drawCrackBranch(124, 32, 70, 22, 42, 12);
          drawCrackBranch(124, 32, 68, 42, 46, 54);
        } else if (slamDir == 2) {
          drawStar(64 + (int)(starT * 42), 14 + (int)(sin(starT * PI) * 8), 6, 2, rot);
          drawStar(70 + (int)(starT * 34), 48 - (int)(sin(starT * PI) * 8), 5, 2, -rot);
          drawCrackBranch(4, 32, 58, 22, 86, 12);
          drawCrackBranch(4, 32, 60, 42, 82, 54);
        } else if (slamDir == 3) {
          drawStar(28, 26 + (int)(starT * 24), 6, 2, rot);
          drawStar(100, 26 + (int)(starT * 24), 6, 2, -rot);
          drawCrackBranch(64, 18, 48, 36, 36, 52);
          drawCrackBranch(64, 18, 80, 36, 92, 52);
        } else {
          drawStar(28, 38 - (int)(starT * 24), 6, 2, rot);
          drawStar(100, 38 - (int)(starT * 24), 6, 2, -rot);
          drawCrackBranch(64, 46, 48, 28, 36, 12);
          drawCrackBranch(64, 46, 80, 28, 92, 12);
        }

        // 3) Linea luminosa sulla cornice colpita
        if (slamDir == 1)      display.fillRect(124, 2, 3, 60, SSD1306_WHITE);
        else if (slamDir == 2) display.fillRect(1, 2, 3, 60, SSD1306_WHITE);
        else if (slamDir == 3) display.fillRect(2, 1, 124, 3, SSD1306_WHITE);
        else                   display.fillRect(2, 60, 124, 3, SSD1306_WHITE);
      } else {
        // FASE 3 (1200..1950 ms): Distacco elastico dalla cornice + rimbalzo gelatinoso al centro!
        float p = min(1.0f, (elapsed - 1200) / 750.0f);
        float elastic = 1.0f - exp(-4.2f * p) * cos(p * 2.5f * PI);
        float startYOffset = (slamDir == 1 || slamDir == 2) ? 7.0f : ((slamDir == 3) ? 4.0f : 0.0f);
        cxL = xL1 + (xL0 - xL1) * elastic; cyL = (yL1 + startYOffset) + (yL0 - (yL1 + startYOffset)) * elastic;
        wL  = wL1 + (wL0 - wL1) * elastic; hL  = hL1 + (hL0 - hL1) * elastic;
        cxR = xR1 + (xR0 - xR1) * elastic; cyR = (yR1 + startYOffset) + (yR0 - (yR1 + startYOffset)) * elastic;
        wR  = wR1 + (wR0 - wR1) * elastic; hR  = hR1 + (hR0 - hR1) * elastic;
      }

      int iwL = max(8, (int)round(wL)), ihL = max(8, (int)round(hL));
      int iwR = max(8, (int)round(wR)), ihR = max(8, (int)round(hR));
      int rxL = constrain((int)round(cxL) - iwL / 2, 3, 124 - iwL);
      int ryL = constrain((int)round(cyL) - ihL / 2, 3, 60 - ihL);
      int rxR = constrain((int)round(cxR) - iwR / 2, 3, 124 - iwR);
      int ryR = constrain((int)round(cyR) - ihR / 2, 3, 60 - ihR);

      // Bordo nero di stacco per far risaltare entrambi gli occhi anche quando si accalcano!
      display.fillRoundRect(rxL - 2, ryL - 2, iwL + 4, ihL + 4, min(10, min(iwL, ihL) / 2), SSD1306_BLACK);
      display.fillRoundRect(rxL, ryL, iwL, ihL, min(8, min(iwL, ihL) / 2), SSD1306_WHITE);
      display.fillRoundRect(rxR - 2, ryR - 2, iwR + 4, ihR + 4, min(10, min(iwR, ihR) / 2), SSD1306_BLACK);
      display.fillRoundRect(rxR, ryR, iwR, ihR, min(8, min(iwR, ihR) / 2), SSD1306_WHITE);

      int midLx = rxL + iwL / 2, midLy = ryL + ihL / 2;
      int midRx = rxR + iwR / 2, midRy = ryR + ihR / 2;

      if (elapsed < 85) {
        // Pupille terrorizzate durante il volo
        display.fillCircle(midLx, midLy, 3, SSD1306_BLACK);
        display.fillCircle(midRx, midRy, 3, SSD1306_BLACK);
      } else if (elapsed < 1200) {
        // Grosse > < spesse 2 px ben visibili dentro gli occhi spiaccicati!
        for (int t = 0; t <= 1; t++) {
          display.drawLine(midLx - 4, midLy - 4 + t, midLx + 3, midLy + t, SSD1306_BLACK);
          display.drawLine(midLx - 4, midLy + 4 + t, midLx + 3, midLy + t, SSD1306_BLACK);
          display.drawLine(midRx + 4, midRy - 4 + t, midRx - 3, midRy + t, SSD1306_BLACK);
          display.drawLine(midRx + 4, midRy + 4 + t, midRx - 3, midRy + t, SSD1306_BLACK);
        }
      } else {
        // Pupille stordite che guardano verso la parete colpita
        int px = (slamDir == 1) ? 4 : ((slamDir == 2) ? -4 : 0);
        int py = (slamDir == 3) ? -4 : ((slamDir == 4) ? 4 : 0);
        display.fillCircle(midLx + px, midLy + py, 4, SSD1306_BLACK);
        display.fillCircle(midRx + px, midRy + py, 4, SSD1306_BLACK);
      }
      break;
    }

    // --- FINESTRA NOTIFICA IPHONE BLUETOOTH (APPLE ANCS) — TESTO GRANDE SIZE 2 SCORREVOLE ---
    case MOOD_NOTIFY: {
      // Cornice rientrata di 3 px per non essere mai coperta dal guscio 3D MacPlus
      display.drawRect(3, 3, 122, 58, SSD1306_WHITE);
      // Barra titolo compatta in alto (y=4..14) invertita bianco su nero
      display.fillRect(4, 4, 120, 11, SSD1306_WHITE);

      // Mini-icona animata 8x8 a sinistra dentro la barra titolo (x=6..14, y=5..13)
      int bounce = ((now / 260) % 2 == 0) ? 0 : 1;
      if (notifyIcon == NICON_CALL) {
        // Cornetta che vibra
        int vib = ((now / 70) % 2 == 0) ? -1 : 1;
        display.fillRect(7 + vib, 6, 3, 3, SSD1306_BLACK);
        display.fillRect(11 + vib, 10, 3, 3, SSD1306_BLACK);
        display.drawLine(8 + vib, 8, 12 + vib, 11, SSD1306_BLACK);
      } else if (notifyIcon == NICON_MSG) {
        // Fumetto messaggio
        display.fillRoundRect(6, 5 + bounce, 9, 7, 2, SSD1306_BLACK);
        display.fillTriangle(7, 11 + bounce, 10, 11 + bounce, 6, 13 + bounce, SSD1306_BLACK);
      } else if (notifyIcon == NICON_MAIL) {
        // Busta email
        display.drawRect(6, 6, 9, 7, SSD1306_BLACK);
        display.drawLine(6, 6, 10, 10, SSD1306_BLACK);
        display.drawLine(14, 6, 10, 10, SSD1306_BLACK);
      } else if (notifyIcon == NICON_CAL) {
        // Mini calendario
        display.drawRect(6, 6, 9, 7, SSD1306_BLACK);
        display.fillRect(6, 6, 9, 2, SSD1306_BLACK);
        display.drawPixel(9, 10, SSD1306_BLACK);
        display.drawPixel(12, 10, SSD1306_BLACK);
      } else if (notifyIcon == NICON_HOME) {
        // Casetta Bentornato!
        display.fillTriangle(10, 5, 6, 9, 14, 9, SSD1306_BLACK);
        display.fillRect(7, 9, 7, 4, SSD1306_BLACK);
      } else if (notifyIcon == NICON_ALARM) {
        // Sveglia / Timer animata che vibra!
        int vib = ((now / 65) % 2 == 0) ? -1 : 1;
        display.drawCircle(10 + vib, 9, 3, SSD1306_BLACK);
        display.drawPixel(7 + vib, 6, SSD1306_BLACK);
        display.drawPixel(13 + vib, 6, SSD1306_BLACK);
        display.drawLine(10 + vib, 9, 10 + vib, 7, SSD1306_BLACK);
        display.drawLine(10 + vib, 9, 12 + vib, 9, SSD1306_BLACK);
      } else if (notifyIcon == NICON_VIP) {
        // Cuoricino pulsante per contatti VIP!
        int rH = ((now / 250) % 2 == 0) ? 2 : 1;
        display.fillCircle(8, 8, rH, SSD1306_BLACK);
        display.fillCircle(12, 8, rH, SSD1306_BLACK);
        display.fillTriangle(6, 9, 14, 9, 10, 13, SSD1306_BLACK);
      } else {
        // Campanella generica
        display.fillCircle(10, 8, 3, SSD1306_BLACK);
        display.fillRect(7, 8, 7, 3, SSD1306_BLACK);
        display.fillRect(9 + bounce, 12, 2, 1, SSD1306_BLACK);
      }

      // Titolo (mittente / app) in nero su barra bianca (size 1, max 16 char)
      display.setTextSize(1);
      display.setTextColor(SSD1306_BLACK);
      display.setCursor(18, 6);
      display.print(notifyTitle);

      // Messaggio principale GRANDE (size 2 = 12x16 px!) centrato o scorrevole fluido
      display.setTextSize(2);
      display.setTextColor(SSD1306_WHITE);
      display.setTextWrap(false);
      int msgLen = strlen(notifyMsg);
      int textW = msgLen * 12;
      const int innerLeft = 7;
      const int innerW = 114;
      int drawX;
      if (textW <= innerW) {
        drawX = innerLeft + (innerW - textW) / 2;
      } else {
        int maxShift = textW - innerW + 12;
        unsigned long scrollMs = (unsigned long)(maxShift * 24UL); // ~42 px/s ben leggibile
        unsigned long cycleMs = 1100UL + scrollMs + 850UL;
        unsigned long tCyc = elapsed % cycleMs;
        int shift = 0;
        if (tCyc > 1100UL) {
          if (tCyc < 1100UL + scrollMs) {
            shift = (int)(((tCyc - 1100UL) * (unsigned long)maxShift) / scrollMs);
          } else {
            shift = maxShift;
          }
        }
        drawX = innerLeft - shift;
      }
      display.setCursor(drawX, 25);
      display.print(notifyMsg);
      display.setTextWrap(true);

      // Maschere laterali pulite per non sporcare mai la cornice durante lo scorrimento
      display.fillRect(0, 16, 6, 36, SSD1306_BLACK);
      display.fillRect(122, 16, 6, 36, SSD1306_BLACK);
      display.drawFastVLine(3, 15, 45, SSD1306_WHITE);
      display.drawFastVLine(124, 15, 45, SSD1306_WHITE);

      // Barra inferiore: su Chiamata mostra hint azioni (1x:NO HOLD:SI), altrimenti countdown!
      if (notifyIcon == NICON_CALL && notifyAncsCat == 1) {
        display.setTextSize(1);
        display.setTextColor(SSD1306_WHITE);
        display.setCursor(14, 51);
        display.print("1x:NO   HOLD:SI");
      } else {
        float remFrac = 1.0f - min(1.0f, (float)elapsed / (float)max(1000UL, stateDuration));
        int barW = (int)(remFrac * 112.0f);
        display.drawRect(7, 52, 114, 5, SSD1306_WHITE);
        if (barW > 0) display.fillRect(8, 53, barW, 3, SSD1306_WHITE);
      }
      break;
    }

    // --- SOLLEVATO DA TERRA: 3 FASI (0-2,5s Sorpreso -> 2,5-5,0s Si altera -> >5,0s FURIBONDO!) ---
    case MOOD_PICKED_UP: {
      if (pickupStage == 0) {
        // FASE 1: Sorpreso / spaesato ("Ehi, dove mi porti?")
        int exL = leftX;
        int exR = rightX;
        int ey  = 16;
        int ew  = 36;
        int eh  = 36;
        // Sopracciglia alte stupite
        display.drawFastHLine(exL + 5, 10, ew - 10, SSD1306_WHITE);
        display.drawFastHLine(exR + 5, 10, ew - 10, SSD1306_WHITE);
        // Occhi grandi che guardano in basso verso la scrivania
        display.fillRoundRect(exL, ey, ew, eh, 10, SSD1306_WHITE);
        display.fillRoundRect(exR, ey, ew, eh, 10, SSD1306_WHITE);
        int px = constrain((int)round(lookX * 0.55f), -6, 6);
        int py = constrain((int)round(lookY * 0.65f), -3, 7);
        display.fillCircle(exL + (ew / 2) + px, ey + (eh / 2) + py, 5, SSD1306_BLACK);
        display.fillCircle(exR + (ew / 2) + px, ey + (eh / 2) + py, 5, SSD1306_BLACK);
        display.drawPixel(exL + (ew / 2) + px - 2, ey + (eh / 2) + py - 2, SSD1306_WHITE);
        display.drawPixel(exR + (ew / 2) + px - 2, ey + (eh / 2) + py - 2, SSD1306_WHITE);
        // Piccolo "?" curioso che ondeggia in alto
        int qBob = (int)(sin(now / 180.0f) * 2.0f);
        display.setTextSize(1);
        display.setTextColor(SSD1306_WHITE);
        display.setCursor(116, 8 + qBob);
        display.print("?");
      } else if (pickupStage == 1) {
        // FASE 2: Inizia ad alterarsi ("Ok basta, mettimi giù...")
        int jx = ((now / 120) % 2 == 0) ? 0 : random(-1, 2);
        int exL = leftX + jx;
        int exR = rightX + jx;
        int ey  = 16;
        int ew  = 35;
        int eh  = 28;
        display.fillRoundRect(exL, ey, ew, eh, 6, SSD1306_WHITE);
        display.fillRoundRect(exR, ey, ew, eh, 6, SSD1306_WHITE);
        // Sopracciglia aggrottate moderate
        display.fillTriangle(exL - 2, ey - 2, exL + ew + 2, ey - 2, exL + ew + 2, ey + 10, SSD1306_BLACK);
        display.fillTriangle(exR - 2, ey - 2, exR + ew + 2, ey - 2, exR - 2, ey + 10, SSD1306_BLACK);
        display.drawLine(exL, ey, exL + ew, ey + 9, SSD1306_WHITE);
        display.drawLine(exR + ew, ey, exR, ey + 9, SSD1306_WHITE);
        int px = constrain((int)round(lookX * 0.45f), -5, 5);
        display.fillCircle(exL + (ew / 2) + px, ey + 16, 4, SSD1306_BLACK);
        display.fillCircle(exR + (ew / 2) + px, ey + 16, 4, SSD1306_BLACK);
        // Bocca imbronciata/borbottante
        int mw = ((now / 140) % 2 == 0) ? 18 : 24;
        display.fillRoundRect(64 - mw / 2, 51, mw, 4, 2, SSD1306_WHITE);
        // Primo sbuffo di vapore
        int puff = (now / 95) % 8;
        display.drawCircle(116 + puff / 2, 24 - puff, 2, SSD1306_WHITE);
      } else {
        // FASE 3: FURIBONDO! ("METTIMI GIÙÙÙ!! #!@*")
        int jx = random(-2, 3);
        int jy = random(-2, 3);
        int exL = leftX + jx;
        int exR = rightX + jx;
        int ey  = 14 + jy;
        int ew  = 34;
        int eh  = 24;

        // Occhi furibondi tremolanti con taglio a V profondo
        display.fillRoundRect(exL, ey, ew, eh, 5, SSD1306_WHITE);
        display.fillRoundRect(exR, ey, ew, eh, 5, SSD1306_WHITE);
        display.fillTriangle(exL - 2, ey - 2, exL + ew + 2, ey - 2, exL + ew + 2, ey + 15, SSD1306_BLACK);
        display.fillTriangle(exR - 2, ey - 2, exR + ew + 2, ey - 2, exR - 2, ey + 15, SSD1306_BLACK);
        // Sopracciglia spesse furiose
        display.drawLine(exL, ey, exL + ew, ey + 13, SSD1306_WHITE);
        display.drawLine(exL, ey + 1, exL + ew, ey + 14, SSD1306_WHITE);
        display.drawLine(exR + ew, ey, exR, ey + 13, SSD1306_WHITE);
        display.drawLine(exR + ew, ey + 1, exR, ey + 14, SSD1306_WHITE);
        // Pupille nervose che scattano da un lato all'altro
        int px = constrain((int)round(lookX * 0.45f), -5, 5);
        display.fillCircle(exL + (ew / 2) + px, ey + 16, 4, SSD1306_BLACK);
        display.fillCircle(exR + (ew / 2) + px, ey + 16, 4, SSD1306_BLACK);

        // Bocca urlante animata in basso che si apre/chiude a ritmo di litigio!
        int mouthOpen = 4 + (int)((now / 75) % 4) * 3; // 4, 7, 10, 13 px
        int my = 51 - mouthOpen / 2;
        display.fillRoundRect(46 + jx / 2, my, 36, mouthOpen, 3, SSD1306_WHITE);
        if (mouthOpen >= 7) {
          display.fillRoundRect(49 + jx / 2, my + 2, 30, mouthOpen - 4, 2, SSD1306_BLACK);
          for (int tx = 52; tx <= 74; tx += 6) {
            display.drawFastVLine(tx + jx / 2, my + 2, 2, SSD1306_WHITE);
          }
        }

        // Simboli fumetto di rabbia (! # *) e sbuffi di vapore ai lati!
        display.setTextSize(1);
        display.setTextColor(SSD1306_WHITE);
        int symPhase = (now / 140) % 3;
        const char* sL = (symPhase == 0) ? "!" : ((symPhase == 1) ? "#" : "*");
        const char* sR = (symPhase == 0) ? "#" : ((symPhase == 1) ? "!" : "@");
        int puff = (now / 70) % 10;
        display.setCursor(6, 12 - (puff / 2));
        display.print(sL);
        display.setCursor(116, 12 - ((puff + 5) % 10) / 2);
        display.print(sR);
        display.drawCircle(10 - puff / 2, 36 - puff, 2, SSD1306_WHITE);
        display.drawCircle(118 + puff / 2, 36 - puff, 2, SSD1306_WHITE);
      }
      break;
    }

    // --- BUSSA SULLO SCHERMO ("TOC-TOC-TOC! EHI, CI SEI?!") ---
    case MOOD_KNOCK: {
      // Controlla se siamo nell'istante di uno dei 3 colpi (620 / 1220 / 1820 ms)
      int hitAge = -1;
      if (elapsed >= 620 && elapsed < 860)       hitAge = (int)(elapsed - 620);
      else if (elapsed >= 1220 && elapsed < 1460) hitAge = (int)(elapsed - 1220);
      else if (elapsed >= 1820 && elapsed < 2060) hitAge = (int)(elapsed - 1820);

      int sx = (hitAge >= 0 && hitAge < 110) ? random(-2, 3) : 0;
      int sy = (hitAge >= 0 && hitAge < 110) ? random(-2, 3) : 0;

      // Occhi grandi curiosi vicini al vetro che guardano fuori verso di te!
      int kw = (elapsed >= 2300) ? 40 : 38;
      int kh = (elapsed >= 2300) ? 44 : 40;
      int ky = ((elapsed >= 2300) ? 10 : 8) + sy;
      int lx = 20 + sx;
      int rx = 128 - 20 - kw + sx;
      display.fillRoundRect(lx, ky, kw, kh, 10, SSD1306_WHITE);
      display.fillRoundRect(rx, ky, kw, kh, 10, SSD1306_WHITE);
      int px = constrain((int)round(lookX * 0.55f), -6, 6);
      int py = (elapsed < 2300) ? 5 : 0; // Mentre bussa guarda la manina, poi guarda dritto fuori!
      display.fillCircle(lx + kw / 2 + px, ky + kh / 2 + py, 6, SSD1306_BLACK);
      display.fillCircle(rx + kw / 2 + px, ky + kh / 2 + py, 6, SSD1306_BLACK);
      display.fillCircle(lx + kw / 2 + px - 2, ky + kh / 2 + py - 2, 2, SSD1306_WHITE);
      display.fillCircle(rx + kw / 2 + px - 2, ky + kh / 2 + py - 2, 2, SSD1306_WHITE);

      if (elapsed < 2300) {
        // Pugnetto pixel che sale e bussa sul vetro al centro-basso (x=64, y=46)
        int cycle = (int)((elapsed % 600));
        int thrust = (cycle < 140) ? (cycle / 18) : max(0, 8 - (cycle - 140) / 35);
        int fx = 57 + sx;
        int fy = 45 - thrust / 2 + sy;
        int fw = 14 + thrust / 2;
        int fh = 13 + thrust / 3;
        // Bordo nero di stacco + pugnetto con 3 nocche
        display.fillRoundRect(fx - 2, fy - 2, fw + 4, fh + 4, 5, SSD1306_BLACK);
        display.fillRoundRect(fx, fy, fw, fh, 4, SSD1306_WHITE);
        display.drawFastVLine(fx + 4, fy + 2, 5, SSD1306_BLACK);
        display.drawFastVLine(fx + 8, fy + 2, 5, SSD1306_BLACK);
        display.drawFastVLine(fx + 12, fy + 2, 5, SSD1306_BLACK);
        // Polso verso il fondo
        display.fillRect(fx + 3, fy + fh - 1, fw - 6, 12, SSD1306_WHITE);

        // Onde d'impatto concentriche + raggini sul vetro ad ogni "TOC!"
        if (hitAge >= 0) {
          int r1 = 8 + (hitAge / 10);
          display.drawCircle(64, 48, r1, SSD1306_WHITE);
          if (r1 > 13) display.drawCircle(64, 48, r1 - 6, SSD1306_WHITE);
          if (hitAge < 150) {
            display.drawLine(46, 42, 41, 38, SSD1306_WHITE);
            display.drawLine(82, 42, 87, 38, SSD1306_WHITE);
            display.drawLine(64, 34, 64, 29, SSD1306_WHITE);
          }
        }
      } else {
        // Dopo i 3 colpi sbircia fuori aspettando risposta con "?" animato!
        int qBob = (int)(sin(now / 170.0f) * 2.0f);
        display.setTextSize(1);
        display.setTextColor(SSD1306_WHITE);
        display.setCursor(116, 8 + qBob);
        display.print("?");
        display.setCursor(7, 8 - qBob);
        display.print("?");
      }
      break;
    }

    // --- CINEMA: RITORNO AL FUTURO (FLUSSO CANALIZZATORE -> 88 MPH -> SALTO TEMPORALE -> SCIE DI FUOCO!) ---
    case MOOD_BTTF: {
      // Flash temporale secco esattamente al raggiungimento degli 88 MPH (1820..1900 ms)
      display.invertDisplay(elapsed >= 1820 && elapsed < 1900);

      if (elapsed < 2250) {
        // FASE 1 & 2: Occhi stupiti ai lati + Flusso Canalizzatore a Y al centro + Tachimetro fino a 88 MPH!
        int jx = (elapsed >= 1600) ? random(-1, 2) : 0;
        // Occhi ai lati che fissano il Flusso Canalizzatore centrale
        display.fillRoundRect(6 + jx, 12, 26, 30, 7, SSD1306_WHITE);
        display.fillRoundRect(96 + jx, 12, 26, 30, 7, SSD1306_WHITE);
        display.fillCircle(23 + jx, 27, 4, SSD1306_BLACK);
        display.fillCircle(105 + jx, 27, 4, SSD1306_BLACK);

        // Cornice del Flusso Canalizzatore al centro (x=40..88, y=5..47)
        display.drawRoundRect(40, 5, 48, 42, 4, SSD1306_WHITE);
        display.drawRect(43, 8, 42, 36, SSD1306_WHITE);
        // I 3 rami a Y che convergono al centro (64, 27)
        display.drawLine(48, 13, 64, 27, SSD1306_WHITE);
        display.drawLine(49, 13, 65, 27, SSD1306_WHITE);
        display.drawLine(80, 13, 64, 27, SSD1306_WHITE);
        display.drawLine(79, 13, 63, 27, SSD1306_WHITE);
        display.drawFastVLine(64, 27, 14, SSD1306_WHITE);
        display.drawFastVLine(65, 27, 14, SSD1306_WHITE);
        // Impulsi luminosi che corrono sempre più veloci verso il centro della Y!
        int speedDiv = (elapsed < 1000) ? 75 : 35;
        int step = (now / speedDiv) % 4;
        float frac = step / 3.0f;
        int pLx = 48 + (int)(frac * 16.0f), pLy = 13 + (int)(frac * 14.0f);
        int pRx = 80 - (int)(frac * 16.0f), pRy = 13 + (int)(frac * 14.0f);
        int pBy = 41 - (int)(frac * 14.0f);
        display.fillCircle(pLx, pLy, 2, SSD1306_WHITE);
        display.fillCircle(pRx, pRy, 2, SSD1306_WHITE);
        display.fillCircle(64, pBy, 2, SSD1306_WHITE);
        display.fillCircle(64, 27, (elapsed >= 1700) ? 4 : 2, SSD1306_WHITE);

        // Scariche elettriche dal Flusso al salto temporale (1800..2250 ms)
        if (elapsed >= 1800) {
          display.drawLine(40, 14, 22, 6, SSD1306_WHITE);
          display.drawLine(22, 6, 8, 12, SSD1306_WHITE);
          display.drawLine(88, 14, 106, 6, SSD1306_WHITE);
          display.drawLine(106, 6, 120, 12, SSD1306_WHITE);
          display.drawLine(40, 38, 16, 48, SSD1306_WHITE);
          display.drawLine(88, 38, 112, 48, SSD1306_WHITE);
        }

        // Tachimetro digitale in basso: sale da 55 a 88 MPH!
        int mph = min(88, 55 + (int)((elapsed * 34UL) / 1800UL));
        display.setTextSize(1);
        display.setTextColor(SSD1306_WHITE);
        display.setCursor(41, 52);
        display.print(mph);
        display.print(" MPH!");
      } else {
        // FASE 3: Due iconiche scie di fuoco in prospettiva + 88 MPH / 1985 + occhi stupiti con stelle!
        display.setTextSize(1);
        display.setTextColor(SSD1306_WHITE);
        display.setCursor(26, 3);
        display.print("88 MPH - 1985");

        // Occhi stupiti in alto ai lati
        display.fillRoundRect(10, 15, 24, 22, 6, SSD1306_WHITE);
        display.fillRoundRect(94, 15, 24, 22, 6, SSD1306_WHITE);
        display.fillCircle(22 + (int)lookX / 2, 26, 4, SSD1306_BLACK);
        display.fillCircle(106 + (int)lookX / 2, 26, 4, SSD1306_BLACK);

        // Le 2 scie di fuoco in prospettiva che corrono dal basso verso l'orizzonte centrale!
        display.drawLine(36, 63, 57, 26, SSD1306_WHITE);
        display.drawLine(39, 63, 59, 26, SSD1306_WHITE);
        display.drawLine(92, 63, 71, 26, SSD1306_WHITE);
        display.drawLine(89, 63, 69, 26, SSD1306_WHITE);

        // Fiamme pixel animate lungo le due scie
        for (int i = 0; i < 6; i++) {
          float tSeg = i / 5.0f;
          int fxL = 38 + (int)(tSeg * 20.0f);
          int fxR = 90 - (int)(tSeg * 20.0f);
          int fy  = 61 - (int)(tSeg * 32.0f);
          int flH = 4 + ((now / 70 + i * 3) % 6);
          display.fillTriangle(fxL - 3, fy, fxL + 3, fy, fxL + ((i % 2 == 0) ? -1 : 1), fy - flH, SSD1306_WHITE);
          display.fillTriangle(fxR - 3, fy, fxR + 3, fy, fxR + ((i % 2 == 0) ? 1 : -1), fy - flH, SSD1306_WHITE);
        }
        // Stelline scintillanti del salto temporale
        if ((now / 160) % 2 == 0) {
          drawStar(64, 20, 5, 2, now / 200.0f);
        }
      }
      break;
    }

    // --- CADUTO DI LATO (DESTRA O SINISTRA ~90° — "AIUTO! RIMETTIMI DRITTO!") ---
    case MOOD_FALLEN_SIDE: {
      // Piccolo tremolio periodico come se provasse a rialzarsi da solo senza riuscirci!
      bool wiggleNow = ((now % 2200) < 360);
      int jx = wiggleNow ? random(-2, 3) : 0;
      int jy = wiggleNow ? random(-1, 2) : 0;
      bool rightDown = (fallenSideDir > 0); // true = lato destro appoggiato sul tavolo; false = lato sinistro

      // L'occhio sul lato "a terra" è leggermente schiacciato verso il bordo; quello "in alto" guarda in su implorando aiuto!
      int lw = rightDown ? 34 : 26;
      int lh = rightDown ? 36 : 42;
      int rw = rightDown ? 26 : 34;
      int rh = rightDown ? 42 : 36;
      int lx = (rightDown ? 22 : 12) + jx;
      int rx = (rightDown ? 90 : 72) + jx;
      int ly = 34 - (lh / 2) + jy;
      int ry = 34 - (rh / 2) + jy;

      display.fillRoundRect(lx, ly, lw, lh, 8, SSD1306_WHITE);
      display.fillRoundRect(rx, ry, rw, rh, 8, SSD1306_WHITE);

      // Sopracciglia tristi / supplichevoli
      display.drawLine(lx, ly - 2, lx + lw, ly - 7, SSD1306_WHITE);
      display.drawLine(rx, ry - 7, rx + rw, ry - 2, SSD1306_WHITE);

      // Occhio inferiore strizzato ">" / "<", occhio superiore grande con pupilla che guarda verso l'alto reale!
      if (rightDown) {
        // Occhio sinistro (in alto): pupilla supplichevole verso sinistra (alto reale)
        display.fillCircle(lx + 11, ly + (lh / 2) + (int)(lookY * 0.5f), 5, SSD1306_BLACK);
        display.drawPixel(lx + 9, ly + (lh / 2) - 2, SSD1306_WHITE);
        // Occhio destro (schiacciato sul tavolo): strizzato "<"
        int mrx = rx + rw / 2, mry = ry + rh / 2;
        display.drawLine(mrx + 5, mry - 5, mrx - 4, mry, SSD1306_BLACK);
        display.drawLine(mrx + 5, mry + 5, mrx - 4, mry, SSD1306_BLACK);
        display.drawLine(mrx + 5, mry - 4, mrx - 4, mry + 1, SSD1306_BLACK);
        display.drawLine(mrx + 5, mry + 6, mrx - 4, mry + 1, SSD1306_BLACK);
      } else {
        // Occhio destro (in alto): pupilla supplichevole verso destra (alto reale)
        display.fillCircle(rx + rw - 11, ry + (rh / 2) + (int)(lookY * 0.5f), 5, SSD1306_BLACK);
        display.drawPixel(rx + rw - 13, ry + (rh / 2) - 2, SSD1306_WHITE);
        // Occhio sinistro (schiacciato sul tavolo): strizzato ">"
        int mlx = lx + lw / 2, mly = ly + lh / 2;
        display.drawLine(mlx - 5, mly - 5, mlx + 4, mly, SSD1306_BLACK);
        display.drawLine(mlx - 5, mly + 5, mlx + 4, mly, SSD1306_BLACK);
        display.drawLine(mlx - 5, mly - 4, mlx + 4, mly + 1, SSD1306_BLACK);
        display.drawLine(mlx - 5, mly + 6, mlx + 4, mly + 1, SSD1306_BLACK);
      }

      // Gocciolina di sudore animata che cade ORIZZONTALMENTE verso il lato appoggiato al tavolo (vera gravità!)
      int dropPos = (now / 55) % 22;
      if (rightDown) {
        int dx = 62 + dropPos;
        display.fillCircle(dx, 16, 2, SSD1306_WHITE);
        display.drawPixel(dx - 3, 16, SSD1306_WHITE);
        // Freccia animata sul lato alto che invita a rialzarlo verso sinistra!
        if ((now / 320) % 2 == 0) {
          display.drawLine(6, 32, 14, 26, SSD1306_WHITE);
          display.drawLine(6, 32, 14, 38, SSD1306_WHITE);
          display.drawFastHLine(7, 32, 10, SSD1306_WHITE);
        }
      } else {
        int dx = 66 - dropPos;
        display.fillCircle(dx, 16, 2, SSD1306_WHITE);
        display.drawPixel(dx + 3, 16, SSD1306_WHITE);
        // Freccia animata sul lato alto che invita a rialzarlo verso destra!
        if ((now / 320) % 2 == 0) {
          display.drawLine(121, 32, 113, 26, SSD1306_WHITE);
          display.drawLine(121, 32, 113, 38, SSD1306_WHITE);
          display.drawFastHLine(111, 32, 10, SSD1306_WHITE);
        }
      }
      break;
    }

    // --- STRUMENTO MUSICALE: THEREMIN 6-DOF (INCLINA PER SUONARE!) ---
    case MOOD_THEREMIN: {
      // Barra superiore stile synth Classic Mac
      display.fillRect(4, 3, 120, 10, SSD1306_WHITE);
      display.setTextSize(1);
      display.setTextColor(SSD1306_BLACK);
      display.setCursor(8, 4);
      display.print("THEREMIN 6D");
      display.setCursor(86, 4);
      display.print(thereminMuted ? "MUTO" : THEREMIN_NOTE_NAMES[constrain((int)thereminNoteIdx, 0, 9)]);

      // Occhietti simpatici che seguono l'inclinazione del tono
      int lx = 14 + (int)(lookX * 0.4f);
      int rx = 92 + (int)(lookX * 0.4f);
      int ey = 17 + (int)(lookY * 0.3f);
      display.fillRoundRect(lx, ey, 22, 18, 5, SSD1306_WHITE);
      display.fillRoundRect(rx, ey, 22, 18, 5, SSD1306_WHITE);
      display.fillCircle(lx + 11 + (int)(lookX * 0.3f), ey + 9, 4, SSD1306_BLACK);
      display.fillCircle(rx + 11 + (int)(lookX * 0.3f), ey + 9, 4, SSD1306_BLACK);

      // Nota musicale grande al centro + oscilloscopio live!
      drawMusicNote(60, 19 + (int)(sin(now / 140.0f) * 2.0f));
      int amp = thereminMuted ? 0 : (3 + (audioVizLevel * 8) / 100);
      float freqVis = 0.14f + (float)thereminNoteIdx * 0.045f;
      int prevY = 44;
      for (int x = 8; x <= 120; x += 2) {
        int wy = 44 + (int)(sin((float)x * freqVis + (now / 45.0f)) * (float)amp);
        if (x > 8) display.drawLine(x - 2, prevY, x, wy, SSD1306_WHITE);
        prevY = wy;
      }
      // Indicatore posizione nota (10 tacche pentatoniche) + hint comandi
      int dotX = 12 + (int)thereminNoteIdx * 11;
      display.drawFastHLine(10, 54, 108, SSD1306_WHITE);
      display.fillRect(dotX - 2, 52, 5, 5, SSD1306_WHITE);
      display.setTextSize(1);
      display.setTextColor(SSD1306_WHITE);
      display.setCursor(16, 56);
      display.print("1x:MUTE  2x:ESCI");
      break;
    }

    // --- SVEGLIA CLASSIC MAC OS (1x: SNOOZE 5m | HOLD / 2x: STOP!) ---
    case MOOD_ALARM: {
      bool flashInv = ((now / 450) % 2 == 0);
      drawMacWindowFrame(flashInv ? "SVEGLIA!!" : "BUONGIORNO!");

      // Sveglia analogica pixel a doppia campanella a sinistra che vibra & rimbalza!
      int jx = ((now / 55) % 2 == 0) ? -1 : 1;
      int jy = ((now / 110) % 2 == 0) ? -1 : 0;
      int cx = 23 + jx;
      int cy = 33 + jy;
      // Campanelle in alto + martelletto
      display.fillCircle(cx - 8, cy - 10, 4, SSD1306_WHITE);
      display.fillCircle(cx + 8, cy - 10, 4, SSD1306_WHITE);
      display.drawFastVLine(cx, cy - 14, 4, SSD1306_WHITE);
      // Corpo tondo sveglia + lancette
      display.fillCircle(cx, cy, 10, SSD1306_WHITE);
      display.fillCircle(cx, cy, 8, SSD1306_BLACK);
      display.drawLine(cx, cy, cx, cy - 6, SSD1306_WHITE);
      display.drawLine(cx, cy, cx + 5, cy + 2, SSD1306_WHITE);
      // Piedini + ondine sonore che vibrano
      display.drawLine(cx - 6, cy + 9, cx - 9, cy + 12, SSD1306_WHITE);
      display.drawLine(cx + 6, cy + 9, cx + 9, cy + 12, SSD1306_WHITE);
      if ((now / 140) % 2 == 0) {
        display.drawLine(cx - 14, cy - 11, cx - 16, cy - 14, SSD1306_WHITE);
        display.drawLine(cx + 14, cy - 11, cx + 16, cy - 14, SSD1306_WHITE);
      }

      // Ora corrente grande a destra (o orario sveglia se NTP non sync)
      struct tm ti;
      char tStr[8];
      if (getFastLocalTime(ti)) {
        snprintf(tStr, sizeof(tStr), "%02d:%02d", ti.tm_hour, ti.tm_min);
      } else {
        snprintf(tStr, sizeof(tStr), "%02d:%02d", alarmTimeMin / 60, alarmTimeMin % 60);
      }
      display.setTextSize(2);
      display.setTextColor(SSD1306_WHITE);
      display.setCursor(45, 25);
      display.print(tStr);

      // Barra inferiore con istruzioni chiarissime
      display.fillRect(4, 51, 120, 10, SSD1306_WHITE);
      display.setTextSize(1);
      display.setTextColor(SSD1306_BLACK);
      display.setCursor(7, 52);
      display.print("1x:SNOOZE  HOLD:OK");
      break;
    }

    // --- GIOCO 2X MACNET: BATTAGLIA LASER CROSS-SCREEN ---
    case MOOD_LASER_DUEL: {
      bool peerRight = (getEffectiveSide() == 1); // Se sono a Sinistra l'amico è a Destra!
      int eyeShift = peerRight ? -10 : 10;         // Mi metto leggermente indietro per dare spazio al raggio!
      int lx = 38 + eyeShift, rx = 86 + eyeShift;
      int cy = 32;

      // Flash drammatico sul colpo a segno KO!
      display.invertDisplay(laserRole == 3 && elapsed >= 400 && elapsed < 510);

      if (laserRole == 3 && elapsed >= 400) {
        // COLPITO KO! Occhi a X tremanti + scintille di esplosione!
        int jx = ((now / 45) % 2 == 0) ? -2 : 2;
        int jy = ((now / 70) % 2 == 0) ? -1 : 1;
        for (int e = 0; e < 2; e++) {
          int ex = (e == 0 ? 40 : 88) + jx, ey = 28 + jy;
          display.drawLine(ex - 11, ey - 11, ex + 11, ey + 11, SSD1306_WHITE);
          display.drawLine(ex - 10, ey - 11, ex + 12, ey + 11, SSD1306_WHITE);
          display.drawLine(ex + 11, ey - 11, ex - 11, ey + 11, SSD1306_WHITE);
          display.drawLine(ex + 10, ey - 11, ex - 12, ey + 11, SSD1306_WHITE);
        }
        for (int s = 0; s < 8; s++) {
          float ang = s * 0.785f + (now / 180.0f);
          int rad = 16 + (int)((elapsed - 400) / 35);
          if (rad < 38) display.fillCircle(64 + (int)(cos(ang) * rad), 28 + (int)(sin(ang) * (rad * 0.6f)), 2, SSD1306_WHITE);
        }
        display.setTextSize(1);
        display.setTextColor(SSD1306_WHITE);
        display.setCursor(38, 53);
        display.print("COLPITO!!");
      } else {
        // Occhi agguerriti rivolti verso l'amico (sopracciglia a V)
        int lookX = peerRight ? 6 : -6;
        display.fillRoundRect(lx - 14 + lookX, cy - 13, 28, 26, 7, SSD1306_WHITE);
        display.fillRoundRect(rx - 14 + lookX, cy - 13, 28, 26, 7, SSD1306_WHITE);
        // Sopracciglia determinate
        display.fillTriangle(lx - 15 + lookX, cy - 14, lx + 15 + lookX, cy - 14, lx + 15 + lookX, cy - 6, SSD1306_BLACK);
        display.fillTriangle(rx - 15 + lookX, cy - 14, rx + 15 + lookX, cy - 14, rx - 15 + lookX, cy - 6, SSD1306_BLACK);

        if (laserRole == 1) {
          // Carica sfera energetica (0..500 ms) poi SPARA raggio verso il bordo dell'amico!
          int muzzleX = peerRight ? (rx + 18) : (lx - 18);
          if (elapsed < 500) {
            int rOrb = 3 + (int)(elapsed / 65);
            display.drawCircle(muzzleX, cy, rOrb, SSD1306_WHITE);
            if ((now / 60) % 2 == 0) display.fillCircle(muzzleX, cy, max(2, rOrb - 3), SSD1306_WHITE);
          } else {
            float p = constrain((elapsed - 500) / 360.0f, 0.0f, 1.0f);
            int bx = peerRight ? (muzzleX + (int)(p * (128 - muzzleX))) : (muzzleX - (int)(p * muzzleX));
            int len = 26;
            int x0 = peerRight ? max(muzzleX, bx - len) : max(0, bx);
            int x1 = peerRight ? min(127, bx) : min(muzzleX, bx + len);
            if (x1 > x0) {
              display.fillRect(x0, cy - 4, x1 - x0, 3, SSD1306_WHITE);
              display.fillRect(x0, cy + 2, x1 - x0, 3, SSD1306_WHITE);
            }
          }
          display.setTextSize(1);
          display.setCursor(34, 54);
          display.print("FUOCO LASER!");
        } else if (laserRole == 2) {
          // Raggio in arrivo (0..420ms) -> SCUDO ENERGETICO (420..820ms) -> CONTRATTACCO (820..1200ms)!
          int shieldX = peerRight ? (rx + 19) : (lx - 19);
          if (elapsed < 420) {
            float p = elapsed / 420.0f;
            int bx = peerRight ? (127 - (int)(p * (127 - shieldX))) : (int)(p * shieldX);
            int x0 = max(0, bx - 14), x1 = min(127, bx + 14);
            display.fillRect(x0, cy - 3, x1 - x0, 6, SSD1306_WHITE);
          } else if (elapsed < 820) {
            // Scudo a semicerchio + scintille!
            for (int dy = -20; dy <= 20; dy += 2) {
              int curve = (dy * dy) / 55;
              int sx = peerRight ? (shieldX + 5 - curve) : (shieldX - 5 + curve);
              display.fillRect(sx, cy + dy, 3, 2, SSD1306_WHITE);
            }
            if ((now / 70) % 2 == 0) {
              display.drawLine(shieldX, cy, shieldX + (peerRight ? 10 : -10), cy - 11, SSD1306_WHITE);
              display.drawLine(shieldX, cy, shieldX + (peerRight ? 10 : -10), cy + 11, SSD1306_WHITE);
            }
            display.setTextSize(1);
            display.setCursor(44, 54);
            display.print("SCUDO!!");
          } else {
            // Contrattacco verso l'amico!
            float p = constrain((elapsed - 820) / 340.0f, 0.0f, 1.0f);
            int bx = peerRight ? (shieldX + (int)(p * (128 - shieldX))) : (shieldX - (int)(p * shieldX));
            int x0 = peerRight ? max(shieldX, bx - 28) : max(0, bx);
            int x1 = peerRight ? min(127, bx) : min(shieldX, bx + 28);
            if (x1 > x0) {
              display.fillRect(x0, cy - 4, x1 - x0, 3, SSD1306_WHITE);
              display.fillRect(x0, cy + 2, x1 - x0, 3, SSD1306_WHITE);
            }
            display.setTextSize(1);
            display.setCursor(26, 54);
            display.print("CONTRATTACCO!");
          }
        } else if (laserRole == 3) {
          // Raggio fatale in arrivo (0..400 ms)
          float p = elapsed / 400.0f;
          int bx = peerRight ? (127 - (int)(p * 64)) : (int)(p * 64);
          display.fillRect(max(0, bx - 16), cy - 3, 32, 6, SSD1306_WHITE);
        } else {
          // laserRole == 4: In attesa di vedere se ha colpito o se torna indietro!
          display.setTextSize(1);
          display.setCursor(peerRight ? 18 : 50, 54);
          display.print("DUELLO...");
        }
      }
      break;
    }

    // --- GIOCO 2X MACNET: PATATA BOLLENTE / BOMBA CLASSIC MAC (1x TAP: LANCIA!) ---
    case MOOD_HOT_POTATO: {
      bool peerRight = (getEffectiveSide() == 1);
      display.invertDisplay(bombExploded && elapsed < 220);

      if (bombExploded) {
        // ESPLOSIONE CLASSIC MAC!
        int r = min(48, 8 + (int)(elapsed / 12));
        display.drawCircle(64, 28, r, SSD1306_WHITE);
        if (r > 10) display.drawCircle(64, 28, r - 6, SSD1306_WHITE);
        for (int s = 0; s < 10; s++) {
          float ang = s * 0.628f + (now / 220.0f);
          display.drawLine(64, 28, 64 + (int)(cos(ang) * r), 28 + (int)(sin(ang) * (r * 0.7f)), SSD1306_WHITE);
        }
        display.fillRect(28, 20, 72, 18, SSD1306_BLACK);
        display.drawRect(28, 20, 72, 18, SSD1306_WHITE);
        display.setTextSize(2);
        display.setTextColor(SSD1306_WHITE);
        display.setCursor(35, 22);
        display.print("BOOM!");
      } else if (bombIsHere) {
        // HO IO LA BOMBA! Occhi terrorizzati + Bomba Classic Mac sfrigolante!
        int panic = (bombFuseMs < 2200) ? 2 : 1;
        int jx = (((now / 45) % 2) == 0 ? -panic : panic);
        int jy = (((now / 65) % 2) == 0 ? -1 : 1);
        // Occhi sbarrati a sinistra, bomba fumante a destra (o centrata in basso)
        display.fillRoundRect(14 + jx, 12 + jy, 24, 28, 6, SSD1306_WHITE);
        display.fillRoundRect(44 + jx, 12 + jy, 24, 28, 6, SSD1306_WHITE);
        // Pupille microscopiche nel panico che fissano la bomba!
        display.fillCircle(31 + jx, 27 + jy, 3, SSD1306_BLACK);
        display.fillCircle(61 + jx, 27 + jy, 3, SSD1306_BLACK);
        // Goccia di sudore
        display.fillTriangle(7, 13, 4, 21, 10, 21, SSD1306_WHITE);
        display.fillCircle(7, 21, 3, SSD1306_WHITE);
        // Bomba Classic Mac che pulsa!
        int bx = 98 + jx, by = 32 + jy;
        int br = 12 + (((now / (bombFuseMs < 2000 ? 80 : 180)) % 2 == 0) ? 1 : 0);
        display.fillCircle(bx, by, br, SSD1306_WHITE);
        display.fillRect(bx - 4, by - br - 3, 8, 4, SSD1306_WHITE);
        display.fillCircle(bx - 4, by - 4, 2, SSD1306_BLACK); // Riflesso lucido
        // Miccia ricurva + scintilla impazzita
        display.drawLine(bx, by - br - 3, bx + 6, by - br - 9, SSD1306_WHITE);
        int sx = bx + 8, sy = by - br - 10;
        if ((now / 55) % 2 == 0) {
          display.drawLine(sx - 4, sy, sx + 4, sy, SSD1306_WHITE);
          display.drawLine(sx, sy - 4, sx, sy + 4, SSD1306_WHITE);
        } else {
          display.drawLine(sx - 3, sy - 3, sx + 3, sy + 3, SSD1306_WHITE);
          display.drawLine(sx - 3, sy + 3, sx + 3, sy - 3, SSD1306_WHITE);
        }
        // Hint in basso
        display.fillRect(4, 52, 120, 10, SSD1306_WHITE);
        display.setTextSize(1);
        display.setTextColor(SSD1306_BLACK);
        display.setCursor(16, 53);
        display.print("SCOTTA! TAP=LANCIA");
      } else {
        // BOMBA LANCIATA ALL'AMICO! Occhi sollevati che sbirciano verso l'amico!
        int lookX = peerRight ? 12 : -12;
        display.fillRoundRect(24 + lookX, 14, 30, 30, 8, SSD1306_WHITE);
        display.fillRoundRect(74 + lookX, 14, 30, 30, 8, SSD1306_WHITE);
        // Sorriso sollevato / sbirciata
        display.fillRect(24 + lookX, 14, 30, 8, SSD1306_BLACK);
        display.fillRect(74 + lookX, 14, 30, 8, SSD1306_BLACK);
        if (bombTossingAnim) {
          float p = constrain((now - bombTossAnimStart) / 260.0f, 0.0f, 1.0f);
          int bx = peerRight ? (64 + (int)(p * 70)) : (64 - (int)(p * 70));
          int by = 30 - (int)(sin(p * 3.14159f) * 18.0f);
          display.fillCircle(bx, by, 7, SSD1306_WHITE);
        }
        display.setTextSize(1);
        display.setTextColor(SSD1306_WHITE);
        display.setCursor(32, 53);
        display.print("SALVO! FIOUU...");
      }
      break;
    }

    // --- #5: ABOUT THIS MACINTOSH (Statistiche Tamagotchi: Livello, XP, Giorni, Carezze, Record!) ---
    case MOOD_ABOUT_MAC: {
      uint32_t xpInLv = 0, xpNeed = 300;
      uint32_t lv = getPetLevelInfo(petXp, xpInLv, xpNeed);
      display.drawRect(3, 10, 122, 52, SSD1306_WHITE);
      display.fillRect(4, 11, 120, 9, SSD1306_WHITE);
      display.setTextSize(1);
      display.setTextColor(SSD1306_BLACK);
      display.setCursor(12, 12);
      display.print("ABOUT MACPLUS");
      // Mini icona Classic Mac a sinistra
      display.drawRoundRect(8, 24, 18, 20, 2, SSD1306_WHITE);
      display.drawRect(11, 27, 12, 9, SSD1306_WHITE);
      display.drawPixel(14, 30, SSD1306_WHITE);
      display.drawPixel(19, 30, SSD1306_WHITE);
      display.drawFastHLine(15, 33, 4, SSD1306_WHITE);
      display.drawFastHLine(14, 40, 7, SSD1306_WHITE);
      // Livello, Rank e barra XP
      display.setTextColor(SSD1306_WHITE);
      display.setCursor(31, 23);
      display.printf("LV.%lu %s", (unsigned long)lv, getPetRankTitle(lv));
      display.drawRect(31, 33, 88, 6, SSD1306_WHITE);
      int xpW = (xpNeed > 0) ? (int)((xpInLv * 84UL) / xpNeed) : 0;
      if (xpW > 0) display.fillRect(33, 35, xpW, 2, SSD1306_WHITE);
      // Statistiche in basso (alterna Giorni/Carezze e Record Giochi!)
      display.setCursor(9, 44);
      if ((elapsed / 3200) % 2 == 0) {
        display.printf("GG:%u  COC:%lu", (unsigned)petDaysAlive, (unsigned long)petTotalPets);
        display.setCursor(9, 53);
        display.printf("XP:%lu  HI:%u/%u", (unsigned long)petXp, (unsigned)arcadeHighScore, (unsigned)simonHighScore);
      } else {
        display.printf("ARCADE REC: %u", (unsigned)arcadeHighScore);
        display.setCursor(9, 53);
        display.printf("SIMON  REC: %u", (unsigned)simonHighScore);
      }
      break;
    }

    // --- #6: MAGIC 8-BALL AUTENTICA (20 RISPOSTE UFFICIALI IN ITALIANO!) ---
    case MOOD_EIGHTBALL: {
      static const char* const BALL_L1[20] = {
        "E' CERTO!",   "DECISAMENTE", "SENZA",       "SI,",         "PUOI",
        "DIREI",       "MOLTO",       "BUONE",       "SI!",         "TUTTO",
        "RISPOSTA",    "CHIEDI",      "MEGLIO NON",  "NON POSSO",   "CONCENTRATI",
        "NON CI",      "LA RISPOSTA", "LE FONTI",    "PROSPETTIVE", "MOLTO"
      };
      static const char* const BALL_L2[20] = {
        "SI AL 100%",  "SI!",         "DUBBIO!",     "DI SICURO!",  "CONTARCI!",
        "DI SI!",      "PROBABILE",   "PROSPETTIVE", "CERTO!",      "DICE SI!",
        "CONFUSA...",  "PIU' TARDI",  "DIRLO ORA",   "DIRLO ORA",   "E RICHIEDI",
        "CONTARE...",  "E' NO!",      "DICONO NO",   "NON BUONE",   "DUBBIO..."
      };
      if (elapsed < 1650) {
        // Sfera 8 che si agita nel liquido con bollicine!
        int jx = random(-3, 4);
        int jy = random(-2, 3);
        int cx = 64 + jx, cy = 36 + jy;
        display.drawCircle(cx, cy, 24, SSD1306_WHITE);
        display.drawCircle(cx, cy, 23, SSD1306_WHITE);
        display.fillCircle(cx, cy, 12, SSD1306_WHITE);
        display.setTextSize(2);
        display.setTextColor(SSD1306_BLACK);
        display.setCursor(cx - 5, cy - 7);
        display.print("8");
        // Bollicine agitate ai lati
        display.drawCircle(20, 22 + ((now / 70) % 18), 2, SSD1306_WHITE);
        display.drawCircle(108, 42 - ((now / 85) % 18), 2, SSD1306_WHITE);
      } else {
        // Finestra triangolare 8-Ball + risposta che emerge dal liquido!
        display.drawCircle(64, 36, 25, SSD1306_WHITE);
        display.drawTriangle(64, 13, 39, 54, 89, 54, SSD1306_WHITE);
        uint8_t idx = eightBallIdx % 20;
        display.setTextSize(1);
        display.setTextColor(SSD1306_WHITE);
        int x1 = max(8, (128 - (int)strlen(BALL_L1[idx]) * 6) / 2);
        int x2 = max(8, (128 - (int)strlen(BALL_L2[idx]) * 6) / 2);
        display.fillRect(10, 27, 108, 22, SSD1306_BLACK);
        display.drawRect(10, 27, 108, 22, SSD1306_WHITE);
        display.setCursor(x1, 30);
        display.print(BALL_L1[idx]);
        display.setCursor(x2, 40);
        display.print(BALL_L2[idx]);
      }
      break;
    }

    // --- #7: MINI-GIOCO ARCADE "FLAPPY/DINO MAC" (SX=A SALTA, DX=B SUPER-DASH, HOLD=ESCI) ---
    case MOOD_ARCADE_GAME: {
      // HUD punteggio in alto (y=10..18)
      display.setTextSize(1);
      display.setTextColor(SSD1306_WHITE);
      display.setCursor(4, 10);
      display.printf("PT:%u", (unsigned)arcScore);
      display.setCursor(62, 10);
      display.printf("HI:%u", (unsigned)max(arcScore, arcadeHighScore));
      // Pista scorrevole in basso (y=58)
      display.drawFastHLine(0, 58, 128, SSD1306_WHITE);
      int gShift = (now / 45) % 12;
      for (int gx = -gShift; gx < 128; gx += 12) {
        display.drawPixel(gx, 60, SSD1306_WHITE);
      }
      // Mini Macintosh giocatore (x=16, y=arcMacY)
      int my = (int)arcMacY;
      bool dashing = ((long)(arcDashUntil - now) > 0);
      display.fillRoundRect(16, my, 11, 12, 2, SSD1306_WHITE);
      display.fillRect(18, my + 2, 7, 5, SSD1306_BLACK);
      display.drawPixel(20, my + 4, SSD1306_WHITE);
      display.drawPixel(23, my + 4, SSD1306_WHITE);
      if (dashing) {
        // Scie di velocità Turbo Dash (tasto B)!
        display.drawFastHLine(6, my + 3, 8, SSD1306_WHITE);
        display.drawFastHLine(8, my + 7, 6, SSD1306_WHITE);
      }
      // Ostacoli (0=Floppy Disk, 1=Bomba Classic Mac, 2=Nuvola/Uccello in aria)
      for (int i = 0; i < 2; i++) {
        int ox = (int)arcObsX[i];
        if (ox < -12 || ox > 128) continue;
        if (arcObsType[i] == 0) {
          display.drawRect(ox, 48, 9, 10, SSD1306_WHITE);
          display.fillRect(ox + 2, 48, 5, 4, SSD1306_WHITE);
        } else if (arcObsType[i] == 1) {
          display.fillCircle(ox + 4, 53, 4, SSD1306_WHITE);
          display.drawLine(ox + 5, 48, ox + 8, 45, SSD1306_WHITE);
        } else {
          int wng = ((now / 110) % 2 == 0) ? -2 : 2;
          display.fillRoundRect(ox, 27, 10, 6, 2, SSD1306_WHITE);
          display.drawLine(ox + 2, 27, ox - 2, 25 + wng, SSD1306_WHITE);
          display.drawLine(ox + 8, 27, ox + 12, 25 + wng, SSD1306_WHITE);
        }
      }
      if (arcGameOver) {
        display.fillRect(20, 22, 88, 26, SSD1306_BLACK);
        display.drawRect(20, 22, 88, 26, SSD1306_WHITE);
        display.setCursor(34, 26); display.print("GAME OVER!");
        display.setCursor(25, 37); display.print("TAP:RIGIOCA");
      }
      break;
    }

    // --- #8: SIMON SAYS 5 COLORI APDS-9960 (ROSSO/VERDE/BLU/GIALLO/VIOLA — NO MANO!) ---
    case MOOD_SIMON: {
      static const char* const SIM_NAMES[5] = {"ROSSO", "VERDE", "BLU", "GIALLO", "VIOLA"};
      display.drawRect(3, 10, 122, 52, SSD1306_WHITE);
      display.fillRect(4, 11, 120, 9, SSD1306_WHITE);
      display.setTextSize(1);
      display.setTextColor(SSD1306_BLACK);
      display.setCursor(10, 12);
      display.printf("SIMON LV.%u  HI:%u", (unsigned)simonLen, (unsigned)simonHighScore);
      display.setTextColor(SSD1306_WHITE);
      if (!apdsConnected) {
        display.setCursor(14, 30); display.print("SOLO CON APDS RGB");
      } else if (simonPhase == 0) {
        unsigned long pEl = now - simonPhaseMs;
        uint8_t showIdx = (uint8_t)(pEl / 920UL);
        bool lit = ((pEl % 920UL) < 650UL);
        display.setCursor(22, 23);
        display.printf("MEMORIZZA %u/%u", (unsigned)min<uint8_t>(showIdx + 1, simonLen), (unsigned)simonLen);
        if (lit && showIdx < simonLen) {
          const char *cn = SIM_NAMES[simonSeq[showIdx]];
          display.setTextSize(2);
          int tx = max(8, (128 - (int)strlen(cn) * 12) / 2);
          display.setCursor(tx, 37);
          display.print(cn);
        }
      } else if (simonPhase == 1) {
        display.setCursor(12, 25);
        display.printf("MOSTRA COLORE %u/%u", (unsigned)(simonStep + 1), (unsigned)simonLen);
        display.setCursor(16, 38);
        display.print("DAVANTI AL FLOPPY!");
        // Barra tempo residuo (11s)
        unsigned long rem = (now - simonPhaseMs < 11000UL) ? (11000UL - (now - simonPhaseMs)) : 0;
        int bw = (int)((rem * 104UL) / 11000UL);
        display.drawRect(10, 51, 108, 6, SSD1306_WHITE);
        if (bw > 0) display.fillRect(12, 53, bw, 2, SSD1306_WHITE);
      } else if (simonPhase == 2) {
        display.setTextSize(2);
        display.setCursor(38, 27); display.print("OK!!");
        display.setTextSize(1);
        display.setCursor(18, 48); display.print("TOGLI LA CARD...");
      } else if (simonPhase == 3) {
        display.setTextSize(2);
        display.setCursor(22, 29); display.print("BRAVO!!");
      } else {
        display.setCursor(32, 24); display.print("FINE GIOCO!");
        if (simonExpectedCol >= 0 && simonExpectedCol < 5) {
          display.setCursor(16, 36);
          display.printf("ERA: %s", SIM_NAMES[simonExpectedCol]);
        }
        display.setCursor(24, 49);
        display.printf("PUNTI: %u", (unsigned)((simonLen > 1) ? (simonLen - 1) : 0));
      }
      break;
    }

    // --- #9: SALVASCHERMO CLASSIC MAC (AFTER DARK FLYING TOASTERS & STARFIELD 3D!) ---
    case MOOD_SCREENSAVER: {
      if (saverVariant == 0) {
        // Mitici Tostapane Alati ("Flying Toasters") + Fette di Pane!
        bool wingUp = ((now / 150) % 2 == 0);
        for (int i = 0; i < 4; i++) {
          int tx = (int)toastX[i];
          int ty = (int)toastY[i];
          if (i % 2 == 0) {
            // Tostapane con ali battenti
            display.fillRoundRect(tx, ty + 4, 15, 11, 3, SSD1306_WHITE);
            display.drawFastHLine(tx + 3, ty + 6, 9, SSD1306_BLACK);
            display.drawFastHLine(tx + 3, ty + 8, 9, SSD1306_BLACK);
            if (wingUp) {
              display.fillTriangle(tx + 3, ty + 4, tx + 11, ty + 4, tx + 7, ty - 4, SSD1306_WHITE);
            } else {
              display.fillTriangle(tx + 3, ty + 14, tx + 11, ty + 14, tx + 7, ty + 20, SSD1306_WHITE);
            }
          } else {
            // Fetta di pane tostato che plana!
            display.drawRoundRect(tx, ty + 4, 10, 10, 2, SSD1306_WHITE);
            display.drawPixel(tx + 3, ty + 8, SSD1306_WHITE);
            display.drawPixel(tx + 6, ty + 10, SSD1306_WHITE);
          }
        }
      } else {
        // Campo Stellare 3D in prospettiva Warp!
        for (int i = 0; i < 20; i++) {
          float z = max(2.0f, starZ[i]);
          int sx = 64 + (int)((starX[i] * 28.0f) / z);
          int sy = 36 + (int)((starY[i] * 22.0f) / z);
          int px = 64 + (int)((starX[i] * 28.0f) / (z + 4.5f));
          int py = 36 + (int)((starY[i] * 22.0f) / (z + 4.5f));
          if (sx >= 2 && sx < 126 && sy >= 10 && sy < 62) {
            display.drawLine(px, py, sx, sy, SSD1306_WHITE);
            if (z < 16.0f) display.fillCircle(sx, sy, 1, SSD1306_WHITE);
          }
        }
      }
      break;
    }

    // --- #10: SFIDA 2X MACNET "TIRO ALLA FUNE" (TAP VELOCE!) ---
    case MOOD_TUG_OF_WAR: {
      int8_t mySide = getEffectiveSide();
      int jx = ((now / 65) % 2 == 0) ? -1 : 1;
      // Occhi concentrati che tirano con forza!
      int eyeShift = (mySide == 1) ? -8 : 8;
      display.fillRoundRect(26 + eyeShift + jx, 12, 26, 20, 5, SSD1306_WHITE);
      display.fillRoundRect(76 + eyeShift + jx, 12, 26, 20, 5, SSD1306_WHITE);
      display.fillTriangle(24 + eyeShift + jx, 11, 54 + eyeShift + jx, 11, 54 + eyeShift + jx, 20, SSD1306_BLACK);
      display.fillTriangle(74 + eyeShift + jx, 11, 104 + eyeShift + jx, 11, 74 + eyeShift + jx, 20, SSD1306_BLACK);
      // Corda tesa orizzontale + nodo rosso/bianco che scorre da -100 a +100!
      display.drawFastHLine(4, 41, 120, SSD1306_WHITE);
      display.drawFastHLine(4, 42, 120, SSD1306_WHITE);
      int knotX = 64 + (int)((tugPos * 54L) / 100L);
      display.fillRoundRect(knotX - 4, 36, 9, 12, 2, SSD1306_WHITE);
      display.drawFastVLine(64, 35, 14, SSD1306_WHITE); // Linea centrale
      // Hint in basso
      display.fillRect(4, 52, 120, 10, SSD1306_WHITE);
      display.setTextSize(1);
      display.setTextColor(SSD1306_BLACK);
      display.setCursor(16, 53);
      display.print("TIRA!! TAP VELOCE!");
      break;
    }

    // --- CELEBRAZIONE LEVEL UP TAMAGOTCHI (y = 10..62) ---
    case MOOD_LEVEL_UP: {
      uint32_t tIn = 0, tNeed = 300;
      uint32_t lv = (levelUpNewLv > 1) ? levelUpNewLv : getPetLevelInfo(petXp, tIn, tNeed);
      display.drawRect(3, 10, 122, 52, SSD1306_WHITE);
      display.drawRect(5, 12, 118, 48, SSD1306_WHITE);

      // Frecce ascendenti ai lati ("UP!") animate
      int arrowOff = (int)((elapsed / 90) % 6);
      for (int s = 0; s < 2; s++) {
        int ax = (s == 0) ? 12 : 115;
        int ay = 40 - arrowOff;
        display.drawLine(ax, ay - 4, ax - 3, ay, SSD1306_WHITE);
        display.drawLine(ax, ay - 4, ax + 3, ay, SSD1306_WHITE);
        display.drawFastVLine(ax, ay - 3, 7, SSD1306_WHITE);
      }

      // Scintille / fuochi d'artificio attorno al livello (senza sovrapporre il titolo!)
      static const int8_t spX[8] = {12, 115, 22, 105, 14, 113, 28, 99};
      static const int8_t spY[8] = {52, 52, 55, 55, 45, 45, 36, 36};
      for (int i = 0; i < 8; i++) {
        if (((elapsed / 120) + i) % 3 != 0) {
          int sx = spX[i], sy = spY[i];
          display.drawPixel(sx, sy, SSD1306_WHITE);
          if (((elapsed / 160) + i) % 2 == 0) {
            display.drawFastHLine(sx - 2, sy, 5, SSD1306_WHITE);
            display.drawFastVLine(sx, sy - 2, 5, SSD1306_WHITE);
          }
        }
      }

      // Banner pulsante "LEVEL UP!" (9 char * 12px = 108px, centrato in x=10..117)
      bool invHdr = (elapsed < 1800) ? (((elapsed / 160) % 2) == 0) : false;
      if (invHdr) {
        display.fillRect(8, 15, 112, 17, SSD1306_WHITE);
        display.setTextColor(SSD1306_BLACK);
      } else {
        display.setTextColor(SSD1306_WHITE);
      }
      display.setTextSize(2);
      display.setCursor(10, 16);
      display.print("LEVEL UP!");

      // Nuovo Livello e Grado centrati
      display.setTextSize(1);
      display.setTextColor(SSD1306_WHITE);
      char lvBuf[24];
      snprintf(lvBuf, sizeof(lvBuf), "LV.%lu %s", (unsigned long)lv, getPetRankTitle(lv));
      int tw = (int)strlen(lvBuf) * 6;
      display.setCursor(max(8, 64 - tw / 2), 36);
      display.print(lvBuf);

      // Barra progresso celebrativa che si riempie fino al 100%, poi XP totale
      if (elapsed < 2200) {
        display.drawRect(22, 48, 84, 8, SSD1306_WHITE);
        int fillW = (int)min(80UL, (elapsed * 80UL) / 1400UL);
        if (fillW > 0) display.fillRect(24, 50, fillW, 4, SSD1306_WHITE);
      } else {
        char xpBuf[24];
        snprintf(xpBuf, sizeof(xpBuf), "TOTALE: %lu XP!", (unsigned long)petXp);
        int xw = (int)strlen(xpBuf) * 6;
        display.setCursor(max(8, 64 - xw / 2), 49);
        display.print(xpBuf);
      }
      break;
    }

    // --- MODALITA "SCRIVANIA PRO": MICRO-WIDGET PREVISIONI PROSSIME ORE & OMBRELLINO (y = 10..62) ---
    case MOOD_DESK_PRO: {
      auto drawMiniWIcon = [&](int cx, int cy, int code) {
        if (code == 800) {
          // Sole con raggi animati
          display.fillCircle(cx, cy, 3, SSD1306_WHITE);
          display.drawFastHLine(cx - 6, cy, 2, SSD1306_WHITE);
          display.drawFastHLine(cx + 5, cy, 2, SSD1306_WHITE);
          display.drawFastVLine(cx, cy - 6, 2, SSD1306_WHITE);
          display.drawFastVLine(cx, cy + 5, 2, SSD1306_WHITE);
          if ((now / 360) % 2 == 0) {
            display.drawPixel(cx - 4, cy - 4, SSD1306_WHITE);
            display.drawPixel(cx + 4, cy - 4, SSD1306_WHITE);
            display.drawPixel(cx - 4, cy + 4, SSD1306_WHITE);
            display.drawPixel(cx + 4, cy + 4, SSD1306_WHITE);
          }
        } else if (code == 801 || code == 802) {
          // Sole + Nuvola
          display.fillCircle(cx + 4, cy - 3, 2, SSD1306_WHITE);
          display.fillCircle(cx - 3, cy + 1, 3, SSD1306_WHITE);
          display.fillCircle(cx + 1, cy, 3, SSD1306_WHITE);
          display.fillRect(cx - 3, cy + 1, 7, 4, SSD1306_WHITE);
        } else if (code >= 700 && code < 800) {
          // Nebbia / Foschia
          display.drawFastHLine(cx - 6, cy - 3, 12, SSD1306_WHITE);
          display.drawFastHLine(cx - 4, cy,     10, SSD1306_WHITE);
          display.drawFastHLine(cx - 6, cy + 3, 11, SSD1306_WHITE);
        } else if (code >= 200 && code < 300) {
          // Temporale (Nuvola + Fulmine)
          display.fillCircle(cx - 3, cy - 2, 3, SSD1306_WHITE);
          display.fillCircle(cx + 2, cy - 2, 3, SSD1306_WHITE);
          display.fillRect(cx - 3, cy - 2, 6, 4, SSD1306_WHITE);
          if ((now / 240) % 2 == 0) {
            display.drawLine(cx + 1, cy + 2, cx - 2, cy + 5, SSD1306_WHITE);
            display.drawFastHLine(cx - 2, cy + 5, 4, SSD1306_WHITE);
            display.drawLine(cx + 1, cy + 5, cx - 1, cy + 8, SSD1306_WHITE);
          }
        } else if (code >= 300 && code < 600) {
          // Pioggia (Nuvola + Gocce animate)
          display.fillCircle(cx - 3, cy - 2, 3, SSD1306_WHITE);
          display.fillCircle(cx + 2, cy - 2, 3, SSD1306_WHITE);
          display.fillRect(cx - 3, cy - 2, 6, 4, SSD1306_WHITE);
          int dropOff = (int)((now / 150) % 3);
          display.drawLine(cx - 4, cy + 3 + dropOff, cx - 5, cy + 5 + dropOff, SSD1306_WHITE);
          display.drawLine(cx,     cy + 4 + ((dropOff + 1) % 3), cx - 1, cy + 6 + ((dropOff + 1) % 3), SSD1306_WHITE);
          display.drawLine(cx + 4, cy + 3 + ((dropOff + 2) % 3), cx + 3, cy + 5 + ((dropOff + 2) % 3), SSD1306_WHITE);
        } else if (code >= 600 && code < 700) {
          // Neve (Nuvola + Fiocchi)
          display.fillCircle(cx - 3, cy - 2, 3, SSD1306_WHITE);
          display.fillCircle(cx + 2, cy - 2, 3, SSD1306_WHITE);
          display.fillRect(cx - 3, cy - 2, 6, 4, SSD1306_WHITE);
          int flk = (int)((now / 260) % 3);
          display.drawPixel(cx - 4 + (flk % 2), cy + 4 + flk, SSD1306_WHITE);
          display.drawPixel(cx + 1 - (flk % 2), cy + 5 + ((flk + 1) % 3), SSD1306_WHITE);
          display.drawPixel(cx + 4,             cy + 3 + ((flk + 2) % 3), SSD1306_WHITE);
        } else {
          // Nuvoloso
          display.fillCircle(cx - 4, cy + 1, 3, SSD1306_WHITE);
          display.fillCircle(cx,     cy - 1, 4, SSD1306_WHITE);
          display.fillCircle(cx + 4, cy + 1, 3, SSD1306_WHITE);
          display.fillRect(cx - 4, cy + 1, 9, 4, SSD1306_WHITE);
        }
      };

      // Cornice Classic Mac OS (y = 10..62)
      display.drawRect(3, 10, 122, 52, SSD1306_WHITE);
      display.fillRect(4, 11, 120, 9, SSD1306_WHITE);
      display.setTextSize(1);
      display.setTextColor(SSD1306_BLACK);

      struct tm tiNow;
      char hhmm[8] = "--:--";
      if (getFastLocalTime(tiNow)) {
        snprintf(hhmm, sizeof(hhmm), "%02d:%02d", tiNow.tm_hour, tiNow.tm_min);
      }

      if (!hourlyValid) {
        display.setCursor(10, 12);
        display.print("SCRIVANIA PRO");
        display.setTextColor(SSD1306_WHITE);
        display.setCursor(14, 30);
        display.print("CARICAMENTO");
        display.setCursor(14, 42);
        display.print("OPEN-METEO...");
        break;
      }

      bool showUmbrellaPage = (rainInHours > 0) && (elapsed < 4100);

      if (showUmbrellaPage) {
        // PAGINA 1: AVVISO OMBRELLINO ANIMATO (Pioggia/Temporale/Neve in arrivo!)
        display.setCursor(6, 12);
        display.print("AVVISO METEO");
        display.setCursor(92, 12);
        display.print(hhmm);

        // Ombrellino pixel art animato a sinistra (x=8..36, y=22..58)
        int bob = ((now / 360) % 2 == 0) ? 0 : 1;
        int ux = 22, uy = 37 + bob;
        display.fillCircle(ux, uy, 12, SSD1306_WHITE);
        display.fillRect(ux - 13, uy + 1, 27, 13, SSD1306_BLACK);
        // Archi inferiori dell'ombrello
        display.fillCircle(ux - 8, uy + 1, 2, SSD1306_BLACK);
        display.fillCircle(ux,     uy + 1, 2, SSD1306_BLACK);
        display.fillCircle(ux + 8, uy + 1, 2, SSD1306_BLACK);
        // Puntale e manico a J
        display.drawFastVLine(ux, uy - 14, 3, SSD1306_WHITE);
        display.drawFastVLine(ux, uy + 1, 15, SSD1306_WHITE);
        display.drawPixel(ux - 1, uy + 16, SSD1306_WHITE);
        display.drawPixel(ux - 2, uy + 17, SSD1306_WHITE);
        display.drawPixel(ux - 3, uy + 17, SSD1306_WHITE);
        display.drawPixel(ux - 4, uy + 16, SSD1306_WHITE);
        display.drawPixel(ux - 4, uy + 15, SSD1306_WHITE);

        // Gocce animate (o fiocchi neve / lampo) sopra l'ombrellino
        int dropPhase = (int)((now / 120) % 8);
        for (int d = 0; d < 4; d++) {
          int dx = 9 + d * 8;
          int dy = 21 + ((dropPhase + d * 3) % 8);
          if (dy < uy - 11 || abs(dx - ux) > 10) {
            if (rainAlertCode >= 600 && rainAlertCode < 700) {
              display.drawPixel(dx, dy, SSD1306_WHITE);
            } else {
              display.drawLine(dx, dy, dx - 1, dy + 2, SSD1306_WHITE);
            }
          }
        }
        if (rainAlertCode >= 200 && rainAlertCode < 300 && ((now / 220) % 2 == 0)) {
          display.drawLine(35, 22, 32, 26, SSD1306_WHITE);
          display.drawLine(32, 26, 35, 26, SSD1306_WHITE);
          display.drawLine(35, 26, 33, 30, SSD1306_WHITE);
        }

        // Testo avviso a destra (max 13 char per riga dentro x=39..123!)
        int rIdx = constrain((int)rainInHours - 1, 0, 5);
        bool rainingNow = (weatherCode >= 200 && weatherCode < 700);
        char l1[16], l2[16], l3[16];
        if (rainAlertCode >= 600 && rainAlertCode < 700) {
          if (rainingNow && rainInHours == 1) snprintf(l1, sizeof(l1), "NEVE IN CORSO");
          else snprintf(l1, sizeof(l1), "NEVE TRA %dH!", (int)rainInHours);
        } else if (rainAlertCode >= 200 && rainAlertCode < 300) {
          if (rainingNow && rainInHours == 1) snprintf(l1, sizeof(l1), "TEMPORALE!");
          else snprintf(l1, sizeof(l1), "TEMPORALE %dH!", (int)rainInHours);
        } else {
          if (rainingNow && rainInHours == 1) snprintf(l1, sizeof(l1), "PIOGGIA ORA!");
          else snprintf(l1, sizeof(l1), "PIOGGIA %dH!", (int)rainInHours);
        }
        snprintf(l2, sizeof(l2), "ORE %02d:00 %dC", (int)hourlyHour[rIdx], (int)hourlyTemp[rIdx]);
        snprintf(l3, sizeof(l3), "PROBABIL. %u%%", (unsigned)rainAlertProb);

        display.fillRect(39, 22, 84, 10, SSD1306_WHITE);
        display.setTextColor(SSD1306_BLACK);
        display.setCursor(41, 23);
        display.print(l1);

        display.setTextColor(SSD1306_WHITE);
        display.setCursor(41, 35);
        display.print(l2);
        display.setCursor(41, 44);
        display.print(l3);
        if ((now / 450) % 2 == 0) {
          display.setCursor(41, 53);
          display.print("USA OMBRELLO!");
        }
      } else {
        // PAGINA 2 (o fissa se asciutto): MICRO-WIDGET 3 FASCE ORARIE (+1h, +3h, +5h)
        char hdrBuf[22];
        snprintf(hdrBuf, sizeof(hdrBuf), "%s PROX 6H %dC", hhmm, (int)lroundf(weatherTemp));
        display.setCursor(6, 12);
        display.print(hdrBuf);

        int slots[3] = {0, 2, 4}; // +1h, +3h, +5h
        if (rainInHours == 2) slots[1] = 1;       // Mostra subito l'ora esatta della pioggia!
        else if (rainInHours == 4) slots[1] = 3;
        else if (rainInHours == 6) slots[2] = 5;

        static const int colCx[3] = {23, 64, 104};
        display.drawFastVLine(43, 20, 32, SSD1306_WHITE);
        display.drawFastVLine(84, 20, 32, SSD1306_WHITE);
        display.setTextColor(SSD1306_WHITE);

        for (int c = 0; c < 3; c++) {
          int idx = slots[c];
          int cx = colCx[c];
          char hb[6], tb[8];
          snprintf(hb, sizeof(hb), "%02dh", (int)hourlyHour[idx]);
          display.setCursor(cx - 9, 21);
          display.print(hb);
          drawMiniWIcon(cx, 34, hourlyCode[idx]);
          snprintf(tb, sizeof(tb), "%dC", (int)hourlyTemp[idx]);
          int tw = (int)strlen(tb) * 6;
          display.setCursor(cx - tw / 2, 44);
          display.print(tb);
        }

        // Barra riassuntiva inferiore (y=52..61)
        display.drawFastHLine(4, 52, 120, SSD1306_WHITE);
        char footBuf[22];
        if (rainInHours > 0) {
          snprintf(footBuf, sizeof(footBuf), "OMBRELLO TRA %dH %u%%", (int)rainInHours, (unsigned)rainAlertProb);
        } else {
          int8_t mn = hourlyTemp[0], mx = hourlyTemp[0];
          for (int k = 1; k < 6; k++) {
            if (hourlyTemp[k] < mn) mn = hourlyTemp[k];
            if (hourlyTemp[k] > mx) mx = hourlyTemp[k];
          }
          snprintf(footBuf, sizeof(footBuf), "6H ASCIUTTO %d..%dC", (int)mn, (int)mx);
        }
        int fw = (int)strlen(footBuf) * 6;
        display.setCursor(max(6, 64 - fw / 2), 54);
        display.print(footBuf);
      }
      break;
    }

    // --- MINI-GIOCO SPACE MAC (Space Invaders Classic Mac, y = 10..62) ---
    case MOOD_SPACE_MAC: {
      display.setTextSize(1);
      display.setTextColor(SSD1306_WHITE);
      display.setCursor(3, 10);
      display.printf("SPC W%u", (unsigned)spcWave);
      display.setCursor(52, 10);
      display.printf("%u", (unsigned)spcScore);
      for (int l = 0; l < spcLives; l++) {
        display.fillCircle(106 + l * 7, 13, 2, SSD1306_WHITE);
      }
      display.drawFastHLine(2, 16, 124, SSD1306_WHITE);

      // Alieni 2x5 animati
      bool legFlip = ((now / 260) % 2 == 0);
      for (int i = 0; i < 10; i++) {
        if (!spcAliens[i]) continue;
        int ax = (int)spcAlienX + (i % 5) * 18;
        int ay = (int)spcAlienY + (i / 5) * 10;
        display.fillRect(ax + 1, ay + 1, 8, 4, SSD1306_WHITE);
        display.drawPixel(ax + 3, ay + 2, SSD1306_BLACK);
        display.drawPixel(ax + 6, ay + 2, SSD1306_BLACK);
        display.drawPixel(ax + 2, ay, SSD1306_WHITE);
        display.drawPixel(ax + 7, ay, SSD1306_WHITE);
        if (legFlip) {
          display.drawPixel(ax, ay + 5, SSD1306_WHITE);
          display.drawPixel(ax + 9, ay + 5, SSD1306_WHITE);
        } else {
          display.drawPixel(ax + 2, ay + 5, SSD1306_WHITE);
          display.drawPixel(ax + 7, ay + 5, SSD1306_WHITE);
        }
      }
      // Laser giocatore e plasma nemico
      if (spcBulY >= 16.0f) display.drawFastVLine((int)spcBulX, (int)spcBulY, 4, SSD1306_WHITE);
      if (spcEnBulY <= 62.0f) display.fillRect((int)spcEnBulX - 1, (int)spcEnBulY, 2, 4, SSD1306_WHITE);

      // Navicella Mac in basso (y=55..61)
      if ((long)(now - spcHitFlashUntil) >= 0 || ((now / 60) % 2 == 0)) {
        int sx = (int)spcShipX;
        display.fillTriangle(sx, 55, sx - 7, 61, sx + 7, 61, SSD1306_WHITE);
        display.drawPixel(sx, 58, SSD1306_BLACK);
      }

      if (spcGameOver) {
        display.fillRect(16, 19, 96, 35, SSD1306_BLACK);
        display.drawRect(16, 19, 96, 35, SSD1306_WHITE);
        display.setCursor(37, 23); display.print("GAME OVER");
        display.setCursor(24, 34); display.printf("PT:%u HI:%u", (unsigned)spcScore, (unsigned)spaceHighScore);
        display.setCursor(22, 44); display.print("TAP:RIGIOCA");
      }
      break;
    }

    // --- MINI-GIOCO BREAKOUT MAC (Arkanoid Mattoncini, y = 10..62) ---
    case MOOD_BREAKOUT: {
      display.setTextSize(1);
      display.setTextColor(SSD1306_WHITE);
      display.setCursor(3, 10);
      display.printf("BRK L%u", (unsigned)brkLevel);
      display.setCursor(52, 10);
      display.printf("%u", (unsigned)brkScore);
      for (int l = 0; l < brkLives; l++) {
        display.fillCircle(106 + l * 7, 13, 2, SSD1306_WHITE);
      }
      display.drawRect(2, 16, 124, 46, SSD1306_WHITE);

      // 3 righe x 8 mattoncini
      for (int r = 0; r < 3; r++) {
        for (int c = 0; c < 8; c++) {
          if (!(brkBricks[r] & (1 << c))) continue;
          int bx = 4 + c * 15;
          int by = 18 + r * 5;
          if (r == 0)      display.fillRect(bx, by, 13, 3, SSD1306_WHITE);
          else if (r == 1) { display.drawRect(bx, by, 13, 3, SSD1306_WHITE); display.drawFastHLine(bx + 2, by + 1, 9, SSD1306_WHITE); }
          else             display.drawRect(bx, by, 13, 3, SSD1306_WHITE);
        }
      }
      // Pallina e Racchetta (y=58)
      display.fillRect((int)brkBallX - 1, (int)brkBallY - 1, 3, 3, SSD1306_WHITE);
      display.fillRoundRect((int)brkPadX - 12, 57, 24, 3, 1, SSD1306_WHITE);

      if (brkGameOver) {
        display.fillRect(16, 19, 96, 35, SSD1306_BLACK);
        display.drawRect(16, 19, 96, 35, SSD1306_WHITE);
        display.setCursor(37, 23); display.print("GAME OVER");
        display.setCursor(24, 34); display.printf("PT:%u HI:%u", (unsigned)brkScore, (unsigned)breakoutHighScore);
        display.setCursor(22, 44); display.print("TAP:RIGIOCA");
      }
      break;
    }

    // --- MINI-GIOCO ACCHIAPPA FLOPPY (Floppy & Cuori vs Bombe 1984, y = 10..62) ---
    case MOOD_CATCH_GAME: {
      display.setTextSize(1);
      display.setTextColor(SSD1306_WHITE);
      display.setCursor(3, 10);
      display.print("FLOPPY");
      display.setCursor(52, 10);
      display.printf("%u", (unsigned)catScore);
      for (int l = 0; l < catLives; l++) {
        display.fillCircle(106 + l * 7, 13, 2, SSD1306_WHITE);
      }
      display.drawFastHLine(2, 16, 124, SSD1306_WHITE);

      // Oggetti che cadono (0=Floppy, 1=Cuore Bonus, 2=Bomba Mac!)
      for (int i = 0; i < 3; i++) {
        int ix = (int)catItemX[i];
        int iy = (int)catItemY[i];
        if (iy < 17 || iy > 60) continue;
        if (catItemType[i] == 2) {
          // Bomba Mac 1984 con miccia scintillante
          display.fillCircle(ix, iy + 3, 4, SSD1306_WHITE);
          display.drawLine(ix + 2, iy - 1, ix + 4, iy - 3, SSD1306_WHITE);
          if ((now / 110) % 2 == 0) display.drawPixel(ix + 5, iy - 3, SSD1306_WHITE);
        } else if (catItemType[i] == 1) {
          // Cuore bonus
          drawHeart(ix, iy + 2, 3);
        } else {
          // Floppy Disk
          display.drawRect(ix - 4, iy, 8, 8, SSD1306_WHITE);
          display.fillRect(ix - 2, iy, 4, 3, SSD1306_WHITE);
          display.drawPixel(ix, iy + 5, SSD1306_WHITE);
        }
      }

      // Cestino / Mac Caddy in basso (y=55..61)
      if ((long)(now - catHitFlashUntil) >= 0 || ((now / 60) % 2 == 0)) {
        int cx = (int)catX;
        display.drawFastHLine(cx - 11, 61, 23, SSD1306_WHITE);
        display.drawFastHLine(cx - 10, 60, 21, SSD1306_WHITE);
        display.drawFastVLine(cx - 11, 55, 6, SSD1306_WHITE);
        display.drawFastVLine(cx + 11, 55, 6, SSD1306_WHITE);
        display.drawFastVLine(cx - 10, 56, 5, SSD1306_WHITE);
        display.drawFastVLine(cx + 10, 56, 5, SSD1306_WHITE);
      }

      if (catGameOver) {
        display.fillRect(16, 19, 96, 35, SSD1306_BLACK);
        display.drawRect(16, 19, 96, 35, SSD1306_WHITE);
        display.setCursor(37, 23); display.print("GAME OVER");
        display.setCursor(24, 34); display.printf("PT:%u HI:%u", (unsigned)catScore, (unsigned)catchHighScore);
        display.setCursor(22, 44); display.print("TAP:RIGIOCA");
      }
      break;
    }

    default:
      display.invertDisplay(false);
      break;
  }

  // Badge bustina "hai messaggi non letti" sincronizzato in tempo reale con iPhone (visibile in IDLE/LOOK)
  if ((currentMood == MOOD_IDLE || currentMood == MOOD_LOOK) && ancsUnreadCount > 0 && ((now / 700) % 2 == 0)) {
    display.fillRect(111, 4, 11, 9, SSD1306_BLACK);
    display.drawRect(112, 5, 9, 7, SSD1306_WHITE);
    display.drawLine(112, 5, 116, 9, SSD1306_WHITE);
    display.drawLine(120, 5, 116, 9, SSD1306_WHITE);
  }

  flushOledDisplay();
}