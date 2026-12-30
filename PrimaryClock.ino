#include <ESP8266WiFi.h>
#include <ESP8266WebServer.h>
#include <ESP8266HTTPUpdateServer.h>
#include <EEPROM.h>
#include <Wire.h>
#include <RTClib.h>
#include <time.h>
#include <ESP8266mDNS.h>

// ================= АППАРАТНЫЕ НАСТРОЙКИ (ESP-12F) =================
const int RELAY1_PIN = 4;  // GPIO4  -> База ключа Реле 1
const int RELAY2_PIN = 5;  // GPIO5  -> База ключа Реле 2
const int LED_PIN    = 2;  // GPIO2  -> Встроенный светодиод (активный LOW)

const int SDA_PIN    = 12; // GPIO12 -> DS1307 SDA
const int SCL_PIN    = 13; // GPIO13 -> DS1307 SCL

const char* host_name = "PrimaryClock";
const char* ap_ssid   = "PrimaryClock-Setup";

const char* ota_user = "admin";
const char* ota_pass = "12345678";
// ==================================================================

struct Config {
  uint8_t magic;
  char ssid[33];
  char pass[65];
  char ntp[65];
  int8_t tz;            // Часовой пояс от -12 до +14
  uint16_t ntpInterval; // Период опроса NTP в минутах (0 = отключено)
  uint8_t nightMode;    // 0 = выкл, 1 = запрет быстрого догона, 2 = полная остановка хода
  uint8_t nightStart;   // Час начала ночного режима (0..23)
  uint8_t nightEnd;     // Час окончания ночного режима (0..23)
} cfg;

const uint8_t NVRAM_START_ADDR = 0x08;
const uint8_t RTC_MAGIC_BYTE   = 0xA6;

RTC_DS1307 rtc;
ESP8266WebServer server(80);
ESP8266HTTPUpdateServer httpUpdater;

uint16_t handsMinutes   = 0;
uint8_t  lastPolarity   = 0;
uint32_t totalSteps     = 0;
uint16_t rtcFails       = 0;

uint32_t uptimeDays           = 0;
unsigned long uptimeDayStartMs= 0;
unsigned long lastTickMs      = 0;
unsigned long lastNtpSyncMs   = 0;
unsigned long lastWifiRetryMs = 0;
bool firstNtpDone             = false;
bool oddTick                  = false;
bool manualStepPending        = false;
bool pulseActive              = false;

unsigned long bootMs      = 0;
unsigned long apStartMs   = 0;
bool apActive             = false;
bool apUsedInSession      = false;

// --- РАБОТА С EEPROM ---
void loadConfig() {
  EEPROM.begin(256);
  EEPROM.get(0, cfg);
  if (cfg.magic != 0x44) {
    memset(&cfg, 0, sizeof(cfg));
    cfg.magic = 0x44;
    strcpy(cfg.ntp, "pool.ntp.org");
    cfg.tz = 3;
    cfg.ntpInterval = 60;
    cfg.nightMode = 0;
    cfg.nightStart = 23;
    cfg.nightEnd = 7;
    EEPROM.put(0, cfg);
    EEPROM.commit();
  }
}

void saveConfig() {
  EEPROM.put(0, cfg);
  EEPROM.commit();
}

// --- РАБОТА С ОЗУ (SRAM) DS1307 ---
void saveStateToRTC() {
  uint8_t buf[10] = {
    RTC_MAGIC_BYTE,
    (uint8_t)((handsMinutes >> 8) & 0xFF),
    (uint8_t)(handsMinutes & 0xFF),
    lastPolarity,
    (uint8_t)((totalSteps >> 24) & 0xFF),
    (uint8_t)((totalSteps >> 16) & 0xFF),
    (uint8_t)((totalSteps >> 8) & 0xFF),
    (uint8_t)(totalSteps & 0xFF),
    (uint8_t)((rtcFails >> 8) & 0xFF),
    (uint8_t)(rtcFails & 0xFF)
  };
  rtc.writenvram(NVRAM_START_ADDR, buf, 10);
}

