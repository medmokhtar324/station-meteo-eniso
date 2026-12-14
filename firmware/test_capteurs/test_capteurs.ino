/*
 * Test des 3 capteurs -> Moniteur série (115200 bauds)
 * DS3231 (date/heure) + DHT22/AM2302 (T, HR) + SPS30 (PM)
 *
 * Câblage réel :
 *   DHT22  : DATA -> GPIO4, VCC -> 3V3
 *   DS3231 : bus I2C n°1 (Wire)  SDA -> GPIO22, SCL -> GPIO23, VCC 3V3
 *   SPS30  : bus I2C n°2 (Wire1) SDA -> GPIO12, SCL -> GPIO14, VDD 5V, SEL -> GND
 *
 * Bibliothèques : RTClib (Adafruit), DHT sensor library (Adafruit)
 *                 + Adafruit Unified Sensor,
 *                 "Sensirion I2C SPS30" (+ "Sensirion Core", installée avec)
 */

#include <Wire.h>
#include <RTClib.h>
#include <DHT.h>
#include <SensirionI2cSps30.h>

#define DHTPIN  4
#define DHTTYPE DHT22

#define RTC_SDA 22
#define RTC_SCL 23
#define SPS_SDA 12
#define SPS_SCL 14

RTC_DS3231 rtc;
DHT dht(DHTPIN, DHTTYPE);
SensirionI2cSps30 sps30;
bool sps30Ok = false;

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
  // Règle l'heure seulement si le DS3231 l'a perdue (pile vide / premier usage)
  if (rtc.lostPower()) {
    rtc.adjust(DateTime(F(__DATE__), F(__TIME__)));
    Serial.println("DS3231 réglé sur l'heure de compilation.");
  }

  sps30.begin(Wire1, SPS30_I2C_ADDR_69);
  sps30.stopMeasurement();   // repart d'un état propre après un reset
  delay(100);
  for (int i = 0; i < 5 && !sps30Ok; i++) {
    if (sps30.startMeasurement(SPS30_OUTPUT_FORMAT_OUTPUT_FORMAT_FLOAT) == 0) sps30Ok = true;
    else { Serial.println("SPS30 introuvable, nouvel essai..."); delay(500); }
  }
  if (sps30Ok) {
    Serial.println("SPS30 démarré (valeurs stables après ~30 s).");

    // Diagnostic : registre d'état (bit 21 = vitesse ventilateur, 5 = laser, 4 = ventilateur)
    delay(2000);
    uint32_t etat = 0;
    if (sps30.readDeviceStatusRegister(etat) == 0) {
      Serial.printf("SPS30 état = 0x%08lX", (unsigned long)etat);
      if (etat & (1UL << 21)) Serial.print("  -> ALERTE vitesse ventilateur (alimentation 5V ?)");
      if (etat & (1UL << 5))  Serial.print("  -> ERREUR laser");
      if (etat & (1UL << 4))  Serial.print("  -> ERREUR ventilateur (bloqué ou cassé)");
      if (etat == 0) Serial.print("  -> OK");
      Serial.println();
    }

    // Nettoyage du ventilateur (soufflerie max ~10 s) pour chasser la poussière
    if (sps30.startFanCleaning() == 0) {
      Serial.println("Nettoyage du ventilateur SPS30 (10 s)...");
      delay(12000);
    }
  }
  else Serial.println("Erreur : SPS30 absent (vérifier 5V, SEL->GND, SDA=12 / SCL=14).");
}

void loop() {
  delay(2000);

  DateTime now = rtc.now();
  char dateHeure[25];
  snprintf(dateHeure, sizeof(dateHeure), "%02d/%02d/%04d %02d:%02d:%02d",
           now.day(), now.month(), now.year(),
           now.hour(), now.minute(), now.second());
  Serial.print(dateHeure);
  Serial.flush();   // ligne envoyée avant la lecture du DHT22 (évite les caractères parasites)

  float humidite = dht.readHumidity();
  float temperature = dht.readTemperature();
  if (isnan(humidite) || isnan(temperature)) {
    Serial.print("  |  DHT22 : erreur de lecture");
  } else {
    Serial.printf("  |  T : %.1f °C  |  HR : %.1f %%", temperature, humidite);
  }

  if (sps30Ok) {
    uint16_t pret = 0;
    float pm1, pm25, pm4, pm10, nc05, nc1, nc25, nc4, nc10, taille;
    if (sps30.readDataReadyFlag(pret) == 0 && pret &&
        sps30.readMeasurementValuesFloat(pm1, pm25, pm4, pm10,
                                         nc05, nc1, nc25, nc4, nc10, taille) == 0) {
      Serial.printf("  |  PM1 : %.1f  PM2.5 : %.1f  PM4 : %.1f  PM10 : %.1f µg/m³",
                    pm1, pm25, pm4, pm10);
      // Diagnostic : nombre de particules et taille typique
      Serial.printf("  |  NC0.5 : %.0f #/cm³  |  taille : %.2f µm", nc05, taille);
    } else {
      Serial.print("  |  SPS30 : pas encore de donnée");
    }
  } else {
    Serial.print("  |  SPS30 : absent");
  }
  Serial.println();
  Serial.flush();
}
