/*
  Smart Classroom AC: คุมแอร์ห้องเรียนด้วยตารางเรียน + YOLO ผ่าน MQTT

  Board: ESP32 Dev Module, ESP32 Arduino core 3.x หรือ 4.x
  Libraries (Library Manager):
    - PubSubClient (Nick O'Leary)
    - ArduinoJson v7 (Benoit Blanchon)
    - IRremoteESP8266 2.9.0 ขึ้นไป (ใช้เฉพาะตอนตั้ง AC_DRIVER_IR)

  ก่อนอัปโหลด: คัดลอก secrets.example.h เป็น secrets.h แล้วใส่ค่าจริง
  กติกาเปิด/ปิดแอร์อยู่ใน ac_logic.h
*/

#include <ArduinoJson.h>
#include <Preferences.h>
#include <PubSubClient.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <time.h>

#include "settings.h"
#include "secrets.h"
#include "ac_logic.h"
#include "ac_driver.h"

#define TOPIC_BASE "classroom/" ROOM_ID "/"
const char* T_CMD = TOPIC_BASE "cmd";            // เว็บ -> ESP32
const char* T_CONFIG = TOPIC_BASE "config";      // เว็บ -> ESP32 (retained)
const char* T_VISION = TOPIC_BASE "vision";      // กล้อง -> ESP32, เว็บ
const char* T_STATE = TOPIC_BASE "state";        // ESP32 -> เว็บ (retained)
const char* T_STATUS = TOPIC_BASE "status";      // online/offline (retained, LWT)

const uint32_t HEARTBEAT_MS = 30000;
const uint32_t RECONNECT_MS = 5000;

// ชุด Root CA ที่ฝังมากับ ESP32 Arduino core 3.x หรือ 4.x
extern const uint8_t caBundleStart[] asm("_binary_x509_crt_bundle_start");
extern const uint8_t caBundleEnd[] asm("_binary_x509_crt_bundle_end");

WiFiClientSecure tls;
PubSubClient mqtt(tls);
Preferences prefs;
Controller ctl;

String clientId;
String lastCmdId;
const char* configError = nullptr;
bool stateDirty = true;
uint32_t lastPublish = 0;
uint32_t lastMqttTry = 0;
uint32_t lastTick = 0;

void applyAc() {
  acDriverApply(ctl.acOn, ctl.tempC);
  if (prefs.getBool("on", false) != ctl.acOn) prefs.putBool("on", ctl.acOn);
  stateDirty = true;
}

void handleCommand(const uint8_t* data, size_t len) {
  JsonDocument doc;
  if (deserializeJson(doc, data, len)) return;
  const char* id = doc["id"] | "";
  const char* act = doc["act"] | "";
  if (!*id || lastCmdId == id) return;  // QoS 1 อาจส่งซ้ำ

  if (!strcmp(act, "on") || !strcmp(act, "off")) {
    bool hold = !strcmp(doc["hold"] | "period", "forever");
    ctl.manual(!strcmp(act, "on"), hold, millis());
    applyAc();  // ส่งทุกครั้งแม้สถานะเดิม เผื่อแอร์ไม่ได้รับ IR รอบก่อน
  } else if (!strcmp(act, "auto")) {
    ctl.mode = MODE_AUTO;
    lastTick = 0;  // ตัดสินใหม่ทันที
  } else if (!strcmp(act, "temp")) {
    int t = doc["temp"] | 0;
    if (t < 16 || t > 30) return;
    ctl.tempC = t;
    prefs.putUChar("temp", t);
    if (ctl.acOn) applyAc();
  } else {
    return;
  }
  lastCmdId = id;
  stateDirty = true;
  Serial.printf("[CMD] %s\n", act);
}

void handleConfig(const uint8_t* data, size_t len) {
  if (len == 0) return;
  uint32_t oldVersion = ctl.cfg.version;
  configError = parseConfig(data, len, ctl.cfg);
  stateDirty = true;
  if (configError) {
    Serial.printf("[CONFIG] ใช้ไม่ได้: %s\n", configError);
    return;
  }
  if (ctl.cfg.version != oldVersion) {
    prefs.putBytes("cfg", &ctl.cfg, sizeof(Config));
    Serial.printf("[CONFIG] saved v%lu\n", (unsigned long)ctl.cfg.version);
  }
  lastTick = 0;
}

void handleVision(const uint8_t* data, size_t len) {
  JsonDocument doc;
  if (deserializeJson(doc, data, len) || !doc["people"].is<int>()) return;
  int n = doc["people"];
  if (n < 0) return;
  if (n != ctl.people) stateDirty = true;
  ctl.onVision(n, millis());
}

void onMessage(char* topic, uint8_t* payload, unsigned int len) {
  if (!strcmp(topic, T_CMD)) handleCommand(payload, len);
  else if (!strcmp(topic, T_CONFIG)) handleConfig(payload, len);
  else if (!strcmp(topic, T_VISION)) handleVision(payload, len);
}

