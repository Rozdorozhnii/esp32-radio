#include <Arduino.h>
#include <WiFi.h>
#include <ESPmDNS.h>
#include <AsyncTCP.h>
#include <ESPAsyncWebServer.h>
#include <ElegantOTA.h>
#include <LittleFS.h>
#include <ArduinoJson.h>
#include <Preferences.h>
#include <HTTPClient.h>
#include <WiFiClientSecure.h>
#include <LiquidCrystal.h>
#include <vector>
#include "AudioTools.h"
#include "AudioTools/AudioCodecs/CodecMP3Helix.h"
#include "AudioTools/Communication/AudioHttp.h"
#include "secrets.h"
#include "web_ui.h"

#define VERSION "v0.7.1"
#define LED_PIN 2
#define LED_FLASH_MS 100 // тривалість спалаху
#define I2S_BCLK 26
#define I2S_LRC 25
#define I2S_DIN 22
#define START_VOLUME 0.3 // 0.0 … 1.0
#define DEBOUNCE_MS 50
#define STALL_TIMEOUT_MS 5000 // скільки чекаємо без даних, перш ніж перепідключитись
#define MAX_RECONNECTS 3      // після стількох невдач поспіль — наступна станція
#define STATIONS_FILE "/stations.json"
#define STATIONS_URL "https://raw.githubusercontent.com/Rozdorozhnii/esp32-radio/main/stations.json"
#define PREFS_NS "radio"
#define POT_PIN 34
#define POT_READ_MS 50            // читаємо ручку 20 разів на секунду
#define POT_THRESHOLD 0.02        // реагуємо на зміну положення > 2%
#define VOLUME_SAVE_DELAY_MS 2000 // зберігаємо, коли ручку не чіпають 2 с
#define LCD_RS 21
#define LCD_E 19
#define LCD_D4 18
#define LCD_D5 17
#define LCD_D6 16
#define LCD_D7 4
#define LCD_REFRESH_MS 1000

// ---------- Аудіо-ланцюжок ----------
AsyncWebServer server(80);
URLStream url;                                              // джерело: HTTP-потік
I2SStream i2s;                                              // приймач: MAX98357A
VolumeStream volume(i2s);                                   // регулятор гучності перед I2S
EncodedAudioStream decoder(&volume, new MP3DecoderHelix()); // MP3 → PCM
StreamCopy copier(decoder, url);                            // "насос": url → decoder

// ---------- Станції ----------
struct Station
{
  String name;
  String url;
};

const std::vector<Station> DEFAULT_STATIONS = {
    {"HitFM", "https://online.hitfm.ua/HitFM"},
    {"HitFM_Ukr", "https://online.hitfm.ua/HitFM_Ukr"},
    {"HitFM_Best", "https://online.hitfm.ua/HitFM_Best"},
    {"HitFM_Top", "https://online.hitfm.ua/HitFM_Top"},
};

std::vector<Station> stations;
int currentStation = 0;
bool isPlaying = true;

// ---------- Налаштування (NVS) ----------
Preferences prefs;
float currentVolume = START_VOLUME;

// ---------- Потенціометр ----------
float potPosition = 0;    // згладжене положення ручки 0.0 … 1.0
float potLastApplied = 0; // положення, з якого востаннє взяли гучність
unsigned long lastPotReadMs = 0;
bool volumeDirty = false; // гучність змінилась, але ще не збережена
unsigned long lastVolumeChangeMs = 0;

// ---------- Дисплей ----------
LiquidCrystal lcd(LCD_RS, LCD_E, LCD_D4, LCD_D5, LCD_D6, LCD_D7);
bool lcdDirty = true; // щось змінилось — перемалювати одразу
unsigned long lastLcdMs = 0;

// ---------- Кнопки ----------
struct Button
{
  uint8_t pin;
  bool lastReading;
  bool stableState;
  unsigned long lastChangeMs;
};

Button btnPrev = {32, HIGH, HIGH, 0};
Button btnPause = {33, HIGH, HIGH, 0};
Button btnNext = {27, HIGH, HIGH, 0};

// ---------- LED ----------
bool ledOn = false;
unsigned long ledOnAtMs = 0;

// ---------- Метрики / watchdog ----------
unsigned long lastStatsMs = 0;
size_t bytesSinceStats = 0;
unsigned long lastDataMs = 0;
int reconnectAttempts = 0;

// ---------- Фонові задачі (вебобробник ставить, loop() виконує) ----------
volatile bool syncRequested = false;

