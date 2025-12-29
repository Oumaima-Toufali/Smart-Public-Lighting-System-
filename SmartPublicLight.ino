#include <WiFi.h>
#include <PubSubClient.h>
#include <ArduinoJson.h>
#include <EEPROM.h>
#include <time.h>
#include <esp_task_wdt.h>

// ============ CONFIGURATION ============
const char* WIFI_SSID = "ZTE_81A7B7";
const char* WIFI_PASSWORD = "49866662";
const char* TB_SERVER = "eu.thingsboard.cloud";
const char* TB_TOKEN = "v8jarohsuesidc7c9cgu";
const int TB_PORT = 1883;

const char* NTP_SERVER = "pool.ntp.org";
const long GMT_OFFSET_SEC = 3600;
const int DAYLIGHT_OFFSET_SEC = 0;

// PINS
#define LDR_PIN 34
#define PIR_PIN 4
#define LED_PIN 17

// ============ MODES ÉCLAIRAGE ============
enum LightingMode {
  MODE_AUTO,           // Détection pure 100%
  MODE_ECO,            // Économie 60%
  MODE_SECURITY,       // Sécurité 30%
  MODE_FULL_AUTO,      // Auto intelligent selon fréquence
  MODE_MANUAL          // Manuel
};

LightingMode currentMode = MODE_AUTO;

// ============ MACHINE À ÉTATS ============
enum SystemState {
  INIT,
  WIFI_CONNECTING,
  WIFI_CONNECTED,
  MQTT_CONNECTING,
  OPERATIONAL,
  OFFLINE_MODE
};

SystemState systemState = INIT;
unsigned long stateTimeout = 0;
const unsigned long WIFI_TIMEOUT = 30000;
const unsigned long MQTT_TIMEOUT = 5000;
const unsigned long OFFLINE_RETRY = 60000;

// ============ HORLOGE LOCALE ============
class LocalClock {
private:
  unsigned long bootTime = 0;
  int lastKnownHour = 20;
  bool ntpSynced = false;
  
public:
  void syncNTP() {
    struct tm timeinfo;
    if (getLocalTime(&timeinfo)) {
      lastKnownHour = timeinfo.tm_hour;
      bootTime = millis() - (timeinfo.tm_hour * 3600000UL + 
                             timeinfo.tm_min * 60000UL);
      ntpSynced = true;
      Serial.printf("⏰ NTP: %02d:%02d:%02d\n", 
                    timeinfo.tm_hour, timeinfo.tm_min, timeinfo.tm_sec);
    }
  }
  
  int getEstimatedHour() {
    if (!ntpSynced) return lastKnownHour;
    unsigned long elapsed = millis();
    if (elapsed < bootTime) return lastKnownHour;
    unsigned long totalMs = elapsed - bootTime;
    int hours = (totalMs / 3600000UL) % 24;
    return hours;
  }
  
  bool isNightTime() {
    int h = getEstimatedHour();
    return (h >= 19 || h < 7);
  }
  
  void getCurrentTime(char* buffer, size_t len) {
    unsigned long elapsed = millis() - bootTime;
    int h = (elapsed / 3600000UL) % 24;
    int m = (elapsed / 60000UL) % 60;
    int s = (elapsed / 1000UL) % 60;
    snprintf(buffer, len, "%02d:%02d:%02d%s", h, m, s, ntpSynced ? "" : "*");
  }
};

LocalClock localClock;

// ============ FILTRE LDR ============
class AdaptiveLDRFilter {
private:
  float filtered = 0;
  float alpha = 0.2;
  int history[5] = {0};
  int historyIndex = 0;
  
public:
  // Constructeur pour initialiser l'historique
  AdaptiveLDRFilter() {
    for (int i = 0; i < 5; i++) history[i] = 0;
  }
  
  int filter(int rawValue) {
    history[historyIndex] = rawValue;
    historyIndex = (historyIndex + 1) % 5;
    
    float mean = 0;
    for (int i = 0; i < 5; i++) mean += history[i];
    mean /= 5;
    
    float variance = 0;
    for (int i = 0; i < 5; i++) {
      variance += pow(history[i] - mean, 2);
    }
    variance /= 5;
    
    alpha = variance > 100 ? 0.3 : 0.15;
    
    if (filtered == 0) filtered = rawValue;
    filtered = alpha * rawValue + (1 - alpha) * filtered;
    
    return (int)filtered;
  }
  
