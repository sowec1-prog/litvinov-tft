#include <Arduino.h>
#include <ArduinoOTA.h>
#include <HTTPClient.h>
#include <HTTPUpdate.h>
#include <Update.h>
#include <WiFiClientSecure.h>
#include <mbedtls/sha256.h>
#include <WiFi.h>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>
#include <freertos/semphr.h>
#include <freertos/task.h>
#include <WebServer.h>
#include <DNSServer.h>
#include <Preferences.h>
#include <SPI.h>
#include <time.h>
#include <esp_sntp.h>
#include <esp_system.h>
#include <esp_heap_caps.h>
#include <math.h>
#include <Adafruit_GFX.h>
#include <Adafruit_ILI9341.h>
#include <Adafruit_NeoPixel.h>
#include <XPT2046_Touchscreen.h>
#include <U8g2_for_Adafruit_GFX.h>
#include <ArduinoJson.h>
#include "hockey_log_logic.h"
#include "hockey_poll_logic.h"
#include "ota_stream_logic.h"
#include "preview_icons.h"
#include "hockey_team_logos.h"
#include "football_team_logos.h"
#include "competition_logos.h"
#include "remote_ota_ca.h"
#include "config.h"
#include "worker_clock_saver.h"

#ifndef TFT_SETUP_AP_SSID
#define TFT_SETUP_AP_SSID "Litvinov-TFT-Setup"
#endif
#ifndef TFT_SETUP_AP_PASSWORD
#define TFT_SETUP_AP_PASSWORD "litvinov"
#endif
#ifndef TFT_RESET_WIFI_ON_BOOT
#define TFT_RESET_WIFI_ON_BOOT 0
#endif
#ifndef TFT_FOOTBALL_TEAM_CODE
#define TFT_FOOTBALL_TEAM_CODE "SPA"
#endif
#ifndef TFT_FOOTBALL_TEAM_LABEL
#define TFT_FOOTBALL_TEAM_LABEL "SPARTA"
#endif
#ifndef TFT_RGB_LED_PIN
#define TFT_RGB_LED_PIN 48
#endif
#ifndef TFT_RGB_LED_COUNT
#define TFT_RGB_LED_COUNT 1
#endif
#ifndef TFT_REMOTE_UPDATE_CHANNEL
#define TFT_REMOTE_UPDATE_CHANNEL "sparta"
#endif
#ifndef TFT_FIRMWARE_VERSION
#define TFT_FIRMWARE_VERSION "1.3.0"
#endif
#ifndef TFT_WORKER_CLOCK_SCREENSAVER
#define TFT_WORKER_CLOCK_SCREENSAVER 0
#endif

static constexpr uint32_t POLL_INTERVAL_LIVE_MS = 5000;
static constexpr uint32_t POLL_INTERVAL_OTHER_MS = 30000;
static constexpr uint32_t HTTP_REQUEST_TIMEOUT_MS = 30000;
static constexpr uint32_t WIFI_WAIT_TIMEOUT_MS = 15000;
static constexpr uint32_t HTTP_RETRY_PAUSE_MS = 2000;
static constexpr uint8_t HTTP_REQUEST_ATTEMPTS = 3;
static constexpr uint32_t kIncompleteRetryDelayMs = 5000;
static constexpr uint8_t kIncompleteRetryMaxAttempts = 3;
static constexpr int HTTP_WIFI_UNAVAILABLE = -100;
static constexpr uint32_t IDLE_CLOCK_TIMEOUT_MS = 5UL * 60UL * 1000UL;
// V hodinovém spořiči je podsvit hlavní odběr; live obrazovka se vždy vrátí na uživatelský jas.
// Hodinový spořič zůstává úspornější než live obrazovka, ale při 60 % je dobře čitelný i přes den.
static constexpr uint8_t CLOCK_SAVER_BRIGHTNESS = 60;
static constexpr uint8_t INTERMISSION_BRIGHTNESS = 35;
// TFT backlight is ramped after boot so it does not overlap a full inrush with Wi-Fi startup.
static constexpr uint32_t BOOT_BACKLIGHT_RAMP_MS = 1600;
// HTTPS OTA stačí ověřit při startu a pak jednou za 24 hodin.
static constexpr uint32_t REMOTE_UPDATE_CHECK_MS = 24UL * 60UL * 60UL * 1000UL;
static constexpr uint32_t OTA_HTTP_TIMEOUT_MS = 60000UL;
static constexpr uint32_t OTA_STREAM_NO_PROGRESS_MS = 60000UL;
static constexpr uint32_t OTA_STREAM_TOTAL_DEADLINE_MS = 300000UL;
static constexpr uint32_t OTA_STREAM_TIMEOUT_SECONDS = 60UL;
static constexpr uint32_t OTA_STREAM_CHUNK_BYTES = 4096UL;
static constexpr uint8_t OTA_DOWNLOAD_ATTEMPTS = 3;
static constexpr uint32_t SKY_LOCATION_RETRY_MS = 15UL * 60UL * 1000UL;
static constexpr uint32_t SKY_LOCATION_REFRESH_MS = 24UL * 60UL * 60UL * 1000UL;
static constexpr char DEFAULT_TIMEZONE_POSIX[] = "CET-1CEST,M3.5.0/2,M10.5.0/3";
static constexpr uint16_t TOP_BAR_H = 28;
static constexpr uint16_t BACKGROUND = ILI9341_BLACK;
static constexpr uint16_t PANEL = 0x10C4;  // preview CSS #101823
static constexpr uint16_t LINE = 0x29A5;
static constexpr uint16_t LIME = 0xD7E0;
static constexpr uint16_t LIT_RED = 0xC800;
static constexpr bool TOUCH_DIAGNOSTIC = false;
static constexpr uint32_t WIFI_SETUP_DELAY_MS = 120000;
static constexpr byte DNS_PORT = 53;

WebServer wifiSetupServer(80);
DNSServer wifiSetupDns;
Preferences wifiPreferences;
Preferences skyPreferences;
double skyLatitude = 0.0;
double skyLongitude = 0.0;
String skyTimezonePosix;
bool skyLocationLoaded = false;
bool skyLocationFetchSucceeded = false;
bool skyFetchAttempted = false;
bool skyWifiWasConnected = false;
uint32_t lastSkyFetchAttempt = 0;
bool wifiSetupPortalActive = false;
bool wifiSetupStarted = false;
bool wifiSetupPortalSuppressed = false;
uint32_t wifiConnectStarted = 0;
bool forceWifiSetup = false;
String savedWifiSsid;
String savedWifiPassword;

static_assert(TFT_SCK_PIN >= 0 && TFT_MOSI_PIN >= 0 && TFT_MISO_PIN >= 0, "Set TFT SPI pins in local config.h.");
static_assert(TFT_CS_PIN >= 0 && TFT_DC_PIN >= 0 && TFT_RST_PIN >= 0, "Set TFT control pins in local config.h.");

Adafruit_ILI9341 tft(TFT_CS_PIN, TFT_DC_PIN, TFT_RST_PIN);
XPT2046_Touchscreen touch(TOUCH_CS_PIN, TOUCH_IRQ_PIN);
U8G2_FOR_ADAFRUIT_GFX u8g2;
// RGB test confirmed the TFT WS2812B data line is GPIO48.
Adafruit_NeoPixel goalLed(TFT_RGB_LED_COUNT, TFT_RGB_LED_PIN, NEO_GRB + NEO_KHZ800);

enum Screen : uint8_t { HOME, HOCKEY, FOOTBALL };
enum class NetworkJobType : uint8_t { kSport, kSky, kRemoteOta };
struct NetworkJob {
  NetworkJobType type;
  Screen requestedScreen;
  bool setupPortalActive;
};
struct NetworkResult {
  NetworkJobType type;
  Screen requestedScreen;
  int httpStatus;
  char* body;
  size_t bodyLength;
};
constexpr BaseType_t NETWORK_WORKER_CORE = 0;
constexpr UBaseType_t NETWORK_WORKER_PRIORITY = 1;
static_assert(ARDUINO_RUNNING_CORE == 1,
              "TFT drawing loop must stay on ESP32-S3 core 1");
static_assert(NETWORK_WORKER_CORE == 0 &&
                  NETWORK_WORKER_CORE != ARDUINO_RUNNING_CORE,
              "Network worker must stay isolated on core 0");
constexpr uint32_t NETWORK_WORKER_STACK_BYTES = 12288;
QueueHandle_t networkJobQueue = nullptr;
QueueHandle_t networkResultQueue = nullptr;
TaskHandle_t networkWorkerHandle = nullptr;
SemaphoreHandle_t otaUpdateMutex = nullptr;
volatile bool localOtaInProgress = false;
bool networkWorkerReady = false;
int lastWifiStatusForLog = -1;
bool timeSyncReported = false;
bool sportFetchPending = false;
bool sportFetchInFlight = false;
bool incompleteRetryPending = false;
uint8_t incompleteRetryAttempts = 0;
uint32_t incompleteRetryDueAt = 0;
bool skyFetchInFlight = false;
uint32_t retainedMatchStartEpoch = 0;
Screen screen = HOME;

struct MatchData {
  String state = "scheduled";
  String homeCode = "LIT";
  String awayCode = "KOM";
  String homeLogo = "litvinov";
  String awayLogo = "kometa";
  String eventId;
  String audioCue;
  String goalSide;
  String liveEvent;
  String liveEventCode;
  String penaltyIndicator;
  String penaltyText;
  String penaltyState;
  String penaltyPlayer;
  String statusText = "25.10. 17:30";
  String periodText;
  String competition;
  int scoreHome = 0;
  int scoreAway = 0;
  int tablePosition = 0;
  uint32_t matchStartEpoch = 0;
  bool cached = false;
};
MatchData match;
bool hockeyDataLoaded = false;
bool finishedHoldStarted = false;
uint32_t finishedHoldStartedAt = 0;

void persistSelectedScreen() {
  Preferences uiPreferences;
  uiPreferences.begin("ui", false);
  uiPreferences.putUChar("screen", static_cast<uint8_t>(screen));
  uiPreferences.end();
}

void restoreSelectedScreen() {
  Preferences uiPreferences;
  uiPreferences.begin("ui", true);
  const uint8_t stored = uiPreferences.getUChar("screen", 0xFF);
  uiPreferences.end();
  screen = stored == HOME ? HOME : (stored == FOOTBALL ? FOOTBALL : HOCKEY);
  if (screen == FOOTBALL) {
    match.homeCode = TFT_FOOTBALL_TEAM_CODE;
    match.awayCode = "?";
    match.homeLogo = TFT_FOOTBALL_TEAM_CODE;
    match.awayLogo = "";
    match.statusText = "NACITAM FOTBAL";
  } else if (screen == HOCKEY) {
    match.statusText = "NACITAM HOKEJ";
  }
}

