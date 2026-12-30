#pragma once

// --- ОБЩИЕ СТИЛИ ТЁМНОЙ КОНТРАСТНОЙ ТЕМЫ ---
const char HTML_HEAD[] PROGMEM = R"rawliteral(
<!DOCTYPE html><html><head><meta charset='utf-8'>
<meta name='viewport' content='width=device-width,initial-scale=1'>
<title>Первичные часы</title>
<style>
  body { background:#0d1117; color:#f0f6fc; font-family:system-ui,-apple-system,sans-serif; max-width:440px; margin:16px auto; padding:0 14px; }
  h2 { color:#58a6ff; margin-bottom:14px; font-size:1.4em; }
  h3 { color:#e6edf3; margin-top:0; font-size:1.1em; border-bottom:1px solid #30363d; padding-bottom:8px; }
  .box { background:#161b22; border:1px solid #30363d; padding:14px; border-radius:8px; margin-bottom:14px; }
  .row { display:flex; justify-content:space-between; padding:4px 0; border-bottom:1px solid #21262d; }
  .row:last-child { border-bottom:none; }
  .val { font-weight:bold; color:#79c0ff; }
  .grid { display:flex; gap:8px; }
  .grid div { flex:1; }
  label { display:block; margin-top:10px; font-size:0.9em; color:#8b949e; }
  input, select { background:#0d1117; color:#f0f6fc; border:1px solid #30363d; padding:9px; margin-top:4px; width:100%; box-sizing:border-box; border-radius:6px; font-size:1em; }
  input:focus, select:focus { outline:none; border-color:#58a6ff; }
  button { background:#238636; color:#ffffff; border:1px solid #2ea043; padding:11px 14px; cursor:pointer; margin-top:12px; width:100%; border-radius:6px; font-size:1em; font-weight:bold; }
  button:hover { background:#2ea043; }
  .btn-sec { background:#21262d; border-color:#30363d; color:#c9d1d9; }
  .btn-sec:hover { background:#30363d; }
  .nav { display:flex; justify-content:space-between; margin-top:16px; margin-bottom:16px; }
  a { color:#58a6ff; text-decoration:none; font-weight:500; }
  a:hover { text-decoration:underline; }
</style></head><body>
)rawliteral";

// --- ГЛАВНАЯ СТРАНИЦА ---
void handleRoot() {
  DateTime now = rtc.now();
  unsigned long daySec = (millis() - uptimeDayStartMs) / 1000UL;

  String ntpStr = "Никогда";
  if (firstNtpDone) {
    unsigned long agoMin = (millis() - lastNtpSyncMs) / 60000UL;
    ntpStr = (agoMin == 0) ? "Только что" : (String(agoMin) + " мин назад");
  }

  uint8_t dispH = (handsMinutes / 60 == 0) ? 12 : (handsMinutes / 60);

  String html = FPSTR(HTML_HEAD);
  html += F("<h2>Первичные часы</h2><div class='box'>");

  html += "<div class='row'><span>Время:</span><span class='val'>" + String(now.hour()) + ":" + (now.minute() < 10 ? "0" : "") + String(now.minute()) + ":" + (now.second() < 10 ? "0" : "") + String(now.second()) + "</span></div>";
  html += "<div class='row'><span>На стрелках:</span><span class='val'>" + String(dispH) + ":" + ((handsMinutes % 60) < 10 ? "0" : "") + String(handsMinutes % 60) + "</span></div>";
 
  if (cfg.nightMode > 0) {
    String nState = isNightTime(now.hour()) ? (cfg.nightMode == 2 ? "Активен (остановлены)" : "Активен (без догона)") : "Ожидание";
    html += "<div class='row'><span>Ночь (" + String(cfg.nightStart) + ":00–" + String(cfg.nightEnd) + ":00):</span><span class='val'>" + nState + "</span></div>";
  }
  html += F("</div><div class='box'>");

  html += "<div class='row'><span>Wi-Fi:</span><span class='val'>" + (WiFi.status() == WL_CONNECTED ? WiFi.localIP().toString() : (apActive ? "Точка доступа (192.168.4.1)" : "Не подключен")) + "</span></div>";
  if (WiFi.status() == WL_CONNECTED) {
    html += "<div class='row'><span>RSSI:</span><span class='val'>" + String(WiFi.RSSI()) + " dBm</span></div>";
  }
  html += "<div class='row'><span>Uptime:</span><span class='val'>" + String(uptimeDays) + " д " + String((daySec / 3600UL) % 24) + " ч " + String((daySec / 60UL) % 60) + " мин</span></div>";
  html += "<div class='row'><span>Причина перезагрузки:</span><span class='val'>" + ESP.getResetReason() + "</span></div>";
  html += "<div class='row'><span>Синхронизация NTP:</span><span class='val'>" + ntpStr + "</span></div>";
  html += "<div class='row'><span>Сбои DS1307 / Пробег стрелок:</span><span class='val'>" + String(rtcFails) + " / " + String(totalSteps) + " шаг.</span></div>";
  html += F("</div>");

  html += F("<div class='box'><h3>Подводка стрелок</h3><form action='/set' method='GET'>");
  html += "<label>Часы на циферблате (0–12):</label><input type='number' name='h' min='0' max='12' value='" + String(handsMinutes / 60) + "'>";
  html += "<label>Минуты на циферблате (0–59):</label><input type='number' name='m' min='0' max='59' value='" + String(handsMinutes % 60) + "'>";
  html += F("<button type='submit'>Сохранить положение стрелок</button></form>");
  html += F("<a href='/step'><button type='button' class='btn-sec'>Сделать 1 шаг вручную (+1 мин)</button></a></div>");

  html += F("<div class='nav'><a href='/settings'>⚙ Настройки</a></div></body></html>");
  server.send(200, "text/html", html);
}

// --- СТРАНИЦА НАСТРОЕК ---
void handleSettings() {
  DateTime now = rtc.now();
  String html = FPSTR(HTML_HEAD);
  html += F("<h2>Настройки системы</h2>");

  // Блок 1: Ночной режим
  html += F("<div class='box'><h3>Ночной режим</h3><form action='/night' method='POST'>");
  html += F("<label>Режим работы ночью:</label><select name='nm'>");
  html += "<option value='0'" + String(cfg.nightMode == 0 ? " selected" : "") + ">Стандартная работа</option>";
  html += "<option value='1'" + String(cfg.nightMode == 1 ? " selected" : "") + ">Запрет быстрого догона</option>";
  html += "<option value='2'" + String(cfg.nightMode == 2 ? " selected" : "") + ">Полная остановка хода</option>";
  html += F("</select><div class='grid'>");
  html += "<div><label>Начало (час 0–23):</label><input type='number' name='ns' min='0' max='23' value='" + String(cfg.nightStart) + "'></div>";
  html += "<div><label>Конец (час 0–23):</label><input type='number' name='ne' min='0' max='23' value='" + String(cfg.nightEnd) + "'></div>";
  html += F("</div><button type='submit'>Сохранить</button></form></div>");

  // Блок 2: Ручная установка времени DS1307
  html += F("<div class='box'><h3>Время первичных часов</h3><form action='/set_rtc' method='POST'><div class='grid'>");
  html += "<div><label>Часы (0–23):</label><input type='number' name='rh' min='0' max='23' value='" + String(now.hour()) + "'></div>";
  html += "<div><label>Минуты (0–59):</label><input type='number' name='rm' min='0' max='59' value='" + String(now.minute()) + "'></div>";
  html += "<div><label>Секунды (0–59):</label><input type='number' name='rs' min='0' max='59' value='" + String(now.second()) + "'></div>";
  html += F("</div><button type='submit'>Установить время</button></form></div>");

  // Блок 3: Wi-Fi и NTP
  html += F("<div class='box'><h3>Сеть</h3><form action='/cfg' method='POST'>");
  html += "<label>Имя сети (Wi-Fi SSID):</label><input type='text' name='ssid' maxlength='32' value='" + String(cfg.ssid) + "'>";
  html += "<label>Пароль Wi-Fi:</label><input type='password' name='pass' maxlength='64' value='" + String(cfg.pass) + "'>";
  html += "<label>Адрес NTP сервера:</label><input type='text' name='ntp' maxlength='64' value='" + String(cfg.ntp) + "'>";
  html += "<label>Период опроса NTP в минутах (0 = откл.):</label><input type='number' name='ntpi' min='0' max='10080' value='" + String(cfg.ntpInterval) + "'>";
  html += F("<label>Часовой пояс:</label><select name='tz'>");
  for (int i = -12; i <= 14; i++) {
    html += "<option value='" + String(i) + "'" + (i == cfg.tz ? " selected" : "") + ">GMT" + (i >= 0 ? "+" : "") + String(i) + "</option>";
  }
  html += F("</select><button type='submit'>Сохранить и применить</button></form></div>");

  // Блок 4: Обслуживание
  html += F("<div class='box'><h3>Обслуживание</h3><a href='/update'><button type='button' class='btn-sec'>Обновление прошивки (OTA)</button></a></div>");
  html += F("<div class='nav'><a href='/'>&larr; На главную</a><a href='/reset_stats' onclick=\"return confirm('Вы уверены?')\">Сбросить статистику</a></div></body></html>");
  server.send(200, "text/html", html);
}

// --- ОБРАБОТЧИКИ ФОРМ ---
void handleSet() {
  if (server.hasArg("h") && server.hasArg("m")) {
    handsMinutes = (server.arg("h").toInt() % 12) * 60 + (server.arg("m").toInt() % 60);
    saveStateToRTC();
  }
  server.sendHeader("Location", "/");
  server.send(303);
}

void handleStep() {
  manualStepPending = true;
  server.sendHeader("Location", "/");
  server.send(303);
}

void handleResetStats() {
  totalSteps = 0;
  rtcFails = 0;
  saveStateToRTC();
  server.sendHeader("Location", "/settings");
  server.send(303);
}

void handleNight() {
  if (server.hasArg("nm")) cfg.nightMode  = constrain(server.arg("nm").toInt(), 0, 2);
  if (server.hasArg("ns")) cfg.nightStart = constrain(server.arg("ns").toInt(), 0, 23);
  if (server.hasArg("ne")) cfg.nightEnd   = constrain(server.arg("ne").toInt(), 0, 23);
  saveConfig();
  server.sendHeader("Location", "/settings");
  server.send(303);
}

void handleSetRtc() {
  if (server.hasArg("rh") && server.hasArg("rm") && server.hasArg("rs")) {
    DateTime cur = rtc.now();
    int h = constrain(server.arg("rh").toInt(), 0, 23);
    int m = constrain(server.arg("rm").toInt(), 0, 59);
    int s = constrain(server.arg("rs").toInt(), 0, 59);
    rtc.adjust(DateTime(cur.year(), cur.month(), cur.day(), h, m, s));
  }
  server.sendHeader("Location", "/settings");
  server.send(303);
}

void handleCfg() {
  
  // Если подключены к роутеру — возвращаемся на текущий IP (/), если настраиваем через ТД — на mDNS
  String targetUrl = (WiFi.status() == WL_CONNECTED) ? "/" : "http://primaryclock.local";
  String targetName = (WiFi.status() == WL_CONNECTED) ? "главную страницу" : "<b>primaryclock.local</b>";

  String html = FPSTR(HTML_HEAD);
  html += "<meta http-equiv='refresh' content='6;url=" + targetUrl + "'>"
          "<div class='box'><h3>Настройки сохранены</h3>"
          "<p>Устройство подключается к Wi-Fi. Переход на " + targetName + " через 6 секунд...</p>"
          "<a href='" + targetUrl + "'><button type='button'>Перейти сейчас</button></a></div></body></html>";
  server.send(200, "text/html", html);
  
  if (server.hasArg("ssid")) {
    strncpy(cfg.ssid, server.arg("ssid").c_str(), sizeof(cfg.ssid) - 1);
    cfg.ssid[sizeof(cfg.ssid) - 1] = '\0';
    strncpy(cfg.pass, server.arg("pass").c_str(), sizeof(cfg.pass) - 1);
    cfg.pass[sizeof(cfg.pass) - 1] = '\0';
    strncpy(cfg.ntp, server.arg("ntp").c_str(), sizeof(cfg.ntp) - 1);
    cfg.ntp[sizeof(cfg.ntp) - 1] = '\0';
    cfg.tz = server.arg("tz").toInt();
    cfg.ntpInterval = constrain(server.arg("ntpi").toInt(), 0, 10080);
    saveConfig();

    firstNtpDone = false;
    startNtp();
    if (apActive) {
      WiFi.softAPdisconnect(true);
      apActive = false;
    }
    connectSta();
  }
}

// --- ИНИЦИАЛИЗАЦИЯ ВЕБ-СЕРВЕРА ---
void setupWebServer() {
  server.on("/", handleRoot);
  server.on("/settings", handleSettings);
  server.on("/set", handleSet);
  server.on("/step", handleStep);
  server.on("/reset_stats", handleResetStats);
  server.on("/night", HTTP_POST, handleNight);
  server.on("/set_rtc", HTTP_POST, handleSetRtc);
  server.on("/cfg", HTTP_POST, handleCfg);
  httpUpdater.setup(&server, "/update", ota_user, ota_pass);
  server.begin();
}