  void reset() {
    filtered = 0;
    for (int i = 0; i < 5; i++) history[i] = 0;
  }
};

AdaptiveLDRFilter ldrFilter;

// ============ DÉTECTEUR MOUVEMENT ============
class SmartMotionDetector {
private:
  unsigned long detections[20] = {0};
  int index = 0;
  unsigned long lastMotion = 0;
  
public:
  int count = 0;
  float frequency = 0.0;
  
  void recordMotion() {
    unsigned long now = millis();
    lastMotion = now;
    count++;
    
    detections[index] = now;
    index = (index + 1) % 20;
    
    updateFrequency();
  }
  
  void updateFrequency() {
    unsigned long now = millis();
    unsigned long window = 60000;
    
    int recent = 0;
    for (int i = 0; i < 20; i++) {
      if (detections[i] > 0 && (now - detections[i]) < window) {
        recent++;
      }
    }
    
    frequency = recent / 1.0;
  }
  
  bool isRecent(unsigned long holdTime) {
    return (millis() - lastMotion) < holdTime;
  }
  
  bool isHighTraffic() {
    return frequency > 3.0;
  }
  
  void reset() {
    for (int i = 0; i < 20; i++) detections[i] = 0;
    index = 0;
  }
};

SmartMotionDetector motionDetector;

// ============ PARAMÈTRES ============
int ldrThreshold = 1000;
unsigned long motionHoldMs = 10000;
unsigned long telemetryInterval = 5000;
unsigned long statsInterval = 300000;

const int PWM_CHANNEL = 0;
const int PWM_FREQ = 5000;
const int PWM_RESOLUTION = 8;

int brightness = 0;
int targetBrightness = 0;
const int BRIGHTNESS_STEP = 5;

bool isDarkState = false;
bool lastPirState = LOW;
unsigned long lastPirChangeTime = 0;
const unsigned long PIR_DEBOUNCE = 50;

unsigned long totalOnTime = 0;
unsigned long lastOnTime = 0;
float energySaved = 0.0;
unsigned long lastEnergyCalc = 0;

unsigned long lastTelemetrySend = 0;
unsigned long lastStatsSend = 0;
unsigned long lastSerialPrint = 0;

const int ADDR_LDR_THRESHOLD = 0;
const int ADDR_MOTION_HOLD = 4;
const int ADDR_MODE = 8;

WiFiClient wifiClient;
PubSubClient client(wifiClient);

// ============ LOGIQUE ÉCLAIRAGE SIMPLIFIÉE ============
int calculateSmartBrightness(bool isDark, bool motionRecent, int hour) {
  
  // ✅ RÈGLE SIMPLE ET CLAIRE :
  // LED s'allume UNIQUEMENT si (LDR < threshold) ET (mouvement détecté)
  
  if (!isDark || !motionRecent) {
    return 0;  // ✅ ÉTEINT dans tous les autres cas
  }
  
  // ✅ Les deux conditions sont remplies : obscurité + mouvement
  switch (currentMode) {
    case MODE_ECO:
      return 60;  // Mode économie : 60%
    
    case MODE_SECURITY:
      return 30;  // Mode sécurité : 30%
    
    case MODE_FULL_AUTO:
      // Adaptation selon fréquence
      if (motionDetector.isHighTraffic()) return 100;
      if (motionDetector.frequency > 1.5) return 80;
      return 60;
    
    case MODE_MANUAL:
      return targetBrightness;  // Contrôle manuel
    
    case MODE_AUTO:
    default:
      return 100;  // ✅ Pleine puissance
  }
}

