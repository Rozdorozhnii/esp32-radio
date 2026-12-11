#include <Arduino.h>
#include "led.h"
#include "config.h"

namespace Led
{
  namespace // приватний стан модуля — ззовні недоступний
  {
    bool isOn = false;
    unsigned long onAtMs = 0;
  }

  void begin()
  {
    pinMode(LED_PIN, OUTPUT);
    digitalWrite(LED_PIN, LOW);
  }

  void flash()
  {
    digitalWrite(LED_PIN, HIGH);
    isOn = true;
    onAtMs = millis();
  }

  void tick()
  {
    if (isOn && millis() - onAtMs >= LED_FLASH_MS)
    {
      digitalWrite(LED_PIN, LOW);
      isOn = false;
    }
  }
}