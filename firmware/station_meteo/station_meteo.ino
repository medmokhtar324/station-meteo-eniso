/*
 * Station météo ENISo - ESP32 + DHT22 (AM2302) + SPS30 + DS3231 -> InfluxDB
 *
 * Câblage réel :
 *   DHT22 / AM2302 : DATA -> GPIO4, VCC -> 3V3, GND -> GND
 *   DS3231 : bus I2C n°1 (Wire)  SDA -> GPIO22, SCL -> GPIO23, VCC 3V3
 *   SPS30  : bus I2C n°2 (Wire1) SDA -> GPIO12, SCL -> GPIO14, VDD 5V,
 *            SEL -> GND (obligatoire pour le mode I2C)
 *
 * Bibliothèques (Gestionnaire de bibliothèques Arduino) :
 *   - "RTClib" (Adafruit)
 *   - "DHT sensor library" (Adafruit) + "Adafruit Unified Sensor"
 *   - "Sensirion I2C SPS30" (+ "Sensirion Core") -> #include <SensirionI2cSps30.h>
 *   - "ESP8266 Influxdb" (Tobias Schürg, InfluxDB-Client-for-Arduino) -> #include <InfluxDbClient.h>
 *
 * Envoi vers InfluxDB Cloud en HTTPS : l'heure doit être juste avant la
 * connexion (validation du certificat). Elle vient de NTP, sinon du DS3231.
 */

#include <WiFi.h>
#include <Wire.h>
#include <time.h>
#include <RTClib.h>
#include <DHT.h>
#include <SensirionI2cSps30.h>
#include <InfluxDbClient.h>
#include <InfluxDbCloud.h>   // certificat InfluxDbCloud2CACert
#include <sys/time.h>

// ===================== CONFIGURATION =====================
// Identifiants Wi-Fi et InfluxDB : copier secrets.h.example en secrets.h
// et le remplir. secrets.h est ignoré par git (voir .gitignore).
#include "secrets.h"

#define STATION_ID      "station-1"   // changer pour chacune des 4 stations
#define PERIODE_ENVOI_MS 60000UL      // une mesure par minute
// =====================================================

// Fuseau horaire Tunisie (UTC+1, pas d'heure d'été) pour l'affichage série.
// Le DS3231 et InfluxDB travaillent en UTC.
#define TZ_INFO "<+01>-1"   // UTC+1 (format POSIX ; "UTC1" voudrait dire UTC-1)
#define NTP_SERVER1 "pool.ntp.org"
#define NTP_SERVER2 "time.google.com"

#define DHTPIN  4
#define DHTTYPE DHT22
#define RTC_SDA 22
#define RTC_SCL 23
#define SPS_SDA 12
#define SPS_SCL 14

RTC_DS3231 rtc;
DHT dht(DHTPIN, DHTTYPE);
SensirionI2cSps30 sps30;
InfluxDBClient client;
Point mesure("meteo");

bool sps30Ok = false;

// Déclarée en haut du fichier : l'IDE Arduino génère les prototypes de
// fonctions avant le code, le type doit donc être connu dès le début.
struct MesurePM { float pm1, pm25, pm4, pm10, taille; };
unsigned long dernierEnvoi = 0;

// ---------- Wi-Fi ----------
void connecterWiFi() {
  if (WiFi.status() == WL_CONNECTED) return;
  Serial.print("Connexion Wi-Fi");
  WiFi.mode(WIFI_STA);
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
  unsigned long debut = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - debut < 20000) {
    delay(500);
    Serial.print(".");
  }
  if (WiFi.status() == WL_CONNECTED) {
    Serial.print(" OK, IP : ");
    Serial.println(WiFi.localIP());
  } else {
    Serial.println(" échec (on continue avec l'heure du DS3231)");
  }
}

// ---------- Heure : NTP -> DS3231 ----------
// Règle le DS3231 sur NTP (UTC) quand le Wi-Fi est dispo.
// Sans Wi-Fi, on ne touche au DS3231 que s'il a perdu l'heure (pile vide).
void synchroniserRTC() {
  if (WiFi.status() == WL_CONNECTED) {
    configTzTime(TZ_INFO, NTP_SERVER1, NTP_SERVER2);
    struct tm t;
    if (getLocalTime(&t, 10000)) {
      time_t epoch = time(nullptr);           // UTC
      rtc.adjust(DateTime((uint32_t)epoch));
      Serial.println("DS3231 synchronisé par NTP (UTC).");
      return;
    }
    Serial.println("NTP indisponible.");
  }
  if (rtc.lostPower()) {
    // Dernier recours : heure de compilation (heure locale du PC -> UTC)
    rtc.adjust(DateTime(F(__DATE__), F(__TIME__)) - TimeSpan(0, 1, 0, 0));
    Serial.println("DS3231 avait perdu l'heure : réglé sur l'heure de compilation.");
  }
  // Sans NTP, on donne l'heure du DS3231 à l'ESP32 (nécessaire pour le HTTPS)
  struct timeval tv = { (time_t)rtc.now().unixtime(), 0 };
  settimeofday(&tv, nullptr);
  setenv("TZ", TZ_INFO, 1);
  tzset();
  Serial.println("Heure système prise sur le DS3231.");
}