uint32_t lastPoll = 0;
uint32_t lastRemoteUpdateCheck = 0;
uint32_t lastTouch = 0;
uint32_t lastUserActivity = 0;
uint32_t lastClockFrameAt = 0;
bool clockSaverActive = false;
bool gameFrameDrawn = false;
bool needsRedraw = true;
bool otaReady = false;
bool otaConfigReported = false;
uint8_t brightness = 82;
bool bootBacklightRampActive = false;
bool preMatchMonitoring = false;
bool clockWifiSuspended = false;
uint32_t bootBacklightRampStarted = 0;
int debugRawX = 0, debugRawY = 0, debugMapX = 0, debugMapY = 0;
bool debugTouchSeen = false;
String previousGoalEventId;
String lastTopBarClock;
uint32_t lastTopBarClockCheck = 0;
bool goalBaselineKnown = false;
bool goalAnimationActive = false;
bool goalByHome = true;
uint32_t goalAnimationStarted = 0;
uint32_t lastGoalFrame = 0;
bool goalLedFlashActive = false;
uint32_t goalLedFlashStarted = 0;
uint32_t goalLedFlashColor = 0;
uint8_t goalLedFlashStep = 0xFF;
bool footballScoreBaselineKnown = false;
int previousFootballFavoriteScore = 0;
int previousFootballOpponentScore = 0;

int clampMap(int value, int fromLow, int fromHigh, int toLow, int toHigh) {
  const long mapped = map(value, fromLow, fromHigh, toLow, toHigh);
  return constrain(mapped, min(toLow, toHigh), max(toLow, toHigh));
}

bool otaConfigured() {
  return strlen(OTA_PASSWORD) >= 12 && strncmp(OTA_PASSWORD, "CHANGE_ME_", 10) != 0;
}

const char* resetReasonName(esp_reset_reason_t reason) {
  switch (reason) {
    case ESP_RST_POWERON: return "POWERON";
    case ESP_RST_EXT: return "EXTERNAL";
    case ESP_RST_SW: return "SOFTWARE";
    case ESP_RST_PANIC: return "PANIC";
    case ESP_RST_INT_WDT: return "INT_WATCHDOG";
    case ESP_RST_TASK_WDT: return "TASK_WATCHDOG";
    case ESP_RST_WDT: return "WATCHDOG";
    case ESP_RST_DEEPSLEEP: return "DEEPSLEEP";
    case ESP_RST_BROWNOUT: return "BROWNOUT";
    case ESP_RST_SDIO: return "SDIO";
    default: return "OTHER";
  }
}

const char* configuredTimezonePosix() {
  return skyTimezonePosix.isEmpty()
      ? DEFAULT_TIMEZONE_POSIX : skyTimezonePosix.c_str();
}

void logWifiStateChange() {
  const int status = static_cast<int>(WiFi.status());
  if (status == lastWifiStatusForLog) return;
  lastWifiStatusForLog = status;
  const char* name = status == WL_CONNECTED ? "connected"
      : status == WL_CONNECT_FAILED ? "connect-failed"
      : status == WL_CONNECTION_LOST ? "connection-lost" : "not-connected";
  Serial.printf("[WIFI] state=%s code=%d\n", name, status);
}

void logTimeSyncIfReady() {
  if (timeSyncReported) return;
  time_t epoch = 0;
  time(&epoch);
  if (epoch < 1700000000) return;
  timeSyncReported = true;
  Serial.printf("[TIME] ntp=sync tz_posix=%s\n", configuredTimezonePosix());
}

void writeBacklight(uint8_t percent) {
  ledcWrite(0, map(constrain(percent, 0, 100), 0, 100, 0, 255));
}

void setBrightness(uint8_t percent) {
  brightness = constrain(percent, 20, 100);
  if (!clockSaverActive && !bootBacklightRampActive) writeBacklight(brightness);
}

void updateBootBacklightRamp() {
  if (!bootBacklightRampActive) return;
  const uint32_t elapsed = millis() - bootBacklightRampStarted;
  if (elapsed >= BOOT_BACKLIGHT_RAMP_MS) {
    bootBacklightRampActive = false;
    writeBacklight(brightness);
    return;
  }
  writeBacklight(map(elapsed, 0, BOOT_BACKLIGHT_RAMP_MS, 0, brightness));
}

void startOta() {
  if (!otaConfigured()) {
    if (!otaConfigReported) {
      Serial.println("[OTA] local-arduinoota=disabled reason=not-configured");
      otaConfigReported = true;
    }
    return;
  }
  ArduinoOTA.setHostname(OTA_HOSTNAME);
  ArduinoOTA.setPassword(OTA_PASSWORD);
  ArduinoOTA.onStart([]() { localOtaInProgress = true; });
  ArduinoOTA.onEnd([]() { localOtaInProgress = false; });
  ArduinoOTA.onError([](ota_error_t error) {
    (void)error;
    localOtaInProgress = false;
  });
  ArduinoOTA.begin();
  otaReady = true;
  Serial.printf("[OTA] local-arduinoota=ready host=%s\n", OTA_HOSTNAME);
}

void startWifi() {
  wifiPreferences.begin("wifi", false);
#if TFT_RESET_WIFI_ON_BOOT
  if (!wifiPreferences.getBool("reset_done", false)) {
    wifiPreferences.clear();
    wifiPreferences.putBool("reset_done", true);
    wifiPreferences.putBool("setup_mode", true);
  }
#endif
  forceWifiSetup = wifiPreferences.getBool("setup_mode", false);
  savedWifiSsid = wifiPreferences.getString("ssid", "");
  savedWifiPassword = wifiPreferences.getString("pass", "");
  wifiPreferences.end();
  WiFi.mode(WIFI_STA);
  // Modem sleep keeps the association but reduces idle radio consumption.
  WiFi.setSleep(true);
  if (forceWifiSetup) {
    wifiConnectStarted = millis() - WIFI_SETUP_DELAY_MS;
    Serial.println("[WIFI] setup=portal-pending");
    return;
  }
  if (!savedWifiSsid.isEmpty()) WiFi.begin(savedWifiSsid.c_str(), savedWifiPassword.c_str());
  else WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
  wifiConnectStarted = millis();
  Serial.println("[WIFI] connection=started");
}

void showWifiSetupPage() {
  const int count = WiFi.scanNetworks();
  String options;
  for (int i = 0; i < count; ++i) {
    const String ssid = WiFi.SSID(i);
    if (!ssid.isEmpty()) options += "<option value='" + ssid + "'>";
  }
  WiFi.scanDelete();
  const String page = "<!doctype html><meta name=viewport content='width=device-width,initial-scale=1'>"
    "<title>Litvinov TFT Wi-Fi</title><style>body{font-family:sans-serif;max-width:32rem;margin:2rem auto;padding:0 1rem}input,button{box-sizing:border-box;width:100%;font-size:1rem;padding:.7rem;margin:.4rem 0}button{background:#bd0000;color:white;border:0;border-radius:.3rem}</style>"
    "<h2>Litvinov TFT - Wi-Fi</h2><p>Vyber nebo napiš 2,4 GHz Wi-Fi a heslo. Po uložení se TFT připojí a hotspot zmizí.</p>"
    "<form method=post action=/save><label>Wi-Fi síť</label><input name=ssid list=ssids required><datalist id=ssids>" + options + "</datalist>"
    "<label>Heslo Wi-Fi</label><input name=pass type=password required><button type=submit>Uložit a připojit</button></form>";
  wifiSetupServer.send(200, "text/html; charset=utf-8", page);
}

void saveWifiSetup() {
  const String ssid = wifiSetupServer.arg("ssid");
  const String password = wifiSetupServer.arg("pass");
  if (ssid.isEmpty() || password.isEmpty()) {
    wifiSetupServer.send(400, "text/plain; charset=utf-8", "Chybí název sítě nebo heslo.");
    return;
  }
  wifiPreferences.begin("wifi", false);
  wifiPreferences.putString("ssid", ssid);
  wifiPreferences.putString("pass", password);
  wifiPreferences.putBool("setup_mode", false);
  wifiPreferences.end();
  forceWifiSetup = false;
  savedWifiSsid = ssid;
  savedWifiPassword = password;
  wifiSetupServer.send(200, "text/html; charset=utf-8", "<meta name=viewport content='width=device-width'><h2>Uloženo</h2><p>TFT se připojuje. Hotspot za chvíli zmizí.</p>");
  WiFi.begin(savedWifiSsid.c_str(), savedWifiPassword.c_str());
  wifiConnectStarted = millis();
}

void startWifiSetupPortal() {
  if (wifiSetupPortalActive) return;
  WiFi.mode(WIFI_AP_STA);
  WiFi.softAP(TFT_SETUP_AP_SSID, TFT_SETUP_AP_PASSWORD);
  wifiSetupDns.start(DNS_PORT, "*", WiFi.softAPIP());
  wifiSetupServer.on("/", HTTP_GET, showWifiSetupPage);
  wifiSetupServer.on("/save", HTTP_POST, saveWifiSetup);
  wifiSetupServer.on("/generate_204", HTTP_GET, showWifiSetupPage);
  wifiSetupServer.onNotFound(showWifiSetupPage);
  wifiSetupServer.begin();
  wifiSetupPortalActive = true;
  match.statusText = "WIFI: 192.168.4.1";
  needsRedraw = true;
  Serial.println("[WIFI] state=setup-portal");
  Serial.printf("Wi-Fi setup portal: %s / 192.168.4.1\n", TFT_SETUP_AP_SSID);
}

void stopWifiSetupPortal() {
  if (!wifiSetupPortalActive) return;
  wifiSetupDns.stop();
  wifiSetupServer.stop();
  WiFi.softAPdisconnect(true);
  WiFi.mode(WIFI_STA);
  wifiSetupPortalActive = false;
  needsRedraw = true;
}

void handleWifiSetup() {
  if (wifiSetupPortalSuppressed) return;
  if (wifiSetupPortalActive) {
    wifiSetupDns.processNextRequest();
    wifiSetupServer.handleClient();
  }
  if (WiFi.status() == WL_CONNECTED) {
    stopWifiSetupPortal();
    return;
  }
  if (millis() - wifiConnectStarted >= WIFI_SETUP_DELAY_MS) startWifiSetupPortal();
}

void drawAsciiCentered(const String &text, int y, uint8_t size, uint16_t color) {
  tft.setTextSize(size);
  tft.setTextColor(color);
  const int x = max(0, (320 - int(text.length()) * 6 * size) / 2);
  tft.setCursor(x, y);
  tft.print(text);
}

void drawUtf8Centered(const char *text, int baseline, uint16_t color) {
  // The latin subset omits Czech glyphs such as č, ě and ř.
  u8g2.setFont(u8g2_font_unifont_t_extended);
  u8g2.setFontMode(1);
  u8g2.setForegroundColor(color);
  String fitted(text);
  // Cut only at UTF-8 codepoint boundaries; never draw beyond the 320px panel.
  while (u8g2.getUTF8Width(fitted.c_str()) > 316 && fitted.length() > 0) {
    int last = fitted.length() - 1;
    while (last > 0 && (static_cast<uint8_t>(fitted[last]) & 0xC0) == 0x80) --last;
    fitted.remove(last);
  }
  const int x = max(2, (320 - u8g2.getUTF8Width(fitted.c_str())) / 2);
  u8g2.drawUTF8(x, baseline, fitted.c_str());
}