enum class Command
{
  None,
  Play,
  TogglePause,
  Next,
  Prev,
  Volume
};

volatile Command pendingCommand = Command::None;
volatile int pendingArg = 0;

// ---------- Системні функції ----------
void printChipInfo()
{
  Serial.printf("Chip:      %s rev %d, %d cores, %lu MHz\n",
                ESP.getChipModel(), ESP.getChipRevision(),
                ESP.getChipCores(), ESP.getCpuFreqMHz());
  Serial.printf("Flash:     %lu bytes\n", ESP.getFlashChipSize());
  Serial.printf("PSRAM:     %lu bytes\n", ESP.getPsramSize());
  Serial.printf("Free heap: %lu bytes\n", ESP.getFreeHeap());
}

// ---------- LED ----------
void flashLed()
{
  digitalWrite(LED_PIN, HIGH);
  ledOn = true;
  ledOnAtMs = millis();
}

void updateLed()
{
  if (ledOn && millis() - ledOnAtMs >= LED_FLASH_MS)
  {
    digitalWrite(LED_PIN, LOW);
    ledOn = false;
  }
}

// ---------- Дисплей ----------
void lcdPrintLine(uint8_t row, const char *text)
{
  char buf[17];
  snprintf(buf, sizeof(buf), "%-16.16s", text); // рівно 16 символів: обрізати або доповнити пробілами
  lcd.setCursor(0, row);
  lcd.print(buf);
}

void setupLcd()
{
  lcd.begin(16, 2);
  lcdPrintLine(0, "ESP32 Radio " VERSION);
  lcdPrintLine(1, "Connecting WiFi");
}

void connectWiFi()
{
  WiFi.mode(WIFI_STA);
  WiFi.begin(WIFI_SSID, WIFI_PASS);
  WiFi.setSleep(false); // стабільніша мережа — важливо для аудіопотоку
  while (WiFi.status() != WL_CONNECTED)
  {
    delay(500);
    Serial.print(".");
  }
  String ip = WiFi.localIP().toString();
  Serial.printf("\nIP: %s\n", ip.c_str());
  lcdPrintLine(1, ip.c_str());
  MDNS.begin("radio"); // → http://radio.local
  delay(1500);         // показати IP на екрані перед стартом звуку
}

// ---------- Сховище станцій (LittleFS + JSON) ----------
void setupStorage()
{
  if (!LittleFS.begin(true)) // true = відформатувати, якщо не вдалося змонтувати
  {
    Serial.println("✖ LittleFS mount failed");
    return;
  }
  Serial.printf("LittleFS: %u / %u bytes used\n", LittleFS.usedBytes(), LittleFS.totalBytes());
}

bool parseStationsJson(JsonDocument &doc, std::vector<Station> &out)
{
  if (!doc.is<JsonArray>())
    return false;

  out.clear();
  for (JsonObject o : doc.as<JsonArray>())
  {
    String name = o["name"] | "";
    String link = o["url"] | "";
    if (name.isEmpty() || !link.startsWith("http"))
      continue; // пропускаємо биті записи, а не валимо весь список
    out.push_back({name, link});
  }
  return !out.empty();
}

void saveStations()
{
  JsonDocument doc;
  JsonArray arr = doc.to<JsonArray>();
  for (const Station &s : stations)
  {
    JsonObject o = arr.add<JsonObject>();
    o["name"] = s.name;
    o["url"] = s.url;
  }

  File f = LittleFS.open(STATIONS_FILE, "w");
  serializeJsonPretty(doc, f);
  f.close();
  Serial.printf("💾 Saved %u stations\n", stations.size());
}

void loadStations()
{
  if (!LittleFS.exists(STATIONS_FILE))
  {
    Serial.println("stations.json not found → seeding defaults");
    stations = DEFAULT_STATIONS;
    saveStations();
    return;
  }

  File f = LittleFS.open(STATIONS_FILE, "r");
  JsonDocument doc;
  DeserializationError err = deserializeJson(doc, f);
  f.close();

  std::vector<Station> loaded;
  if (err || !parseStationsJson(doc, loaded))
  {
    Serial.println("✖ stations.json broken → defaults");
    stations = DEFAULT_STATIONS;
    saveStations();
  }
  else
  {
    stations = loaded;
  }
  Serial.printf("📻 Loaded %u stations\n", stations.size());
}

