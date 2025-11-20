#include <Arduino.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <WebServer.h>
#include <ArduinoJson.h>
#include <math.h>

// >>>>>>> HIER WLAN-DATEN EINTRAGEN <<<<<<
const char* WIFI_SSID     = "WI-UC1";
const char* WIFI_PASSWORD = "UbiComp4";

// ---- Orte definieren ----
struct Location {
  const char* name;
  double latitude;
  double longitude;
  float temperature;  // letzte gemessene Temperatur
  int weatherCode;    // Wetter-Code nach Open-Meteo
};

Location locations[] = {
  { "Sistrans",   47.2379, 11.4471, NAN, -1 },
  { "Innsbruck",  47.2692, 11.4041, NAN, -1 },
  { "Wien",       48.2082, 16.3738, NAN, -1 },
  { "Salzburg",   47.8095, 13.0550, NAN, -1 },
  { "Graz",       47.0707, 15.4395, NAN, -1 }
};

const uint8_t NUM_LOCATIONS = sizeof(locations) / sizeof(locations[0]);

// ---- Webserver ----
WebServer server(80);

// ---- Zeitsteuerung ----
unsigned long lastWeatherUpdate   = 0;
const unsigned long WEATHER_UPDATE_INTERVAL = 10UL * 60UL * 1000UL;  // 10 Minuten

unsigned long lastLocationSwitch  = 0;
const unsigned long LOCATION_SWITCH_INTERVAL = 10UL * 1000UL;       // 10 Sekunden

uint8_t currentLocationIndex = 0;

// ---- Funktions-Prototypen ----
bool fetchTemperatureForLocation(uint8_t index);
void updateAllLocations();
void handleRoot();
void handleUpdate();
void handleNotFound();
String buildHtmlPage();
String getWeatherEmoji(int code);
String getWeatherDescription(int code);

// ------------------------------------------
// Wetter-Emoji + Beschreibung
// ------------------------------------------
String getWeatherEmoji(int code) {
  if (code == 0) return "☀️";               // Klarer Himmel
  if (code == 1 || code == 2) return "🌤️";  // Überwiegend klar / teils bewölkt
  if (code == 3) return "☁️";               // Bewölkt
  if (code == 45 || code == 48) return "🌫️"; // Nebel

  if (code >= 51 && code <= 57) return "🌦️"; // Nieselregen
  if (code >= 61 && code <= 67) return "🌧️"; // Regen
  if (code >= 71 && code <= 77) return "🌨️"; // Schnee
  if (code >= 80 && code <= 82) return "🌧️"; // Regenschauer
  if (code >= 85 && code <= 86) return "❄️"; // Schneeschauer
  if (code >= 95 && code <= 99) return "⛈️"; // Gewitter

  return "❓"; // Unbekannt
}

String getWeatherDescription(int code) {
  if (code == 0) return "klar";
  if (code == 1) return "überwiegend klar";
  if (code == 2) return "teils bewölkt";
  if (code == 3) return "bewölkt";
  if (code == 45 || code == 48) return "Nebel";

  if (code >= 51 && code <= 57) return "Nieselregen";
  if (code >= 61 && code <= 67) return "Regen";
  if (code >= 71 && code <= 77) return "Schnee";
  if (code >= 80 && code <= 82) return "Regenschauer";
  if (code >= 85 && code <= 86) return "Schneeschauer";
  if (code >= 95 && code <= 99) return "Gewitter";

  return "unbekannt";
}