// ---------- SPS30 ----------
void initialiserSPS30() {
  sps30.begin(Wire1, SPS30_I2C_ADDR_69);   // SPS30 sur le 2e bus (12/14)
  sps30.stopMeasurement();
  delay(100);
  for (int i = 0; i < 5 && !sps30Ok; i++) {
    if (sps30.startMeasurement(SPS30_OUTPUT_FORMAT_OUTPUT_FORMAT_FLOAT) == 0) sps30Ok = true;
    else { Serial.println("SPS30 introuvable, nouvel essai..."); delay(500); }
  }
  if (sps30Ok) Serial.println("SPS30 prêt (premières valeurs fiables après ~30 s).");
  else Serial.println("Erreur : SPS30 absent (vérifier 5V, SEL->GND, SDA=12 / SCL=14).");
}

bool lireSPS30(MesurePM &m) {
  if (!sps30Ok) return false;
  uint16_t pret = 0;
  for (int i = 0; i < 10; i++) {                 // attend jusqu'à ~1 s
    if (sps30.readDataReadyFlag(pret) != 0) return false;
    if (pret) break;
    delay(100);
  }
  if (!pret) return false;
  float nc05, nc1, nc25, nc4, nc10;
  return sps30.readMeasurementValuesFloat(m.pm1, m.pm25, m.pm4, m.pm10,
                                          nc05, nc1, nc25, nc4, nc10, m.taille) == 0;
}

// ---------- InfluxDB ----------
void initialiserInflux() {
  client.setConnectionParams(INFLUXDB_URL, INFLUXDB_ORG, INFLUXDB_BUCKET,
                             INFLUXDB_TOKEN, InfluxDbCloud2CACert);
  // Horodatage en secondes ; garde jusqu'à 60 mesures en mémoire si le Cloud est injoignable
  client.setWriteOptions(WriteOptions()
                           .writePrecision(WritePrecision::S)
                           .batchSize(1)
                           .bufferSize(60));
  mesure.addTag("station", STATION_ID);

  if (WiFi.status() == WL_CONNECTED) {
    if (client.validateConnection()) {
      Serial.print("Connecté à InfluxDB : ");
      Serial.println(client.getServerUrl());
    } else {
      Serial.print("InfluxDB injoignable : ");
      Serial.println(client.getLastErrorMessage());
    }
  }
}

// ---------- Setup ----------
void setup() {
  Serial.begin(115200);
  delay(500);

  Wire.begin(RTC_SDA, RTC_SCL);    // bus du DS3231
  Wire1.begin(SPS_SDA, SPS_SCL);   // bus du SPS30
  dht.begin();

  if (!rtc.begin(&Wire)) {
    Serial.println("Erreur : module DS3231 introuvable ! Vérifiez SDA=22 / SCL=23.");
    while (1) delay(1000);
  }

  connecterWiFi();
  synchroniserRTC();
  initialiserSPS30();
  initialiserInflux();
}

// ---------- Loop ----------
void loop() {
  if (millis() - dernierEnvoi < PERIODE_ENVOI_MS && dernierEnvoi != 0) return;
  dernierEnvoi = millis();

  connecterWiFi();   // reconnexion si le Wi-Fi a sauté

  DateTime maintenant = rtc.now();                         // UTC
  DateTime local = maintenant + TimeSpan(0, 1, 0, 0);      // UTC+1 pour l'affichage

  float humidite = dht.readHumidity();
  float temperature = dht.readTemperature();
  bool dhtOk = !(isnan(humidite) || isnan(temperature));

  MesurePM pm;
  bool pmOk = lireSPS30(pm);

  char dateHeure[25];
  snprintf(dateHeure, sizeof(dateHeure), "%02d/%02d/%04d %02d:%02d:%02d",
           local.day(), local.month(), local.year(),
           local.hour(), local.minute(), local.second());
  Serial.print(dateHeure);

  if (!dhtOk && !pmOk) {
    Serial.println("  |  Aucune mesure valide (DHT22 et SPS30).");
    return;
  }

  mesure.clearFields();
  if (dhtOk) {
    mesure.addField("temperature", temperature);
    mesure.addField("humidite", humidite);
    Serial.printf("  |  T : %.1f °C  |  HR : %.1f %%", temperature, humidite);
  } else {
    Serial.print("  |  DHT22 : erreur");
  }
  if (pmOk) {
    mesure.addField("pm1_0", pm.pm1);
    mesure.addField("pm2_5", pm.pm25);
    mesure.addField("pm4_0", pm.pm4);
    mesure.addField("pm10",  pm.pm10);
    mesure.addField("taille_particules", pm.taille);
    Serial.printf("  |  PM1 : %.1f  PM2.5 : %.1f  PM10 : %.1f µg/m³",
                  pm.pm1, pm.pm25, pm.pm10);
  } else {
    Serial.print("  |  SPS30 : pas de donnée");
  }
  mesure.addField("rssi", WiFi.RSSI());
  mesure.setTime((unsigned long long)maintenant.unixtime()); // horodatage du DS3231
  Serial.println();
  Serial.flush();   // finir d'envoyer la ligne avant l'émission Wi-Fi (évite les caractères parasites)

  if (!client.writePoint(mesure)) {
    Serial.print("Échec d'envoi InfluxDB (mis en mémoire tampon) : ");
    Serial.println(client.getLastErrorMessage());
  }
}