void loadStateFromRTC() {
  uint8_t buf[10];
  rtc.readnvram(buf, 10, NVRAM_START_ADDR);
  if (buf[0] == RTC_MAGIC_BYTE) {
    handsMinutes = ((uint16_t)buf[1] << 8) | buf[2];
    if (handsMinutes >= 720) handsMinutes = 0;
    lastPolarity = buf[3] ? 1 : 0;
    totalSteps = ((uint32_t)buf[4] << 24) | ((uint32_t)buf[5] << 16) | ((uint32_t)buf[6] << 8) | buf[7];
    rtcFails = ((uint16_t)buf[8] << 8) | buf[9];
  } else {
    handsMinutes = 0;
    lastPolarity = 0;
    totalSteps = 0;
    rtcFails = 0;
    saveStateToRTC();
  }
}

// --- ПРОВЕРКА НОЧНОГО РЕЖИМА ---
bool isNightTime(uint8_t currentHour) {
  if (cfg.nightMode == 0 || cfg.nightStart == cfg.nightEnd) return false;
  if (cfg.nightStart < cfg.nightEnd) {
    return (currentHour >= cfg.nightStart && currentHour < cfg.nightEnd);
  } else {
    return (currentHour >= cfg.nightStart || currentHour < cfg.nightEnd);
  }
}

// --- СБРОС БИТА ОСТАНОВКИ ГЕНЕРАТОРА DS1307 (CH = 0) ---
void resumeRtcOscillator() {
  Wire.beginTransmission(0x68);
  Wire.write(0x00);
  if (Wire.endTransmission() == 0) {
    if (Wire.requestFrom(0x68, 1) == 1) {
      uint8_t sec = Wire.read();
      Wire.beginTransmission(0x68);
      Wire.write(0x00);
      Wire.write(sec & 0x7F);
      Wire.endTransmission();
    }
  }
  rtcFails++;
  saveStateToRTC();
  firstNtpDone = false;
}

// --- УПРАВЛЕНИЕ РЕЛЕЙНЫМ КАСКАДОМ ---
void startClockPulse() {
  uint8_t currentPolarity = !lastPolarity;

  // Сначала обновляем состояние и пишем в DS1307 по тихой шине I2C (ДО щелчка реле)
  handsMinutes = (handsMinutes + 1) % 720;
  lastPolarity = currentPolarity;
  totalSteps++;
  saveStateToRTC();

  // И только потом включаем реле
  if (currentPolarity == 0) {
    digitalWrite(RELAY1_PIN, HIGH);
    digitalWrite(RELAY2_PIN, LOW);
  } else {
    digitalWrite(RELAY1_PIN, LOW);
    digitalWrite(RELAY2_PIN, HIGH);
  }

  pulseActive = true;
}

void stopClockPulse() {
  digitalWrite(RELAY1_PIN, LOW);
  digitalWrite(RELAY2_PIN, LOW);
  pulseActive = false;
}

// --- ИНДИКАЦИЯ СОСТОЯНИЯ НА GPIO2 ---
void updateStatusLed(unsigned long nowMs) {
  bool ledOn = false;

  if (pulseActive) {
    ledOn = true;
  } else if (apActive) {
    ledOn = ((nowMs / 250) % 2) == 0;
  } else if (WiFi.status() != WL_CONNECTED) {
    ledOn = ((nowMs / 500) % 2) == 0;
  } else {
    ledOn = (nowMs % 4000) < 80;
  }

  digitalWrite(LED_PIN, ledOn ? LOW : HIGH);
}

// --- СИНХРОНИЗАЦИЯ ПО NTP ---
void startNtp() {
  if (cfg.ntpInterval > 0) {
    configTime(cfg.tz * 3600L, 0, cfg.ntp);
  }
}

void syncNtpToRtc() {
  if (cfg.ntpInterval == 0 || WiFi.status() != WL_CONNECTED) return;
  time_t now = time(nullptr);
  struct tm* ti = localtime(&now);
  if (ti->tm_year + 1900 >= 2025) {
    rtc.adjust(DateTime(ti->tm_year + 1900, ti->tm_mon + 1, ti->tm_mday,
                        ti->tm_hour, ti->tm_min, ti->tm_sec));
    firstNtpDone = true;
    lastNtpSyncMs = millis();
  }
}