// ------------------------------------------
// SETUP
// ------------------------------------------
void setup() {
  Serial.begin(115200);
  delay(1000);
  Serial.println();
  Serial.println("ESP32 Wetterstation startet...");

  // WLAN verbinden
  WiFi.mode(WIFI_STA);
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
  Serial.print("Verbinde mit WLAN");
  while (WiFi.status() != WL_CONNECTED) {
    delay(500);
    Serial.print(".");
  }
  Serial.println();

  IPAddress ip = WiFi.localIP();
  Serial.println("WLAN verbunden!");
  Serial.print("IP-Adresse: ");
  Serial.println(ip);
  Serial.print("Rufe im Browser auf: http://");
  Serial.println(ip);

  // Erste Wetterabfrage für alle Orte
  updateAllLocations();
  lastWeatherUpdate  = millis();
  lastLocationSwitch = millis();

  // Webserver-Routen
  server.on("/", HTTP_GET, handleRoot);
  server.on("/update", HTTP_ANY, handleUpdate);
  server.onNotFound(handleNotFound);

  server.begin();
  Serial.println("Webserver gestartet, lausche auf Port 80.");
}

// ------------------------------------------
// LOOP
// ------------------------------------------
void loop() {
  server.handleClient();
  unsigned long now = millis();

  // 1) Alle 10 Minuten automatisch neue Wetterdaten holen
  if (now - lastWeatherUpdate >= WEATHER_UPDATE_INTERVAL) {
    Serial.println("Automatisches Wetter-Update (alle 10 Minuten)...");
    updateAllLocations();
    lastWeatherUpdate = now;
  }

  // 2) Alle 10 Sekunden zum nächsten Ort wechseln
  if (now - lastLocationSwitch >= LOCATION_SWITCH_INTERVAL) {
    currentLocationIndex = (currentLocationIndex + 1) % NUM_LOCATIONS;
    lastLocationSwitch = now;

    Serial.print("Wechsle Anzeige zu Ort: ");
    Serial.println(locations[currentLocationIndex].name);
  }
}

// ------------------------------------------
// Wetter-Abruf für einen Ort
// ------------------------------------------
bool fetchTemperatureForLocation(uint8_t index) {
  if (index >= NUM_LOCATIONS) return false;

  Location &loc = locations[index];

  // Open-Meteo API URL:
  // current=temperature_2m,weather_code liefert Temperatur + Wetterzustand
  String url = "https://api.open-meteo.com/v1/forecast?latitude=";
  url += String(loc.latitude, 6);
  url += "&longitude=";
  url += String(loc.longitude, 6);
  url += "&current=temperature_2m,weather_code&timezone=auto";

  Serial.println("-----------------------------------");
  Serial.print("Hole Wetterdaten fuer: ");
  Serial.println(loc.name);
  Serial.println(url);

  WiFiClientSecure client;
  client.setInsecure();  // Zertifikatsprüfung ausschalten (einfachste Variante)

  HTTPClient http;
  if (!http.begin(client, url)) {
    Serial.println("HTTP: http.begin() fehlgeschlagen!");
    return false;
  }

  int httpCode = http.GET();
  if (httpCode != 200) {
    Serial.print("HTTP Fehler, Code: ");
    Serial.println(httpCode);
    http.end();
    return false;
  }

  String payload = http.getString();
  http.end();

  // JSON parsen
  StaticJsonDocument<2048> doc;
  DeserializationError error = deserializeJson(doc, payload);
  if (error) {
    Serial.print("JSON Deserialisierung fehlgeschlagen: ");
    Serial.println(error.c_str());
    return false;
  }

  JsonObject current = doc["current"];
  if (current.isNull()) {
    Serial.println("JSON enthaelt kein 'current'-Objekt!");
    return false;
  }

  float temp = current["temperature_2m"] | NAN;
  loc.temperature = temp;

  int wcode = current["weather_code"] | -1;
  loc.weatherCode = wcode;

  Serial.print("Temperatur in ");
  Serial.print(loc.name);
  Serial.print(": ");
  Serial.print(loc.temperature, 1);
  Serial.print(" °C  ");
  Serial.print(getWeatherEmoji(loc.weatherCode));
  Serial.print(" (");
  Serial.print(getWeatherDescription(loc.weatherCode));
  Serial.println(")");

  return true;
}

