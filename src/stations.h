#pragma once
#include <Arduino.h>

struct Station
{
  String name;
  String url;
};

namespace Stations
{
  void begin();                  // змонтувати LittleFS і завантажити список (або засіяти дефолтні)
  int count();                   // скільки станцій
  const Station &get(int index); // станція за індексом (межі перевіряє той, хто викликає)
  bool sync();                   // завантажити список з GitHub; true — якщо оновлено
  void resetToDefaults();        // повернути DEFAULT_STATIONS
}