// --- УПРАВЛЕНИЕ WI-FI И ТОЧКОЙ ДОСТУПА ---
void connectSta() {
  WiFi.persistent(false);
  WiFi.setAutoReconnect(true);
  WiFi.setSleepMode(WIFI_NONE_SLEEP);
  WiFi.mode(WIFI_STA);
  WiFi.hostname(host_name);
  if (strlen(cfg.ssid) > 0) {
    WiFi.begin(cfg.ssid, cfg.pass);
  }
}

void manageWiFi(unsigned long nowMs) {
  if (WiFi.status() == WL_CONNECTED) {
    if (apActive) {
      WiFi.softAPdisconnect(true);
      WiFi.mode(WIFI_STA);
      apActive = false;
      apUsedInSession = true;
    }
    return;
  }

  if (!apActive && !apUsedInSession && (nowMs - bootMs >= 40000UL)) {
    WiFi.mode(WIFI_AP_STA);
    WiFi.softAP(ap_ssid);
    apActive = true;
    apUsedInSession = true;
    apStartMs = nowMs;
    return;
  }

  if (apActive && (nowMs - apStartMs >= 300000UL)) {
    WiFi.softAPdisconnect(true);
    apActive = false;
    connectSta();
    lastWifiRetryMs = nowMs;
    return;
  }

  if (!apActive && strlen(cfg.ssid) > 0 && (nowMs - lastWifiRetryMs >= 30000UL)) {
    lastWifiRetryMs = nowMs;
    WiFi.disconnect();
    WiFi.begin(cfg.ssid, cfg.pass);
  }
}

#include "web_ui.h"

void setup() {
  pinMode(RELAY1_PIN, OUTPUT);
  pinMode(RELAY2_PIN, OUTPUT);
  pinMode(LED_PIN, OUTPUT);
  digitalWrite(LED_PIN, HIGH);
  stopClockPulse();

  Wire.begin(SDA_PIN, SCL_PIN);
  Wire.setClock(100000L);
  Wire.setClockStretchLimit(15000L); // Таймаут I2C 15 мс, чтобы шина не вешала WDT
  rtc.begin();
  if (!rtc.isrunning()) {
    rtc.adjust(DateTime(2026, 1, 1, 0, 0, 0));
  }

  loadStateFromRTC();
  loadConfig();

  bootMs = millis();
  connectSta();
  startNtp();

  setupWebServer();

  MDNS.begin(host_name);
}

void loop() {
  server.handleClient();
  MDNS.update();
  unsigned long nowMs = millis();
  if (nowMs - uptimeDayStartMs >= 86400000UL) { // Отсчёт полных суток
    uptimeDayStartMs += 86400000UL;
    uptimeDays++;
  }

  manageWiFi(nowMs);
  updateStatusLed(nowMs);

  // Таймер хода часов с шагом 1500 мс (чётный/нечётный такт)
  if (nowMs - lastTickMs >= 1500UL) {
    lastTickMs = nowMs;
    oddTick = !oddTick;

    if (oddTick) {
      stopClockPulse();
    } else {
      if (manualStepPending) {
        manualStepPending = false;
        startClockPulse();
      } else if (rtc.isrunning()) {
        DateTime t1 = rtc.now();
        delay(5);
        DateTime t2 = rtc.now();

        if (t1.year() >= 2025 && t1.year() == t2.year() &&
            t1.hour() == t2.hour() && t1.minute() == t2.minute()) {
          uint16_t rtcMinutes = (t2.hour() % 12) * 60 + t2.minute();
          int diff = (rtcMinutes - handsMinutes + 720) % 720;

          if (diff > 0 && diff < 660) {
            bool night = isNightTime(t2.hour());
            if (!night || (cfg.nightMode == 1 && diff == 1)) {
              startClockPulse();
            }
          }
        }
      } else {
        resumeRtcOscillator();
      }
    }
  }

  // Коррекция DS1307 по NTP
  if (cfg.ntpInterval > 0 && WiFi.status() == WL_CONNECTED) {
    unsigned long intervalMs = (unsigned long)cfg.ntpInterval * 60000UL;
    if (!firstNtpDone || (nowMs - lastNtpSyncMs >= intervalMs)) {
      syncNtpToRtc();
    }
  }

  delay(1);
}