// ============ GESTION ÉTAT SYSTÈME ============
void handleSystemState() {
  unsigned long now = millis();
  
  switch (systemState) {
    case INIT:
      systemState = WIFI_CONNECTING;
      WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
      stateTimeout = now;
      Serial.println("📡 WiFi connecting...");
      break;
      
    case WIFI_CONNECTING:
      if (WiFi.status() == WL_CONNECTED) {
        systemState = MQTT_CONNECTING;
        stateTimeout = now;
        Serial.print("✅ WiFi OK - IP: ");
        Serial.println(WiFi.localIP());
        
        configTime(GMT_OFFSET_SEC, DAYLIGHT_OFFSET_SEC, NTP_SERVER);
        delay(500);
        localClock.syncNTP();
      } else if (now - stateTimeout > WIFI_TIMEOUT) {
        systemState = OFFLINE_MODE;
        stateTimeout = now;
        Serial.println("⚠️  WiFi timeout -> Mode offline");
      }
      break;
      
    case MQTT_CONNECTING:
      if (client.connect("ESP32", TB_TOKEN, NULL)) {
        client.subscribe("v1/devices/me/rpc/request/+");
        systemState = OPERATIONAL;
        Serial.println("✅ MQTT OK - Opérationnel");
      } else if (now - stateTimeout > MQTT_TIMEOUT) {
        systemState = OFFLINE_MODE;
        stateTimeout = now;
        Serial.println("⚠️  MQTT timeout -> Mode offline");
      }
      break;
      
    case OPERATIONAL:
      if (!client.connected() || WiFi.status() != WL_CONNECTED) {
        systemState = OFFLINE_MODE;
        stateTimeout = now;
        Serial.println("⚠️  Connexion perdue -> Mode offline");
      }
      break;
      
    case OFFLINE_MODE:
      if (now - stateTimeout > OFFLINE_RETRY) {
        if (WiFi.status() != WL_CONNECTED) {
          systemState = WIFI_CONNECTING;
          WiFi.reconnect();
          stateTimeout = now;
          Serial.println("🔄 Reconnexion WiFi...");
        } else {
          systemState = MQTT_CONNECTING;
          stateTimeout = now;
          Serial.println("🔄 Reconnexion MQTT...");
        }
      }
      break;
  }
}

// ============ ÉCONOMIES ============
void calculateEnergySavings() {
  unsigned long now = millis();
  
  if (lastEnergyCalc == 0 || now < lastEnergyCalc) {  // Protection débordement
    lastEnergyCalc = now;
    return;
  }
  
  unsigned long elapsed = now - lastEnergyCalc;
  if (elapsed == 0) return;
  
  float maxPower = 10.0;
  float currentPower = (brightness / 100.0) * maxPower;
  float powerSaved = maxPower - currentPower;
  
  float hours = elapsed / 3600000.0;
  energySaved += (powerSaved / 1000.0) * hours;
  
  lastEnergyCalc = now;
}

// ============ TÉLÉMÉTRIE ============
void sendOptimizedTelemetry(int ldr, bool isDark, int pir, bool motionRecent) {
  if (systemState != OPERATIONAL) return;
  
  StaticJsonDocument<384> doc;
  
  doc["ldr"] = ldr;
  doc["pir"] = pir;
  doc["bright"] = brightness;
  doc["target"] = targetBrightness;
  doc["mode"] = (int)currentMode;
  doc["dark"] = isDark ? 1 : 0;
  doc["motion"] = motionRecent ? 1 : 0;
  doc["freq"] = motionDetector.frequency;
  doc["rssi"] = WiFi.RSSI();
  
  char buffer[384];
  serializeJson(doc, buffer);
  
  if (!client.publish("v1/devices/me/telemetry", buffer)) {
    Serial.println("❌ Télémétrie failed");
  }
}

// ============ STATISTIQUES ============
void sendStatistics() {
  if (systemState != OPERATIONAL) return;
  
  StaticJsonDocument<256> doc;
  
  doc["energy_kwh"] = energySaved;
  doc["uptime_h"] = millis() / 3600000;
  doc["motion_count"] = motionDetector.count;
  doc["on_time_min"] = totalOnTime / 60000;
  doc["heap"] = ESP.getFreeHeap();
  doc["threshold"] = ldrThreshold;
  doc["hold_ms"] = motionHoldMs;
  
  char buffer[256];
  serializeJson(doc, buffer);
  
  client.publish("v1/devices/me/attributes", buffer);
  Serial.println("📊 Stats envoyées");
}

