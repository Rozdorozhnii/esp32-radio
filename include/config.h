#pragma once

// ---------- Версія ----------
#define VERSION "v0.8.0"

// ---------- Піни ----------
#define LED_PIN 2

#define I2S_BCLK 26
#define I2S_LRC 25
#define I2S_DIN 22

#define BTN_PREV_PIN 32
#define BTN_PAUSE_PIN 33
#define BTN_NEXT_PIN 27

#define POT_PIN 34

#define LCD_RS 21
#define LCD_E 19
#define LCD_D4 18
#define LCD_D5 17
#define LCD_D6 16
#define LCD_D7 4

// ---------- Таймінги ----------
#define LED_FLASH_MS 100          // тривалість спалаху
#define DEBOUNCE_MS 50            // антидребезг кнопок
#define POT_READ_MS 50            // читаємо ручку 20 разів на секунду
#define POT_THRESHOLD 0.02        // реагуємо на зміну положення > 2%
#define VOLUME_SAVE_DELAY_MS 2000 // зберігаємо гучність, коли її не чіпають 2 с
#define STALL_TIMEOUT_MS 5000     // скільки чекаємо без даних, перш ніж перепідключитись
#define MAX_RECONNECTS 3          // після стількох невдач поспіль — наступна станція
#define LCD_REFRESH_MS 1000       // оновлення RSSI на дисплеї
#define STATS_INTERVAL_MS 2000    // метрики в Serial

// ---------- Аудіо ----------
#define START_VOLUME 0.3 // 0.0 … 1.0

// ---------- Сховище ----------
#define STATIONS_FILE "/stations.json"
#define STATIONS_URL "https://raw.githubusercontent.com/Rozdorozhnii/esp32-radio/main/stations.json"
#define PREFS_NS "radio"

// ---------- Мережа ----------
#define MDNS_NAME "radio"