bool syncStations()
{
  Serial.println("🔄 Sync: " STATIONS_URL);

  WiFiClientSecure client;
  client.setInsecure(); // шифруємо, але не перевіряємо сертифікат — для публічного списку прийнятно
  HTTPClient http;
  http.begin(client, STATIONS_URL);
  http.setTimeout(10000);

  int code = http.GET();
  if (code != HTTP_CODE_OK)
  {
    Serial.printf("✖ Sync failed: HTTP %d\n", code);
    http.end();
    return false;
  }

  String body = http.getString();
  http.end();

  JsonDocument doc;
  std::vector<Station> fresh;
  if (deserializeJson(doc, body) || !parseStationsJson(doc, fresh))
  {
    Serial.println("✖ Sync: invalid JSON, keeping current list");
    return false;
  }

  stations = fresh;
  saveStations();
  if (currentStation >= (int)stations.size()) // список міг зменшитись
    currentStation = 0;

  Serial.printf("✅ Synced %u stations from server\n", stations.size());
  return true;
}

// ---------- Налаштування (Preferences) ----------
void loadSettings()
{
  prefs.begin(PREFS_NS, true); // true = тільки читання
  currentStation = prefs.getInt("station", 0);
  currentVolume = prefs.getFloat("volume", START_VOLUME);
  prefs.end();

  if (currentStation >= (int)stations.size()) // список міг зменшитись
    currentStation = 0;

  Serial.printf("⚙ Settings: station %d, volume %.2f\n", currentStation, currentVolume);
}

void saveStation()
{
  prefs.begin(PREFS_NS, false); // false = читання і запис
  prefs.putInt("station", currentStation);
  prefs.end();
}

// ---------- Гучність / потенціометр ----------
float readPotRaw()
{
  return analogRead(POT_PIN) / 4095.0; // 0 … 4095 → 0.0 … 1.0
}

void setupPot()
{
  potPosition = readPotRaw();
  potLastApplied = potPosition; // точка відліку; гучність НЕ чіпаємо (soft takeover)
}

void applyVolume(float v)
{
  currentVolume = constrain(v, 0.0, 1.0);
  volume.setVolume(currentVolume);
  volumeDirty = true;
  lastVolumeChangeMs = millis();
  lcdDirty = true;
}

void handlePot()
{
  if (millis() - lastPotReadMs < POT_READ_MS)
    return;
  lastPotReadMs = millis();

  potPosition = potPosition * 0.8 + readPotRaw() * 0.2; // згладжування (EMA)

  if (fabs(potPosition - potLastApplied) < POT_THRESHOLD)
    return; // ручку не крутили — нічого не робимо
  potLastApplied = potPosition;

  applyVolume(potPosition * potPosition); // квадратична крива — природніше на слух
  Serial.printf("🔊 Volume %.0f%%\n", currentVolume * 100);
}

void saveVolumeIfIdle()
{
  if (!volumeDirty || millis() - lastVolumeChangeMs < VOLUME_SAVE_DELAY_MS)
    return;
  volumeDirty = false;

  prefs.begin(PREFS_NS, false);
  prefs.putFloat("volume", currentVolume);
  prefs.end();
  Serial.printf("💾 Volume %.0f%% saved\n", currentVolume * 100);
}

// ---------- Плеєр ----------
void playStation(int index)
{
  currentStation = index;
  url.end();     // закрити поточне HTTP-з'єднання
  decoder.end(); // скинути стан MP3-декодера
  decoder.begin();
  url.begin(stations[index].url.c_str(), "audio/mp3");
  isPlaying = true;
  Serial.printf("▶ [%d/%u] %s\n", index + 1, stations.size(), stations[index].name.c_str());
  lastDataMs = millis(); // даємо новому з'єднанню 5 секунд «фори»
  lcdDirty = true;
}

void nextStation()
{
  reconnectAttempts = 0;
  playStation((currentStation + 1) % (int)stations.size());
  saveStation();
}

void prevStation()
{
  reconnectAttempts = 0;
  playStation((currentStation - 1 + (int)stations.size()) % (int)stations.size());
  saveStation();
}

void togglePause()
{
  if (isPlaying)
  {
    url.end();
    isPlaying = false;
    lcdDirty = true;
    Serial.println("⏸ pause");
  }
  else
  {
    reconnectAttempts = 0;
    playStation(currentStation);
  }
}

void checkStreamHealth()
{
  if (!isPlaying || millis() - lastDataMs < STALL_TIMEOUT_MS)
    return;

  reconnectAttempts++;
  if (reconnectAttempts > MAX_RECONNECTS)
  {
    Serial.printf("✖ %s не відповідає, перемикаю на наступну\n", stations[currentStation].name.c_str());
    nextStation();
  }
  else
  {
    Serial.printf("⚠ Потік зупинився, перепідключення %d/%d\n", reconnectAttempts, MAX_RECONNECTS);
    playStation(currentStation);
  }
}