// ============ RPC CALLBACK ============
void rpcCallback(char* topic, byte* payload, unsigned int length) {
  if (length > 512) return;
  
  char message[513];
  memcpy(message, payload, length);
  message[length] = '\0';
  
  StaticJsonDocument<256> doc;
  if (deserializeJson(doc, message)) return;
  
  String method = doc["method"];
  
  if (method == "setMode") {
    int newMode = doc["params"];
    if (newMode >= 0 && newMode <= 4) {
      currentMode = (LightingMode)newMode;
      EEPROM.put(ADDR_MODE, newMode);
      EEPROM.commit();
      
      const char* modeNames[] = {"Auto", "Eco", "Security", "Full Auto", "Manual"};
      Serial.printf("🔧 Mode: %s\n", modeNames[newMode]);
    }
  }
  else if (method == "setBrightness") {
    int br = doc["params"];
    if (br >= 0 && br <= 100) {
      currentMode = MODE_MANUAL;
      targetBrightness = br;
      Serial.printf("💡 Manuel: %d%%\n", br);
    }
  }
  else if (method == "setThreshold") {
    int val = doc["params"];
    if (val > 0 && val < 4095) {
      ldrThreshold = val;
      EEPROM.put(ADDR_LDR_THRESHOLD, val);
      EEPROM.commit();
      Serial.printf("🌙 Seuil: %d\n", val);
    }
  }
  else if (method == "setHoldTime") {
    int val = doc["params"];
    if (val >= 1000 && val <= 300000) {
      motionHoldMs = val;
      EEPROM.put(ADDR_MOTION_HOLD, val);
      EEPROM.commit();
      Serial.printf("⏱️  Hold: %dms\n", val);
    }
  }
  else if (method == "reset") {
    Serial.println("🔄 Reboot...");
    delay(1000);
    ESP.restart();
  }
  else if (method == "calibrate") {
    Serial.println("🔧 Calibration LDR...");
    int minVal = 4095, maxVal = 0;
    for (int i = 0; i < 50; i++) {
      int val = analogRead(LDR_PIN);
      minVal = min(minVal, val);
      maxVal = max(maxVal, val);
      delay(100);
    }
    ldrThreshold = (minVal + maxVal) / 2;
    EEPROM.put(ADDR_LDR_THRESHOLD, ldrThreshold);
    EEPROM.commit();
    Serial.printf("✅ Auto: %d (min=%d, max=%d)\n", ldrThreshold, minVal, maxVal);
  }
  else if (method == "resetEEPROM") {
    Serial.println("🔄 Reset EEPROM aux valeurs par défaut...");
    ldrThreshold = 1000;
    motionHoldMs = 10000;
    currentMode = MODE_AUTO;
    
    EEPROM.put(ADDR_LDR_THRESHOLD, ldrThreshold);
    EEPROM.put(ADDR_MOTION_HOLD, motionHoldMs);
    EEPROM.put(ADDR_MODE, (int)currentMode);
    EEPROM.commit();
    
    Serial.println("✅ EEPROM réinitialisé:");
    Serial.printf("   • Seuil LDR: %d\n", ldrThreshold);
    Serial.printf("   • Hold: %dms\n", motionHoldMs);
    Serial.printf("   • Mode: AUTO\n");
  }
}

// ============ PIR ============
void handlePIR() {
  unsigned long now = millis();
  bool pirReading = digitalRead(PIR_PIN);
  
  if (pirReading != lastPirState && (now - lastPirChangeTime > PIR_DEBOUNCE)) {
    lastPirState = pirReading;
    lastPirChangeTime = now;
    
    if (pirReading == HIGH) {
      motionDetector.recordMotion();
      
      char time[16];
      localClock.getCurrentTime(time, sizeof(time));
      Serial.printf("[%s] 🚶 PIR #%d | Fréq: %.1f/min\n", 
                    time, motionDetector.count, motionDetector.frequency);
      
      int ldr = ldrFilter.filter(analogRead(LDR_PIN));
      sendOptimizedTelemetry(ldr, isDarkState, HIGH, true);
      lastTelemetrySend = now;
    }
  }
}

