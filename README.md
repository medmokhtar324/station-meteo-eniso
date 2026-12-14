# 🌦️ Station météo autonome — ENISo

Réseau de stations météo DIY à base d'**ESP32** qui mesurent la température, l'humidité et les particules fines (PM1 → PM10), horodatent les mesures avec une RTC et les envoient chaque minute vers **InfluxDB Cloud**, visualisées dans un tableau de bord **Grafana**.

Projet semestriel — **École Nationale d'Ingénieurs de Sousse (ENISo)**, filière Mécatronique, année universitaire 2025/2026.

![Tableau de bord Grafana](docs/captures/dashboard_vue_complete.jpg)

## 👥 Équipe

- Mohamed Rayen Bnouni
- Fatma Ben Lassoued
- Mohamed El Mokhtar Ely Salem

**Encadrants :** M. Moncef Ghiss, M. Badreddine Bouzouita

## 🎯 Objectif

Concevoir un réseau de **4 stations météo** autonomes réparties sur le campus, chacune dans un abri ventilé alimenté par panneau solaire, pour suivre en temps réel la qualité de l'air et les conditions climatiques.

## 🧰 Matériel

| Composant | Rôle | Alimentation |
|---|---|---|
| ESP32 | Microcontrôleur + Wi-Fi | USB / solaire |
| DHT22 (AM2302) | Température + humidité | 3,3 V |
| Sensirion SPS30 | Particules fines PM1 / PM2.5 / PM4 / PM10 (I2C) | 5 V |
| RTC DS3231 | Horloge temps réel (secours si pas de NTP) | 3,3 V |
| Panneau solaire + ventilateur | Autonomie et ventilation de l'abri | — |

## 🔌 Câblage

| Capteur | Broche capteur | ESP32 |
|---|---|---|
| DHT22 | DATA | GPIO 4 |
| DS3231 (bus `Wire`) | SDA / SCL | GPIO 22 / GPIO 23 |
| SPS30 (bus `Wire1`) | SDA / SCL | GPIO 12 / GPIO 14 |
| SPS30 | SEL | GND (obligatoire pour le mode I2C) |
| SPS30 | VDD | 5 V |

Le SPS30 est sur un **second bus I2C** (`Wire1`), séparé de la RTC.

## 🏗️ Architecture

```
[DHT22]──┐
[SPS30]──┼──> ESP32 ──Wi-Fi/HTTPS──> InfluxDB Cloud (bucket "station") ──SQL──> Grafana
[DS3231]─┘     (1 mesure / minute, mesure "meteo", tag "station")
```

- Heure : NTP au démarrage, sinon DS3231 (indispensable pour valider le certificat HTTPS).
- Base : InfluxDB Cloud Serverless (v3), donc les requêtes Grafana sont en **SQL** (pas de Flux).

## 📁 Contenu du dépôt

```
firmware/
  test_capteurs/      Sketch de test des capteurs (moniteur série uniquement)
  station_meteo/      Sketch final : mesures + envoi InfluxDB
    secrets.h.example Modèle des identifiants à copier en secrets.h
grafana/              Tableaux de bord Grafana à importer (JSON)
docs/
  captures/           Captures du tableau de bord
```

## 🚀 Mise en route

1. **Bibliothèques Arduino** (Gestionnaire de bibliothèques) :
   - `RTClib` (Adafruit)
   - `DHT sensor library` + `Adafruit Unified Sensor`
   - `Sensirion I2C SPS30` (+ `Sensirion Core`)
   - `ESP8266 Influxdb` (InfluxDB-Client-for-Arduino)
2. Carte : **ESP32 Dev Module** (paquet `esp32` d'Espressif).
3. Tester d'abord les capteurs avec `firmware/test_capteurs/test_capteurs.ino` (115200 bauds).
4. Copier `firmware/station_meteo/secrets.h.example` en `secrets.h` et y mettre le Wi-Fi et le token InfluxDB.
5. Changer `STATION_ID` (`station-1` … `station-4`) pour chaque station, puis téléverser `station_meteo.ino`.
6. Dans Grafana : ajouter une source InfluxDB (langage **SQL**, base `station`), puis importer `grafana/dashboard_station_meteo_v2.json`.

## 📸 Captures

| Conditions actuelles | Historique 24 h |
|---|---|
| ![](docs/captures/dashboard_conditions_actuelles.jpg) | ![](docs/captures/dashboard_historique_24h.jpg) |
| **Synthèse et évolution** | **Réseau de stations** |
| ![](docs/captures/dashboard_synthese_evolution.jpg) | ![](docs/captures/dashboard_reseau_stations.jpg) |

## 🔒 Sécurité

Aucun identifiant n'est publié dans ce dépôt. `secrets.h` est ignoré par git ; ne jamais y committer un vrai token.