String clockText() {
  struct tm timeinfo;
  if (!getLocalTime(&timeinfo, 5)) return "--.-- --:--";
  char buffer[18];
  strftime(buffer, sizeof(buffer), "%d.%m. %H:%M", &timeinfo);
  return String(buffer);
}

uint32_t currentEpoch() {
  time_t now = 0;
  time(&now);
  return now > 0 ? static_cast<uint32_t>(now) : 0;
}

bool isCurrentLocalMatchDay(uint32_t matchStartEpoch) {
  // Recheck each second so the 30-minute schedule flips at local midnight.
  static bool cacheValid = false;
  static bool cachedMatchDay = false;
  static uint32_t cachedMatchStartEpoch = 0;
  static uint32_t lastCheckMillis = 0;
  const uint32_t nowMillis = millis();
  if (!cacheValid || cachedMatchStartEpoch != matchStartEpoch ||
      nowMillis - lastCheckMillis >= 1000UL) {
    cacheValid = true;
    cachedMatchStartEpoch = matchStartEpoch;
    lastCheckMillis = nowMillis;
    cachedMatchDay = false;

    const uint32_t nowEpoch = currentEpoch();
    if (nowEpoch < 1700000000UL || matchStartEpoch < 1700000000UL) return false;
    const time_t nowTime = static_cast<time_t>(nowEpoch);
    const time_t startTime = static_cast<time_t>(matchStartEpoch);
    struct tm nowLocal = {};
    struct tm startLocal = {};
    if (localtime_r(&nowTime, &nowLocal) == nullptr ||
        localtime_r(&startTime, &startLocal) == nullptr) return false;
    cachedMatchDay = hockey_poll_logic::sameLocalCalendarDay(
        nowLocal.tm_year, nowLocal.tm_yday,
        startLocal.tm_year, startLocal.tm_yday);
  }
  return cachedMatchDay;
}

void persistMatchStartEpoch(uint32_t epoch) {
  if (epoch == retainedMatchStartEpoch) return;
  retainedMatchStartEpoch = epoch;
  Preferences sleepPreferences;
  sleepPreferences.begin("sleep", false);
  sleepPreferences.putULong("match_epoch", epoch);
  sleepPreferences.end();
}

void restoreMatchStartEpoch() {
  if (retainedMatchStartEpoch != 0) return;
  Preferences sleepPreferences;
  sleepPreferences.begin("sleep", true);
  retainedMatchStartEpoch = sleepPreferences.getULong("match_epoch", 0);
  sleepPreferences.end();
}

bool matchWakeWindowActive() {
  const uint32_t now = currentEpoch();
  if (now < 1700000000UL || retainedMatchStartEpoch == 0) return false;
  return retainedMatchStartEpoch <= now + 10UL * 60UL;
}

void pauseWifiForClock() {
  // TFT je napájené ze sítě: spořič smí ztlumit pouze podsvit.
  // Wi-Fi, veřejné sportovní aktualizace i OTA zůstávají připojené.
}

void resumeWifiAfterClock() {
  // Wi-Fi nebyla při spořiči vypnuta, není co obnovovat.
}

void drawWifiIcon();

bool liveMatchScreenActive() {
  return screen != HOME && match.state == "live";
}

bool shouldShowClockSaver() {
#if TFT_WORKER_CLOCK_SCREENSAVER
  return !wifiSetupPortalActive && !preMatchMonitoring && !liveMatchScreenActive() &&
      millis() - lastUserActivity >= IDLE_CLOCK_TIMEOUT_MS;
#else
  return false;
#endif
}

int64_t civilTimeSeconds(const struct tm& value) {
  int year = value.tm_year + 1900;
  const int month = value.tm_mon + 1;
  year -= month <= 2;
  const int era = (year >= 0 ? year : year - 399) / 400;
  const unsigned yearOfEra = static_cast<unsigned>(year - era * 400);
  const unsigned shiftedMonth = static_cast<unsigned>(month + (month > 2 ? -3 : 9));
  const unsigned dayOfYear = (153 * shiftedMonth + 2) / 5 +
                             static_cast<unsigned>(value.tm_mday - 1);
  const unsigned dayOfEra = yearOfEra * 365 + yearOfEra / 4 -
                            yearOfEra / 100 + dayOfYear;
  const int64_t days = static_cast<int64_t>(era) * 146097 + dayOfEra;
  return days * 86400 + value.tm_hour * 3600 + value.tm_min * 60 + value.tm_sec;
}

void drawWorkerClockSaver() {
  struct tm timeinfo = {};
  const bool timeValid = getLocalTime(&timeinfo, 5);
  if (timeValid) {
    const time_t epoch = time(nullptr);
    struct tm utcTime = {};
    if (gmtime_r(&epoch, &utcTime)) {
      const int64_t offset = civilTimeSeconds(timeinfo) - civilTimeSeconds(utcTime);
      if (offset >= -14 * 3600 && offset <= 14 * 3600)
        worker_clock_saver::setLocalUtcOffsetSeconds(static_cast<int32_t>(offset));
    }
  }
  worker_clock_saver::draw(tft, timeValid ? &timeinfo : nullptr, timeValid, millis());
}

void drawWifiIcon() {
  if (WiFi.status() != WL_CONNECTED) {
    tft.drawLine(299, 7, 313, 21, ILI9341_RED);
    tft.drawLine(313, 7, 299, 21, ILI9341_RED);
    return;
  }
  const int rssi = WiFi.RSSI();
  uint8_t bars = 0;
  if (rssi >= -60) bars = 4;
  else if (rssi >= -67) bars = 3;
  else if (rssi >= -75) bars = 2;
  else if (rssi >= -82) bars = 1;
  for (uint8_t i = 0; i < 4; ++i) {
    const int x = 295 + i * 5;
    const int h = 4 + i * 4;
    const uint16_t color = i < bars ? ILI9341_GREEN : ILI9341_DARKGREY;
    tft.fillRect(x, 22 - h, 4, h, color);
  }
}

void drawTopBar() {
  tft.fillRect(0, 0, 320, TOP_BAR_H, 0x1082);
  tft.drawFastHLine(0, TOP_BAR_H - 1, 320, LINE);
  tft.setTextSize(1);
  tft.setTextColor(ILI9341_WHITE);
  tft.setCursor(5, 10);
  if (screen == FOOTBALL) {
    tft.print(TFT_FOOTBALL_TEAM_LABEL);
    tft.print(" ");
    tft.print(match.tablePosition > 0 ? String("#") + match.tablePosition : "-");
  } else {
    tft.print("LITVINOV");
    if (match.tablePosition > 0) {
      tft.print(" ");
      tft.print(match.tablePosition);
    }
  }
  const String currentClock = clockText();
  tft.setCursor(121, 10);
  tft.print(currentClock);
  lastTopBarClock = currentClock;
  drawWifiIcon();
}

void drawPuck(int x, int y) {
  tft.fillRoundRect(x, y, 68, 20, 8, ILI9341_DARKGREY);
  tft.drawRoundRect(x, y, 68, 20, 8, ILI9341_LIGHTGREY);
  tft.drawFastHLine(x + 8, y + 5, 52, 0x4208);
}

void drawFootball(int cx, int cy) {
  tft.fillCircle(cx, cy, 29, ILI9341_WHITE);
  tft.drawCircle(cx, cy, 29, ILI9341_LIGHTGREY);
  tft.fillTriangle(cx, cy - 10, cx - 10, cy - 3, cx + 10, cy - 3, ILI9341_BLACK);
  tft.drawLine(cx - 10, cy - 3, cx - 19, cy - 16, ILI9341_BLACK);
  tft.drawLine(cx + 10, cy - 3, cx + 19, cy - 16, ILI9341_BLACK);
  tft.drawLine(cx - 10, cy + 7, cx - 18, cy + 19, ILI9341_BLACK);
  tft.drawLine(cx + 10, cy + 7, cx + 18, cy + 19, ILI9341_BLACK);
}

void drawHome() {
  tft.fillScreen(BACKGROUND);
  drawTopBar();
  drawAsciiCentered("VYBER SPORT", 40, 2, ILI9341_WHITE);

  tft.fillRoundRect(12, 62, 140, 112, 10, PANEL);
  tft.fillRoundRect(168, 62, 140, 112, 10, PANEL);
  tft.drawRoundRect(12, 62, 140, 112, 10, LINE);
  tft.drawRoundRect(168, 62, 140, 112, 10, LINE);
  // These are RGB565 exports of the SVG artwork used by ui-preview.html.
  tft.drawRGBBitmap(50, 76, kPreviewSoccer, 64, 64);
  tft.drawRGBBitmap(200, 64, kPreviewPuck, 76, 76);
  drawAsciiCentered("", 0, 1, ILI9341_WHITE);
  tft.setTextSize(2);
  tft.setTextColor(LIT_RED);
  tft.setCursor(42, 142); tft.print("FOTBAL");
  tft.setCursor(44, 160); tft.print(TFT_FOOTBALL_TEAM_LABEL);
  tft.setTextColor(LIME);
  tft.setCursor(192, 142); tft.print("HOKEJ");
  tft.setCursor(177, 160); tft.print("LITVINOV");

  if (TOUCH_DIAGNOSTIC) {
    tft.fillRoundRect(6, 187, 308, 49, 5, PANEL);
    tft.drawRoundRect(6, 187, 308, 49, 5, ILI9341_ORANGE);
    tft.setTextSize(1);
    tft.setTextColor(ILI9341_ORANGE);
    tft.setCursor(13, 193); tft.print("DIAGNOSTIKA: klepni na obe karty");
    tft.setTextColor(ILI9341_WHITE);
    if (debugTouchSeen) {
      tft.setCursor(13, 207); tft.printf("RAW %d,%d  MAP %d,%d", debugRawX, debugRawY, debugMapX, debugMapY);
      tft.setCursor(13, 221); tft.print(debugMapX < 160 ? "MAP zóna: LEVA" : "MAP zóna: PRAVA");
    } else {
      tft.setCursor(13, 211); tft.print("cekam na prvni dotyk...");
    }
  } else {
    tft.setTextSize(1);
    tft.setTextColor(ILI9341_LIGHTGREY);
    tft.setCursor(20, 202); tft.print("JAS");
    tft.drawRect(50, 201, 210, 10, LINE);
    const int fill = map(brightness, 20, 100, 0, 208);
    tft.fillRect(51, 202, fill, 8, LIME);
    tft.setTextColor(ILI9341_WHITE);
    tft.setCursor(270, 202); tft.printf("%u %%", brightness);
  }
}

void drawTeamBadge(int cx, int cy, const String &code, uint16_t color) {
  tft.drawCircle(cx, cy, 30, color);
  tft.drawCircle(cx, cy, 29, color);
  tft.setTextSize(2);
  tft.setTextColor(color);
  const int x = cx - int(code.length()) * 6;
  tft.setCursor(x, cy - 7);
  tft.print(code);
}

