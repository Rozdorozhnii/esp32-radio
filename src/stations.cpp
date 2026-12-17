#include <LittleFS.h>
#include <ArduinoJson.h>
#include <HTTPClient.h>
#include <WiFiClientSecure.h>
#include <vector>
#include "stations.h"
#include "config.h"

namespace Stations
{
  namespace // ---------- приватна частина ----------
  {
    const std::vector<Station> DEFAULTS = {
        {"HitFM", "https://online.hitfm.ua/HitFM"},
        {"HitFM_Ukr", "https://online.hitfm.ua/HitFM_Ukr"},
        {"HitFM_Best", "https://online.hitfm.ua/HitFM_Best"},
        {"HitFM_Top", "https://online.hitfm.ua/HitFM_Top"},
    };

    std::vector<Station> list;

    bool parse(JsonDocument &doc, std::vector<Station> &out)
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

    void save()
    {
      JsonDocument doc;
      JsonArray arr = doc.to<JsonArray>();
      for (const Station &s : list)
      {
        JsonObject o = arr.add<JsonObject>();
        o["name"] = s.name;
        o["url"] = s.url;
      }

      File f = LittleFS.open(STATIONS_FILE, "w");

      if (!f)
      {
        Serial.println("✖ Can't open stations.json for writing");
        return;
      }

      serializeJsonPretty(doc, f);
      f.close();
      Serial.printf("💾 Saved %d stations\n", count());
    }

    void load()
    {
      if (!LittleFS.exists(STATIONS_FILE))
      {
        Serial.println("stations.json not found → seeding defaults");
        list = DEFAULTS;
        save();
        return;
      }

      File f = LittleFS.open(STATIONS_FILE, "r");
      JsonDocument doc;
      DeserializationError err = deserializeJson(doc, f);
      f.close();

      std::vector<Station> loaded;
      if (err || !parse(doc, loaded))
      {
        Serial.println("✖ stations.json broken → defaults");
        list = DEFAULTS;
        save();
      }
      else
      {
        list = loaded;
      }
      Serial.printf("📻 Loaded %d stations\n", count());
    }
  }

  // ---------- публічна частина ----------
  void begin()
  {
    if (!LittleFS.begin(true)) // true = відформатувати, якщо не вдалося змонтувати
      Serial.println("✖ LittleFS mount failed");
    else
      Serial.printf("LittleFS: %u / %u bytes used\n", LittleFS.usedBytes(), LittleFS.totalBytes());

    load();
  }

  int count()
  {
    return static_cast<int>(list.size());
  }

  const Station &get(int index)
  {
    return list[index];
  }

  bool sync()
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
    if (deserializeJson(doc, body) || !parse(doc, fresh))
    {
      Serial.println("✖ Sync: invalid JSON, keeping current list");
      return false;
    }

    list = fresh;
    save();
    Serial.printf("✅ Synced %d stations from server\n", count());
    return true;
  }

  void resetToDefaults()
  {
    list = DEFAULTS;
    save();
  }
}
