#pragma once

namespace Led
{
  void begin(); // налаштувати пін, вимкнути діод
  void flash(); // короткий спалах
  void tick();  // викликати в кожному loop() — вимикає діод, коли мине час
}