void handleSyncRequest()
{
  if (!syncRequested)
    return;
  syncRequested = false;
  flashLed();

  bool wasPlaying = isPlaying;
  url.end(); // звільняємо пам'ять потоку: два TLS-з'єднання одночасно — забагато
  lcdPrintLine(1, "Syncing...");
  syncStations();
  lcdDirty = true;

  if (wasPlaying)
    playStation(currentStation);
}

// ---------- Команди з вебінтерфейсу ----------
void queueCommand(Command c, int arg = 0)
{
  pendingArg = arg;
  pendingCommand = c; // ставимо останнім — loop() бачить команду лише з готовим аргументом
}

void handleWebCommand()
{
  Command c = pendingCommand;
  if (c == Command::None)
    return;
  flashLed();
  int arg = pendingArg;
  pendingCommand = Command::None;

  switch (c)
  {
  case Command::Play:
    if (arg >= 0 && arg < (int)stations.size())
    {
      reconnectAttempts = 0;
      playStation(arg);
      saveStation();
    }
    break;
  case Command::TogglePause:
    togglePause();
    break;
  case Command::Next:
    nextStation();
    break;
  case Command::Prev:
    prevStation();
    break;
  case Command::Volume:
    applyVolume(arg / 100.0);
    Serial.printf("🔊 Volume %d%% (web)\n", arg);
    break;
  default:
    break;
  }
}

void updateLcd()
{
  if (!lcdDirty && millis() - lastLcdMs < LCD_REFRESH_MS)
    return;
  lcdDirty = false;
  lastLcdMs = millis();

  lcdPrintLine(0, stations[currentStation].name.c_str());

  char line[17];
  snprintf(line, sizeof(line), "%-2s V%3d%% %4ddB",
           isPlaying ? ">" : "||",
           (int)(currentVolume * 100 + 0.5),
           (int)WiFi.RSSI());
  lcdPrintLine(1, line);
}

// ---------- Кнопки ----------
bool wasPressed(Button &b)
{
  bool reading = digitalRead(b.pin);

  if (reading != b.lastReading) // сигнал змінився → перезапуск таймера
  {
    b.lastReading = reading;
    b.lastChangeMs = millis();
  }

  if (millis() - b.lastChangeMs > DEBOUNCE_MS && reading != b.stableState)
  {
    b.stableState = reading;     // стан стабільний 50 мс → приймаємо
    return b.stableState == LOW; // true лише в момент натискання
  }
  return false;
}

// ---------- Ініціалізація ----------
void setupAudio()
{
  auto config = i2s.defaultConfig(TX_MODE); // TX = передаємо звук назовні
  config.pin_bck = I2S_BCLK;
  config.pin_ws = I2S_LRC; // ws = word select, те саме що LRC
  config.pin_data = I2S_DIN;
  i2s.begin(config);

  volume.begin(config);
  volume.setVolume(currentVolume);

  playStation(currentStation);
}

void sendAccepted(AsyncWebServerRequest *r)
{
  r->send(202, "application/json", "{\"status\":\"accepted\"}");
}