const uint16_t* sportLogoForCode(String code) {
  code.toUpperCase();
  if (screen == HOCKEY) {
    if (code == "CEB" || code == "MOT") return kHockeyLogoCEB;
    if (code == "HKR" || code == "MHK") return kHockeyLogoHKR;
    if (code == "KLA") return kHockeyLogoKLA;
    if (code == "KOM") return kHockeyLogoKOM;
    if (code == "KVA") return kHockeyLogoKVA;
    if (code == "LIB") return kHockeyLogoLIB;
    if (code == "LIT") return kHockeyLogoLIT;
    if (code == "MBL") return kHockeyLogoMBL;
    if (code == "OLO") return kHockeyLogoOLO;
    if (code == "PCE") return kHockeyLogoPCE;
    if (code == "PLZ") return kHockeyLogoPLZ;
    if (code == "SPA") return kHockeyLogoSPA;
    if (code == "TRI") return kHockeyLogoTRI;
    if (code == "VIT") return kHockeyLogoVIT;
  } else if (screen == FOOTBALL) {
    if (code == "ART") return kFootballLogoART;
    if (code == "BOH") return kFootballLogoBOH;
    if (code == "FCB") return kFootballLogoFCB;
    if (code == "FCS" || code == "SLO") return kFootballLogoFCS;
    if (code == "FCZ") return kFootballLogoFCZ;
    if (code == "FKJ") return kFootballLogoFKJ;
    if (code == "FKP" || code == "PCE") return kFootballLogoFKP;
    if (code == "HKR") return kFootballLogoHKR;
    if (code == "LIB") return kFootballLogoLIB;
    if (code == "MBL") return kFootballLogoMBL;
    if (code == "PLZ") return kFootballLogoPLZ;
    if (code == "SIG") return kFootballLogoSIG;
    if (code == "SKS") return kFootballLogoSKS;
    if (code == "SPA") return kFootballLogoSPA;
    if (code == "TEP") return kFootballLogoTEP;
    if (code == "ZBR") return kFootballLogoZBR;
  }
  return nullptr;
}

void drawTeamLogo(int x, int y, const String &, const String &code, uint16_t color) {
  const uint16_t *bitmap = sportLogoForCode(code);
  if (bitmap) tft.drawRGBBitmap(x, y, bitmap, 60, 60);
  else drawTeamBadge(x + 30, y + 30, code, color);
}

void drawGoalAnimation() {
  if (!goalAnimationActive) return;
  constexpr uint32_t PASS_MS = 2800;
  const uint32_t elapsed = min<uint32_t>(millis() - goalAnimationStarted, PASS_MS);
  const int puckX = goalByHome
      ? map(elapsed, 0, PASS_MS, -76, 320)
      : map(elapsed, 0, PASS_MS, 320, -76);
  // Puk projede obrazem, ale nápis zůstává po celou animaci stabilně viditelný.
  tft.drawRGBBitmap(puckX, 84, kPreviewPuck, 76, 76);
  drawAsciiCentered("GOOOL!", 66, 3, goalByHome ? LIME : ILI9341_WHITE);
}

void drawGame() {
  // Kreslit celý rám pouze při přechodu na sportovní obrazovku.
  // Při běžné obnově API se mění jen obsahová plocha, takže TFT nebliká.
  if (!gameFrameDrawn) {
    tft.fillScreen(BACKGROUND);
    tft.fillRoundRect(5, 33, 58, 22, 5, PANEL);
    tft.setTextSize(1); tft.setTextColor(ILI9341_WHITE); tft.setCursor(11, 41); tft.print("< ZPET");
    gameFrameDrawn = true;
  }
  // Lišta se obnovuje i při částečném překreslení: po načtení API tak ukáže správný klub i tabulku.
  drawTopBar();
  tft.fillRect(0, 56, 320, 184, BACKGROUND);

  const bool live = match.state == "live";
  const bool finished = match.state == "finished";
  if (finished) drawUtf8Centered("KONEC ZÁPASU", 77, ILI9341_LIGHTGREY);
  else if (!live) {
    if (screen == FOOTBALL && match.competition.indexOf("MOL Cup") >= 0) {
      tft.drawRGBBitmap(124, 61, kLogoMolCup, 72, 32);
    } else if (screen == FOOTBALL && match.competition.indexOf("Chance") >= 0) {
      tft.drawRGBBitmap(102, 61, kLogoChanceLiga, 116, 32);
    } else {
      drawUtf8Centered("NÁSLEDUJE", 77, ILI9341_LIGHTGREY);
    }
  }
  if (screen == HOCKEY && live && !match.periodText.isEmpty())
    drawUtf8Centered(match.periodText.c_str(), 70, ILI9341_LIGHTGREY);
  if (live && !match.statusText.isEmpty()) drawUtf8Centered(match.statusText.c_str(), 90, ILI9341_CYAN);
  drawTeamLogo(45, 92, match.homeLogo, match.homeCode, screen == HOCKEY ? LIME : LIT_RED);
  drawTeamLogo(215, 92, match.awayLogo, match.awayCode, ILI9341_WHITE);
  if (live || finished) {
    drawAsciiCentered(String(match.scoreHome) + ":" + String(match.scoreAway), 103, 4, ILI9341_YELLOW);
  } else {
    drawAsciiCentered("VS", 113, 3, ILI9341_LIGHTGREY);
  }
  tft.drawFastHLine(14, 194, 292, LINE);
  const bool periodBreak = match.liveEvent.indexOf("PRESTAVKA") >= 0 || match.liveEvent.indexOf("KOMERCNI") >= 0 ||
      match.liveEvent.indexOf("POLOCAS") >= 0;
  writeBacklight(periodBreak ? INTERMISSION_BRIGHTNESS : brightness);
  const String bottomText = live
      ? (periodBreak ? match.liveEvent : (!match.penaltyText.isEmpty() ? match.penaltyText : (!match.liveEvent.isEmpty() ? match.liveEvent : match.penaltyIndicator)))
      : match.statusText;
  const uint16_t bottomColor = live && !bottomText.isEmpty()
      ? (match.liveEventCode == "LIT" || bottomText.indexOf("LIT") >= 0 ? LIME : ILI9341_ORANGE)
      : ILI9341_CYAN;
  if (live) {
    if (!match.penaltyState.isEmpty()) {
      drawUtf8Centered(match.penaltyState.c_str(), 203, ILI9341_ORANGE);
      if (!match.penaltyPlayer.isEmpty()) {
        const int separator = match.penaltyPlayer.indexOf(" / ");
        if (separator >= 0) {
          // Both penalized players get their own line and complete UTF-8 glyphs.
          drawUtf8Centered(match.penaltyPlayer.substring(0, separator).c_str(), 220, ILI9341_WHITE);
          drawUtf8Centered(match.penaltyPlayer.substring(separator + 3).c_str(), 238, ILI9341_WHITE);
        } else {
          drawUtf8Centered(match.penaltyPlayer.c_str(), 232, ILI9341_WHITE);
        }
      }
    } else if (!bottomText.isEmpty()) {
      drawUtf8Centered(bottomText.c_str(), 220, bottomColor);
    }
  } else if (!bottomText.isEmpty()) {
    drawUtf8Centered(bottomText.c_str(), 217, bottomColor);
  }
  drawGoalAnimation();
  // Any tap outside < ZPET still forces an immediate API refresh; no on-screen hint.
}

void drawWifiSetupInstructions() {
  tft.fillScreen(BACKGROUND);
  tft.fillRect(0, 0, 320, TOP_BAR_H, 0x1082);
  drawUtf8Centered("NASTAVENÍ WI-FI", 55, ILI9341_YELLOW);
  drawUtf8Centered("1. Připoj se k síti", 88, ILI9341_LIGHTGREY);
  drawAsciiCentered(TFT_SETUP_AP_SSID, 105, 2, ILI9341_WHITE);
  drawUtf8Centered("Heslo: litvinov", 128, ILI9341_CYAN);
  drawUtf8Centered("2. Otevři v mobilu", 165, ILI9341_LIGHTGREY);
  drawAsciiCentered("192.168.4.1", 184, 2, ILI9341_WHITE);
  drawUtf8Centered("a zadej novou Wi-Fi", 216, ILI9341_LIGHTGREY);
}

void drawScreen() {
  if (wifiSetupPortalActive) drawWifiSetupInstructions();
  else if (clockSaverActive) drawWorkerClockSaver();
  else if (screen == HOME) drawHome();
  else drawGame();
  needsRedraw = false;
}

void clearGoalLed() {
  goalLed.clear();
  goalLed.show();
}

void startGoalLedFlash(bool favoriteScored) {
  // Four short flashes: green for Litvínov/selected football club, red for conceded goal.
  goalLedFlashColor = favoriteScored ? goalLed.Color(0, 180, 0) : goalLed.Color(210, 0, 0);
  goalLedFlashStarted = millis();
  goalLedFlashStep = 0xFF;
  goalLedFlashActive = true;
}

void updateGoalLed() {
  if (!goalLedFlashActive) return;
  // Three one-second flashes: 1 s on, 1 s off, repeated three times.
  constexpr uint32_t STEP_MS = 1000;
  constexpr uint8_t STEPS = 6;  // on/off × three flashes
  const uint32_t elapsed = millis() - goalLedFlashStarted;
  if (elapsed >= STEP_MS * STEPS) {
    goalLedFlashActive = false;
    clearGoalLed();
    return;
  }
  const uint8_t step = elapsed / STEP_MS;
  if (step == goalLedFlashStep) return;
  goalLedFlashStep = step;
  goalLed.setPixelColor(0, (step % 2 == 0) ? goalLedFlashColor : 0);
  goalLed.show();
}

void handleFootballScoreCue() {
  if (screen != FOOTBALL) return;
  const bool favoriteIsHome = match.homeCode == TFT_FOOTBALL_TEAM_CODE;
  const bool favoriteIsAway = match.awayCode == TFT_FOOTBALL_TEAM_CODE;
  if (!favoriteIsHome && !favoriteIsAway) return;
  const int favoriteScore = favoriteIsHome ? match.scoreHome : match.scoreAway;
  const int opponentScore = favoriteIsHome ? match.scoreAway : match.scoreHome;
  if (footballScoreBaselineKnown) {
    if (favoriteScore > previousFootballFavoriteScore) startGoalLedFlash(true);
    else if (opponentScore > previousFootballOpponentScore) startGoalLedFlash(false);
  }
  previousFootballFavoriteScore = favoriteScore;
  previousFootballOpponentScore = opponentScore;
  footballScoreBaselineKnown = true;
}

void handleGoalCue() {
  if (screen != HOCKEY) return;
  if (!goalBaselineKnown) {
    previousGoalEventId = match.eventId;
    goalBaselineKnown = true;
    return;
  }
  if (match.eventId.isEmpty() || match.eventId == previousGoalEventId) return;
  previousGoalEventId = match.eventId;
  if (match.audioCue != "lit_goal" && match.audioCue != "conceded_goal") return;
  startGoalLedFlash(match.audioCue == "lit_goal");
  goalByHome = match.goalSide != "away";
  goalAnimationStarted = millis();
  goalAnimationActive = true;
  lastGoalFrame = 0;
}

