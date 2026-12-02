#pragma once

// Activation du reseau
// 0 = test sans WiFi et MQTT
// 1 = fonctionnement normal
#define ENABLE_NETWORK 1

// Configuration WiFi
#define WIFI_SSID "VOTRE_SSID"          // a remplacer par le nom du Wi-Fi
#define WIFI_PASS "VOTRE_MOT_DE_PASSE"  // a remplacer (ne pas publier le vrai)

// Configuration MQTT
#define BROKER_HOST "192.168.1.42"
#define BROKER_PORT 1883
#define MQTT_USER ""
#define MQTT_PASS ""

// Configuration production
#define TOPIC_ROOT "cplab"
#define LINE_NAME "Festo CP Lab 400"
#define WIP_MAX_DEFAULT 10

// Configuration maintenance
#define MACHINE_NUM 1
#define MACHINE_NAME "Convoyeur poste 1"

// Capteur de vibration
#define VIB_PIN 53
#define VIB_AO_PIN -1
#define VIB_ACTIVE_LOW true

// Seuils de detection
#define TH_OFF_DEFAULT 11.88802f
#define TH_HIGH_DEFAULT 238.1014f
#define CV_ABNORMAL 0.3f
#define OFF_CONFIRM_S 3
#define ABN_CONFIRM_S 3