void setupRoutes()
{
  // ----- Сторінка -----
  server.on("/", HTTP_GET, [](AsyncWebServerRequest *r)
            { r->send(200, "text/html", INDEX_HTML); });

  // ----- Читання стану -----
  server.on("/api/status", HTTP_GET, [](AsyncWebServerRequest *r)
            {
    JsonDocument doc;
    int idx = currentStation;
    doc["version"] = VERSION;
    doc["station"] = idx;
    doc["stationName"] = idx < (int)stations.size() ? stations[idx].name : "";
    doc["playing"] = isPlaying;
    doc["volume"] = (int)(currentVolume * 100 + 0.5);
    doc["rssi"] = WiFi.RSSI();
    doc["freeHeap"] = ESP.getFreeHeap();
    doc["uptimeMs"] = millis();
    String out;
    serializeJson(doc, out);
    r->send(200, "application/json", out); });

  server.on("/api/info", HTTP_GET, [](AsyncWebServerRequest *r)
            {
    char json[200];
    snprintf(json, sizeof(json),
             "{\"version\":\"" VERSION "\",\"chip\":\"%s\",\"psram\":%lu,\"freeHeap\":%lu,\"uptimeMs\":%lu}",
             ESP.getChipModel(), ESP.getPsramSize(),
             ESP.getFreeHeap(), millis());
    r->send(200, "application/json", json); });

  server.on("/api/stations", HTTP_GET, [](AsyncWebServerRequest *r)
            { r->send(LittleFS, STATIONS_FILE, "application/json"); });

  // ----- Команди (виконуються в loop()) -----
  server.on("/api/play", HTTP_POST, [](AsyncWebServerRequest *r)
            {
    if (!r->hasParam("index", true))
    {
      r->send(400, "application/json", "{\"error\":\"index required\"}");
      return;
    }
    queueCommand(Command::Play, r->getParam("index", true)->value().toInt());
    sendAccepted(r); });

  server.on("/api/pause", HTTP_POST, [](AsyncWebServerRequest *r)
            { queueCommand(Command::TogglePause); sendAccepted(r); });

  server.on("/api/next", HTTP_POST, [](AsyncWebServerRequest *r)
            { queueCommand(Command::Next); sendAccepted(r); });

  server.on("/api/prev", HTTP_POST, [](AsyncWebServerRequest *r)
            { queueCommand(Command::Prev); sendAccepted(r); });

  server.on("/api/volume", HTTP_POST, [](AsyncWebServerRequest *r)
            {
    if (!r->hasParam("value", true))
    {
      r->send(400, "application/json", "{\"error\":\"value required\"}");
      return;
    }
    int v = constrain(r->getParam("value", true)->value().toInt(), 0, 100);
    queueCommand(Command::Volume, v);
    sendAccepted(r); });

  server.on("/api/stations/sync", HTTP_POST, [](AsyncWebServerRequest *r)
            {
    syncRequested = true;
    sendAccepted(r); });

  server.on("/api/stations/reset", HTTP_POST, [](AsyncWebServerRequest *r)
            {
    stations = DEFAULT_STATIONS;
    saveStations();
    r->send(200, "application/json", "{\"ok\":true}"); });
}

void setup()
{
  Serial.begin(115200);
  pinMode(LED_PIN, OUTPUT);
  digitalWrite(LED_PIN, LOW);
  pinMode(btnPrev.pin, INPUT_PULLUP);
  pinMode(btnPause.pin, INPUT_PULLUP);
  pinMode(btnNext.pin, INPUT_PULLUP);
  setupLcd(); // якомога раніше — щоб одразу бачити стан старту
  delay(500); // дати монітору час підключитися
  printChipInfo();

  setupStorage();
  loadStations();
  loadSettings(); // після loadStations — перевіряє розмір списку
  setupPot();     // точка відліку для ручки; гучність лишається збереженою

  connectWiFi();
  setupAudio();
  setupRoutes();

  ElegantOTA.begin(&server);
  ElegantOTA.setAuth(OTA_USER, OTA_PASS);
  ElegantOTA.onStart([]()
                     { Serial.println("OTA start"); lcdPrintLine(1, "OTA update..."); });
  ElegantOTA.onProgress([](size_t cur, size_t total)
                        { Serial.printf("OTA: %u / %u\r", cur, total); });
  ElegantOTA.onEnd([](bool ok)
                   { Serial.println(ok ? "\nOTA OK" : "\nOTA FAILED"); });

  server.begin();

  Serial.println("Ready: http://radio.local/");
}

void loop()
{
  ElegantOTA.loop();

  if (wasPressed(btnPrev))
  {
    flashLed();
    prevStation();
  }
  if (wasPressed(btnPause))
  {
    flashLed();
    togglePause();
  }
  if (wasPressed(btnNext))
  {
    flashLed();
    nextStation();
  }

  handlePot();
  saveVolumeIfIdle();
  handleWebCommand();

  if (isPlaying)
  {
    size_t n = copier.copy();
    bytesSinceStats += n;
    if (n > 0)
    {
      lastDataMs = millis();
      reconnectAttempts = 0; // дані пішли → з'єднання здорове
    }
  }
  checkStreamHealth();
  handleSyncRequest();
  updateLcd();
  updateLed();

  if (millis() - lastStatsMs >= 2000)
  {
    float kbps = bytesSinceStats * 8.0 / (millis() - lastStatsMs); // біти / мс = кбіт/с
    Serial.printf("RSSI: %d dBm | stream: %.0f kbps | heap: %lu\n",
                  WiFi.RSSI(), kbps, ESP.getFreeHeap());
    bytesSinceStats = 0;
    lastStatsMs = millis();
  }
}