bool isStrictlyNewerFirmwareVersion(const String &candidate, const String &current) {
  int candidateMajor = -1, candidateMinor = -1, candidatePatch = -1;
  int currentMajor = -1, currentMinor = -1, currentPatch = -1;
  char trailing = '\0';
  if (sscanf(candidate.c_str(), "%d.%d.%d%c", &candidateMajor, &candidateMinor, &candidatePatch, &trailing) != 3 ||
      sscanf(current.c_str(), "%d.%d.%d%c", &currentMajor, &currentMinor, &currentPatch, &trailing) != 3) return false;
  if (candidateMajor < 0 || candidateMinor < 0 || candidatePatch < 0 ||
      currentMajor < 0 || currentMinor < 0 || currentPatch < 0) return false;
  if (candidateMajor != currentMajor) return candidateMajor > currentMajor;
  if (candidateMinor != currentMinor) return candidateMinor > currentMinor;
  return candidatePatch > currentPatch;
}

void checkRemoteFirmwareUpdate(bool setupPortalActive) {
  if (setupPortalActive) {
    Serial.println("[OTA] check=skipped reason=setup-portal");
    return;
  }
  Serial.printf("[OTA] check=started channel=%s version=%s\n",
                TFT_REMOTE_UPDATE_CHANNEL, TFT_FIRMWARE_VERSION);
  const String manifestUrl = String(TFT_API_BASE_URL) + "/api/v1/tft/firmware?channel=" + TFT_REMOTE_UPDATE_CHANNEL + "&current=" + TFT_FIRMWARE_VERSION;
  const uint32_t manifestStartedAt = millis();
  WiFiClientSecure manifestClient;
  manifestClient.setCACert(kRemoteOtaRootCa);
  HTTPClient manifestHttp;
  manifestHttp.setTimeout(12000);
  if (!manifestHttp.begin(manifestClient, manifestUrl)) {
    Serial.println("[OTA] check=failed stage=manifest-connect");
    return;
  }
  const int manifestCode = manifestHttp.GET();
  Serial.printf("[OTA] phase=manifest http=%d elapsed_ms=%lu free_heap=%u free_psram=%u\n",
                manifestCode, (unsigned long)(millis() - manifestStartedAt),
                (unsigned)ESP.getFreeHeap(), (unsigned)ESP.getFreePsram());
  if (manifestCode != HTTP_CODE_OK) {
    Serial.printf("[OTA] check=failed stage=manifest http=%d\n", manifestCode);
    manifestHttp.end();
    return;
  }
  JsonDocument manifest;
  const DeserializationError manifestError = deserializeJson(manifest, manifestHttp.getString());
  manifestHttp.end();
  if (manifestError) {
    Serial.println("[OTA] check=failed stage=manifest-json");
    return;
  }
  if (!(manifest["available"] | false)) {
    Serial.println("[OTA] check=current");
    return;
  }
  const String version = manifest["version"] | "";
  const String binaryUrl = manifest["url"] | "";
  const String expectedSha256 = manifest["sha256"] | "";
  Serial.printf("[OTA] update=available version=%s\n", version.c_str());
  if (version.isEmpty() || !isStrictlyNewerFirmwareVersion(version, TFT_FIRMWARE_VERSION) ||
      binaryUrl.indexOf("https://") != 0 || expectedSha256.length() != 64) {
    Serial.println("[OTA] update=rejected reason=invalid-manifest");
    return;
  }

  uint8_t* image = nullptr;
  size_t imageSize = 0;
  char actualSha256[65] = {};
  const uint32_t downloadStartedAt = millis();
  const bool sleepDisabled = WiFi.setSleep(false);
  Serial.printf("[OTA] wifi-sleep=off result=%u free_heap=%u free_psram=%u\n",
                (unsigned)sleepDisabled, (unsigned)ESP.getFreeHeap(),
                (unsigned)ESP.getFreePsram());
  if (!sleepDisabled) {
    const bool sleepRestored = WiFi.setSleep(true);
    Serial.printf("[OTA] update=failed stage=wifi-sleep reason=disable-failed restore=%u\n",
                  (unsigned)sleepRestored);
    return;
  }

  const bool downloaded = remote_ota::runWithRetries(
      OTA_DOWNLOAD_ATTEMPTS,
      [&](uint8_t attempt) -> bool {
        const uint32_t requestStartedAt = millis();
        WiFiClientSecure firmwareClient;
        firmwareClient.setCACert(kRemoteOtaRootCa);
        HTTPClient firmwareHttp;
        firmwareHttp.setTimeout(OTA_HTTP_TIMEOUT_MS);
        if (!firmwareHttp.begin(firmwareClient, binaryUrl)) {
          Serial.printf("[OTA] download=failed attempt=%u reason=begin-failed elapsed_ms=%lu free_heap=%u free_psram=%u\n",
                        (unsigned)attempt, (unsigned long)(millis() - requestStartedAt),
                        (unsigned)ESP.getFreeHeap(), (unsigned)ESP.getFreePsram());
          return false;
        }

        const int firmwareCode = firmwareHttp.GET();
        const int contentLength = firmwareHttp.getSize();
        Serial.printf("[OTA] phase=firmware-response attempt=%u http=%d content_length=%d elapsed_ms=%lu free_heap=%u free_psram=%u\n",
                      (unsigned)attempt, firmwareCode, contentLength,
                      (unsigned long)(millis() - requestStartedAt),
                      (unsigned)ESP.getFreeHeap(), (unsigned)ESP.getFreePsram());
        if (firmwareCode != HTTP_CODE_OK) {
          Serial.printf("[OTA] download=failed attempt=%u reason=http-status http=%d content_length=%d\n",
                        (unsigned)attempt, firmwareCode, contentLength);
          firmwareHttp.end();
          return false;
        }
        if (contentLength <= 0) {
          Serial.printf("[OTA] download=failed attempt=%u reason=invalid-content-length http=%d content_length=%d\n",
                        (unsigned)attempt, firmwareCode, contentLength);
          firmwareHttp.end();
          return false;
        }

        if (image == nullptr || imageSize != static_cast<size_t>(contentLength)) {
          if (image != nullptr) heap_caps_free(image);
          image = nullptr;
          imageSize = 0;
          const size_t freePsram = ESP.getFreePsram();
          const size_t largestPsram = heap_caps_get_largest_free_block(
              MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
          const uint32_t allocationStartedAt = millis();
          image = static_cast<uint8_t*>(heap_caps_malloc(
              static_cast<size_t>(contentLength),
              MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
          if (image == nullptr) {
            Serial.printf("[OTA] download=failed attempt=%u reason=psram-allocation bytes=%d free_heap=%u free_psram=%u largest_psram=%u elapsed_ms=%lu\n",
                          (unsigned)attempt, contentLength,
                          (unsigned)ESP.getFreeHeap(), (unsigned)freePsram,
                          (unsigned)largestPsram,
                          (unsigned long)(millis() - allocationStartedAt));
            firmwareHttp.end();
            return false;
          }
          imageSize = static_cast<size_t>(contentLength);
          Serial.printf("[OTA] phase=psram-buffer bytes=%u free_heap=%u free_psram_before=%u largest_psram_before=%u elapsed_ms=%lu\n",
                        (unsigned)imageSize, (unsigned)ESP.getFreeHeap(),
                        (unsigned)freePsram, (unsigned)largestPsram,
                        (unsigned long)(millis() - allocationStartedAt));
        }

        WiFiClient* stream = firmwareHttp.getStreamPtr();
        if (stream == nullptr) {
          Serial.printf("[OTA] download=failed attempt=%u reason=null-stream http=%d content_length=%d\n",
                        (unsigned)attempt, firmwareCode, contentLength);
          firmwareHttp.end();
          return false;
        }
        // WiFiClient::setTimeout takes seconds; HTTPClient::setTimeout takes ms.
        const int timeoutSet = stream->setTimeout(OTA_STREAM_TIMEOUT_SECONDS);
        const int initialAvailable = stream->available();
        const bool initialConnected = stream->connected();
        Serial.printf("[OTA] stream=started attempt=%u http=%d content_length=%d timeout_s=%u timeout_result=%d available=%d connected=%u free_heap=%u free_psram=%u\n",
                      (unsigned)attempt, firmwareCode, contentLength,
                      (unsigned)OTA_STREAM_TIMEOUT_SECONDS, timeoutSet,
                      initialAvailable, (unsigned)initialConnected,
                      (unsigned)ESP.getFreeHeap(), (unsigned)ESP.getFreePsram());
        if (timeoutSet < 0) {
          Serial.printf("[OTA] download=failed attempt=%u reason=stream-timeout-setup http=%d content_length=%d available=%d connected=%u\n",
                        (unsigned)attempt, firmwareCode, contentLength,
                        initialAvailable, (unsigned)initialConnected);
          firmwareHttp.end();
          return false;
        }

        const remote_ota::ReadResult readResult = remote_ota::readStreamFully(
            *stream, image, imageSize, OTA_STREAM_CHUNK_BYTES,
            OTA_STREAM_NO_PROGRESS_MS, OTA_STREAM_TOTAL_DEADLINE_MS,
            []() { return static_cast<uint32_t>(millis()); },
            [](uint32_t waitMs) { vTaskDelay(pdMS_TO_TICKS(waitMs)); });
        const int finalAvailable = stream->available();
        const bool finalConnected = stream->connected();
        firmwareHttp.end();
        Serial.printf("[OTA] stream=%s attempt=%u reason=%s http=%d content_length=%d received=%u available=%d connected=%u elapsed_ms=%lu no_progress_ms=%lu free_heap=%u free_psram=%u\n",
                      readResult.reason == remote_ota::ReadFailure::kComplete ? "complete" : "failed",
                      (unsigned)attempt, remote_ota::readFailureName(readResult.reason),
                      firmwareCode, contentLength, (unsigned)readResult.received,
                      finalAvailable, (unsigned)finalConnected,
                      (unsigned long)readResult.elapsedMs,
                      (unsigned long)readResult.noProgressMs,
                      (unsigned)ESP.getFreeHeap(), (unsigned)ESP.getFreePsram());
        if (readResult.reason != remote_ota::ReadFailure::kComplete ||
            readResult.received != imageSize) return false;

        const uint32_t hashStartedAt = millis();
        mbedtls_sha256_context sha;
        mbedtls_sha256_init(&sha);
        int shaCode = mbedtls_sha256_starts_ret(&sha, 0);
        size_t hashOffset = 0;
        while (shaCode == 0 && hashOffset < imageSize) {
          size_t hashBytes = imageSize - hashOffset;
          if (hashBytes > OTA_STREAM_CHUNK_BYTES) hashBytes = OTA_STREAM_CHUNK_BYTES;
          shaCode = mbedtls_sha256_update_ret(&sha, image + hashOffset, hashBytes);
          hashOffset += hashBytes;
        }
        uint8_t digest[32] = {};
        if (shaCode == 0) shaCode = mbedtls_sha256_finish_ret(&sha, digest);
        mbedtls_sha256_free(&sha);
        if (shaCode != 0) {
          Serial.printf("[OTA] download=failed attempt=%u reason=sha256-error code=%d elapsed_ms=%lu\n",
                        (unsigned)attempt, shaCode,
                        (unsigned long)(millis() - hashStartedAt));
          return false;
        }
        for (uint8_t i = 0; i < sizeof(digest); ++i)
          snprintf(actualSha256 + i * 2, 3, "%02x", digest[i]);
        actualSha256[64] = '\0';
        Serial.printf("[OTA] phase=sha256 attempt=%u elapsed_ms=%lu bytes=%u\n",
                      (unsigned)attempt, (unsigned long)(millis() - hashStartedAt),
                      (unsigned)imageSize);
        if (expectedSha256 != actualSha256) {
          Serial.printf("[OTA] download=failed attempt=%u reason=sha256-mismatch expected=%s actual=%s\n",
                        (unsigned)attempt, expectedSha256.c_str(), actualSha256);
          return false;
        }
        Serial.printf("[OTA] sha256=verified attempt=%u bytes=%u\n",
                      (unsigned)attempt, (unsigned)imageSize);
        return true;
      },
      [](uint8_t failedAttempt) {
        const uint32_t backoffMs = 1000UL * failedAttempt;
        Serial.printf("[OTA] retry=scheduled failed_attempt=%u next_attempt=%u delay_ms=%lu free_heap=%u free_psram=%u\n",
                      (unsigned)failedAttempt, (unsigned)failedAttempt + 1U,
                      (unsigned long)backoffMs, (unsigned)ESP.getFreeHeap(),
                      (unsigned)ESP.getFreePsram());
        vTaskDelay(pdMS_TO_TICKS(backoffMs));
      });

  auto restoreWifiSleep = [&]() {
    const bool sleepRestored = WiFi.setSleep(true);
    Serial.printf("[OTA] wifi-sleep=restored result=%u elapsed_ms=%lu free_heap=%u free_psram=%u\n",
                  (unsigned)sleepRestored,
                  (unsigned long)(millis() - downloadStartedAt),
                  (unsigned)ESP.getFreeHeap(), (unsigned)ESP.getFreePsram());
  };
  if (!downloaded) {
    restoreWifiSleep();
    if (image != nullptr) heap_caps_free(image);
    Serial.printf("[OTA] update=failed stage=download retries=%u elapsed_ms=%lu\n",
                  (unsigned)OTA_DOWNLOAD_ATTEMPTS,
                  (unsigned long)(millis() - downloadStartedAt));
    return;
  }

  const uint32_t updateBeginStartedAt = millis();
  if (!Update.begin(imageSize, U_FLASH)) {
    const uint8_t updateError = Update.getError();
    const char* updateMessage = Update.errorString();
    Serial.printf("[OTA] update=failed stage=begin bytes=%u error=%u:%s elapsed_ms=%lu free_heap=%u free_psram=%u\n",
                  (unsigned)imageSize, (unsigned)updateError, updateMessage,
                  (unsigned long)(millis() - updateBeginStartedAt),
                  (unsigned)ESP.getFreeHeap(), (unsigned)ESP.getFreePsram());
    heap_caps_free(image);
    restoreWifiSleep();
    return;
  }
  Serial.printf("[OTA] phase=update-begin bytes=%u elapsed_ms=%lu free_heap=%u free_psram=%u\n",
                (unsigned)imageSize,
                (unsigned long)(millis() - updateBeginStartedAt),
                (unsigned)ESP.getFreeHeap(), (unsigned)ESP.getFreePsram());

  const uint32_t flashStartedAt = millis();
  size_t bytesWritten = 0;
  bool flashWriteFailed = false;
  while (bytesWritten < imageSize) {
    size_t requested = imageSize - bytesWritten;
    if (requested > OTA_STREAM_CHUNK_BYTES) requested = OTA_STREAM_CHUNK_BYTES;
    const size_t written = Update.write(image + bytesWritten, requested);
    bytesWritten += written;
    if (written != requested) {
      flashWriteFailed = true;
      break;
    }
  }
  if (flashWriteFailed) {
    const uint8_t updateError = Update.getError();
    const char* updateMessage = Update.errorString();
    Serial.printf("[OTA] update=failed stage=flash-write written=%u expected=%u error=%u:%s elapsed_ms=%lu free_heap=%u free_psram=%u\n",
                  (unsigned)bytesWritten, (unsigned)imageSize,
                  (unsigned)updateError, updateMessage,
                  (unsigned long)(millis() - flashStartedAt),
                  (unsigned)ESP.getFreeHeap(), (unsigned)ESP.getFreePsram());
    Update.abort();
    heap_caps_free(image);
    restoreWifiSleep();
    return;
  }
  Serial.printf("[OTA] phase=flash-write bytes=%u elapsed_ms=%lu free_heap=%u free_psram=%u\n",
                (unsigned)bytesWritten,
                (unsigned long)(millis() - flashStartedAt),
                (unsigned)ESP.getFreeHeap(), (unsigned)ESP.getFreePsram());

  const uint32_t finalizeStartedAt = millis();
  if (!Update.end(true)) {
    const uint8_t updateError = Update.getError();
    const char* updateMessage = Update.errorString();
    Serial.printf("[OTA] update=failed stage=finalize bytes=%u error=%u:%s elapsed_ms=%lu\n",
                  (unsigned)bytesWritten, (unsigned)updateError, updateMessage,
                  (unsigned long)(millis() - finalizeStartedAt));
    Update.abort();
    heap_caps_free(image);
    restoreWifiSleep();
    return;
  }
  Serial.printf("[OTA] phase=finalize elapsed_ms=%lu\n",
                (unsigned long)(millis() - finalizeStartedAt));
  restoreWifiSleep();
  heap_caps_free(image);
  Serial.printf("[OTA] update=installed version=%s bytes=%u sha256=%s\n",
                version.c_str(), (unsigned)bytesWritten, actualSha256);
  Serial.printf("Installing remote firmware %s for %s\n", version.c_str(), TFT_REMOTE_UPDATE_CHANNEL);
  delay(250);
  ESP.restart();
}

bool queueNetworkJob(const NetworkJob& job) {
  return networkWorkerReady && networkJobQueue != nullptr &&
      xQueueSend(networkJobQueue, &job, 0) == pdTRUE;
}

void networkWorkerTask(void* parameter) {
  (void)parameter;
  NetworkJob job = {};
  for (;;) {
    if (xQueueReceive(networkJobQueue, &job, portMAX_DELAY) != pdTRUE) continue;
    if (job.type == NetworkJobType::kRemoteOta) {
      while (localOtaInProgress) vTaskDelay(pdMS_TO_TICKS(250));
      if (xSemaphoreTake(otaUpdateMutex, portMAX_DELAY) == pdTRUE) {
        if (!localOtaInProgress)
          checkRemoteFirmwareUpdate(job.setupPortalActive);
        xSemaphoreGive(otaUpdateMutex);
      }
      continue;
    }

    NetworkResult result = {job.type, job.requestedScreen, 0, nullptr, 0};
    String url;
    if (job.type == NetworkJobType::kSport) {
      const char* sport = job.requestedScreen == FOOTBALL ? "football" : "hockey";
      url = String(TFT_API_BASE_URL) + "/api/v1/sport/" + sport;
      if (job.requestedScreen == FOOTBALL) url += "?team=" TFT_FOOTBALL_TEAM_CODE;
    } else if (job.type == NetworkJobType::kSky) {
      url = String(TFT_API_BASE_URL) + "/api/v1/tft/sky?channel=sparta";
    }

    for (uint8_t attempt = 1; attempt <= HTTP_REQUEST_ATTEMPTS; ++attempt) {
      Serial.printf("[HTTP] kind=%s attempt=%u/%u wifi=%d\n",
          job.type == NetworkJobType::kSport ? "sport" : "sky",
          attempt, HTTP_REQUEST_ATTEMPTS, WiFi.status());
      if (WiFi.status() != WL_CONNECTED) {
        WiFi.reconnect();
        const uint32_t wifiStart = millis();
        while (WiFi.status() != WL_CONNECTED && millis() - wifiStart < WIFI_WAIT_TIMEOUT_MS)
          vTaskDelay(pdMS_TO_TICKS(250));
        Serial.printf("[HTTP] attempt=%u wifi=%d wait_ms=%lu result=%s\n",
            attempt, WiFi.status(), (unsigned long)(millis() - wifiStart),
            WiFi.status() == WL_CONNECTED ? "connected" : "wifi-unavailable");
        if (WiFi.status() != WL_CONNECTED) {
          result.httpStatus = HTTP_WIFI_UNAVAILABLE;
          break;  // No HTTP request was made; retry at the next normal poll.
        }
      }

      HTTPClient http;
      http.setConnectTimeout(HTTP_REQUEST_TIMEOUT_MS);
      http.setTimeout(HTTP_REQUEST_TIMEOUT_MS);
      WiFiClientSecure skyClient;
      bool began = false;
      const uint32_t requestStart = millis();
      if (job.type == NetworkJobType::kSport) {
        began = http.begin(url);
      } else if (job.type == NetworkJobType::kSky) {
        skyClient.setCACert(kRemoteOtaRootCa);
        began = http.begin(skyClient, url);
      }
      result.httpStatus = began ? http.GET() : -1;
      if (result.httpStatus == HTTP_CODE_OK) {
        const String body = http.getString();
        const int expectedLength = http.getSize();
        if (body.isEmpty() || (expectedLength > 0 && body.length() < (size_t)expectedLength)) {
          result.httpStatus = HTTPC_ERROR_READ_TIMEOUT;
          Serial.printf("[HTTP] incomplete body bytes=%u expected=%d\n",
              (unsigned)body.length(), expectedLength);
        } else {
          result.bodyLength = body.length();
          result.body = static_cast<char*>(malloc(result.bodyLength + 1));
          if (result.body != nullptr) {
            memcpy(result.body, body.c_str(), result.bodyLength);
            result.body[result.bodyLength] = '\0';
          } else {
            result.httpStatus = -2;
            result.bodyLength = 0;
          }
        }
      }
      if (began) http.end();
      const bool retryable = result.httpStatus == HTTPC_ERROR_READ_TIMEOUT ||
          result.httpStatus == 429;
      Serial.printf("[HTTP] attempt=%u code=%d elapsed_ms=%lu result=%s\n",
          attempt, result.httpStatus, (unsigned long)(millis() - requestStart),
          result.httpStatus == HTTP_CODE_OK ? "ok" :
          retryable && attempt < HTTP_REQUEST_ATTEMPTS ? "retry" : "failed");
      if (!retryable || attempt == HTTP_REQUEST_ATTEMPTS) break;
      vTaskDelay(pdMS_TO_TICKS(HTTP_RETRY_PAUSE_MS));
    }
    if (xQueueSend(networkResultQueue, &result, portMAX_DELAY) != pdTRUE)
      free(result.body);
  }
}

bool setupNetworkWorker() {
  networkJobQueue = xQueueCreate(4, sizeof(NetworkJob));
  networkResultQueue = xQueueCreate(4, sizeof(NetworkResult));
  otaUpdateMutex = xSemaphoreCreateMutex();
  if (networkJobQueue == nullptr || networkResultQueue == nullptr ||
      otaUpdateMutex == nullptr) {
    if (networkJobQueue != nullptr) vQueueDelete(networkJobQueue);
    if (networkResultQueue != nullptr) vQueueDelete(networkResultQueue);
    if (otaUpdateMutex != nullptr) vSemaphoreDelete(otaUpdateMutex);
    networkJobQueue = nullptr;
    networkResultQueue = nullptr;
    otaUpdateMutex = nullptr;
    return false;
  }
  const BaseType_t created = xTaskCreatePinnedToCore(
      networkWorkerTask, "net_worker", NETWORK_WORKER_STACK_BYTES, nullptr,
      NETWORK_WORKER_PRIORITY, &networkWorkerHandle, NETWORK_WORKER_CORE);
  if (created != pdPASS) {
    vQueueDelete(networkJobQueue);
    vQueueDelete(networkResultQueue);
    vSemaphoreDelete(otaUpdateMutex);
    networkJobQueue = nullptr;
    networkResultQueue = nullptr;
    otaUpdateMutex = nullptr;
    return false;
  }
  networkWorkerReady = true;
  return true;
}

void loadSkyLocationSettings() {
#if TFT_WORKER_CLOCK_SCREENSAVER
  skyPreferences.begin("sky", true);
  const bool hasCoordinates = skyPreferences.isKey("lat") && skyPreferences.isKey("lon");
  const double latitude = skyPreferences.getDouble("lat", 999.0);
  const double longitude = skyPreferences.getDouble("lon", 999.0);
  skyTimezonePosix = skyPreferences.getString("tz", "");
  skyPreferences.end();
  if (hasCoordinates && latitude >= -90.0 && latitude <= 90.0 &&
      longitude >= -180.0 && longitude <= 180.0 && !skyTimezonePosix.isEmpty()) {
    skyLatitude = latitude;
    skyLongitude = longitude;
    skyLocationLoaded = true;
    worker_clock_saver::setSolarLocation(skyLatitude, skyLongitude);
    setenv("TZ", skyTimezonePosix.c_str(), 1);
    tzset();
  } else {
    skyTimezonePosix = "";
  }
#endif
}

bool applySkyLocationResponse(const char* body) {
#if TFT_WORKER_CLOCK_SCREENSAVER
  if (body == nullptr) return false;
  JsonDocument response;
  if (deserializeJson(response, body) || !(response["available"] | false) ||
      response["latitude"].isNull() || response["longitude"].isNull()) return false;
  const double latitude = response["latitude"].as<double>();
  const double longitude = response["longitude"].as<double>();
  const String timezone = response["timezone"] | "";
  const String timezonePosix = response["timezone_posix"] | "";
  if (!isfinite(latitude) || !isfinite(longitude) || latitude < -90.0 ||
      latitude > 90.0 || longitude < -180.0 || longitude > 180.0 ||
      timezone.isEmpty() || timezonePosix.isEmpty() || timezonePosix.length() > 80) return false;

  skyPreferences.begin("sky", false);
  const size_t latBytes = skyPreferences.putDouble("lat", latitude);
  const size_t lonBytes = skyPreferences.putDouble("lon", longitude);
  const size_t tzBytes = skyPreferences.putString("tz", timezonePosix);
  skyPreferences.end();
  if (latBytes == 0 || lonBytes == 0 || tzBytes == 0) return false;
  if (setenv("TZ", timezonePosix.c_str(), 1) != 0) return false;
  tzset();
  skyLatitude = latitude;
  skyLongitude = longitude;
  skyTimezonePosix = timezonePosix;
  skyLocationLoaded = true;
  worker_clock_saver::setSolarLocation(latitude, longitude);
  return true;
#else
  (void)body;
  return false;
#endif
}

void updateSkyLocation() {
#if TFT_WORKER_CLOCK_SCREENSAVER
  if (WiFi.status() != WL_CONNECTED) {
    skyWifiWasConnected = false;
    return;
  }
  if (wifiSetupPortalActive) return;
  if (!skyWifiWasConnected) {
    skyWifiWasConnected = true;
    skyFetchAttempted = false;
  }
  const uint32_t interval = skyLocationFetchSucceeded
      ? SKY_LOCATION_REFRESH_MS : SKY_LOCATION_RETRY_MS;
  if (skyFetchInFlight ||
      (skyFetchAttempted && millis() - lastSkyFetchAttempt < interval)) return;
  const NetworkJob job = {NetworkJobType::kSky, screen, false};
  if (queueNetworkJob(job)) {
    skyFetchAttempted = true;
    lastSkyFetchAttempt = millis();
    skyFetchInFlight = true;
  }
#endif
}

String visibleMatchKey() {
  return match.state + "|" + match.competition + "|" + match.homeCode + "|" + match.awayCode + "|" +
      match.homeLogo + "|" + match.awayLogo + "|" + match.statusText + "|" + match.periodText + "|" + match.liveEvent + "|" +
      match.liveEventCode + "|" + match.penaltyIndicator + "|" + match.penaltyText + "|" +
      match.penaltyState + "|" + match.penaltyPlayer + "|" + String(match.scoreHome) + "|" + String(match.scoreAway) + "|" + String(match.tablePosition);
}

void resetIncompleteHockeyRetry() {
  incompleteRetryPending = false;
  incompleteRetryAttempts = 0;
  incompleteRetryDueAt = 0;
}

void scheduleIncompleteHockeyRetry() {
  if (incompleteRetryAttempts >= kIncompleteRetryMaxAttempts) {
    incompleteRetryPending = false;
    Serial.printf("[HTTP] hockey incomplete retry=exhausted attempts=%u\n",
                  static_cast<unsigned>(incompleteRetryAttempts));
    return;
  }
  ++incompleteRetryAttempts;
  incompleteRetryPending = true;
  incompleteRetryDueAt = millis() + kIncompleteRetryDelayMs;
  Serial.printf("[HTTP] hockey incomplete retry=scheduled attempt=%u/%u delay_ms=%lu\n",
                static_cast<unsigned>(incompleteRetryAttempts),
                static_cast<unsigned>(kIncompleteRetryMaxAttempts),
                static_cast<unsigned long>(kIncompleteRetryDelayMs));
}

void fetchSelectedSport() {
  if (screen != HOME) sportFetchPending = true;
}

void applySportFetch(const NetworkResult& result) {
  if (result.requestedScreen != screen) return;
  if (result.httpStatus != HTTP_CODE_OK || result.body == nullptr) {
    match.statusText = result.httpStatus <= 0
        ? "CHYBA API" : "API HTTP " + String(result.httpStatus);
    needsRedraw = true;
    return;
  }
  JsonDocument doc;
  const DeserializationError error = deserializeJson(
      doc, result.body, result.bodyLength);
  if (error) {
    match.statusText = "JSON " + String(error.c_str());
    needsRedraw = true;
    return;
  }
  const char* sport = result.requestedScreen == FOOTBALL ? "football" : "hockey";
  const String beforeRender = visibleMatchKey();
  const bool wasFinished = match.state == "finished";
  const String previousEventId = match.eventId;
  match.state = doc["state"] | "scheduled";
  match.competition = doc["competition"] | "";
  match.homeCode = doc["home"]["code"] |
      (result.requestedScreen == HOCKEY ? "LIT" : TFT_FOOTBALL_TEAM_CODE);
  match.awayCode = doc["away"]["code"] | "?";
  match.homeLogo = doc["home"]["logo"] | match.homeCode;
  match.awayLogo = doc["away"]["logo"] | match.awayCode;
  match.eventId = doc["event_id"] | "";
  if (match.state == "finished") {
    if (!finishedHoldStarted || !wasFinished ||
        (!previousEventId.isEmpty() && match.eventId != previousEventId)) {
      finishedHoldStarted = true;
      finishedHoldStartedAt = millis() - hockey_poll_logic::finishedElapsedMs(
          doc["server_epoch"] | 0LL, doc["finished_until_epoch"] | 0LL);
    }
  } else {
    finishedHoldStarted = false;
  }
  match.audioCue = doc["audio_cue"] | "";
  match.goalSide = doc["goal_side"] | "";
  match.liveEvent = doc["live_event"] | "";
  match.liveEventCode = doc["live_event_code"] | "";
  match.penaltyIndicator = doc["penalty_indicator"] | "";
  match.penaltyText = doc["penalty_text"] | "";
  match.penaltyState = doc["penalty_state"] | "";
  match.penaltyPlayer = doc["penalty_player"] | "";
  match.statusText = doc["status_text"] | "";
  if (match.statusText.isEmpty()) match.statusText = "TERMIN CEKA";
  match.periodText = doc["period_text"] | "";
  match.scoreHome = doc["score_home"] | 0;
  match.scoreAway = doc["score_away"] | 0;
  match.tablePosition = doc["table_position"] | 0;
  match.matchStartEpoch = doc["match_start_epoch"] | 0;
  persistMatchStartEpoch(match.matchStartEpoch);
  preMatchMonitoring = match.state != "live" && matchWakeWindowActive();
  match.cached = doc["cached"] | false;
  if (result.requestedScreen == HOCKEY) hockeyDataLoaded = true;
  handleGoalCue();
  handleFootballScoreCue();
  if (result.requestedScreen == HOCKEY) {
    char hockeyLog[320];
    hockey_log_logic::formatHockeySerialLog(
        hockeyLog, sizeof(hockeyLog), match.state.c_str(),
        match.homeCode.c_str(), match.awayCode.c_str(),
        match.scoreHome, match.scoreAway, match.periodText.c_str(),
        match.statusText.c_str(), match.liveEvent.c_str(), match.penaltyText.c_str());
    Serial.println(hockeyLog);
  } else {
    Serial.printf("%s: %s %s-%s %s\n", sport, match.state.c_str(),
                  match.homeCode.c_str(), match.awayCode.c_str(),
                  match.statusText.c_str());
  }
  needsRedraw = needsRedraw || beforeRender != visibleMatchKey();
  if (result.requestedScreen == HOCKEY && match.state == "scheduled" &&
      match.matchStartEpoch == 0 && match.statusText == "ZKUSIM ZNOVU") {
    scheduleIncompleteHockeyRetry();
  } else {
    resetIncompleteHockeyRetry();
  }
}

void processNetworkResults() {
  if (networkResultQueue == nullptr) return;
  NetworkResult result = {};
  while (xQueueReceive(networkResultQueue, &result, 0) == pdTRUE) {
    if (result.type == NetworkJobType::kSport) {
      sportFetchInFlight = false;
      if (result.httpStatus == HTTP_WIFI_UNAVAILABLE) {
        sportFetchPending = true;
        Serial.println("[HTTP] sport wifi unavailable; keeping current screen until reconnection");
      } else if (result.requestedScreen == screen) {
        applySportFetch(result);
      }
    } else if (result.type == NetworkJobType::kSky) {
      skyFetchInFlight = false;
      skyLocationFetchSucceeded = result.httpStatus == HTTP_CODE_OK &&
          result.body != nullptr && applySkyLocationResponse(result.body);
    }
    free(result.body);
  }
}

void serviceNetworkRequests() {
  if (!networkWorkerReady || WiFi.status() != WL_CONNECTED) return;
  if (screen == HOME) {
    sportFetchPending = false;
    return;
  }
  if (sportFetchPending && !sportFetchInFlight) {
    const NetworkJob job = {NetworkJobType::kSport, screen, false};
    if (queueNetworkJob(job)) {
      sportFetchPending = false;
      sportFetchInFlight = true;
    }
  } else if (incompleteRetryPending && !sportFetchInFlight &&
             static_cast<int32_t>(millis() - incompleteRetryDueAt) >= 0) {
    incompleteRetryPending = false;
    sportFetchPending = true;
    Serial.printf("[HTTP] hockey incomplete retry=dispatch attempt=%u/%u\n",
                  static_cast<unsigned>(incompleteRetryAttempts),
                  static_cast<unsigned>(kIncompleteRetryMaxAttempts));
  }
}

void openScreen(Screen next) {
  resetIncompleteHockeyRetry();
  screen = next;
  finishedHoldStarted = false;
  persistSelectedScreen();
  gameFrameDrawn = false;
  footballScoreBaselineKnown = false;
  if (screen == HOCKEY) {
    goalBaselineKnown = false;
    goalAnimationActive = false;
    // Never leave football data visible while the OLED bridge refreshes hockey.
    match = MatchData();
    match.state = "scheduled";
    match.homeCode = "LIT";
    match.awayCode = "KOM";
    match.homeLogo = "litvinov";
    match.awayLogo = "kometa";
    match.statusText = "NACITAM HOKEJ";
    match.tablePosition = 0;
  } else if (screen == FOOTBALL) {
    match = MatchData();
    match.state = "scheduled";
    match.homeCode = TFT_FOOTBALL_TEAM_CODE;
    match.awayCode = "?";
    match.homeLogo = TFT_FOOTBALL_TEAM_CODE;
    match.awayLogo = "";
    match.statusText = "NACITAM FOTBAL";
    match.tablePosition = 0;
  }
  needsRedraw = true;
  if (screen != HOME) {
    lastPoll = millis();
    drawScreen();
    fetchSelectedSport();
  }
}

void handleTouch() {
  if (!touch.touched() || millis() - lastTouch < 250) return;
  const TS_Point point = touch.getPoint();
  // Keep the previously verified physical touch calibration unchanged.
  const int x = clampMap(point.x, 250, 3850, 319, 0);
  const int y = clampMap(point.y, 250, 3850, 239, 0);
  lastTouch = millis();
  lastUserActivity = lastTouch;
  Serial.printf("Touch x=%d y=%d\n", x, y);

  if (clockSaverActive) {
    clockSaverActive = false;
    worker_clock_saver::reset();
    resumeWifiAfterClock();
    resetIncompleteHockeyRetry();
    lastPoll = millis();
    fetchSelectedSport();
    gameFrameDrawn = false;
    needsRedraw = true;
    return;
  }

  if (screen == HOME) {
    if (TOUCH_DIAGNOSTIC) {
      debugRawX = point.x;
      debugRawY = point.y;
      debugMapX = x;
      debugMapY = y;
      debugTouchSeen = true;
      needsRedraw = true;
      return;
    }
    if (y >= 190) {
      // The rendered slider spans x=50..259; map its complete travel to 20..100 %.
      setBrightness(map(constrain(x, 50, 259), 50, 259, 20, 100));
      needsRedraw = true;
    } else {
      // Measured card centers: football MAP 72,124; hockey MAP 216,111.
      openScreen(x < 160 ? FOOTBALL : HOCKEY);
    }
  } else if (x <= 72 && y <= 60) {
    openScreen(HOME);
  } else {
    match.statusText = "OBNOVUJI...";
    needsRedraw = true;
    drawScreen();
    fetchSelectedSport();
    lastPoll = millis();
  }
}

void setup() {
  Serial.begin(115200);
  Serial.printf("Firmware version: %s\n", TFT_FIRMWARE_VERSION);
  Serial.printf("[BOOT] channel=%s reset=%s\n",
                TFT_REMOTE_UPDATE_CHANNEL, resetReasonName(esp_reset_reason()));
  Serial.printf("[HW] chip=%s cores=%u flash_mb=%u psram_bytes=%u psram=%s\n",
                ESP.getChipModel(), static_cast<unsigned>(ESP.getChipCores()),
                static_cast<unsigned>(ESP.getFlashChipSize() / (1024UL * 1024UL)),
                static_cast<unsigned>(ESP.getPsramSize()),
                psramFound() ? "OK" : "not-found");
  lastUserActivity = millis();
  goalLed.begin();
  clearGoalLed();
  delay(300);
  SPI.begin(TFT_SCK_PIN, TFT_MISO_PIN, TFT_MOSI_PIN, TFT_CS_PIN);
  tft.begin(40000000);
  tft.setRotation(1);
  Serial.println("[DISPLAY] driver=ILI9341 begin=done rotation=1");
  ledcSetup(0, 5000, 8);
  ledcAttachPin(TFT_BACKLIGHT_PIN, 0);
  // Keep the TFT dark through the ESP/Wi-Fi startup peak, then raise it gradually.
  writeBacklight(0);
  touch.begin(SPI);
  touch.setRotation(1);
  u8g2.begin(tft);
  loadSkyLocationSettings();
  const char* timezone = configuredTimezonePosix();
  configTzTime(timezone, "pool.ntp.org", "time.nist.gov");
  Serial.printf("[TIME] ntp=started tz_posix=%s\n", timezone);
  // Keep the RTC accurate without an hourly NTP wake-up: sync at boot, then with the daily OTA check.
  sntp_set_sync_interval(REMOTE_UPDATE_CHECK_MS);
  sntp_restart();
  restoreSelectedScreen();
  drawScreen();
  const bool netReady = setupNetworkWorker();
  Serial.printf("[RTOS] ui_core=%d network_core=%d queues=%s worker=%s\n",
                xPortGetCoreID(), NETWORK_WORKER_CORE,
                networkJobQueue != nullptr && networkResultQueue != nullptr && otaUpdateMutex != nullptr
                    ? "OK" : "FAILED",
                netReady ? "OK" : "FAILED");
  if (!netReady) Serial.println("Network worker unavailable; UI remains responsive");
  startWifi();
  bootBacklightRampStarted = millis();
  bootBacklightRampActive = true;
  Serial.println("[READY] setup=complete");
}

void loop() {
  logWifiStateChange();
  logTimeSyncIfReady();
  processNetworkResults();
  updateBootBacklightRamp();
  updateGoalLed();
  handleTouch();
  if (!clockSaverActive) handleWifiSetup();
  if (WiFi.status() == WL_CONNECTED) {
    updateSkyLocation();
    if (!otaReady) startOta();
    if (otaReady) {
      if (otaUpdateMutex == nullptr) {
        ArduinoOTA.handle();
      } else if (xSemaphoreTake(otaUpdateMutex, 0) == pdTRUE) {
        ArduinoOTA.handle();
        xSemaphoreGive(otaUpdateMutex);
      }
    }
    if (!wifiSetupPortalActive &&
        (lastRemoteUpdateCheck == 0 || millis() - lastRemoteUpdateCheck >= REMOTE_UPDATE_CHECK_MS)) {
      const NetworkJob job = {NetworkJobType::kRemoteOta, screen, wifiSetupPortalActive};
      if (queueNetworkJob(job)) {
        lastRemoteUpdateCheck = millis();
        Serial.printf("[OTA] check=queued channel=%s version=%s\n",
                      TFT_REMOTE_UPDATE_CHANNEL, TFT_FIRMWARE_VERSION);
        sntp_restart();
      }
    }
    uint32_t pollInterval = match.state == "live"
        ? POLL_INTERVAL_LIVE_MS : POLL_INTERVAL_OTHER_MS;
    if (screen == HOCKEY) {
      const bool scheduledMatchToday = hockeyDataLoaded &&
          match.state == "scheduled" &&
          isCurrentLocalMatchDay(match.matchStartEpoch);
      pollInterval = hockey_poll_logic::hockeyPollIntervalMs(
          hockeyDataLoaded, match.state == "live", scheduledMatchToday);
    }
    if (match.state == "finished") pollInterval = hockey_poll_logic::kMatchDayPollIntervalMs;
    const uint32_t elapsedSinceLastPoll = millis() - lastPoll;
    const bool isSportPollDue = hockey_poll_logic::finishedPollDue(
        match.state == "finished", finishedHoldStarted,
        millis() - finishedHoldStartedAt, lastPoll != 0,
        elapsedSinceLastPoll, pollInterval) &&
        (screen == HOCKEY || elapsedSinceLastPoll >= pollInterval);
    if (screen != HOME && !sportFetchPending && !sportFetchInFlight &&
        isSportPollDue) {
      lastPoll = millis();
      sportFetchPending = true;
    }
  } else {
    otaReady = false;
  }
  if (goalAnimationActive) {
    constexpr uint32_t PASS_MS = 2800;
    if (millis() - goalAnimationStarted >= PASS_MS) {
      goalAnimationActive = false;
      needsRedraw = true;
    } else if (millis() - lastGoalFrame >= 50) {
      lastGoalFrame = millis();
      needsRedraw = true;
    }
  }
  if (clockSaverActive && matchWakeWindowActive()) {
    preMatchMonitoring = true;
    clockSaverActive = false;
    worker_clock_saver::reset();
    gameFrameDrawn = false;
    needsRedraw = true;
    resumeWifiAfterClock();
  }
  const bool shouldUseClock = shouldShowClockSaver();
  if (shouldUseClock != clockSaverActive) {
    clockSaverActive = shouldUseClock;
    worker_clock_saver::reset();
    writeBacklight(clockSaverActive ? CLOCK_SAVER_BRIGHTNESS : brightness);
    if (clockSaverActive) pauseWifiForClock();
    else {
      resumeWifiAfterClock();
      if (screen != HOME) gameFrameDrawn = false;
    }
    lastClockFrameAt = 0;
    needsRedraw = true;
  }
  if (clockSaverActive && millis() - lastClockFrameAt >= worker_clock_saver::kFrameIntervalMs) {
    lastClockFrameAt = millis();
    needsRedraw = true;
  }
  if (!wifiSetupPortalActive && !clockSaverActive && screen != HOME && millis() - lastTopBarClockCheck >= 1000) {
    lastTopBarClockCheck = millis();
    if (clockText() != lastTopBarClock) drawTopBar();
  }
  serviceNetworkRequests();
  if (needsRedraw) drawScreen();
  delay(5);  // Keep OTA/touch responsive while avoiding a busy 240 MHz idle loop.
}