// ------------------------------------------
// Wetter-Abruf für alle Orte
// ------------------------------------------
void updateAllLocations() {
  Serial.println("=== Update aller Orte startet ===");
  for (uint8_t i = 0; i < NUM_LOCATIONS; i++) {
    bool ok = fetchTemperatureForLocation(i);
    if (!ok) {
      Serial.print("Fehler beim Abruf fuer Ort: ");
      Serial.println(locations[i].name);
    }
    // Kleine Pause, um den API-Server nicht zu „spammen“
    delay(300);
  }
  Serial.println("=== Update aller Orte beendet ===");
}

// ------------------------------------------
// HTML-Seite erzeugen
// ------------------------------------------
String buildHtmlPage() {
  Location &loc = locations[currentLocationIndex];

  String html;
  html.reserve(3000);

  html += F("<!DOCTYPE html><html><head>"
            "<meta charset='UTF-8'>"
            "<meta name='viewport' content='width=device-width,initial-scale=1'>"
            "<meta http-equiv='refresh' content='10'>"
            "<title>ESP32 Wetter</title>"
            "<style>"
            "body{font-family:Arial,Helvetica,sans-serif;background:#f5f5f5;margin:0;padding:0;}"
            ".container{max-width:480px;margin:2rem auto;padding:1rem;}"
            ".card{background:#fff;border-radius:10px;padding:1.5rem;box-shadow:0 2px 8px rgba(0,0,0,0.15);}"
            "h1{margin-top:0;font-size:1.6rem;}"
            "p{margin:0.3rem 0;}"
            "ul{padding-left:1.2rem;}"
            "button{margin-top:0.8rem;padding:0.6rem 1.2rem;font-size:1rem;border:none;border-radius:6px;cursor:pointer;background:#2196F3;color:#fff;}"
            "button:hover{background:#1976D2;}"
            ".small{font-size:0.85rem;color:#666;}"
            ".active{font-weight:bold;}"
            "</style>"
            "</head><body><div class='container'><div class='card'>");

  html += F("<h1>ESP32 Wetter</h1>");

  html += F("<p><strong>Aktueller Ort:</strong> ");
  html += loc.name;
  html += F("</p>");

  html += F("<p><strong>Temperatur:</strong> ");
  if (isnan(loc.temperature)) {
    html += F("keine Daten verf&uuml;gbar");
  } else {
    html += String(loc.temperature, 1);
    html += F(" &deg;C ");
    html += getWeatherEmoji(loc.weatherCode);
    html += " (";
    html += getWeatherDescription(loc.weatherCode);
    html += ")";
  }
  html += F("</p>");

  html += F("<p class='small'>Ortswechsel alle 10&nbsp;Sekunden.<br>"
            "Automatische API-Abfrage alle 10&nbsp;Minuten oder per Klick auf <em>Update</em>.</p>");

  html += F("<form action=\"/update\" method=\"POST\">"
            "<button type=\"submit\">Update</button>"
            "</form>");

  html += F("<hr><h3>Alle Orte</h3><ul>");
  for (uint8_t i = 0; i < NUM_LOCATIONS; i++) {
    html += F("<li");
    if (i == currentLocationIndex) html += F(" class='active'");
    html += F(">");
    html += locations[i].name;
    html += F(": ");
    if (isnan(locations[i].temperature)) {
      html += F("(noch keine Daten)");
    } else {
      html += String(locations[i].temperature, 1);
      html += F(" &deg;C ");
      html += getWeatherEmoji(locations[i].weatherCode);
    }
    html += F("</li>");
  }
  html += F("</ul>");

  html += F("</div></div></body></html>");

  return html;
}

// ------------------------------------------
// Webserver-Handler
// ------------------------------------------
void handleRoot() {
  server.send(200, "text/html", buildHtmlPage());
}

void handleUpdate() {
  Serial.println("Update-Button gedrueckt -> hole neue Wetterdaten...");
  updateAllLocations();
  lastWeatherUpdate = millis();
  server.send(200, "text/html", buildHtmlPage());
}

void handleNotFound() {
  String message = "404: Not found\n\n";
  message += "URI: ";
  message += server.uri();
  server.send(404, "text/plain", message);
}