void publishState() {
  time_t now = time(nullptr);
  JsonDocument doc;
  doc["on"] = ctl.acOn;
  doc["temp"] = ctl.tempC;
  doc["mode"] = ctl.mode == MODE_AUTO ? "auto" : ctl.mode == MODE_MANUAL_HOLD ? "hold" : "period";
  doc["reason"] = ctl.reason;
  doc["people"] = ctl.people;
  doc["occupied"] = ctl.occupied(millis());
  doc["camera"] = ctl.cameraOnline(millis());
  doc["cfgVer"] = ctl.cfg.version;
  if (configError) doc["cfgError"] = configError;
  doc["cmdId"] = lastCmdId;
  doc["driver"] = AC_DRIVER == AC_DRIVER_IR ? "ir" : "relay";
  doc["rssi"] = WiFi.RSSI();
  doc["time"] = (uint32_t)now;

  char buf[512];
  size_t n = serializeJson(doc, buf, sizeof(buf));
  if (mqtt.publish(T_STATE, (const uint8_t*)buf, n, true)) {
    stateDirty = false;
    lastPublish = millis();
  }
}

void connectMqtt() {
  if (WiFi.status() != WL_CONNECTED || mqtt.connected()) return;
  if (lastMqttTry != 0 && millis() - lastMqttTry < RECONNECT_MS) return;
  lastMqttTry = millis();

  Serial.print("[MQTT] connecting... ");
  // LWT: ถ้า ESP32 หลุด broker จะประกาศ offline ให้เอง
  if (!mqtt.connect(clientId.c_str(), MQTT_USER, MQTT_PASS, T_STATUS, 1, true, "offline")) {
    char err[120] = "";
    tls.lastError(err, sizeof(err));
    Serial.printf("failed state=%d %s\n", mqtt.state(), err);
    return;
  }
  Serial.println("ok");
  mqtt.publish(T_STATUS, "online", true);
  mqtt.subscribe(T_CMD, 1);
  mqtt.subscribe(T_CONFIG, 1);
  mqtt.subscribe(T_VISION, 0);
  stateDirty = true;
}

void runLogic() {
  if (lastTick != 0 && millis() - lastTick < 1000) return;
  lastTick = millis();
  static const char* prevReason = "";
  static Mode prevMode = MODE_AUTO;
  static bool prevCamera = false;

  time_t t = time(nullptr);
  bool timeOk = t > 1700000000;
  struct tm lt;
  localtime_r(&t, &lt);
  if (ctl.tick(timeOk, lt.tm_wday, lt.tm_hour * 60 + lt.tm_min, millis())) applyAc();

  bool camera = ctl.cameraOnline(millis());
  if (strcmp(prevReason, ctl.reason) || prevMode != ctl.mode || prevCamera != camera) stateDirty = true;
  prevReason = ctl.reason;
  prevMode = ctl.mode;
  prevCamera = camera;
}

void setup() {
  prefs.begin("classroom-ac");
  ctl.minOffMs = MIN_OFF_SECONDS * 1000UL;
  ctl.tempC = prefs.getUChar("temp", 25);
  if (prefs.getBytesLength("cfg") == sizeof(Config)) {
    Config saved;
    prefs.getBytes("cfg", &saved, sizeof(Config));
    if (saved.valid()) ctl.cfg = saved;
  }
  ctl.begin(prefs.getBool("on", false), millis());

  Serial.begin(115200);
  acDriverBegin(ctl.acOn);
  pinMode(STATUS_LED_PIN, OUTPUT);
  Serial.println("\nSmart Classroom AC starting (" ROOM_ID ")");

  WiFi.mode(WIFI_STA);
  WiFi.setAutoReconnect(true);
  WiFi.setSleep(false);  // ปิดโหมดประหยัดไฟของ Wi-Fi เพื่อให้รับคำสั่งเร็วที่สุด
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
  configTzTime(TIMEZONE, "pool.ntp.org", "time.google.com");

#ifdef MQTT_CA_CERT
  tls.setCACert(MQTT_CA_CERT);
#else
  tls.setCACertBundle(caBundleStart, caBundleEnd - caBundleStart);
#endif
  tls.setHandshakeTimeout(10);

  clientId = String("esp32-" ROOM_ID "-") + String((uint32_t)ESP.getEfuseMac(), HEX);
  mqtt.setServer(MQTT_HOST, MQTT_PORT);
  mqtt.setCallback(onMessage);
  mqtt.setBufferSize(6144);  // ตารางเรียนพร้อมชื่อวิชาภาษาไทย
  mqtt.setKeepAlive(15);
}

void loop() {
  connectMqtt();
  mqtt.loop();
  runLogic();
  if (mqtt.connected() && (stateDirty || millis() - lastPublish >= HEARTBEAT_MS)) publishState();
  digitalWrite(STATUS_LED_PIN, mqtt.connected());
  delay(2);
}