// ============ LED ============
void updateBrightness() {
  if (brightness < targetBrightness) {
    brightness = min(brightness + BRIGHTNESS_STEP, targetBrightness);
  } else if (brightness > targetBrightness) {
    brightness = max(brightness - BRIGHTNESS_STEP, targetBrightness);
  }
  
  int pwmValue = map(brightness, 0, 100, 0, 255);
  
  #if ESP_ARDUINO_VERSION >= ESP_ARDUINO_VERSION_VAL(3, 0, 0)
    ledcWrite(LED_PIN, pwmValue);
  #else
    ledcWrite(PWM_CHANNEL, pwmValue);
  #endif
}

// ============ SETUP ============
void setup() {
  Serial.begin(115200);
  delay(1000);
  
  Serial.println("\n╔════════════════════════════════════════╗");
  Serial.println("║  🌟 ÉCLAIRAGE INTELLIGENT v3.2        ║");
  Serial.println("║     Logique Simplifiée & Validée      ║");
  Serial.println("╚════════════════════════════════════════╝\n");
  
  // PWM LED
  #if ESP_ARDUINO_VERSION >= ESP_ARDUINO_VERSION_VAL(3, 0, 0)
    ledcAttach(LED_PIN, PWM_FREQ, PWM_RESOLUTION);
    ledcWrite(LED_PIN, 0);
  #else
    ledcSetup(PWM_CHANNEL, PWM_FREQ, PWM_RESOLUTION);
    ledcAttachPin(LED_PIN, PWM_CHANNEL);
    ledcWrite(PWM_CHANNEL, 0);
  #endif
  
  pinMode(PIR_PIN, INPUT);
  
  // Watchdog
  #if ESP_ARDUINO_VERSION >= ESP_ARDUINO_VERSION_VAL(3, 0, 0)
    esp_task_wdt_config_t wdt_config = {
      .timeout_ms = 60000,
      .idle_core_mask = 0,
      .trigger_panic = true
    };
    esp_task_wdt_init(&wdt_config);
    esp_task_wdt_add(NULL);
  #else
    esp_task_wdt_init(60, true);
    esp_task_wdt_add(NULL);
  #endif
  Serial.println("🐕 Watchdog: 60s");
  
  // EEPROM
  EEPROM.begin(512);
  
  // Lecture avec validation stricte
  EEPROM.get(ADDR_LDR_THRESHOLD, ldrThreshold);
  if (ldrThreshold <= 0 || ldrThreshold > 4095) {
    Serial.println("⚠️  Seuil LDR invalide, réinitialisation à 1000");
    ldrThreshold = 1000;
    EEPROM.put(ADDR_LDR_THRESHOLD, ldrThreshold);
    EEPROM.commit();
  }
  
  EEPROM.get(ADDR_MOTION_HOLD, motionHoldMs);
  if (motionHoldMs <= 0 || motionHoldMs > 300000) {
    Serial.println("⚠️  Hold time invalide, réinitialisation à 10000ms");
    motionHoldMs = 10000;
    EEPROM.put(ADDR_MOTION_HOLD, motionHoldMs);
    EEPROM.commit();
  }
  
  int savedMode;
  EEPROM.get(ADDR_MODE, savedMode);
  if (savedMode >= 0 && savedMode <= 4) {
    currentMode = (LightingMode)savedMode;
  }
  
  Serial.printf("📊 Seuil LDR: %d (Valeurs < %d = DARK)\n", ldrThreshold, ldrThreshold);
  Serial.printf("⏱️  Hold: %dms\n", motionHoldMs);
  
  const char* modeNames[] = {"AUTO (100%)", "ECO (60%)", "SECURITY (30%)", "FULL_AUTO (Adaptatif)", "MANUAL"};
  Serial.printf("🤖 Mode: %s\n\n", modeNames[(int)currentMode]);
  
  Serial.println("💡 RÈGLE D'ALLUMAGE SIMPLIFIÉE :");
  Serial.println("   ✅ LED ON  = (LDR < threshold) ET (Mouvement = OUI)");
  Serial.println("   ❌ LED OFF = Tous les autres cas\n");
  
  Serial.println("📋 TABLEAU DE VÉRITÉ :");
  Serial.println("   LDR<threshold | Mouvement | LED");
  Serial.println("   ─────────────┼───────────┼─────");
  Serial.println("   OUI          | OUI       | ✅ ON");
  Serial.println("   OUI          | NON       | ❌ OFF");
  Serial.println("   NON          | OUI       | ❌ OFF");
  Serial.println("   NON          | NON       | ❌ OFF\n");
  
  // Stabilisation LDR
  Serial.println("🔄 Stabilisation capteurs...");
  for (int i = 0; i < 10; i++) {
    ldrFilter.filter(analogRead(LDR_PIN));
    delay(100);
  }
  
  // Initialisation état obscurité
  int initialLDR = ldrFilter.filter(analogRead(LDR_PIN));
  isDarkState = (initialLDR < ldrThreshold);
  Serial.printf("🌙 État initial: %s (LDR=%d, Seuil=%d)\n\n", 
                isDarkState ? "DARK" : "LIGHT", initialLDR, ldrThreshold);
  
  // WiFi/MQTT
  WiFi.mode(WIFI_STA);
  client.setServer(TB_SERVER, TB_PORT);
  client.setCallback(rpcCallback);
  client.setBufferSize(512);
  
  systemState = INIT;
  
  Serial.println("✅ Système prêt (fonctionne offline)\n");
  Serial.println("━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━\n");
  
  lastEnergyCalc = millis();
}

// ============ LOOP ============
void loop() {
  esp_task_wdt_reset();
  unsigned long now = millis();
  
  handleSystemState();
  
  if (systemState == OPERATIONAL) {
    client.loop();
  }
  
  // ========== LOGIQUE LOCALE ==========
  
  int ldr = ldrFilter.filter(analogRead(LDR_PIN));
  
  // Hystérésis obscurité
  if (ldr > ldrThreshold + 40) {
    isDarkState = false;
  } else if (ldr < ldrThreshold - 40) {
    isDarkState = true;
  }
  
  handlePIR();
  motionDetector.updateFrequency();
  
  bool motionRecent = motionDetector.isRecent(motionHoldMs);
  int hour = localClock.getEstimatedHour();
  
  // ✅ CALCUL LUMINOSITÉ SIMPLIFIÉ
  if (currentMode != MODE_MANUAL) {
    targetBrightness = calculateSmartBrightness(isDarkState, motionRecent, hour);
  }
  
  int oldBrightness = brightness;
  updateBrightness();
  
  // Détection changement état
  bool ledOn = (brightness > 0);
  bool wasOn = (oldBrightness > 0);
  
  if (ledOn != wasOn) {
    if (ledOn) {
      lastOnTime = now;
    } else {
      if (lastOnTime > 0) {
        totalOnTime += (now - lastOnTime);
      }
    }
    
    char time[16];
    localClock.getCurrentTime(time, sizeof(time));
    Serial.printf("[%s] 💡 LED %d%% → %s | LDR:%d PIR:%d Motion:%s\n", 
                  time, brightness, ledOn ? "ON" : "OFF", 
                  ldr, lastPirState, motionRecent ? "YES" : "NO");
    
    if (systemState == OPERATIONAL) {
      sendOptimizedTelemetry(ldr, isDarkState, lastPirState, motionRecent);
      lastTelemetrySend = now;
    }
  }
  
  calculateEnergySavings();
  
  // Télémétrie périodique
  if (systemState == OPERATIONAL && now - lastTelemetrySend >= telemetryInterval) {
    sendOptimizedTelemetry(ldr, isDarkState, lastPirState, motionRecent);
    lastTelemetrySend = now;
  }
  
  // Stats périodiques
  if (systemState == OPERATIONAL && now - lastStatsSend >= statsInterval) {
    sendStatistics();
    lastStatsSend = now;
  }
  
  // Logs console avec DEBUG
  if (now - lastSerialPrint >= 2000) {  // Toutes les 2 secondes
    char time[16];
    localClock.getCurrentTime(time, sizeof(time));
    
    Serial.printf("[%s] DEBUG: LDR=%d %s %d | PIR=%d Motion=%s | → LED=%d%%\n",
                  time, 
                  ldr, 
                  ldr < ldrThreshold ? "<" : ">",
                  ldrThreshold,
                  lastPirState,
                  motionRecent ? "YES" : "NO ",
                  brightness);
    lastSerialPrint = now;
  }
  
  delay(50);
}
